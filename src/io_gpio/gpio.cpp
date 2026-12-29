// `gpio.in` (edge events on a thread of the node), `gpio.out`, `gpio.lines` on libgpiod >= 2.
// Texts follow rust:crates/hy-io-gpio/src/lib.rs. Not tried on real lines here: the tests only
// list lines (07 §7).
#include "hy/io_gpio/nodes.hpp"

#include <cerrno>
#include <cstring>
#include <memory>
#include <thread>

#include <gpiod.h>

namespace hy::io_gpio {

namespace {

std::string err()
{
    return std::strerror(errno);
}

struct ChipCloser
{
    void operator()(gpiod_chip *c) const { gpiod_chip_close(c); }
};
using ChipPtr = std::unique_ptr<gpiod_chip, ChipCloser>;

struct RequestReleaser
{
    void operator()(gpiod_line_request *r) const { gpiod_line_request_release(r); }
};
using RequestPtr = std::unique_ptr<gpiod_line_request, RequestReleaser>;

std::expected<unsigned, std::string> line_offset(const std::filesystem::path &chip,
                                                 const Value &line)
{
    if (const auto *i = line.get_if<std::int64_t>()) {
        if (*i < 0 || *i > UINT32_MAX)
            return std::unexpected("bad line offset " + std::to_string(*i));
        return static_cast<unsigned>(*i);
    }
    const std::string name = to_string(line);
    ChipPtr c(gpiod_chip_open(chip.c_str()));
    if (!c)
        return std::unexpected(chip.string() + ": " + err());
    const int o = gpiod_chip_get_line_offset_from_name(c.get(), name.c_str());
    if (o < 0)
        return std::unexpected("no line named `" + name + "` on " + chip.string());
    return static_cast<unsigned>(o);
}

enum class Bias { None, PullUp, PullDown, Disabled };

std::expected<Bias, std::string> bias(const Attrs &attrs)
{
    const auto b = attrs.find("bias");
    if (b == attrs.end())
        return Bias::None;
    const std::string s = to_string(b->second);
    if (s == "pull-up")
        return Bias::PullUp;
    if (s == "pull-down")
        return Bias::PullDown;
    if (s == "disabled")
        return Bias::Disabled;
    return std::unexpected("unknown bias `" + s + "`: pull-up, pull-down, disabled");
}

/// One line requested as input with edges or as output.
std::expected<RequestPtr, std::string> request(const std::filesystem::path &chip, unsigned offset,
                                               bool output, bool initial, Bias b,
                                               std::optional<std::chrono::microseconds> debounce)
{
    ChipPtr c(gpiod_chip_open(chip.c_str()));
    if (!c)
        return std::unexpected(chip.string() + ": " + err());
    std::unique_ptr<gpiod_line_settings, decltype(&gpiod_line_settings_free)> s(
        gpiod_line_settings_new(), &gpiod_line_settings_free);
    if (output) {
        gpiod_line_settings_set_direction(s.get(), GPIOD_LINE_DIRECTION_OUTPUT);
        gpiod_line_settings_set_output_value(s.get(), initial ? GPIOD_LINE_VALUE_ACTIVE
                                                              : GPIOD_LINE_VALUE_INACTIVE);
    } else {
        gpiod_line_settings_set_direction(s.get(), GPIOD_LINE_DIRECTION_INPUT);
        gpiod_line_settings_set_edge_detection(s.get(), GPIOD_LINE_EDGE_BOTH);
        switch (b) {
        case Bias::PullUp:
            gpiod_line_settings_set_bias(s.get(), GPIOD_LINE_BIAS_PULL_UP);
            break;
        case Bias::PullDown:
            gpiod_line_settings_set_bias(s.get(), GPIOD_LINE_BIAS_PULL_DOWN);
            break;
        case Bias::Disabled:
            gpiod_line_settings_set_bias(s.get(), GPIOD_LINE_BIAS_DISABLED);
            break;
        case Bias::None:
            break;
        }
        if (debounce)
            gpiod_line_settings_set_debounce_period_us(
                s.get(), static_cast<unsigned long>(debounce->count()));
    }
    std::unique_ptr<gpiod_line_config, decltype(&gpiod_line_config_free)> lc(
        gpiod_line_config_new(), &gpiod_line_config_free);
    gpiod_line_config_add_line_settings(lc.get(), &offset, 1, s.get());
    std::unique_ptr<gpiod_request_config, decltype(&gpiod_request_config_free)> rc(
        gpiod_request_config_new(), &gpiod_request_config_free);
    gpiod_request_config_set_consumer(rc.get(), "hydridae");
    RequestPtr r(gpiod_chip_request_lines(c.get(), rc.get(), lc.get()));
    if (!r)
        return std::unexpected(chip.string() + " line " + std::to_string(offset) + ": " + err());
    return r;
}

struct Level
{
    bool high = false;
};
struct Failure
{
    std::string error;
};

class GpioIn final : public Node
{
public:
    GpioIn(std::filesystem::path chip, Value line, Bias b,
           std::optional<std::chrono::microseconds> debounce)
        : chip_(std::move(chip))
        , line_(std::move(line))
        , bias_(b)
        , debounce_(debounce)
    {}

