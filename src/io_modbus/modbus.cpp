// `modbus`: requests run one after another on a thread of the node (libmodbus blocks); the
// connection opens with the first request and reopens after a transport error or a timeout, not
// after a Modbus exception. Texts follow rust:crates/hy-io-modbus/src/lib.rs.
#include "hy/io_modbus/modbus.hpp"

#include <algorithm>
#include <bit>
#include <cerrno>
#include <charconv>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>

#include <modbus.h>

namespace hy::io_modbus {

namespace {

std::optional<std::int64_t> num(const Value *v)
{
    if (!v || !v->is_number())
        return std::nullopt;
    return v->to_i64_lossy();
}

std::string debug_opt(const std::optional<std::string> &s)
{
    return s ? "Some(\"" + *s + "\")" : "None";
}

std::string resource_text(const Resource &r)
{
    if (const Tcp *t = std::get_if<Tcp>(&r))
        return t->host + ":" + std::to_string(t->port);
    return std::get<Rtu>(r).path;
}

struct Msg
{
    enum class Kind { Result, Status, Error } kind = Kind::Result;
    std::string label;
    Value value;
    std::string text; // Status, Error
};

class Worker
{
public:
    Worker(Resource r, int unit, std::chrono::milliseconds timeout, NodeSender out)
        : r_(std::move(r))
        , unit_(unit)
        , timeout_(timeout)
        , out_(std::move(out))
        , thread_([this](std::stop_token st) { run(st); })
    {}
    ~Worker()
    {
        thread_.request_stop();
        cv_.notify_all();
        thread_.join();
        close();
    }
    void push(Request r)
    {
        {
            std::lock_guard l(m_);
            queue_.push_back(std::move(r));
        }
        cv_.notify_all();
    }

private:
    void close()
    {
        if (ctx_) {
            modbus_close(ctx_);
            modbus_free(ctx_);
            ctx_ = nullptr;
        }
    }

    std::optional<std::string> connect()
    {
        if (const Tcp *t = std::get_if<Tcp>(&r_))
            ctx_ = modbus_new_tcp_pi(t->host.c_str(), std::to_string(t->port).c_str());
        else {
            const Rtu &u = std::get<Rtu>(r_);
            ctx_ = modbus_new_rtu(u.path.c_str(), static_cast<int>(u.baud), 'N', 8, 1);
        }
        const bool tcp = std::holds_alternative<Tcp>(r_);
        const std::string where = tcp ? "connect " + resource_text(r_) : resource_text(r_);
        if (!ctx_)
            return where + ": " + modbus_strerror(errno);
        modbus_set_slave(ctx_, unit_);
        modbus_set_response_timeout(ctx_, 5, 0); // the connect timeout of Rust
        if (modbus_connect(ctx_) != 0) {
            const std::string e = errno == ETIMEDOUT ? "timeout" : modbus_strerror(errno);
            close();
            return where + ": " + e;
        }
        const auto us = std::chrono::duration_cast<std::chrono::microseconds>(timeout_).count();
        modbus_set_response_timeout(ctx_, static_cast<std::uint32_t>(us / 1'000'000),
                                    static_cast<std::uint32_t>(us % 1'000'000));
        return std::nullopt;
    }

