// `hyd`: the engine daemon and CLI (03-engine §13). So far: run, trace, check, fmt, libs and
// list-nodes; `docs` comes with M3-08 and `serve` with M4.
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <mutex>
#include <thread>

#ifdef HYD_WITH_SERVER
#include <QCoreApplication>
#include <QHostAddress>
#include <QTimer>

#include "hy/server/server.hpp"
#endif
#include "commands.hpp"
#include "hy/engine/engine.hpp"
#include "libs.hpp"
#ifdef HYD_WITH_PLUGINS
#include "hy/plugin/host.hpp"
#endif
#include "trace.hpp"
#ifdef HYD_WITH_PYTHON
#include "hy/python/runtime.hpp"
#include "hy/python/watchdog.hpp"
#endif
#ifdef HYD_WITH_IO_RUNTIME
#include <QCoreApplication>

#include "hy/io_runtime/qt_io_runtime.hpp"
#endif

namespace fs = std::filesystem;

namespace {

std::atomic<bool> g_stop{false};

extern "C" void on_signal(int)
{
    g_stop.store(true, std::memory_order_relaxed);
}

constexpr const char *usage =
    "Hydridae engine\n\n"
    "Usage: hyd [OPTIONS] <COMMAND>\n\n"
    "Commands:\n"
    "  run PATCH [--duration SECONDS] [--stats]   Run a patch headless; `print` output goes to "
    "stdout\n"
#ifdef HYD_WITH_SERVER
    "  serve [PATCH] [--listen ADDR:PORT] [--root DIR] [--token T] [--viewers-control]\n"
    "                                             Run the engine with the session server (editor "
    "clients connect over the network)\n"
#endif
    "  check PATCH                                Load a patch and report problems without running "
    "it\n"
    "  fmt PATCH [--check]                        Rewrite a patch file in canonical form\n"
    "  docs [--out FILE] [--patches DIR]          Generate the node reference (Markdown) and help "
    "patches\n"
    "  libs                                       List the libraries and abstractions in the "
    "library path\n"
    "  list-nodes [--category C]                  List available node types\n"
    "  trace PATCH [--until MS] [--script FILE] [--probe NODE:OUTLET]... [--wall-base NS]\n"
    "                                             Run on a virtual clock and print a reproducible "
    "record\n\n"
    "Options:\n"
    "  --lib DIR    Directory with libraries and abstractions (repeatable; also "
    "HYDRIDAE_LIB_PATH)\n"
    "  --plugin F   Plugin: a shared library with node types (repeatable; also "
    "HYDRIDAE_PLUGINS,\n"
    "               separated by `:`). Native code, unsandboxed: load only your own\n"
    "  --python-timeout MS  Interrupt a synchronous Python call after MS milliseconds (0: off)\n"
    "  --python-venv DIR    Packages for Python nodes from this venv (also HYDRIDAE_VENV,\n"
    "               VIRTUAL_ENV); made with the same Python as the one built in\n"
    "  -h, --help   Print help\n"
    "  -V, --version\n";

struct Args
{
    std::string command;
    std::vector<std::string> positional;
    std::vector<fs::path> libs;
    std::vector<fs::path> plugins;
    std::optional<std::string> python_timeout;
    std::optional<std::string> python_venv;
    std::optional<std::string> duration, until, script, wall_base, category, out, patches, listen,
        root, token;
    bool viewers_control = false;
    bool check = false;
    std::vector<std::string> probes;
    bool stats = false;
};

/// A tiny parser for `--name value` and `--name=value`.
std::expected<Args, std::string> parse_args(int argc, char **argv)
{
    Args a;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        std::optional<std::string> inline_value;
        if (arg.starts_with("--")) {
            if (const auto eq = arg.find('='); eq != std::string::npos) {
                inline_value = arg.substr(eq + 1);
                arg.resize(eq);
            }
        }
        const auto value = [&]() -> std::expected<std::string, std::string> {
            if (inline_value)
                return *inline_value;
            if (i + 1 >= argc)
                return std::unexpected("a value is required for '" + arg +
                                       "' but none was supplied");
            return std::string(argv[++i]);
        };
        const auto take = [&](std::optional<std::string> &dst) -> std::optional<std::string> {
            auto v = value();
            if (!v)
                return v.error();
            dst = std::move(*v);
            return std::nullopt;
        };
        std::optional<std::string> err;
        if (arg == "--lib") {
            std::optional<std::string> v;
            err = take(v);
            if (v)
                a.libs.emplace_back(*v);
        } else if (arg == "--plugin") {
            std::optional<std::string> v;
            err = take(v);
            if (v)
                a.plugins.emplace_back(*v);
        } else if (arg == "--python-timeout") {
            err = take(a.python_timeout);
        } else if (arg == "--python-venv") {
            err = take(a.python_venv);
        } else if (arg == "--duration") {
            err = take(a.duration);
        } else if (arg == "--until") {
            err = take(a.until);
        } else if (arg == "--script") {
            err = take(a.script);
        } else if (arg == "--wall-base") {
            err = take(a.wall_base);
        } else if (arg == "--probe") {
            std::optional<std::string> v;
            err = take(v);
            if (v)
                a.probes.push_back(*v);
        } else if (arg == "--listen") {
            err = take(a.listen);
        } else if (arg == "--root") {
            err = take(a.root);
        } else if (arg == "--token") {
            err = take(a.token);
        } else if (arg == "--viewers-control") {
            a.viewers_control = true;
        } else if (arg == "--out") {
            err = take(a.out);
        } else if (arg == "--patches") {
            err = take(a.patches);
        } else if (arg == "--category") {
            err = take(a.category);
        } else if (arg == "--check") {
            a.check = true;
        } else if (arg == "--stats") {
            a.stats = true;
        } else if (arg == "-h" || arg == "--help") {
            std::fputs(usage, stdout);
            std::exit(0);
        } else if (arg == "-V" || arg == "--version") {
            std::puts("hyd 0.1.0");
            std::exit(0);
        } else if (arg.starts_with("--")) {
            return std::unexpected("unexpected argument '" + arg + "' found");
        } else if (a.command.empty()) {
            a.command = arg;
        } else {
            a.positional.push_back(arg);
        }
        if (err)
            return std::unexpected(*err);
    }
    return a;
}

