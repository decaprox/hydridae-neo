#include "hy/python/runtime.hpp"

#include <fstream>

#include <mutex>

// LeakSanitizer (sanitizer builds): the embedded CPython is never finalized (07 §1.1), so what
// it and NumPy hold at exit is reported as leaked. Not our memory. Linked into every binary that
// uses hy::python (tests, hyd, the editor); a no-op without the sanitizer.
extern "C" __attribute__((used, visibility("default"))) const char *__lsan_default_suppressions()
{
    return "leak:libpython3\nleak:_multiarray_umath\nleak:numpy\n";
}

extern "C" __attribute__((used, visibility("default"))) const char *__lsan_default_options()
{
    return "print_suppressions=0";
}

namespace hy::python {

namespace {

std::once_flag once;
std::optional<std::string> init_error;
std::optional<std::filesystem::path> the_venv;
std::function<void(const std::string &)> the_log;

void say(const std::string &text)
{
    if (the_log)
        the_log("python: " + text);
}

std::filesystem::path site_packages_of(const std::filesystem::path &venv)
{
    return venv / "lib" /
           ("python" + std::to_string(PY_MAJOR_VERSION) + "." + std::to_string(PY_MINOR_VERSION)) /
           "site-packages";
}

/// Puts the venv's site-packages first (its .pth files too), and without the system's packages
/// when the venv does not include them.
constexpr const char *use_venv = R"py(
import os, site, sys
def _hy_use_venv(venv, packages):
    system = False
    try:
        with open(os.path.join(venv, "pyvenv.cfg")) as f:
            for line in f:
                key, _, value = line.partition("=")
                if key.strip() == "include-system-site-packages":
                    system = value.strip().lower() == "true"
    except OSError:
        pass
    if not system:
        sys.path[:] = [p for p in sys.path
                       if not (("site-packages" in p or "dist-packages" in p)
                               and not p.startswith(venv))]
    before = list(sys.path)
    site.addsitedir(packages)
    added = [p for p in sys.path if p not in before]
    sys.path[:] = added + [p for p in sys.path if p not in added]
    sys.prefix = sys.exec_prefix = venv
)py";
Sdk *the_sdk = nullptr; // never destroyed: the interpreter is never finalized

void load()
{
    py::initialize_interpreter(true);
    {
        try {
            if (the_venv) {
                py::object builtins = py::module_::import("builtins");
                py::dict scope;
                builtins.attr("exec")(use_venv, scope);
                scope["_hy_use_venv"](the_venv->string(), site_packages_of(*the_venv).string());
            }
            py::module_ types = py::module_::import("types");
            py::module_ module = types.attr("ModuleType")("hydridae");
            py::object builtins = py::module_::import("builtins");
            py::object code = builtins.attr("compile")(py::str(std::string(sdk_source())),
                                                       "hydridae/__init__.py", "exec");
            builtins.attr("exec")(code, module.attr("__dict__"));
            py::module_::import("sys").attr("modules")["hydridae"] = module;
            module.attr("_install_stdout")();
            // The watchdog's exception (07 §1.5): defined here, the SDK file stays unchanged.
            py::dict scope;
            builtins.attr("exec")(
                "class Timeout(BaseException):\n"
                "    \"\"\"A Python call ran longer than --python-timeout.\"\"\"\n",
                scope);
            module.attr("Timeout") = scope["Timeout"];
            module.attr("Timeout").attr("__module__") = "hydridae";
            auto *s = new Sdk{module,
                              module.attr("bang"),
                              module.attr("Quantity"),
                              module.attr("Waveform"),
                              module.attr("Timeout"),
                              module.attr("Array"),
                              std::nullopt};
            try {
                s->numpy = py::module_::import("numpy");
            } catch (const py::error_already_set &) {
                // arrays come as lists (07 §1.1)
            }
            the_sdk = s;
            if (the_log) {
                py::module_ sys = py::module_::import("sys");
                say("interpreter started: Python " + version() + ", prefix " +
                    py::str(sys.attr("prefix")).cast<std::string>());
                if (the_venv)
                    say("venv " + the_venv->string() + " on sys.path");
                std::string path;
                for (const py::handle p : sys.attr("path"))
                    path += (path.empty() ? "" : ":") + py::str(p).cast<std::string>();
                say("sys.path " + path);
                say(s->numpy ? "numpy " + py::str(s->numpy->attr("__version__")).cast<std::string>()
                             : std::string("no numpy: arrays come as lists"));
            }
        } catch (const py::error_already_set &e) {
            init_error = std::string("python: ") + e.what();
            say(std::string("interpreter failed: ") + e.what());
        }
    }
    // Release the GIL taken by initialize_interpreter: every user acquires it.
    PyEval_SaveThread();
}

} // namespace

