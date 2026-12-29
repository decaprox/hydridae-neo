// `sigrok.capture` and `sigrok.scan`: sigrok-cli as a subprocess on a thread of the node (07 §5).
#include "hy/io_sigrok/sigrok.hpp"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <thread>

extern char **environ;

namespace hy::io_sigrok {

namespace {

std::string sigrok_cli()
{
    const char *e = std::getenv("HY_SIGROK_CLI");
    return e && *e ? e : "sigrok-cli";
}

std::string text(const Value &v)
{
    if (const StringPtr *s = v.get_if<StringPtr>())
        return *s ? **s : std::string();
    if (const ListPtr *l = v.get_if<ListPtr>()) {
        std::string out;
        if (*l)
            for (std::size_t i = 0; i < (*l)->size(); ++i)
                out += (i ? "," : "") + text((**l)[i]);
        return out;
    }
    if (const double *f = v.get_if<double>(); f && std::fmod(*f, 1.0) == 0.0) {
        char b[64];
        std::snprintf(b, sizeof b, "%.0f", *f);
        return b;
    }
    return to_string(v);
}

std::vector<std::string> split(std::string_view s, char sep)
{
    std::vector<std::string> out;
    while (true) {
        const auto at = s.find(sep);
        out.emplace_back(s.substr(0, at));
        if (at == std::string_view::npos)
            return out;
        s.remove_prefix(at + 1);
    }
}

std::string trim(std::string_view s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())))
        s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
        s.remove_suffix(1);
    return std::string(s);
}

struct Run
{
    int status = 0;
    std::string out, err;
};

/// Runs sigrok-cli; killed at `deadline`.
std::expected<Run, std::string> run(const std::vector<std::string> &args,
                                    std::chrono::steady_clock::time_point deadline)
{
    int out[2], err[2];
    if (::pipe2(out, O_CLOEXEC) != 0 || ::pipe2(err, O_CLOEXEC) != 0)
        return std::unexpected(std::string("pipe: ") + std::strerror(errno));
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, out[1], 1);
    posix_spawn_file_actions_adddup2(&fa, err[1], 2);
    const std::string prog = sigrok_cli();
    std::vector<std::string> a = args;
    std::vector<char *> argv{const_cast<char *>(prog.c_str())};
    for (std::string &s : a)
        argv.push_back(s.data());
    argv.push_back(nullptr);
    pid_t pid = -1;
    const int rc = posix_spawnp(&pid, prog.c_str(), &fa, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&fa);
    ::close(out[1]);
    ::close(err[1]);
    if (rc != 0) {
        ::close(out[0]);
        ::close(err[0]);
        return std::unexpected("cannot run " + prog + ": " + std::strerror(rc));
    }
    Run r;
    pollfd fds[2] = {{out[0], POLLIN, 0}, {err[0], POLLIN, 0}};
    int open = 2;
    bool timed_out = false;
    while (open > 0) {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now());
        if (left.count() <= 0) {
            timed_out = true;
            break;
        }
        if (::poll(fds, 2, static_cast<int>(std::min<long long>(left.count(), 1000))) <= 0)
            continue;
        for (int i = 0; i < 2; ++i) {
            if (fds[i].fd < 0 || !(fds[i].revents & (POLLIN | POLLHUP | POLLERR)))
                continue;
            char buf[65536];
            const auto k = ::read(fds[i].fd, buf, sizeof buf);
            if (k <= 0) {
                ::close(fds[i].fd);
                fds[i].fd = -1;
                --open;
            } else {
                (i ? r.err : r.out).append(buf, static_cast<std::size_t>(k));
            }
        }
    }
    for (auto &f : fds)
        if (f.fd >= 0)
            ::close(f.fd);
    if (timed_out)
        ::kill(pid, SIGKILL);
    int status = 0;
    ::waitpid(pid, &status, 0);
    if (timed_out)
        return std::unexpected(std::string("timeout"));
    r.status = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    const std::string e = trim(r.err);
    if (r.status != 0)
        return std::unexpected(
            e.empty() ? "sigrok-cli failed (exit status: " + std::to_string(r.status) + ")" : e);
    if (r.out.empty() && !e.empty() && std::ranges::find(args, "-o") == args.end())
        return std::unexpected(e);
    return r;
}