void print_event(const hy::EngineEvent &e)
{
    switch (e.kind) {
    case hy::EngineEvent::Kind::Log:
        std::printf("%s\n", e.text.c_str());
        break;
    case hy::EngineEvent::Kind::NodeError:
        std::fprintf(stderr, "error #%u: %s\n", e.node->v, e.text.c_str());
        break;
    case hy::EngineEvent::Kind::NodeOk:
        break;
    case hy::EngineEvent::Kind::NodeStatus:
        if (e.status)
            std::fprintf(stderr, "status #%u: %s\n", e.node->v, e.status->c_str());
        break;
    }
    std::fflush(stdout);
}

/// Libraries shared between the watcher thread and the engine thread.
struct SharedLibs
{
    std::mutex mutex;
    hy::Libraries libs;
#ifdef HYD_WITH_PYTHON
    hy::python::Libraries py_libs;
#endif
#ifdef HYD_WITH_PLUGINS
    hy::plugin::Host plugins; // engine thread only
#endif
};

/// Loads the plugins into a running engine, so that they are reloaded when their files change
/// (ADR-0014). Problems are printed as warnings.
void load_plugins(SharedLibs &shared, hy::Engine &engine, const std::vector<fs::path> &paths)
{
#ifdef HYD_WITH_PLUGINS
    for (const fs::path &path : paths) {
        auto info = shared.plugins.load(engine, path);
        if (!info) {
            std::fprintf(stderr, "warning: %s\n", info.error().c_str());
            continue;
        }
        for (const std::string &name : info->skipped)
            std::fprintf(stderr, "warning: %s: node type `%s` already exists and is skipped\n",
                         path.c_str(), name.c_str());
    }
#else
    (void)shared;
    (void)engine;
    if (!paths.empty())
        std::fprintf(stderr, "warning: built without plugin support: --plugin is ignored\n");
#endif
}

