// `hyd`: the engine daemon and CLI (03-engine §13). So far: run, trace, check, fmt, libs and
// list-nodes; `docs` comes with M3-08 and `serve` with M4.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>
#include <thread>

#ifdef HYD_WITH_SERVER
#include <QCoreApplication>
#include <QHostAddress>
#include <QTimer>

#include "hy/server/server.hpp"
#endif
#include "commands.hpp"
#include "engine_settings.hpp"
#include "hy/engine/engine.hpp"
#include "hy/sys/paths.hpp"
#include "libs.hpp"
#include "realtime.hpp"
#ifdef HYD_WITH_PLUGINS
#include "hy/plugin/host.hpp"
#endif
#include "trace.hpp"
#if __has_include("hy/esp32/firmware.hpp")
#include "hy/esp32/firmware.hpp" // PlatformIO for `esp32` comes from the Python venv
#define HYD_WITH_ESP32 1
#endif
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

/// How the engine was set up when it started (X-35): its settings file and where the venv and
/// the timeout of the Python nodes came from.
struct Startup
{
    fs::path file;
    bool file_found = false;
    hy::hyd::EngineFile settings;
    std::string venv_from;    // "--python-venv", "HYDRIDAE_VENV", "VIRTUAL_ENV", "settings", ""
    std::string venv_asked;   // what that source gave
    std::string venv_problem; // why it is not used ("": it is, or none was asked)
    bool timeout_flag = false;
    std::vector<std::string> lib_dirs_at_start; // the settings' library folders hyd runs with
} g_start;

/// Real time on a PREEMPT_RT kernel (X-04, X-47): the plan made at start, what came of it.
hy::hyd::RtOutcome g_rt;

/// The library folders: `--lib` (or ./libs), HYDRIDAE_LIB_PATH, then those of the engine's
/// settings (`lib_dirs`; read at start, so a change waits for the next one).
std::vector<fs::path> all_lib_dirs(const std::vector<fs::path> &given)
{
    std::vector<fs::path> dirs = hy::hyd::lib_dirs(given);
    for (const std::string &d : g_start.settings.lib_dirs)
        if (std::ranges::find(dirs, fs::path(d)) == dirs.end())
            dirs.emplace_back(d);
    return dirs;
}