    /// The result (none for writes) or an error; `drop` says whether the connection is gone.
    std::expected<std::optional<Value>, std::string> exec(const Request &r, bool &drop)
    {
        const auto fail = [&]() -> std::unexpected<std::string> {
            const int e = errno;
            if (e > MODBUS_ENOBASE && e <= MODBUS_ENOBASE + 11) {
                drop = false;
                return std::unexpected(r.label() + ": exception: " + modbus_strerror(e));
            }
            drop = true;
            if (e == ETIMEDOUT)
                return std::unexpected(r.label() + ": timeout");
            return std::unexpected(r.label() + ": " + modbus_strerror(e));
        };
        const auto one_or_list = [](std::vector<Value> v) -> Value {
            return v.size() == 1 ? std::move(v[0]) : Value::list(std::move(v));
        };
        using K = Request::Kind;
        switch (r.kind) {
        case K::Holding:
        case K::Input: {
            const int per = r.ty == Ty::U16 || r.ty == Ty::I16 ? 1 : 2;
            std::vector<std::uint16_t> w(static_cast<std::size_t>(r.count) * per);
            const int n = r.kind == K::Holding
                              ? modbus_read_registers(ctx_, r.addr, int(w.size()), w.data())
                              : modbus_read_input_registers(ctx_, r.addr, int(w.size()), w.data());
            if (n < 0)
                return fail();
            w.resize(static_cast<std::size_t>(n));
            return std::optional(one_or_list(decode_words(w, r.ty)));
        }
        case K::Coils:
        case K::Discrete: {
            std::vector<std::uint8_t> b(r.count);
            const int n = r.kind == K::Coils
                              ? modbus_read_bits(ctx_, r.addr, r.count, b.data())
                              : modbus_read_input_bits(ctx_, r.addr, r.count, b.data());
            if (n < 0)
                return fail();
            std::vector<Value> v;
            for (int i = 0; i < n; ++i)
                v.push_back(Value::from(b[static_cast<std::size_t>(i)] != 0));
            return std::optional(one_or_list(std::move(v)));
        }
        case K::Write: {
            const int rc =
                r.values.size() == 1
                    ? modbus_write_register(ctx_, r.addr, r.values[0])
                    : modbus_write_registers(ctx_, r.addr, int(r.values.size()), r.values.data());
            if (rc < 0)
                return fail();
            return std::optional<Value>{};
        }
        case K::Coil:
            if (modbus_write_bit(ctx_, r.addr, r.on ? 1 : 0) < 0)
                return fail();
            return std::optional<Value>{};
        }
        return std::optional<Value>{};
    }

    void run(std::stop_token st)
    {
        while (true) {
            Request req;
            {
                std::unique_lock l(m_);
                cv_.wait(l, [&] { return st.stop_requested() || !queue_.empty(); });
                if (st.stop_requested())
                    return;
                req = std::move(queue_.front());
                queue_.pop_front();
            }
            if (!ctx_) {
                if (auto e = connect()) {
                    out_.send_value(Msg{Msg::Kind::Error, {}, {}, *e});
                    continue;
                }
                out_.send_value(Msg{Msg::Kind::Status, {}, {}, "connected"});
            }
            bool drop = false;
            auto r = exec(req, drop);
            if (!r) {
                if (drop)
                    close();
                if (!out_.send_value(Msg{Msg::Kind::Error, {}, {}, r.error()}))
                    return;
            } else if (*r &&
                       !out_.send_value(Msg{Msg::Kind::Result, req.label(), std::move(**r), {}})) {
                return;
            }
        }
    }