/// Polls library files once a second and reloads changed ones on the engine thread (ends with
/// `g_stop`; `libs` must outlive it).
std::thread spawn_watcher(SharedLibs &shared, hy::EngineHandle handle,
                          std::function<void(hy::Engine &)> after = {})
{
    return std::thread([&shared, handle = std::move(handle), after = std::move(after)] {
        while (!g_stop.load(std::memory_order_relaxed)) {
            for (int i = 0; i < 20 && !g_stop.load(std::memory_order_relaxed); ++i)
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            if (g_stop.load(std::memory_order_relaxed))
                break;
            bool changed = false;
            {
                const std::lock_guard lock(shared.mutex);
                changed = shared.libs.changed();
#ifdef HYD_WITH_PYTHON
                changed = changed || shared.py_libs.changed();
#endif
            }
#ifdef HYD_WITH_PLUGINS
            changed = changed || !shared.plugins.plugins().empty(); // checked on the engine thread
#endif
            if (!changed)
                continue;
            const bool alive = handle.call([&shared, &after](hy::Engine &e) {
                std::vector<std::string> log;
                {
                    const std::lock_guard lock(shared.mutex);
                    log = shared.libs.reload_changed(e);
#ifdef HYD_WITH_PYTHON
                    for (std::string &line : shared.py_libs.reload_changed(e))
                        log.push_back(std::move(line));
#endif
#ifdef HYD_WITH_PLUGINS
                    for (std::string &line : shared.plugins.reload_changed(e))
                        log.push_back(std::move(line));
#endif
                }
                for (std::string &line : log)
                    e.log(std::move(line));
                if (after)
                    after(e);
            });
            if (!alive)
                break;
        }
    });
}

std::expected<bool, std::string> cmd_run(const Args &a)
{
    if (a.positional.size() != 1)
        return std::unexpected("run: expected one PATCH argument");
    auto patch = hy::hyd::read_patch_file(a.positional[0]);
    if (!patch)
        return std::unexpected(patch.error());
    std::optional<std::chrono::nanoseconds> duration;
    if (a.duration) {
        char *end = nullptr;
        const double secs = std::strtod(a.duration->c_str(), &end);
        if (end == a.duration->c_str() || *end != '\0' || !(secs >= 0.0) || secs > 1e9)
            return std::unexpected("--duration: invalid value '" + *a.duration + "'");
        duration = std::chrono::nanoseconds(static_cast<std::int64_t>(secs * 1e9));
    }
    hy::hyd::Loaded loaded = hy::hyd::build_registry(hy::hyd::lib_dirs(a.libs));
    for (const std::string &p : loaded.problems)
        std::fprintf(stderr, "warning: %s\n", p.c_str());
#ifdef HYD_WITH_IO_RUNTIME
    // Device nodes run their IO on the Qt IO thread (01 §2.1); its event loop needs a
    // QCoreApplication. Declared before the engine: the engine goes first (T6).
    int qt_argc = 1;
    char qt_name[] = "hyd";
    char *qt_argv[] = {qt_name, nullptr};
    QCoreApplication qt_app(qt_argc, qt_argv);
    hy::io::QtIoRuntime io;
#endif
    hy::Engine engine(std::move(loaded.registry), hy::ClockMode::Real);
#ifdef HYD_WITH_IO_RUNTIME
    engine.set_runtime(&io);
#endif
    SharedLibs libs;
    libs.libs = std::move(loaded.abstractions);
#ifdef HYD_WITH_PYTHON
    libs.py_libs = std::move(loaded.py_libs);
#endif
    load_plugins(libs, engine, hy::hyd::plugin_paths(a.plugins));

    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);
    std::thread timer;
    if (duration) {
        timer = std::thread([d = *duration] {
            const auto deadline = std::chrono::steady_clock::now() + d;
            while (!g_stop.load(std::memory_order_relaxed) &&
                   std::chrono::steady_clock::now() < deadline)
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            g_stop.store(true, std::memory_order_relaxed);
        });
    }
    std::thread watcher = spawn_watcher(libs, engine.handle());
    const hy::LoadReport report = engine.load(std::move(*patch));
    for (const std::string &p : report.problems)
        std::fprintf(stderr, "warning: %s\n", p.c_str());
    for (const hy::EngineEvent &e : engine.drain_events())
        print_event(e);
    engine.run_realtime(g_stop, [](std::vector<hy::EngineEvent> events) {
        for (const hy::EngineEvent &e : events)
            print_event(e);
    });
    g_stop.store(true);
    if (timer.joinable())
        timer.join();
    if (watcher.joinable())
        watcher.join();
    if (a.stats)
        std::fputs(hy::to_string(engine.metrics()).c_str(), stderr);
    return true;
}

