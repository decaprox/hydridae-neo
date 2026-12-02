// `scpi`: commands in strict order; a query (ending in `?`) waits for its answer line up to
// @timeout. TCP on a QTcpSocket of the IO thread; USBTMC with blocking open/write/read on a thread
// of the node. The connection opens with the first command and reopens with the next one after
// an error, as in rust:crates/hy-io-scpi/src/lib.rs.
#include "hy/io_scpi/scpi.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <charconv>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>

#include <QTcpSocket>
#include <QTimer>

#include "hy/io_runtime/mailbox.hpp"
#include "hy/io_runtime/qt_task.hpp"

namespace hy::io_scpi {

namespace {

std::string_view trim(std::string_view s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())))
        s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
        s.remove_suffix(1);
    return s;
}

std::optional<double> number(std::string_view s)
{
    s = trim(s);
    if (s.starts_with('+'))
        s.remove_prefix(1);
    if (s.empty() || s.starts_with('+') || s.starts_with("0x") || s.starts_with("0X"))
        return std::nullopt;
    double x = 0;
    const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), x);
    if (ec != std::errc{} || end != s.data() + s.size())
        return std::nullopt;
    return x;
}

bool is_query(std::string_view cmd)
{
    while (!cmd.empty() && std::isspace(static_cast<unsigned char>(cmd.back())))
        cmd.remove_suffix(1);
    return cmd.ends_with('?');
}

struct Msg
{
    enum class Kind { Answer, Status, Error } kind = Kind::Answer;
    std::string command, text;
};

// ---------------------------------------------------------------------------------- TCP

class TcpTask final : public io::QtTask
{
public:
    TcpTask(Tcp r, std::chrono::milliseconds timeout, std::shared_ptr<io::Mailbox<std::string>> box)
        : r_(std::move(r))
        , timeout_(timeout)
        , box_(std::move(box))
    {}

private:
    enum class State { Closed, Connecting, Idle, Waiting };

    void on_start() override
    {
        context_ = std::make_unique<QObject>();
        timer_ = std::make_unique<QTimer>();
        timer_->setSingleShot(true);
        QObject::connect(timer_.get(), &QTimer::timeout, [this] { timed_out(); });
        box_->attach(context_.get(), [this](std::string cmd) {
            queue_.push_back(std::move(cmd));
            next();
        });
    }
    void on_stop() override
    {
        box_->detach();
        timer_.reset();
        drop_socket();
        context_.reset();
    }

    std::string addr() const { return r_.host + ":" + std::to_string(r_.port); }

    void drop_socket()
    {
        if (sock_) {
            sock_->disconnect();
            sock_.release()->deleteLater();
        }
        state_ = State::Closed;
        in_.clear();
    }

    void fail(std::string e)
    {
        timer_->stop();
        drop_socket(); // reopen with the next command
        send(Msg{Msg::Kind::Error, {}, std::move(e)});
    }

    /// Runs the next command if nothing is in flight.
    void next()
    {
        while (state_ == State::Idle && !queue_.empty()) {
            std::string cmd = std::move(queue_.front());
            queue_.pop_front();
            if (exec(cmd))
                return; // waiting for an answer
        }
        if (state_ == State::Closed && !queue_.empty())
            connect();
    }

    void connect()
    {
        state_ = State::Connecting;
        sock_ = std::make_unique<QTcpSocket>();
        sock_->setSocketOption(QAbstractSocket::LowDelayOption, 1);
        QObject::connect(sock_.get(), &QTcpSocket::connected, [this] {
            timer_->stop();
            state_ = State::Idle;
            exec("*IDN?", true);
        });
        QObject::connect(sock_.get(), &QTcpSocket::errorOccurred, [this](auto) {
            if (state_ == State::Connecting) {
                queue_.pop_front(); // the command that opened the connection is lost, as in Rust
                fail("connect " + addr() + ": " + sock_->errorString().toStdString());
                next();
            } else if (state_ == State::Waiting) {
                fail("connection closed by instrument");
                next();
            }
        });
        QObject::connect(sock_.get(), &QTcpSocket::readyRead, [this] { read(); });
        sock_->connectToHost(QString::fromStdString(r_.host), r_.port);
        timer_->start(std::chrono::seconds(5));
    }

    /// Sends `cmd`; true if it waits for an answer.
    bool exec(const std::string &cmd, bool idn = false)
    {
        sock_->write(QByteArray::fromStdString(cmd + "\n"));
        if (!is_query(cmd))
            return false;
        state_ = State::Waiting;
        waiting_for_ = cmd;
        idn_ = idn;
        timer_->start(timeout_);
        return true;
    }