std::atomic<std::uint64_t> next_file{0};

std::expected<Digital, std::string> capture(const Config &cfg)
{
    const auto deadline = std::chrono::steady_clock::now() + cfg.timeout;
    const auto file =
        std::filesystem::temp_directory_path() / ("hy-sigrok-" + std::to_string(::getpid()) + "-" +
                                                  std::to_string(next_file.fetch_add(1)) + ".sr");
    const Timestamp t0 = Timestamp::now();
    const auto result = [&]() -> std::expected<Digital, std::string> {
        auto c = run(cfg.capture_args(file.string()), deadline);
        if (!c)
            return std::unexpected(c.error());
        std::error_code ec;
        if (!std::filesystem::exists(file, ec))
            return std::unexpected(
                "sigrok-cli wrote no capture (device not found? see sigrok-cli --scan)");
        const std::string f = file.string();
        auto show = run({"-i", f, "--show"}, deadline);
        if (!show)
            return std::unexpected(show.error());
        auto [rate, unit, names] = parse_show(show->out);
        auto data = run({"-i", f, "-O", "binary"}, deadline);
        if (!data)
            return std::unexpected(data.error());
        Digital d;
        d.t0 = t0;
        d.samplerate = rate.value_or(0.0);
        for (const std::string &c2 : cfg.channels.empty() ? names : cfg.channels)
            d.channels.push_back(Symbol::intern(c2));
        d.unit_size = unit.value_or(1);
        d.data =
            std::make_shared<const std::vector<std::uint8_t>>(data->out.begin(), data->out.end());
        if (cfg.decoder) {
            std::vector<std::string> a{"-i", f, "-P", *cfg.decoder, "--protocol-decoder-samplenum"};
            if (cfg.annotations) {
                a.push_back("-A");
                a.push_back(*cfg.annotations);
            }
            auto ann = run(a, deadline);
            if (!ann)
                return std::unexpected(ann.error());
            auto list = std::make_shared<std::vector<Annotation>>();
            for (const std::string &line : split(ann->out, '\n'))
                if (auto x = parse_annotation(line))
                    list->push_back(std::move(*x));
            d.annotations = std::move(list);
        }
        return d;
    }();
    std::error_code ec;
    std::filesystem::remove(file, ec);
    if (!result && result.error() == "timeout") {
        const auto ms = cfg.timeout.count();
        const std::string secs = ms % 1000 == 0 ? std::to_string(ms / 1000) + "s"
                                                : std::to_string(ms / 1000) + "." +
                                                      std::to_string(ms % 1000 / 100) + "s";
        return std::unexpected("capture timed out after " + secs + " (trigger not met?)");
    }
    return result;
}

struct Done
{
    std::expected<Digital, std::string> r;
};
// plain fields, not std::expected: GCC 16 at -O2 reports a false -Wmaybe-uninitialized when the
// expected of a vector is moved into the async payload
struct Devices
{
    std::vector<std::string> lines;
    std::string error; // non-empty: the scan failed
};