std::expected<bool, std::string> cmd_trace(const Args &a)
{
    if (a.positional.size() != 1)
        return std::unexpected("trace: expected one PATCH argument");
    hy::hyd::TraceOptions opts;
    if (a.until) {
        char *end = nullptr;
        opts.until_ms = std::strtod(a.until->c_str(), &end);
        if (end == a.until->c_str() || *end != '\0')
            return std::unexpected("--until: invalid value '" + *a.until + "'");
    }
    if (a.script)
        opts.script = fs::path(*a.script);
    if (a.wall_base) {
        char *end = nullptr;
        opts.wall_base = std::strtoll(a.wall_base->c_str(), &end, 10);
        if (end == a.wall_base->c_str() || *end != '\0')
            return std::unexpected("--wall-base: invalid value '" + *a.wall_base + "'");
    }
    for (const std::string &p : a.probes) {
        auto spec = hy::hyd::ProbeSpec::parse(p);
        if (!spec)
            return std::unexpected("--probe: " + spec.error());
        opts.probes.push_back(*spec);
    }
    hy::hyd::Loaded loaded =
        hy::hyd::build_registry(hy::hyd::lib_dirs(a.libs), hy::hyd::plugin_paths(a.plugins));
    for (const std::string &p : loaded.problems)
        std::fprintf(stderr, "warning: %s\n", p.c_str());
    auto text = hy::hyd::run_trace(std::move(loaded.registry), a.positional[0], opts);
    if (!text)
        return std::unexpected(text.error());
    std::fputs(text->c_str(), stdout);
    return true;
}

std::expected<bool, std::string> cmd_check(const Args &a)
{
    if (a.positional.size() != 1)
        return std::unexpected("check: expected one PATCH argument");
    hy::hyd::Loaded loaded =
        hy::hyd::build_registry(hy::hyd::lib_dirs(a.libs), hy::hyd::plugin_paths(a.plugins));
    for (const std::string &p : loaded.problems)
        std::fprintf(stderr, "warning: %s\n", p.c_str());
    auto r = hy::hyd::check(std::move(loaded.registry), a.positional[0]);
    if (!r)
        return std::unexpected(r.error());
    std::fputs(r->out.c_str(), stdout);
    return r->ok;
}

std::expected<bool, std::string> cmd_fmt(const Args &a)
{
    if (a.positional.size() != 1)
        return std::unexpected("fmt: expected one PATCH argument");
    auto r = hy::hyd::fmt(a.positional[0], a.check);
    if (!r)
        return std::unexpected(r.error());
    std::fputs(r->out.c_str(), stdout);
    return r->ok;
}

std::expected<bool, std::string> cmd_docs(const Args &a)
{
    hy::hyd::Loaded loaded =
        hy::hyd::build_registry(hy::hyd::lib_dirs(a.libs), hy::hyd::plugin_paths(a.plugins));
    for (const std::string &p : loaded.problems)
        std::fprintf(stderr, "warning: %s\n", p.c_str());
    std::optional<fs::path> out, patches;
    if (a.out)
        out = *a.out;
    if (a.patches)
        patches = *a.patches;
    auto r = hy::hyd::docs(loaded.registry, out, patches);
    if (!r)
        return std::unexpected(r.error());
    std::fputs(r->out.c_str(), stdout);
    std::fputs(r->log.c_str(), stderr);
    return true;
}

std::expected<bool, std::string> cmd_libs(const Args &a)
{
    std::fputs(
        hy::hyd::describe_libs(hy::hyd::lib_dirs(a.libs), hy::hyd::plugin_paths(a.plugins)).c_str(),
        stdout);
    return true;
}

