// `hyd`: the engine daemon and CLI (03-engine §13). So far: run, trace, check, fmt, libs and
// list-nodes; `docs` comes with M3-08 and `serve` with M4.
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <mutex>
#include <thread>

#include "commands.hpp"
#include "hy/engine/engine.hpp"
#include "libs.hpp"
#include "trace.hpp"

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
    "  --plugin F   Plugin (not supported yet; ignored)\n"
    "  -h, --help   Print help\n"
    "  -V, --version\n";

struct Args
{
    std::string command;
    std::vector<std::string> positional;
    std::vector<fs::path> libs;
    std::optional<std::string> duration, until, script, wall_base, category, out, patches;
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
};

/// Polls library files once a second and reloads changed ones on the engine thread (ends with
/// `g_stop`; `libs` must outlive it).
std::thread spawn_watcher(SharedLibs &shared, hy::EngineHandle handle)
{
    return std::thread([&shared, handle = std::move(handle)] {
        while (!g_stop.load(std::memory_order_relaxed)) {
            for (int i = 0; i < 20 && !g_stop.load(std::memory_order_relaxed); ++i)
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            if (g_stop.load(std::memory_order_relaxed))
                break;
            bool changed = false;
            {
                const std::lock_guard lock(shared.mutex);
                changed = shared.libs.changed();
            }
            if (!changed)
                continue;
            const bool alive = handle.call([&shared](hy::Engine &e) {
                std::vector<std::string> log;
                {
                    const std::lock_guard lock(shared.mutex);
                    log = shared.libs.reload_changed(e);
                }
                for (std::string &line : log)
                    e.log(std::move(line));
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
    hy::Engine engine(std::move(loaded.registry), hy::ClockMode::Real);
    SharedLibs libs{{}, std::move(loaded.abstractions)};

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
    hy::hyd::Loaded loaded = hy::hyd::build_registry(hy::hyd::lib_dirs(a.libs));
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
    hy::hyd::Loaded loaded = hy::hyd::build_registry(hy::hyd::lib_dirs(a.libs));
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
    hy::hyd::Loaded loaded = hy::hyd::build_registry(hy::hyd::lib_dirs(a.libs));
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
    std::fputs(hy::hyd::describe_libs(hy::hyd::lib_dirs(a.libs)).c_str(), stdout);
    return true;
}

std::expected<bool, std::string> cmd_list_nodes(const Args &a)
{
    hy::hyd::Loaded loaded = hy::hyd::build_registry(hy::hyd::lib_dirs(a.libs));
    for (const std::string &p : loaded.problems)
        std::fprintf(stderr, "warning: %s\n", p.c_str());
    std::fputs(hy::hyd::list_nodes(loaded.registry, a.category).c_str(), stdout);
    return true;
}

} // namespace

int main(int argc, char **argv)
{
    auto args = parse_args(argc, argv);
    if (!args) {
        std::fprintf(stderr, "error: %s\n", args.error().c_str());
        return 2;
    }
    std::expected<bool, std::string> result = std::unexpected("");
    if (args->command == "run")
        result = cmd_run(*args);
    else if (args->command == "trace")
        result = cmd_trace(*args);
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
    if (!result) {
        std::fprintf(stderr, "error: %s\n", result.error().c_str());
        return 2;
    }
    return *result ? 0 : 1;
}