class CaptureNode final : public Node
{
public:
    explicit CaptureNode(Config c)
        : cfg_(std::move(c))
    {}
    ~CaptureNode() override
    {
        if (worker_.joinable())
            worker_.join();
    }
    void on_input(Ctx &ctx, std::size_t, Value) override
    {
        if (busy_) {
            ctx.post("capture already running");
            return;
        }
        if (worker_.joinable())
            worker_.join();
        busy_ = true;
        worker_ =
            std::thread([cfg = cfg_, tx = ctx.sender()] { tx.send_value(Done{capture(cfg)}); });
        ctx.set_status("capturing");
        ctx.emit(2, Value::symbol("capturing"));
    }
    void on_async(Ctx &ctx, AsyncMsg msg) override
    {
        const Done *d = payload_cast<Done>(msg);
        if (!d)
            return;
        busy_ = false;
        if (!d->r) {
            ctx.set_status("error");
            ctx.emit(2, Value::symbol("error"));
            ctx.error(d->r.error());
            return;
        }
        ctx.clear_error();
        ctx.set_status(std::to_string(d->r->sample_count()) + " samples");
        ctx.emit(2, Value::symbol("done"));
        if (d->r->annotations && *d->r->annotations) {
            std::vector<Value> lines;
            for (const Annotation &a : **d->r->annotations)
                lines.push_back(Value::string(std::to_string(a.start) + "-" +
                                              std::to_string(a.end) + " " +
                                              std::string(a.decoder.view()) + ": " + a.text));
            ctx.emit(1, Value::list(std::move(lines)));
        }
        ctx.emit(0, Value::digital(*d->r));
    }
    bool on_attr(Ctx &, std::string_view name, const Value &) override
    {
        return name == "size" || name == "label";
    }

private:
    Config cfg_;
    bool busy_ = false;
    std::thread worker_;
};

class ScanNode final : public Node
{
public:
    ~ScanNode() override
    {
        if (worker_.joinable())
            worker_.join();
    }
    void on_input(Ctx &ctx, std::size_t, Value) override
    {
        if (worker_.joinable())
            worker_.join();
        worker_ = std::thread([tx = ctx.sender()] {
            auto r = run({"--scan"}, std::chrono::steady_clock::now() + std::chrono::seconds(60));
            if (!r) {
                tx.send_value(Devices{{}, r.error()});
                return;
            }
            std::vector<std::string> lines;
            for (const std::string &l : split(r->out, '\n'))
                if (!l.empty() && !l.starts_with("The following"))
                    lines.push_back(l);
            tx.send_value(Devices{std::move(lines), {}});
        });
    }
    void on_async(Ctx &ctx, AsyncMsg msg) override
    {
        const Devices *d = payload_cast<Devices>(msg);
        if (!d)
            return;
        if (!d->error.empty()) {
            ctx.error(d->error);
            return;
        }
        std::vector<Value> list;
        for (const std::string &l : d->lines) {
            ctx.post(l);
            list.push_back(Value::string(l));
        }
        ctx.emit(0, Value::list(std::move(list)));
    }

private:
    std::thread worker_;
};

} // namespace

Config Config::from_attrs(const Attrs &attrs)
{
    const auto get = [&attrs](const char *k) -> std::optional<std::string> {
        const auto it = attrs.find(k);
        return it == attrs.end() ? std::nullopt : std::optional(text(it->second));
    };
    Config c;
    c.driver = get("driver").value_or("demo");
    c.conn = get("conn");
    if (const auto ch = get("channels"))
        for (const std::string &s : split(*ch, ','))
            if (const std::string t = trim(s); !t.empty())
                c.channels.push_back(t);
    c.samplerate = get("samplerate").value_or("1m");
    if (const auto s = attrs.find("samples"); s != attrs.end() && s->second.is_number()) {
        const std::int64_t n = s->second.to_i64_lossy();
        c.samples =
            n < 1 ? (n == 0 ? 1 : static_cast<std::uint64_t>(-n)) : static_cast<std::uint64_t>(n);
    }
    c.trigger = get("trigger");
    if (const auto cf = get("config"))
        c.config = split(*cf, ':');
    c.decoder = get("decoder");
    c.annotations = get("annotations");
    double t = 30.0;
    if (const auto to = attrs.find("timeout"); to != attrs.end())
        t = to->second.as_f64().value_or(30.0);
    c.timeout = std::chrono::milliseconds(static_cast<std::int64_t>(std::max(t, 0.1) * 1000));
    return c;
}

