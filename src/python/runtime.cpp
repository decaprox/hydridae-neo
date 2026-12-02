#include "hy/python/runtime.hpp"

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
Sdk *the_sdk = nullptr; // never destroyed: the interpreter is never finalized

void load()
{
    py::initialize_interpreter(true);
    {
        try {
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
                              std::nullopt};
            try {
                s->numpy = py::module_::import("numpy");
            } catch (const py::error_already_set &) {
                // arrays come as lists (07 §1.1)
            }
            the_sdk = s;
        } catch (const py::error_already_set &e) {
            init_error = std::string("python: ") + e.what();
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

const Sdk &sdk()
{
    return *the_sdk;
}

void forget_numpy()
{
    the_sdk->numpy.reset();
}

py::tuple create_inline(const std::string &code, const py::list &args, const py::dict &attrs)
{
    return sdk().module.attr("_create_inline")(code, args, attrs);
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