std::expected<bool, std::string> cmd_list_nodes(const Args &a)
{
    hy::hyd::Loaded loaded =
        hy::hyd::build_registry(hy::hyd::lib_dirs(a.libs), hy::hyd::plugin_paths(a.plugins));
    for (const std::string &p : loaded.problems)
        std::fprintf(stderr, "warning: %s\n", p.c_str());
    std::fputs(hy::hyd::list_nodes(loaded.registry, a.category).c_str(), stdout);
    return true;
}

#ifdef HYD_WITH_SERVER
std::expected<bool, std::string> cmd_serve(const Args &a, int argc, char **argv)
{
    if (a.positional.size() > 1)
        return std::unexpected("serve: expected at most one PATCH argument");
    std::error_code ec;
    const fs::path root = fs::canonical(a.root.value_or("."), ec);
    if (ec)
        return std::unexpected("--root " + a.root.value_or(".") + ": " + ec.message());
    std::string listen =
        a.listen.value_or("127.0.0.1:" + std::to_string(hy::protocol::default_port));
    const auto colon = listen.rfind(':');
    if (colon == std::string::npos)
        return std::unexpected("--listen: expected ADDRESS:PORT, got '" + listen + "'");
    const QHostAddress address(QString::fromStdString(listen.substr(0, colon)));
    char *end = nullptr;
    const unsigned long port_number = std::strtoul(listen.c_str() + colon + 1, &end, 10);
    if (address.isNull() || *end != '\0' || port_number > 65535)
        return std::unexpected("--listen: invalid address '" + listen + "'");
    std::optional<std::string> token = a.token;
    if (!token) {
        if (const char *env = std::getenv("HYD_TOKEN"); env && *env)
            token = env;
    }

    hy::hyd::Loaded loaded = hy::hyd::build_registry(hy::hyd::lib_dirs(a.libs));
    for (const std::string &p : loaded.problems)
        std::fprintf(stderr, "warning: %s\n", p.c_str());
    // Before the engine: the IO thread needs the application, and the engine goes first (T6).
    QCoreApplication app(argc, argv);
    hy::io::QtIoRuntime io;
    hy::Engine engine(std::move(loaded.registry), hy::ClockMode::Real);
    engine.set_runtime(&io);
    SharedLibs libs;
    libs.libs = std::move(loaded.abstractions);
#ifdef HYD_WITH_PYTHON
    libs.py_libs = std::move(loaded.py_libs);
#endif
    load_plugins(libs, engine, hy::hyd::plugin_paths(a.plugins));
    hy::hub::HubConfig hub_config{root, "0.1.0", a.viewers_control, std::nullopt};
    // language servers for the editors' completion, with the Python, venv and SDK of this engine
    // (X-34)
#ifdef HYD_WITH_PYTHON
    hub_config.lsp = hy::hub::default_lsp_config(
        hy::python::venv() ? hy::python::venv()->string() : std::string(),
        hy::python::venv_site_packages() ? hy::python::venv_site_packages()->string()
                                         : std::string(),
        std::string(hy::python::sdk_source()));
#else
    hub_config.lsp = hy::hub::default_lsp_config();
#endif
    hy::hub::Hub hub(std::move(hub_config), engine);

    if (!a.positional.empty()) {
        const fs::path given = a.positional[0];
        const fs::path full = given.is_absolute() ? given : root / given;
        auto patch = hy::hyd::read_patch_file(full);
        if (!patch)
            return std::unexpected(patch.error());
        for (const std::string &p : engine.load(std::move(*patch)).problems)
            std::fprintf(stderr, "warning: %s\n", p.c_str());
        // relative to the root when it lies under it, else absolute (the whole file system is
        // open: Save goes back there either way)
        std::error_code rec;
        const fs::path canon = fs::weakly_canonical(full, rec);
        std::optional<std::string> rel = canon.string();
        if (const fs::path r = canon.lexically_relative(root);
            !rec && !r.empty() && *r.begin() != "..")
            rel = r.generic_string();
        hub.set_path(rel);
    }
    for (const hy::EngineEvent &e : engine.drain_events())
        print_event(e);

    hy::server::ServerConfig config;
    config.token = token;
    hy::server::Server server(hub, engine.handle(), config);
    if (!server.listen(address, static_cast<quint16>(port_number)))
        return std::unexpected("cannot listen on " + listen + ": " + server.error().toStdString());
    const std::string where =
        address.toString().toStdString() + ":" + std::to_string(server.port());
    if (!token && !address.isLoopback())
        std::fprintf(stderr,
                     "warning: listening on %s without a token: anyone in the network can edit\n",
                     where.c_str());
    std::fprintf(stderr, "hyd 0.1.0 listening on ws://%s (root %s)\n", where.c_str(), root.c_str());

    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);
    QTimer stopper;
    stopper.setInterval(50);
    QObject::connect(&stopper, &QTimer::timeout, [&app] {
        if (g_stop.load(std::memory_order_relaxed))
            app.quit();
    });
    stopper.start();

    std::thread engine_thread([&] { hy::server::run_engine(engine, hub, g_stop); });
    std::thread watcher =
        spawn_watcher(libs, engine.handle(), [&hub](hy::Engine &e) { hub.refresh_types(e); });
    app.exec();
    g_stop.store(true);
    // the server's clients leave the hub while the engine thread still listens
    server.close_clients();
    if (watcher.joinable())
        watcher.join();
    if (engine_thread.joinable())
        engine_thread.join();
    return true;
}
#endif

} // namespace