    void read()
    {
        in_.append(sock_->readAll());
        while (state_ == State::Waiting) {
            const auto nl = in_.indexOf('\n');
            if (nl < 0)
                return;
            std::string line = in_.left(nl).toStdString();
            in_.remove(0, nl + 1);
            while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back())))
                line.pop_back();
            answered(std::move(line));
        }
        in_.clear(); // nothing was asked: unsolicited text is dropped
    }

    void answered(std::string line)
    {
        timer_->stop();
        state_ = State::Idle;
        if (idn_)
            send(Msg{Msg::Kind::Status, {}, line.empty() ? "connected" : line});
        else
            send(Msg{Msg::Kind::Answer, waiting_for_, std::move(line)});
        idn_ = false;
        next();
    }

    void timed_out()
    {
        if (state_ == State::Connecting) {
            queue_.pop_front();
            fail("connect " + addr() + ": timeout");
            next();
            return;
        }
        if (state_ != State::Waiting)
            return;
        if (idn_) { // no identity: still connected, as in Rust
            idn_ = false;
            state_ = State::Idle;
            send(Msg{Msg::Kind::Status, {}, "connected"});
            next();
            return;
        }
        fail("`" + waiting_for_ + "`: no answer within " + duration_text(timeout_));
        next();
    }

    Tcp r_;
    std::chrono::milliseconds timeout_;
    std::shared_ptr<io::Mailbox<std::string>> box_;
    std::unique_ptr<QObject> context_;
    std::unique_ptr<QTimer> timer_;
    std::unique_ptr<QTcpSocket> sock_;
    std::deque<std::string> queue_;
    State state_ = State::Closed;
    QByteArray in_;
    std::string waiting_for_;
    bool idn_ = false;
};

// ---------------------------------------------------------------------------------- USBTMC

/// Blocking I/O on a thread of the node: commands queue up and run in order.
class UsbtmcWorker
{
public:
    UsbtmcWorker(std::string path, NodeSender out)
        : path_(std::move(path))
        , out_(std::move(out))
        , thread_([this](std::stop_token st) { run(st); })
    {}
    ~UsbtmcWorker()
    {
        thread_.request_stop();
        cv_.notify_all();
    }
    void push(std::string cmd)
    {
        {
            std::lock_guard l(m_);
            queue_.push_back(std::move(cmd));
        }
        cv_.notify_all();
    }

private:
    std::expected<std::optional<std::string>, std::string> exec(const std::string &cmd)
    {
        const int fd = ::open(path_.c_str(), O_RDWR | O_CLOEXEC);
        if (fd < 0)
            return std::unexpected(path_ + ": " + std::strerror(errno));
        const std::string line = cmd + "\n";
        if (::write(fd, line.data(), line.size()) != static_cast<ssize_t>(line.size())) {
            const std::string e = std::strerror(errno);
            ::close(fd);
            return std::unexpected(e);
        }
        if (!is_query(cmd)) {
            ::close(fd);
            return std::optional<std::string>{};
        }
        std::string buf(64 * 1024, '\0');
        const auto n = ::read(fd, buf.data(), buf.size());
        const int err = errno;
        ::close(fd);
        if (n < 0)
            return std::unexpected(std::strerror(err));
        buf.resize(static_cast<std::size_t>(n));
        while (!buf.empty() && std::isspace(static_cast<unsigned char>(buf.back())))
            buf.pop_back();
        return std::optional<std::string>(std::move(buf));
    }

    void run(std::stop_token st)
    {
        bool open = false;
        while (!st.stop_requested()) {
            std::string cmd;
            {
                std::unique_lock l(m_);
                cv_.wait(l, [&] { return st.stop_requested() || !queue_.empty(); });
                if (st.stop_requested())
                    return;
                cmd = std::move(queue_.front());
                queue_.pop_front();
            }
            if (!open) {
                if (::access(path_.c_str(), F_OK) != 0) {
                    out_.send_value(Msg{Msg::Kind::Error, {}, path_ + ": " + std::strerror(errno)});
                    continue;
                }
                auto idn = exec("*IDN?");
                const std::string s = idn && *idn ? **idn : std::string();
                out_.send_value(Msg{Msg::Kind::Status, {}, s.empty() ? "connected" : s});
                open = true;
            }
            auto r = exec(cmd);
            if (!r) {
                open = false;
                if (!out_.send_value(Msg{Msg::Kind::Error, {}, r.error()}))
                    return;
            } else if (*r && !out_.send_value(Msg{Msg::Kind::Answer, cmd, **r})) {
                return;
            }
        }
    }

    std::string path_;
    NodeSender out_;
    std::mutex m_;
    std::condition_variable cv_;
    std::deque<std::string> queue_;
    std::jthread thread_; // last: stopped and joined first
};

class Scpi final : public Node
{
public:
    Scpi(Resource r, std::chrono::milliseconds timeout)
        : r_(std::move(r))
        , timeout_(timeout)
    {}

    void on_start(Ctx &ctx) override
    {
        if (const Tcp *t = std::get_if<Tcp>(&r_))
            ctx.spawn(std::make_unique<TcpTask>(*t, timeout_, box_));
        else
            usbtmc_ = std::make_unique<UsbtmcWorker>(std::get<Usbtmc>(r_).path, ctx.sender());
    }

    void on_input(Ctx &ctx, std::size_t, Value v) override
    {
        std::string cmd;
        if (const StringPtr *s = v.get_if<StringPtr>())
            cmd = *s ? **s : std::string();
        else if (v.get_if<ListPtr>() || v.get_if<Symbol>())
            cmd = to_string(v);
        else {
            ctx.error("expected an SCPI command, got " + std::string(v.type_name()));
            return;
        }
        if (usbtmc_)
            usbtmc_->push(std::move(cmd));
        else
            box_->push(std::move(cmd));
    }