std::expected<void, std::string> init()
{
    std::call_once(once, load);
    if (init_error)
        return std::unexpected(*init_error);
    return {};
}

std::expected<void, std::string> set_venv(const std::filesystem::path &dir)
{
    auto venv = check_venv(dir);
    if (!venv)
        return std::unexpected(venv.error());
    the_venv = *venv;
    return {};
}

std::expected<std::filesystem::path, std::string> check_venv(const std::filesystem::path &dir)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path venv = fs::weakly_canonical(fs::absolute(dir, ec), ec);
    const fs::path cfg = venv / "pyvenv.cfg";
    if (!fs::exists(cfg, ec))
        return std::unexpected(dir.string() + ": not a virtual environment (no pyvenv.cfg)");
    // made with the same Python (major.minor) as the one built in
    const std::string want =
        std::to_string(PY_MAJOR_VERSION) + "." + std::to_string(PY_MINOR_VERSION);
    std::ifstream in(cfg);
    for (std::string line; std::getline(in, line);) {
        const auto eq = line.find('=');
        if (eq == std::string::npos)
            continue;
        std::string key = line.substr(0, eq), value = line.substr(eq + 1);
        const auto trim = [](std::string &t) {
            t.erase(0, t.find_first_not_of(" \t"));
            t.erase(t.find_last_not_of(" \t\r") + 1);
        };
        trim(key);
        trim(value);
        if ((key == "version" || key == "version_info") && !value.starts_with(want + ".") &&
            value != want)
            return std::unexpected(dir.string() + ": made with Python " + value +
                                   ", the engine has " + want);
    }
    if (!fs::is_directory(site_packages_of(venv), ec))
        return std::unexpected(dir.string() + ": no " + site_packages_of(venv).string());
    return venv;
}

std::string version()
{
    return PY_VERSION;
}

void set_log(std::function<void(const std::string &)> log)
{
    the_log = std::move(log);
}

std::optional<std::filesystem::path> venv()
{
    return the_venv;
}

std::optional<std::filesystem::path> venv_site_packages()
{
    if (!the_venv)
        return std::nullopt;
    return site_packages_of(*the_venv);
}

const Sdk &sdk()
{
    return *the_sdk;
}

void forget_numpy()
{
    the_sdk->numpy.reset();
}

py::tuple create_inline(const std::string &code, const py::list &args, const py::dict &attrs,
                        const std::string &name)
{
    return sdk().module.attr("_create_inline")(code, args, attrs, name);
}

py::tuple create_class(const py::object &cls, const py::list &args, const py::dict &attrs)
{
    return sdk().module.attr("_create_class")(cls, args, attrs);
}

py::tuple invoke(const py::object &obj, const char *method, const py::tuple &args,
                 std::int64_t inlet, double time_s)
{
    return sdk().module.attr("_invoke")(obj, method, args, inlet, time_s);
}

py::list load_library(const std::string &path, const std::string &module_name)
{
    return sdk().module.attr("_load_library")(path, module_name);
}

std::pair<std::string, std::string> describe(const py::error_already_set &e)
{
    std::string full;
    try {
        full = py::str(sdk().module.attr("_format_exception")(e.value()));
    } catch (const py::error_already_set &) {
        full = e.what();
    }
    std::string last = full;
    while (!last.empty() && last.back() == '\n')
        last.pop_back();
    if (const auto nl = last.rfind('\n'); nl != std::string::npos)
        last = last.substr(nl + 1);
    if (last.empty())
        last = "python error";
    return {last, full};
}

} // namespace hy::python