int main(int argc, char **argv)
{
    auto args = parse_args(argc, argv);
    if (!args) {
        std::fprintf(stderr, "error: %s\n", args.error().c_str());
        return 2;
    }
    if (args->python_timeout) {
        char *end = nullptr;
        const long ms = std::strtol(args->python_timeout->c_str(), &end, 10);
        if (end == args->python_timeout->c_str() || *end != '\0' || ms < 0) {
            std::fprintf(stderr, "error: --python-timeout: invalid value '%s'\n",
                         args->python_timeout->c_str());
            return 2;
        }
#ifdef HYD_WITH_PYTHON
        hy::python::set_call_timeout(std::chrono::milliseconds(ms));
#else
        std::fprintf(stderr,
                     "warning: built without Python support: --python-timeout is ignored\n");
#endif
    }
    // the venv of the Python nodes: the flag, else HYDRIDAE_VENV, else an activated venv
    {
        std::optional<std::string> venv = args->python_venv;
        const bool asked = venv.has_value();
        for (const char *var : {"HYDRIDAE_VENV", "VIRTUAL_ENV"})
            if (const char *v = std::getenv(var); !venv && v && *v)
                venv = v;
        if (venv) {
#ifdef HYD_WITH_PYTHON
            if (auto ok = hy::python::set_venv(*venv); !ok) {
                std::fprintf(stderr, "%s: %s\n", asked ? "error" : "warning", ok.error().c_str());
                if (asked)
                    return 2;
            }
#else
            if (asked)
                std::fprintf(stderr,
                             "warning: built without Python support: --python-venv is ignored\n");
#endif
        }
    }
    std::expected<bool, std::string> result = std::unexpected("");
    if (args->command == "run")
        result = cmd_run(*args);
    else if (args->command == "trace")
        result = cmd_trace(*args);
#ifdef HYD_WITH_SERVER
    else if (args->command == "serve")
        result = cmd_serve(*args, argc, argv);
#endif
    else if (args->command == "check")
        result = cmd_check(*args);
    else if (args->command == "fmt")
        result = cmd_fmt(*args);
    else if (args->command == "docs")
        result = cmd_docs(*args);
    else if (args->command == "libs")
        result = cmd_libs(*args);
    else if (args->command == "list-nodes")
        result = cmd_list_nodes(*args);
    else if (args->command.empty()) {
        std::fputs(usage, stderr);
        return 2;
    } else
        result = std::unexpected("unrecognized subcommand '" + args->command + "'");
#ifdef HYD_WITH_PYTHON
    hy::python::stop_worker(); // T6: the engine is gone, the Python worker goes next
#endif
    if (!result) {
        std::fprintf(stderr, "error: %s\n", result.error().c_str());
        return 2;
    }
    return *result ? 0 : 1;
}