std::vector<std::string> Config::capture_args(const std::string &out) const
{
    std::string dev = driver;
    if (conn)
        dev += ":conn=" + *conn;
    std::vector<std::string> a{"-d", dev};
    if (!channels.empty()) {
        std::string ch;
        for (std::size_t i = 0; i < channels.size(); ++i)
            ch += (i ? "," : "") + channels[i];
        a.push_back("-C");
        a.push_back(ch);
    }
    std::string cfg = "samplerate=" + samplerate;
    for (const std::string &x : config)
        cfg += ":" + x;
    a.push_back("--config");
    a.push_back(cfg);
    a.push_back("--samples");
    a.push_back(std::to_string(samples));
    if (trigger) {
        a.push_back("-t");
        a.push_back(*trigger);
    }
    a.push_back("-o");
    a.push_back(out);
    return a;
}

std::optional<Annotation> parse_annotation(std::string_view line)
{
    const auto sp = line.find(' ');
    if (sp == std::string_view::npos)
        return std::nullopt;
    const std::string_view range = line.substr(0, sp), rest = line.substr(sp + 1);
    const auto dash = range.find('-');
    const auto colon = rest.find(": ");
    if (dash == std::string_view::npos || colon == std::string_view::npos)
        return std::nullopt;
    std::uint64_t start = 0, end = 0;
    const std::string_view s = range.substr(0, dash), e = range.substr(dash + 1);
    if (std::from_chars(s.data(), s.data() + s.size(), start).ec != std::errc{} ||
        std::from_chars(e.data(), e.data() + e.size(), end).ec != std::errc{})
        return std::nullopt;
    std::string_view dec = rest.substr(0, colon);
    if (const auto d = dec.rfind('-'); d != std::string_view::npos)
        dec = dec.substr(0, d);
    Annotation a;
    a.start = start;
    a.end = end;
    a.decoder = Symbol::intern(dec);
    a.row = Symbol::intern(dec);
    a.text = trim(rest.substr(colon + 2));
    return a;
}

std::tuple<std::optional<double>, std::optional<std::uint8_t>, std::vector<std::string>>
parse_show(std::string_view out)
{
    std::optional<double> rate;
    std::optional<std::uint8_t> unit;
    std::vector<std::string> chans;
    for (const std::string &line : split(out, '\n')) {
        const std::string l = trim(line);
        if (l.starts_with("Samplerate:")) {
            const std::string v = trim(std::string_view(l).substr(11));
            double x = 0;
            if (std::from_chars(v.data(), v.data() + v.size(), x).ec == std::errc{})
                rate = x;
        } else if (l.starts_with("Logic unitsize:")) {
            const std::string v = trim(std::string_view(l).substr(15));
            unsigned x = 0;
            if (std::from_chars(v.data(), v.data() + v.size(), x).ec == std::errc{} && x < 256)
                unit = static_cast<std::uint8_t>(x);
        } else if (l.starts_with("- ")) {
            const std::string c = l.substr(2);
            const auto colon = c.find(':');
            if (colon != std::string::npos &&
                trim(std::string_view(c).substr(colon + 1)) == "logic")
                chans.push_back(trim(std::string_view(c).substr(0, colon)));
        }
    }
    return {rate, unit, chans};
}

std::vector<Choice> parse_supported(std::string_view out, std::string_view section)
{
    std::vector<Choice> got;
    bool in = false;
    for (const std::string &line : split(out, '\n')) {
        if (!line.empty() && !std::isspace(static_cast<unsigned char>(line.front()))) {
            in = trim(line) == section; // a heading
            continue;
        }
        const std::string l = trim(line);
        if (!in || l.empty())
            continue;
        const auto gap = l.find_first_of(" \t");
        got.push_back(
            {l.substr(0, gap), gap == std::string::npos ? std::string() : trim(l.substr(gap))});
    }
    return got;
}