    void on_start(Ctx &ctx) override
    {
        auto offset = line_offset(chip_, line_);
        if (!offset) {
            ctx.error(offset.error());
            return;
        }
        auto r = request(chip_, *offset, false, false, bias_, debounce_);
        if (!r) {
            ctx.error(r.error());
            return;
        }
        ctx.set_status(chip_.string() + " line " + std::to_string(*offset));
        thread_ = std::jthread([req = std::move(*r), o = *offset,
                                tx = ctx.sender()](std::stop_token st) {
            const auto v = gpiod_line_request_get_value(req.get(), o);
            if (v != GPIOD_LINE_VALUE_ERROR)
                tx.send_value(Level{v == GPIOD_LINE_VALUE_ACTIVE});
            std::unique_ptr<gpiod_edge_event_buffer, decltype(&gpiod_edge_event_buffer_free)> buf(
                gpiod_edge_event_buffer_new(16), &gpiod_edge_event_buffer_free);
            while (!st.stop_requested()) {
                const int w = gpiod_line_request_wait_edge_events(req.get(), 200'000'000);
                if (w == 0)
                    continue;
                if (w < 0) {
                    tx.send_value(Failure{err()});
                    return;
                }
                const int n = gpiod_line_request_read_edge_events(req.get(), buf.get(), 16);
                if (n < 0) {
                    tx.send_value(Failure{err()});
                    return;
                }
                for (int i = 0; i < n; ++i) {
                    gpiod_edge_event *ev =
                        gpiod_edge_event_buffer_get_event(buf.get(), static_cast<unsigned long>(i));
                    if (!tx.send_value(Level{gpiod_edge_event_get_event_type(ev) ==
                                             GPIOD_EDGE_EVENT_RISING_EDGE}))
                        return;
                }
            }
        });
    }
    void on_async(Ctx &ctx, AsyncMsg msg) override
    {
        if (const Level *l = payload_cast<Level>(msg))
            ctx.emit(0, Value::from(l->high));
        else if (const Failure *f = payload_cast<Failure>(msg))
            ctx.error(f->error);
    }
    void on_stop() override { thread_ = {}; } // request_stop + join

private:
    std::filesystem::path chip_;
    Value line_;
    Bias bias_;
    std::optional<std::chrono::microseconds> debounce_;
    std::jthread thread_;
};

class GpioOut final : public Node
{
public:
    GpioOut(std::filesystem::path chip, Value line, bool initial)
        : chip_(std::move(chip))
        , line_(std::move(line))
        , initial_(initial)
    {}
    void on_start(Ctx &ctx) override
    {
        auto offset = line_offset(chip_, line_);
        if (!offset) {
            ctx.error(offset.error());
            return;
        }
        auto r = request(chip_, *offset, true, initial_, Bias::None, std::nullopt);
        if (!r) {
            ctx.error(r.error());
            return;
        }
        ctx.set_status(chip_.string() + " line " + std::to_string(*offset));
        req_ = std::move(*r);
        offset_ = *offset;
    }
    void on_input(Ctx &ctx, std::size_t, Value v) override
    {
        if (!req_) {
            ctx.error("line not available");
            return;
        }
        if (gpiod_line_request_set_value(req_.get(), offset_,
                                         v.is_truthy() ? GPIOD_LINE_VALUE_ACTIVE
                                                       : GPIOD_LINE_VALUE_INACTIVE) < 0)
            ctx.error(err());
    }

private:
    std::filesystem::path chip_;
    Value line_;
    bool initial_;
    RequestPtr req_;
    unsigned offset_ = 0;
};

class Lines final : public Node
{
public:
    void on_input(Ctx &ctx, std::size_t, Value) override
    {
        std::vector<std::filesystem::path> chips;
        std::error_code ec;
        for (const auto &e : std::filesystem::directory_iterator("/dev", ec))
            if (gpiod_is_gpiochip_device(e.path().c_str()))
                chips.push_back(e.path());
        std::ranges::sort(chips);
        std::vector<Value> out;
        for (const auto &path : chips) {
            ChipPtr c(gpiod_chip_open(path.c_str()));
            if (!c) {
                ctx.error(path.string() + ": " + err());
                return;
            }
            std::unique_ptr<gpiod_chip_info, decltype(&gpiod_chip_info_free)> info(
                gpiod_chip_get_info(c.get()), &gpiod_chip_info_free);
            if (!info) {
                ctx.error(err());
                return;
            }
            const std::size_t n = gpiod_chip_info_get_num_lines(info.get());
            for (unsigned o = 0; o < n; ++o) {
                std::unique_ptr<gpiod_line_info, decltype(&gpiod_line_info_free)> li(
                    gpiod_chip_get_line_info(c.get(), o), &gpiod_line_info_free);
                if (!li)
                    continue;
                const char *name = gpiod_line_info_get_name(li.get());
                const char *consumer = gpiod_line_info_get_consumer(li.get());
                out.push_back(Value::dict({
                    {Symbol::intern("chip"), Value::symbol(path.string())},
                    {Symbol::intern("offset"), Value::from(std::int64_t{o})},
                    {Symbol::intern("name"), Value::string(name ? name : "")},
                    {Symbol::intern("used"), Value::from(gpiod_line_info_is_used(li.get()))},
                    {Symbol::intern("consumer"), Value::string(consumer ? consumer : "")},
                }));
            }
        }
        ctx.clear_error();
        ctx.set_status(std::to_string(out.size()) + " lines");
        ctx.emit(0, Value::list(std::move(out)));
    }
};

std::expected<std::filesystem::path, std::string> chip_arg(std::span<const Value> args)
{
    if (args.empty())
        return std::unexpected("chip expected, e.g. gpiochip0");
    return chip_path(to_string(args[0]));
}

} // namespace

std::filesystem::path chip_path(std::string_view s)
{
    return s.starts_with('/') ? std::filesystem::path(s) : std::filesystem::path("/dev") / s;
}

void register_nodes(Registry &registry)
{
    NodeDoc in("gpio.in", "device",
               "GPIO input: outputs the level (true/false) at start and on every edge. @bias "
               "pull-up|pull-down|disabled @debounce ms.");
    in.args = "<gpiochipN> <line offset or name> [@bias pull-up] [@debounce 5]";
    registry.add(std::move(in),
                 [](std::span<const Value> args,
                    const Attrs &attrs) -> std::expected<Instance, std::string> {
                     auto chip = chip_arg(args);
                     if (!chip)
                         return std::unexpected(chip.error());
                     if (args.size() < 2)
                         return std::unexpected("line expected");
                     std::optional<std::chrono::microseconds> debounce;
                     if (const auto d = attrs.find("debounce"); d != attrs.end())
                         if (const auto ms = d->second.as_f64())
                             debounce = std::chrono::microseconds(
                                 static_cast<std::int64_t>(std::max(*ms, 0.0) * 1000.0));
                     auto b = bias(attrs);
                     if (!b)
                         return std::unexpected(b.error());
                     return Instance::make<GpioIn>(
                         Ports{}.outlet("level", PortType::Bool, "true or false"), std::move(*chip),
                         args[1], *b, debounce);
                 });
    NodeDoc out("gpio.out", "device",
                "GPIO output: non-zero / true input drives the line active. Second argument: "
                "initial level.");
    out.args = "<gpiochipN> <line offset or name> [initial=0]";
    registry.add(
        std::move(out),
        [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
            auto chip = chip_arg(args);
            if (!chip)
                return std::unexpected(chip.error());
            if (args.size() < 2)
                return std::unexpected("line expected");
            return Instance::make<GpioOut>(Ports{}.hot("level", PortType::Any, "true/false or 1/0"),
                                           std::move(*chip), args[1],
                                           args.size() > 2 && args[2].is_truthy());
        });
    registry.add(NodeDoc("gpio.lines", "device",
                         "Lists GPIO lines of all chips: {chip, offset, name, used, consumer}."),
                 [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
                     return Instance::make<Lines>(
                         Ports{}
                             .hot("bang", PortType::Any, "list the lines")
                             .outlet("lines", PortType::List,
                                     "list of {chip, offset, name, used, consumer}"));
                 });
}

} // namespace hy::io_gpio