    Resource r_;
    int unit_;
    std::chrono::milliseconds timeout_;
    NodeSender out_;
    modbus_t *ctx_ = nullptr;
    std::mutex m_;
    std::condition_variable cv_;
    std::deque<Request> queue_;
    std::jthread thread_;
};

class Modbus final : public Node
{
public:
    Modbus(Resource r, int unit, std::chrono::milliseconds timeout)
        : r_(std::move(r))
        , unit_(unit)
        , timeout_(timeout)
    {}
    void on_start(Ctx &ctx) override
    {
        worker_ = std::make_unique<Worker>(r_, unit_, timeout_, ctx.sender());
    }
    void on_input(Ctx &ctx, std::size_t, Value v) override
    {
        auto r = parse_request(v);
        if (!r)
            ctx.error(r.error());
        else if (worker_)
            worker_->push(std::move(*r));
    }
    void on_async(Ctx &ctx, AsyncMsg msg) override
    {
        const Msg *m = payload_cast<Msg>(msg);
        if (!m)
            return;
        switch (m->kind) {
        case Msg::Kind::Result:
            ctx.clear_error();
            ctx.emit(1, Value::string(m->label));
            ctx.emit(0, m->value);
            break;
        case Msg::Kind::Status:
            ctx.clear_error();
            ctx.set_status(m->text);
            break;
        case Msg::Kind::Error:
            ctx.set_status("error");
            ctx.error(m->text);
            break;
        }
    }
    void on_stop() override { worker_.reset(); }
    bool on_attr(Ctx &, std::string_view name, const Value &) override
    {
        return name == "size" || name == "label";
    }

private:
    Resource r_;
    int unit_;
    std::chrono::milliseconds timeout_;
    std::unique_ptr<Worker> worker_;
};

} // namespace

std::expected<Resource, std::string> parse_resource(std::string_view s)
{
    if (s.starts_with("tcp:")) {
        const std::string_view rest = s.substr(4);
        const auto colon = rest.rfind(':');
        if (colon == std::string_view::npos)
            return Tcp{std::string(rest), 502};
        unsigned port = 0;
        const std::string_view p = rest.substr(colon + 1);
        const auto [end, ec] = std::from_chars(p.data(), p.data() + p.size(), port);
        if (ec != std::errc{} || end != p.data() + p.size() || port > 65535)
            return std::unexpected("bad port in `" + std::string(s) + "`");
        return Tcp{std::string(rest.substr(0, colon)), static_cast<std::uint16_t>(port)};
    }
    if (s.starts_with("rtu:")) {
        const std::string_view rest = s.substr(4);
        const auto colon = rest.rfind(':');
        if (colon != std::string_view::npos) {
            const std::string_view b = rest.substr(colon + 1);
            if (std::ranges::all_of(b, [](char c) { return c >= '0' && c <= '9'; })) {
                std::uint32_t baud = 0;
                const auto [end, ec] = std::from_chars(b.data(), b.data() + b.size(), baud);
                if (ec != std::errc{} || end != b.data() + b.size())
                    return std::unexpected("bad baud rate");
                return Rtu{std::string(rest.substr(0, colon)), baud};
            }
        }
        return Rtu{std::string(rest), 9600};
    }
    return std::unexpected("unknown resource `" + std::string(s) +
                           "`: use tcp:host[:port] or rtu:/dev/ttyUSB0[:baud]");
}

std::vector<Value> decode_words(std::span<const std::uint16_t> words, Ty ty)
{
    std::vector<Value> out;
    if (ty == Ty::U16 || ty == Ty::I16) {
        for (const std::uint16_t w : words)
            out.push_back(Value::from(ty == Ty::U16 ? std::int64_t{w}
                                                    : std::int64_t{static_cast<std::int16_t>(w)}));
        return out;
    }
    for (std::size_t i = 0; i + 1 < words.size(); i += 2) {
        const std::uint32_t bits = (std::uint32_t{words[i]} << 16) | words[i + 1];
        if (ty == Ty::U32)
            out.push_back(Value::from(std::int64_t{bits}));
        else if (ty == Ty::I32)
            out.push_back(Value::from(std::int64_t{static_cast<std::int32_t>(bits)}));
        else
            out.push_back(Value::from(double{std::bit_cast<float>(bits)}));
    }
    return out;
}

std::string Request::label() const
{
    const std::string a = std::to_string(addr);
    switch (kind) {
    case Kind::Holding:
        return "holding " + a;
    case Kind::Input:
        return "input " + a;
    case Kind::Coils:
        return "coils " + a;
    case Kind::Discrete:
        return "discrete " + a;
    case Kind::Write:
        return "write " + a;
    case Kind::Coil:
        return "coil " + a;
    }
    return a;
}

std::expected<Request, std::string> parse_request(const Value &v)
{
    const ListPtr *lp = v.get_if<ListPtr>();
    if (!lp || !*lp)
        return std::unexpected("expected a request list, got `" + to_string(v) + "`");
    const std::vector<Value> &items = **lp;
    const auto at = [&](std::size_t i) -> const Value * {
        return i < items.size() ? &items[i] : nullptr;
    };
    const auto word = [&](std::size_t i,
                          std::string_view what) -> std::expected<std::uint16_t, std::string> {
        const auto x = num(at(i));
        if (x && *x >= 0 && *x <= 65535)
            return static_cast<std::uint16_t>(*x);
        if (x && *x >= -32768 && *x < 0)
            return static_cast<std::uint16_t>(static_cast<std::int16_t>(*x));
        return std::unexpected(std::string(what) + " expected (0..65535)");
    };
    const auto kw = [&](std::size_t i) -> std::optional<std::string> {
        const Value *x = at(i);
        const Symbol *s = x ? x->get_if<Symbol>() : nullptr;
        return s ? std::optional(std::string(s->view())) : std::nullopt;
    };
    const auto k0 = kw(0);
    Request r;
    if (k0 == "read") {
        auto addr = word(2, "address");
        if (!addr)
            return std::unexpected(addr.error());
        r.addr = *addr;
        if (at(3)) {
            auto c = word(3, "count");
            if (!c)
                return std::unexpected(c.error());
            r.count = std::max<std::uint16_t>(*c, 1);
        }
        const auto t = kw(4);
        if (!t || *t == "u16")
            r.ty = Ty::U16;
        else if (*t == "i16")
            r.ty = Ty::I16;
        else if (*t == "u32")
            r.ty = Ty::U32;
        else if (*t == "i32")
            r.ty = Ty::I32;
        else if (*t == "f32")
            r.ty = Ty::F32;
        else
            return std::unexpected("unknown type `" + *t + "`");
        const auto what = kw(1);
        if (what == "holding")
            r.kind = Request::Kind::Holding;
        else if (what == "input")
            r.kind = Request::Kind::Input;
        else if (what == "coils")
            r.kind = Request::Kind::Coils;
        else if (what == "discrete")
            r.kind = Request::Kind::Discrete;
        else
            return std::unexpected("read what? holding, input, coils or discrete, got " +
                                   debug_opt(what));
        if (r.kind == Request::Kind::Coils || r.kind == Request::Kind::Discrete)
            r.ty = Ty::U16;
        return r;
    }
    if (k0 == "write") {
        auto addr = word(1, "address");
        if (!addr)
            return std::unexpected(addr.error());
        r.kind = Request::Kind::Write;
        r.addr = *addr;
        for (std::size_t i = 2; i < items.size(); ++i) {
            auto w = word(i, "value");
            if (!w)
                return std::unexpected(w.error());
            r.values.push_back(*w);
        }
        if (r.values.empty())
            return std::unexpected("write needs a value");
        return r;
    }
    if (k0 == "coil") {
        auto addr = word(1, "address");
        if (!addr)
            return std::unexpected(addr.error());
        r.kind = Request::Kind::Coil;
        r.addr = *addr;
        r.on = at(2) && at(2)->is_truthy();
        return r;
    }
    return std::unexpected("unknown request " + debug_opt(k0) + ": read, write or coil");
}

void register_nodes(Registry &registry)
{
    NodeDoc doc("modbus", "device",
                "Modbus client (TCP or RTU). Requests: `read holding|input <addr> [count] "
                "[u16|i16|u32|i32|f32]`, `read coils|discrete <addr> [count]`, `write <addr> "
                "<value…>`, `coil <addr> <0|1>`. Outputs the result and the request label. "
                "@timeout ms.");
    doc.args = "<tcp:host[:port] | rtu:/dev/ttyUSB0[:baud]> [unit=1] [@timeout 1000]";
    registry.add(std::move(doc),
                 [](std::span<const Value> args,
                    const Attrs &attrs) -> std::expected<Instance, std::string> {
                     if (args.empty())
                         return std::unexpected("resource expected, e.g. tcp:192.168.1.20");
                     const std::int64_t unit =
                         args.size() > 1 && args[1].is_number() ? args[1].to_i64_lossy() : 1;
                     double ms = 1000.0;
                     if (const auto t = attrs.find("timeout"); t != attrs.end())
                         ms = t->second.as_f64().value_or(1000.0);
                     ms = std::max(ms, 1.0);
                     auto r = parse_resource(to_string(args[0]));
                     if (!r)
                         return std::unexpected(r.error());
                     if (unit < 0 || unit > 255)
                         return std::unexpected("unit must be 0..247");
                     return Instance::make<Modbus>(
                         Ports{}
                             .hot("request", PortType::Any, "read/write/coil list")
                             .outlet("result", PortType::Any, "the answer: a number or a list")
                             .outlet("request", PortType::String, "which request this answers"),
                         std::move(*r), static_cast<int>(unit),
                         std::chrono::milliseconds(static_cast<std::int64_t>(ms)));
                 });
}

} // namespace hy::io_modbus