namespace {

/// What sigrok-cli supports here, asked once (the inspector asks on the scheduler thread: the
/// answer is kept). Without sigrok-cli: the usual drivers and decoders.
const std::pair<std::vector<Choice>, std::vector<Choice>> &supported()
{
    static std::once_flag once;
    static std::pair<std::vector<Choice>, std::vector<Choice>> lists;
    std::call_once(once, [] {
        if (const auto r = run({"--list-supported"},
                               std::chrono::steady_clock::now() + std::chrono::seconds(3));
            r && r->status == 0) {
            lists.first = parse_supported(r->out, "Supported hardware drivers:");
            lists.second = parse_supported(r->out, "Supported protocol decoders:");
        }
        if (lists.first.empty())
            lists.first = {{"demo", "Demo driver and pattern generator"},
                           {"fx2lafw", "fx2lafw (Saleae Logic and clones)"},
                           {"dreamsourcelab-dslogic", "DreamSourceLab DSLogic"}};
        if (lists.second.empty())
            lists.second = {{"i2c", "Inter-Integrated Circuit"},
                            {"spi", "Serial Peripheral Interface"},
                            {"uart", "Universal Asynchronous Receiver/Transmitter"},
                            {"can", "Controller Area Network"},
                            {"onewire_link", "1-Wire serial communication bus (link layer)"}};
    });
    return lists;
}

std::vector<Choice> plain(std::initializer_list<const char *> values)
{
    std::vector<Choice> out;
    for (const char *v : values)
        out.push_back({v, {}});
    return out;
}

} // namespace

void register_nodes(Registry &registry)
{
    // what the attributes may take, for the inspector (X-30)
    registry.add_choices("sigrok.capture", "@driver", [] { return supported().first; });
    registry.add_choices("sigrok.capture", "@decoder", [] {
        // the pins come after the name: `i2c:scl=D0:sda=D1`
        return supported().second;
    });
    registry.add_choices("sigrok.capture", "@samplerate", [] {
        return plain({"10k", "20k", "50k", "100k", "200k", "500k", "1m", "2m", "4m", "5m", "10m",
                      "20m", "25m", "50m", "100m", "200m", "400m"});
    });
    registry.add_choices("sigrok.capture", "@samples",
                         [] { return plain({"1000", "10000", "100000", "1000000", "10000000"}); });
    registry.add_choices("sigrok.capture", "@channels", [] {
        return plain({"D0", "D0,D1", "D0,D1,D2,D3", "D0,D1,D2,D3,D4,D5,D6,D7",
                      "D0,D1,D2,D3,D4,D5,D6,D7,D8,D9,D10,D11,D12,D13,D14,D15"});
    });
    registry.add_choices("sigrok.capture", "@trigger", [] {
        return std::vector<Choice>{{"D0=r", "D0 rising"},
                                   {"D0=f", "D0 falling"},
                                   {"D0=e", "D0 either edge"},
                                   {"D0=1", "D0 high"},
                                   {"D0=0", "D0 low"}};
    });
    registry.add_choices("sigrok.capture", "@timeout",
                         [] { return plain({"5", "10", "30", "60", "120"}); });
    NodeDoc cap("sigrok.capture", "device",
                "Logic analyzer capture via sigrok-cli on bang. @driver (demo, "
                "dreamsourcelab-dslogic, fx2lafw…) @channels D0,D1 @samplerate 1m @samples N "
                "@trigger D0=r @config key=value:… @decoder i2c:scl=D0:sda=D1 @annotations … "
                "@timeout s. Outputs the capture, decoded annotations (text lines) and status.");
    cap.args = "[@driver demo] [@samplerate 1m] [@samples 10000] [@decoder …]";
    registry.add(
        std::move(cap),
        [](std::span<const Value>, const Attrs &attrs) -> std::expected<Instance, std::string> {
            return Instance::make<CaptureNode>(
                Ports{}
                    .hot("bang", PortType::Any, "start a capture")
                    .outlet("capture", PortType::Digital, "the samples, for `logic`")
                    .outlet("annotations", PortType::List,
                            "decoder output: `start-end decoder: text`")
                    .outlet("status", PortType::Symbol, "capturing, done, error"),
                Config::from_attrs(attrs));
        });
    registry.add(
        NodeDoc("sigrok.scan", "device", "Lists devices sigrok can see (sigrok-cli --scan)."),
        [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
            return Instance::make<ScanNode>(
                Ports{}
                    .hot("bang", PortType::Any, "scan")
                    .outlet("devices", PortType::List, "list of devices"));
        });
}

} // namespace hy::io_sigrok