#ifdef HYD_WITH_SERVER
/// $XDG_STATE_HOME/hydridae/session-<root and address>.json (~/.local/state when unset): one per
/// server, so two on one machine do not share it.
fs::path default_session_file(const fs::path &root, const std::string &listen)
{
    fs::path base;
    if (const char *x = std::getenv("XDG_STATE_HOME"); x && *x && fs::path(x).is_absolute())
        base = x;
    else if (const char *h = std::getenv("HOME"); h && *h)
        base = fs::path(h) / ".local" / "state";
    else
        base = fs::temp_directory_path();
    std::uint32_t hash = 2166136261u;
    std::error_code ec;
    for (const char c : fs::weakly_canonical(root, ec).string() + "|" + listen) {
        hash ^= static_cast<std::uint8_t>(c);
        hash *= 16777619u;
    }
    char name[32];
    std::snprintf(name, sizeof name, "session-%08x.json", hash);
    return base / "hydridae" / name;
}
#endif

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
    "  serve [PATCH] [--listen ADDR:PORT] [--root DIR] [--token T] [--trust NETS] "
    "[--viewers-control]\n"
    "                                             Run the engine with the session server (editor "
    "clients connect over the network);\n"
    "                                             --trust: clients from these addresses or "
    "subnets need no\n"
    "                                             token (\"loopback 192.168.1.0/24\"; also "
    "HYD_TRUST);\n"
    "                                             the session (document, widget values) is kept "
    "and resumed\n"
    "                                             on the next start; --fresh: start from PATCH, "
    "--session FILE:\n"
    "                                             keep it there\n"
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
    "  --rt MODE    Real-time scheduling of `run` and `serve`: auto (the default: on a PREEMPT_RT\n"
    "               kernel), on (any kernel) or off; also HYD_RT. Real time: the scheduler thread\n"
    "               at SCHED_FIFO, the memory locked\n"
    "  --rt-prio N  Its SCHED_FIFO priority, 1..98 (default 49: below the kernel's interrupt\n"
    "               threads); alone it means --rt on\n"
    "  --rt-cpu N   Pin the scheduler thread to CPU N (e.g. one kept free with isolcpus=N)\n"
    "  --mlock, --no-mlock  Lock the memory or not, whatever --rt says\n"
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
        root, token, trust, session;
    bool viewers_control = false;
    bool fresh = false;
    bool check = false;
    std::vector<std::string> probes;
    bool stats = false;
    hy::hyd::RtFlags rt;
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
        } else if (arg == "--trust") { // repeatable: the lists add up
            std::optional<std::string> t;
            err = take(t);
            if (t)
                a.trust = a.trust ? *a.trust + " " + *t : *t;
        } else if (arg == "--fresh") {
            a.fresh = true;
        } else if (arg == "--session") {
            err = take(a.session);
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
        } else if (arg == "--rt") {
            err = take(a.rt.mode);
        } else if (arg == "--rt-prio") {
            err = take(a.rt.priority);
        } else if (arg == "--rt-cpu") {
            err = take(a.rt.cpu);
        } else if (arg == "--mlock") {
            a.rt.mlock = true;
        } else if (arg == "--no-mlock") {
            a.rt.mlock = false;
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

/// X-47: plans real time from the flags and HYD_RT and locks the memory (best before the engine's
/// threads start). An invalid flag is an error; what the system refuses is a warning later.
std::expected<void, std::string> start_rt(const Args &a)
{
    auto options = hy::hyd::rt_options(a.rt, hy::sys::getenv_string("HYD_RT"));
    if (!options)
        return std::unexpected(options.error());
    g_rt.kernel = hy::sys::kernel_rt();
    g_rt.plan = hy::sys::plan_rt(*options, g_rt.kernel);
    if (g_rt.plan.mlock)
        g_rt.mlock_problem = hy::sys::lock_memory();
    return {};
}

/// On the scheduler thread, before its loop.
void enter_rt()
{
    if (g_rt.plan.fifo)
        g_rt.fifo_problem = hy::sys::make_thread_realtime(g_rt.plan.priority, g_rt.plan.cpu);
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
    if (auto rt = start_rt(a); !rt)
        return std::unexpected(rt.error());
    hy::hyd::Loaded loaded = hy::hyd::build_registry(all_lib_dirs(a.libs));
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
    // the engine runs on this thread; the threads above keep the normal priority
    enter_rt();
    if (g_rt.fifo_problem || g_rt.mlock_problem)
        std::fprintf(stderr, "warning: %s\n", hy::hyd::rt_summary(g_rt).c_str());
    engine.run_realtime(g_stop, [](std::vector<hy::EngineEvent> events) {
        for (const hy::EngineEvent &e : events)
            print_event(e);
    });
    g_stop.store(true);
    if (timer.joinable())
        timer.join();
    if (watcher.joinable())
        watcher.join();
    if (a.stats) {
        std::fputs(hy::to_string(engine.metrics()).c_str(), stderr);
        std::fprintf(stderr, "%s\n", hy::hyd::rt_summary(g_rt).c_str());
    }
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
        hy::hyd::build_registry(all_lib_dirs(a.libs), hy::hyd::plugin_paths(a.plugins));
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
        hy::hyd::describe_libs(all_lib_dirs(a.libs), hy::hyd::plugin_paths(a.plugins)).c_str(),
        stdout);
    return true;
}