    void on_async(Ctx &ctx, AsyncMsg msg) override
    {
        const Msg *m = payload_cast<Msg>(msg);
        if (!m)
            return;
        switch (m->kind) {
        case Msg::Kind::Answer:
            ctx.clear_error();
            ctx.emit(1, Value::string(m->command));
            ctx.emit(0, parse_answer(m->text));
            break;
        case Msg::Kind::Status:
            ctx.clear_error();
            ctx.set_status(m->text);
            break;
        case Msg::Kind::Error:
            ctx.set_status("disconnected");
            ctx.error(m->text);
            break;
        }
    }

    void on_stop() override { usbtmc_.reset(); }

    bool on_attr(Ctx &, std::string_view name, const Value &) override
    {
        return name == "size" || name == "label";
    }

private:
    Resource r_;
    std::chrono::milliseconds timeout_;
    std::shared_ptr<io::Mailbox<std::string>> box_ = io::Mailbox<std::string>::make();
    std::unique_ptr<UsbtmcWorker> usbtmc_;
};

} // namespace

std::expected<Resource, std::string> parse_resource(std::string_view s)
{
    if (s.starts_with("tcp:")) {
        std::string_view rest = s.substr(4);
        const auto colon = rest.rfind(':');
        if (colon == std::string_view::npos)
            return Tcp{std::string(rest), 5025};
        unsigned port = 0;
        const std::string_view p = rest.substr(colon + 1);
        const auto [end, ec] = std::from_chars(p.data(), p.data() + p.size(), port);
        if (ec != std::errc{} || end != p.data() + p.size() || port > 65535)
            return std::unexpected("bad port in `" + std::string(s) + "`");
        return Tcp{std::string(rest.substr(0, colon)), static_cast<std::uint16_t>(port)};
    }
    if (s.starts_with("usbtmc:"))
        return Usbtmc{std::string(s.substr(7))};
    return std::unexpected("unknown resource `" + std::string(s) +
                           "`: use tcp:host[:port] or usbtmc:/dev/usbtmc0");
}

Value parse_answer(std::string_view s)
{
    s = trim(s);
    if (const auto x = number(s))
        return Value::from(*x);
    if (s.find(',') != std::string_view::npos) {
        std::vector<Value> xs;
        bool all = true;
        std::string_view rest = s;
        while (true) {
            const auto comma = rest.find(',');
            const auto x = number(rest.substr(0, comma));
            if (!x) {
                all = false;
                break;
            }
            xs.push_back(Value::from(*x));
            if (comma == std::string_view::npos)
                break;
            rest.remove_prefix(comma + 1);
        }
        if (all)
            return Value::list(std::move(xs));
    }
    while (!s.empty() && s.front() == '"')
        s.remove_prefix(1);
    while (!s.empty() && s.back() == '"')
        s.remove_suffix(1);
    return Value::string(s);
}

std::string duration_text(std::chrono::milliseconds d)
{
    const auto ms = d.count();
    if (ms % 1000 == 0)
        return std::to_string(ms / 1000) + "s";
    if (ms < 1000)
        return std::to_string(ms) + "ms";
    std::string frac = std::to_string(ms % 1000);
    frac.insert(0, 3 - frac.size(), '0');
    while (frac.back() == '0')
        frac.pop_back();
    return std::to_string(ms / 1000) + "." + frac + "s";
}

void register_nodes(Registry &registry)
{
    NodeDoc doc("scpi", "device",
                "SCPI instrument (PSU, DMM, scope…). Send commands as text (`OUTP ON`, `VOLT 5`); "
                "queries end in `?` and their answer is output (number, list of numbers or text), "
                "with the query on the right outlet. Resource tcp:host[:port] (5025) or "
                "usbtmc:/dev/usbtmc0. @timeout ms.");
    doc.args = "<tcp:host[:port] | usbtmc:/dev/usbtmcN> [@timeout 2000]";
    registry.add(std::move(doc),
                 [](std::span<const Value> args,
                    const Attrs &attrs) -> std::expected<Instance, std::string> {
                     if (args.empty())
                         return std::unexpected("resource expected, e.g. tcp:192.168.1.50");
                     double ms = 2000.0;
                     if (const auto t = attrs.find("timeout"); t != attrs.end())
                         ms = t->second.as_f64().value_or(2000.0);
                     ms = std::max(ms, 1.0);
                     auto r = parse_resource(to_string(args[0]));
                     if (!r)
                         return std::unexpected(r.error());
                     return Instance::make<Scpi>(
                         Ports{}
                             .hot("command", PortType::Any, "SCPI command or query")
                             .outlet("answer", PortType::Any, "")
                             .outlet("query", PortType::String, "the query that was answered"),
                         std::move(*r), std::chrono::milliseconds(static_cast<std::int64_t>(ms)));
                 });
}

} // namespace hy::io_scpi