std::expected<bool, std::string> cmd_list_nodes(const Args &a)
{
    hy::hyd::Loaded loaded =
        hy::hyd::build_registry(all_lib_dirs(a.libs), hy::hyd::plugin_paths(a.plugins));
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
    std::string trust_text = a.trust.value_or("");
    if (!a.trust)
        if (const char *env = std::getenv("HYD_TRUST"); env)
            trust_text = env;
    auto trusted = hy::server::parse_trusted(trust_text);
    if (!trusted)
        return std::unexpected("--trust: " + trusted.error());
    if (auto rt = start_rt(a); !rt)
        return std::unexpected(rt.error());

    // the engine's log: what it found and started, a line each with the time (any thread)
    const auto log = [](const std::string &text) {
        const std::time_t now = std::time(nullptr);
        char stamp[16];
        std::strftime(stamp, sizeof stamp, "%H:%M:%S", std::localtime(&now));
        std::fprintf(stderr, "%s %s\n", stamp, text.c_str());
    };
    log(std::string("settings: ") + g_start.file.string() +
        (g_start.file_found ? "" : " (none yet: the defaults)"));
#ifdef HYD_WITH_PYTHON
    hy::python::set_log(log);
    log("python: built in, Python " + hy::python::version());
    if (const auto v = hy::python::venv())
        log("python: venv " + v->string() + " (from " + g_start.venv_from + "), packages from " +
            hy::python::venv_site_packages()->string());
    else if (!g_start.venv_problem.empty())
        log("python: venv " + g_start.venv_asked + " (from " + g_start.venv_from +
            ") not used: " + g_start.venv_problem);
    else
        log("python: no venv (--python-venv, HYDRIDAE_VENV, VIRTUAL_ENV, settings): the "
            "system's packages");
    if (const auto t = hy::python::call_timeout(); t.count() > 0)
        log("python: a call is interrupted after " + std::to_string(t.count()) + " ms" +
            (g_start.timeout_flag ? " (--python-timeout)" : " (settings)"));
#else
    log("python: built without Python");
#endif
    hy::hyd::Loaded loaded = hy::hyd::build_registry(all_lib_dirs(a.libs));
    for (const std::string &p : loaded.problems)
        std::fprintf(stderr, "warning: %s\n", p.c_str());
    log("nodes: " + std::to_string(loaded.registry.docs().size()) + " types");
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
    hub_config.log = log;
    // language servers for the editors' completion, with the Python, venv and SDK of this engine
    // (X-34)
#ifdef HYD_WITH_PYTHON
    hub_config.lsp = hy::hub::default_lsp_config(
        hy::python::venv() ? hy::python::venv()->string() : std::string(),
        hy::python::venv_site_packages() ? hy::python::venv_site_packages()->string()
                                         : std::string(),
        std::string(hy::python::sdk_source()), g_start.settings.lsp_command);
#else
    hub_config.lsp = hy::hub::default_lsp_config({}, {}, {}, g_start.settings.lsp_command);
#endif
    hub_config.lsp->log = log;
    // the settings an editor sees and changes (X-35); the file is written on every change
    hy::hub::Hub *hub_ptr = nullptr;
    const auto describe = [&hub_ptr] {
        namespace pr = hy::protocol;
        pr::res::EngineSettings out;
        const hy::hyd::EngineFile &f = g_start.settings;
        out.settings =
            pr::EngineSettings{f.python_venv, f.python_timeout_ms, f.lsp_command, f.lib_dirs};
        if (f.lib_dirs != g_start.lib_dirs_at_start) {
            out.restart = true;
            out.notes.push_back("the library folders change when hyd starts again");
        }
        out.file = g_start.file.string();
#ifdef HYD_WITH_PYTHON
        out.python = hy::python::version();
        if (const auto v = hy::python::venv())
            out.venv = v->string();
        out.venv_from = out.venv.empty() ? std::string() : g_start.venv_from;
        const bool settings_venv = g_start.venv_from.empty() || g_start.venv_from == "settings";
        if (!settings_venv) {
            out.notes.push_back(g_start.venv_from + " wins over the venv of the settings");
        } else {
            std::string want;
            if (!f.python_venv.empty())
                if (const auto c = hy::python::check_venv(f.python_venv))
                    want = c->string();
            if (want != out.venv) {
                out.restart = true;
                out.notes.push_back("the venv changes when hyd starts again");
            }
        }
        if (!g_start.venv_problem.empty())
            out.notes.push_back("venv " + g_start.venv_asked +
                                " not used: " + g_start.venv_problem);
        if (g_start.timeout_flag)
            out.notes.push_back("--python-timeout wins over the timeout of the settings");
#else
        out.notes.push_back("this engine is built without Python");
#endif
        if (const char *own = std::getenv("HY_PYTHON_LSP"); own && *own)
            out.notes.push_back("HY_PYTHON_LSP wins over the language server of the settings");
        if (hub_ptr && hub_ptr->lsp())
            out.lsp = hub_ptr->lsp()->chosen();
        return out;
    };
    hub_config.settings = hy::hub::HubConfig::Settings{
        describe,
        [describe, log](const hy::protocol::EngineSettings &s)
            -> std::expected<hy::protocol::res::EngineSettings, std::string> {
            hy::hyd::EngineFile f{s.python_venv, s.python_timeout_ms, s.lsp_command, {}};
            for (const std::string &d : s.lib_dirs) { // folders of the engine's machine
                if (d.empty())
                    continue;
                std::error_code dec;
                if (!fs::is_directory(d, dec))
                    return std::unexpected(d + ": not a folder");
                if (std::ranges::find(f.lib_dirs, d) == f.lib_dirs.end())
                    f.lib_dirs.push_back(d);
            }
#ifdef HYD_WITH_PYTHON
            if (!f.python_venv.empty()) {
                auto c = hy::python::check_venv(f.python_venv);
                if (!c)
                    return std::unexpected(c.error());
                f.python_venv = c->string();
            }
#endif
            if (!hy::hyd::save_engine_file(g_start.file, f))
                return std::unexpected(g_start.file.string() + ": cannot write");
            g_start.settings = f;
            g_start.file_found = true;
#ifdef HYD_WITH_ESP32
            if (g_start.venv_from.empty() || g_start.venv_from == "settings")
                hy::esp32::set_venv(f.python_venv); // PlatformIO: from the next build on
#endif
#ifdef HYD_WITH_PYTHON
            if (!g_start.timeout_flag) // at once, for the next call
                hy::python::set_call_timeout(std::chrono::milliseconds(f.python_timeout_ms));
#endif
            log("settings: saved to " + g_start.file.string() + " (venv '" + f.python_venv +
                "', timeout " + std::to_string(f.python_timeout_ms) + " ms, lsp '" + f.lsp_command +
                "', " + std::to_string(f.lib_dirs.size()) + " library folders)");
            return describe();
        }};
    hy::hub::Hub hub(std::move(hub_config), engine);
    hub_ptr = &hub;
    if (hub.lsp())
        for (const std::string &line : hub.lsp()->describe())
            log(line);

    // the kept session (X-46): resumed unless --fresh; a reboot of the machine (another kernel
    // boot id) brings the document back but not the widgets' values
    const std::string boot = hy::hub::kernel_boot_id();
    const fs::path session_file =
        a.session ? fs::path(*a.session) : default_session_file(root, listen);
    bool resumed = false;
    if (!a.fresh) {
        std::ifstream in(session_file, std::ios::binary);
        std::ostringstream ss;
        if (in)
            ss << in.rdbuf();
        if (in && !ss.str().empty()) {
            auto saved = hy::hub::parse_saved_session(ss.str());
            const bool same_boot = saved && !boot.empty() && saved->boot == boot;
            auto r = saved ? hub.resume(engine, *saved, same_boot)
                           : std::expected<std::vector<std::string>, std::string>(
                                 std::unexpected(saved.error()));
            if (r) {
                resumed = true;
                for (const std::string &p : *r)
                    std::fprintf(stderr, "warning: %s\n", p.c_str());
                log(std::string("session resumed from ") + session_file.string() + ": " +
                    (saved->path ? *saved->path : std::string("(no file)")) +
                    (saved->dirty ? ", unsaved edits" : "") +
                    (same_boot ? ", widget values restored"
                               : ", the machine rebooted: widgets from their initial values"));
            } else {
                log("session not resumed (" + session_file.string() + "): " + r.error());
            }
        }
    }
    if (!resumed && !a.positional.empty()) {
        const fs::path given = a.positional[0];
        const fs::path full = given.is_absolute() ? given : root / given;
        auto patch = hy::hyd::read_patch_file(full);
        if (!patch)
            return std::unexpected(patch.error());
        for (const std::string &p : engine.load(std::move(*patch)).problems)
            std::fprintf(stderr, "warning: %s\n", p.c_str());
        log("patch: " + full.string());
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
    config.trusted = *trusted;
    config.log = log;
    hy::server::Server server(hub, engine.handle(), config);
    if (!server.listen(address, static_cast<quint16>(port_number)))
        return std::unexpected("cannot listen on " + listen + ": " + server.error().toStdString());
    const std::string where =
        address.toString().toStdString() + ":" + std::to_string(server.port());
    if (!token && !address.isLoopback())
        std::fprintf(stderr,
                     "warning: listening on %s without a token: anyone in the network can edit\n",
                     where.c_str());
    if (token && !trusted->empty())
        std::fprintf(stderr, "no token needed from: %s\n", trust_text.c_str());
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

    // keep the session: every 3 s (written when it changed), and at the end
    std::string kept;
    const auto keep = [&](const std::string &text) {
        if (text == kept)
            return;
        if (hy::hub::write_file_atomically(session_file, text))
            kept = text;
        else
            log("cannot write the session to " + session_file.string());
    };
    QTimer keeper;
    keeper.setInterval(3000);
    QObject::connect(&keeper, &QTimer::timeout, [&] {
        engine.handle().call([&hub, &app, &keep, boot](hy::Engine &e) {
            std::string text = hy::hub::to_json(hub.save_session(e, boot));
            QMetaObject::invokeMethod(
                &app, [&keep, t = std::move(text)] { keep(t); }, Qt::QueuedConnection);
        });
    });
    keeper.start();

    std::thread engine_thread([&] {
        enter_rt(); // threads it starts later (Python, devices) get the normal policy
        log(hy::hyd::rt_summary(g_rt));
        hy::server::run_engine(engine, hub, g_stop);
    });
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
    keeper.stop();
    keep(hy::hub::to_json(hub.save_session(engine, boot))); // the engine thread is gone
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
    // the engine's own settings (X-35): what the flags and variables do not say
    g_start.file = hy::hyd::engine_file_path();
    {
        std::error_code ec;
        g_start.file_found = fs::exists(g_start.file, ec);
    }
    g_start.settings = hy::hyd::load_engine_file(g_start.file);
    g_start.lib_dirs_at_start = g_start.settings.lib_dirs;
    g_start.timeout_flag = args->python_timeout.has_value();
#ifdef HYD_WITH_PYTHON
    if (!args->python_timeout && g_start.settings.python_timeout_ms > 0)
        hy::python::set_call_timeout(std::chrono::milliseconds(g_start.settings.python_timeout_ms));
#endif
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
    // the venv of the Python nodes: the flag, else HYDRIDAE_VENV, else an activated venv, else
    // the settings
    {
        std::optional<std::string> venv = args->python_venv;
        const bool asked = venv.has_value();
        if (asked)
            g_start.venv_from = "--python-venv";
        for (const char *var : {"HYDRIDAE_VENV", "VIRTUAL_ENV"})
            if (const char *v = std::getenv(var); !venv && v && *v) {
                venv = v;
                g_start.venv_from = var;
            }
        if (!venv && !g_start.settings.python_venv.empty()) {
            venv = g_start.settings.python_venv;
            g_start.venv_from = "settings";
        }
        if (venv) {
            g_start.venv_asked = *venv;
#ifdef HYD_WITH_ESP32
            hy::esp32::set_venv(*venv);
#endif
#ifdef HYD_WITH_PYTHON
            if (auto ok = hy::python::set_venv(*venv); !ok) {
                std::fprintf(stderr, "%s: %s\n", asked ? "error" : "warning", ok.error().c_str());
                g_start.venv_problem = ok.error();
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
