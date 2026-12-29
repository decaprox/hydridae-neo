// `serial` and `serial.ports` (07 §4). The port lives on the IO thread (QSerialPort in a QtTask);
// writes reach it through a small queue, frames and status come back through the NodeSender.
// Behaviour and texts follow rust:crates/hy-io-serial/src/lib.rs.
#include "hy/io_serial/nodes.hpp"

#include <algorithm>
#include <deque>
#include <expected>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

#include <QObject>
#include <QPointer>
#include <QSerialPort>
#include <QSerialPortInfo>

#include "hy/core/text.hpp"
#include "hy/engine/devices.hpp"
#include "hy/io_runtime/qt_task.hpp"
#include "hy/io_serial/framing.hpp"

namespace hy::io_serial {

namespace {

struct Settings
{
    std::string path;
    std::uint32_t baud = 115200;
    Framing framing = Framing::Line;
};

/// What the IO side sends to the node.
struct Msg
{
    enum class Kind { Frame, Status } kind = Kind::Frame;
    Bytes frame;
    std::string status;
};

/// Bytes waiting to be written. The node pushes on the scheduler thread; the task drains it on
/// the IO thread, woken through `target` (a QObject of the task; null while there is none).
struct WriteQueue
{
    std::mutex m;
    std::deque<Bytes> pending;
    QPointer<QObject> target;
    std::function<void()> drain; // set by the task, runs on the IO thread

    void push(Bytes b)
    {
        std::lock_guard lock(m);
        pending.push_back(std::move(b));
        if (target)
            QMetaObject::invokeMethod(
                target.data(),
                [this] {
                    if (drain)
                        drain();
                },
                Qt::QueuedConnection);
    }
    std::deque<Bytes> take()
    {
        std::lock_guard lock(m);
        return std::exchange(pending, {});
    }
};

class SerialTask final : public io::QtTask
{
public:
    SerialTask(Settings s, std::shared_ptr<WriteQueue> q)
        : s_(std::move(s))
        , q_(std::move(q))
    {}

private:
    void on_start() override
    {
        wake_ = std::make_unique<QObject>();
        {
            std::lock_guard lock(q_->m);
            q_->target = wake_.get();
            q_->drain = [this] { write_pending(); };
        }
        open();
    }

    void on_stop() override
    {
        {
            std::lock_guard lock(q_->m);
            q_->target = nullptr;
            q_->drain = nullptr;
        }
        port_.reset();
        wake_.reset();
    }

    void status(std::string text)
    {
        if (text == last_status_)
            return;
        last_status_ = text;
        send(Msg{Msg::Kind::Status, {}, std::move(text)});
    }

    void open()
    {
        port_ = std::make_unique<QSerialPort>();
        port_->setPortName(QString::fromStdString(s_.path));
        port_->setBaudRate(static_cast<qint32>(s_.baud));
        if (!port_->open(QIODevice::ReadWrite)) {
            status("error: " + s_.path + ": " + port_->errorString().toStdString());
            port_.reset();
            reconnect_later([this] { open(); });
            return;
        }
        deframer_ = Deframer(s_.framing);
        QObject::connect(port_.get(), &QSerialPort::readyRead, [this] { read(); });
        QObject::connect(port_.get(), &QSerialPort::errorOccurred,
                         [this](QSerialPort::SerialPortError e) {
                             if (e != QSerialPort::NoError && e != QSerialPort::TimeoutError)
                                 closed(port_->errorString().toStdString());
                         });
        status("open");
        write_pending();
    }

    void read()
    {
        if (!port_)
            return;
        const QByteArray data = port_->readAll();
        const auto *p = reinterpret_cast<const std::uint8_t *>(data.constData());
        for (Bytes &f : deframer_.push(std::span(p, static_cast<std::size_t>(data.size()))))
            if (!send(Msg{Msg::Kind::Frame, std::move(f), {}}))
                return;
    }

    void write_pending()
    {
        std::deque<Bytes> pending = q_->take();
        if (!port_)
            return; // dropped while closed, as in Rust (the channel is drained on reopen there too)
        for (const Bytes &b : pending) {
            const auto n = port_->write(reinterpret_cast<const char *>(b.data()),
                                        static_cast<qint64>(b.size()));
            if (n != static_cast<qint64>(b.size())) {
                closed("write: " + port_->errorString().toStdString());
                return;
            }
        }
    }

    void closed(const std::string &why)
    {
        if (!port_)
            return;
        status("closed: " + why);
        // not inside the port's own signal: delete it later
        port_.release()->deleteLater();
        reconnect_later([this] { open(); });
    }

    Settings s_;
    std::shared_ptr<WriteQueue> q_;
    std::unique_ptr<QObject> wake_;
    std::unique_ptr<QSerialPort> port_;
    Deframer deframer_{Framing::Line};
    std::string last_status_;
};

class Serial final : public Node
{
public:
    Serial(Settings s, Bytes eol)
        : s_(std::move(s))
        , eol_(std::move(eol))
    {}

    void on_start(Ctx &ctx) override
    {
        q_ = std::make_shared<WriteQueue>();
        ctx.spawn(std::make_unique<SerialTask>(s_, q_));
    }

    void on_input(Ctx &ctx, std::size_t, Value v) override
    {
        auto b = bytes_of(v);
        if (!b) {
            ctx.error(b.error());
            return;
        }
        if (q_)
            q_->push(std::move(*b));
    }

    void on_async(Ctx &ctx, AsyncMsg msg) override
    {
        const Msg *m = payload_cast<Msg>(msg);
        if (!m)
            return;
        if (m->kind == Msg::Kind::Frame) {
            if (s_.framing == Framing::Line)
                ctx.emit(0, Value::string(
                                QString::fromUtf8(reinterpret_cast<const char *>(m->frame.data()),
                                                  static_cast<qsizetype>(m->frame.size()))
                                    .toStdString()));
            else
                ctx.emit(0, Value::bytes(m->frame));
            return;
        }
        const std::string &s = m->status;
        if (s.starts_with("error") || s.starts_with("closed"))
            ctx.error(s);
        else
            ctx.clear_error();
        ctx.set_status(s);
        ctx.emit(1, Value::symbol(s.substr(0, s.find(':'))));
    }

    bool on_attr(Ctx &, std::string_view name, const Value &) override
    {
        return name == "size" || name == "label";
    }

private:
    std::expected<Bytes, std::string> bytes_of(const Value &v) const
    {
        Bytes payload;
        if (const StringPtr *s = v.get_if<StringPtr>()) {
            if (*s)
                payload.assign((*s)->begin(), (*s)->end());
        } else if (const Symbol *sym = v.get_if<Symbol>()) {
            payload.assign(sym->view().begin(), sym->view().end());
        } else if (const BytesPtr *b = v.get_if<BytesPtr>()) {
            if (*b)
                payload = **b;
        } else if (const ListPtr *l = v.get_if<ListPtr>();
                   l && *l && std::ranges::all_of(**l, [](const Value &x) {
                       return x.as_i64().has_value();
                   })) {
            for (const Value &x : **l) {
                const auto i = *x.as_i64();
                if (i < 0 || i > 255)
                    return std::unexpected("byte out of range: " + to_string(x));
                payload.push_back(static_cast<std::uint8_t>(i));
            }
        } else if (v.is_number() || v.get_if<ListPtr>()) {
            const std::string t = to_string(v);
            payload.assign(t.begin(), t.end());
        } else {
            return std::unexpected("cannot write " + std::string(v.type_name()));
        }
        switch (s_.framing) {
        case Framing::Line:
            payload.insert(payload.end(), eol_.begin(), eol_.end());
            return payload;
        case Framing::Slip:
            return slip_encode(payload);
        case Framing::Cobs:
            return cobs_encode(payload);
        case Framing::Raw:
            return payload;
        }
        return payload;
    }

    Settings s_;
    Bytes eol_;
    std::shared_ptr<WriteQueue> q_;
};

class SerialPorts final : public Node
{
public:
    void on_input(Ctx &ctx, std::size_t, Value) override
    {
        std::vector<Value> ports;
        for (const QSerialPortInfo &p : QSerialPortInfo::availablePorts())
            ports.push_back(Value::string(p.systemLocation().toStdString()));
        ctx.emit(0, Value::list(std::move(ports)));
    }
};

std::string text_of(const Value &v)
{
    if (const StringPtr *s = v.get_if<StringPtr>())
        return *s ? **s : std::string();
    return to_string(v);
}

std::string replace_all(std::string s, std::string_view from, std::string_view to)
{
    for (std::size_t at = s.find(from); at != std::string::npos; at = s.find(from, at + to.size()))
        s.replace(at, from.size(), to);
    return s;
}

} // namespace

void register_nodes(Registry &registry)
{
    // the ports present now, with what they are, for the inspector (X-30)
    registry.add_choices("serial", "0", [] {
        std::vector<Choice> out;
        for (const QSerialPortInfo &p : QSerialPortInfo::availablePorts()) {
            std::string label = p.systemLocation().toStdString();
            const QString what = !p.description().isEmpty() ? p.description() : p.manufacturer();
            if (!what.isEmpty())
                label += " — " + what.toStdString();
            out.push_back({p.systemLocation().toStdString(), std::move(label)});
        }
        return out;
    });
    registry.add_choices("serial", "1", [] {
        std::vector<Choice> out;
        for (const char *b : {"9600", "19200", "38400", "57600", "115200", "230400", "460800",
                              "921600", "1000000", "2000000"})
            out.push_back({b, {}});
        return out;
    });
    NodeDoc serial("serial", "device",
                   "Serial port. Input: text (a line, @eol appended), bytes, or a list of byte "
                   "values. Output: lines as strings (@framing line, default) or frames as bytes "
                   "(slip, cobs, raw); status open/closed/error. Reopens automatically.");
    serial.args = R"(<path> [baud=115200] [@framing line|slip|cobs|raw] [@eol "\r\n"])";
    registry.add(std::move(serial),
                 [](std::span<const Value> args,
                    const Attrs &attrs) -> std::expected<Instance, std::string> {
                     if (args.empty())
                         return std::unexpected("port path expected, e.g. /dev/ttyUSB0");
                     Settings s;
                     s.path = text_of(args[0]);
                     std::int64_t baud = 115200;
                     if (args.size() > 1 && args[1].is_number())
                         baud = args[1].to_i64_lossy();
                     if (baud < 0 || baud > std::int64_t{UINT32_MAX})
                         return std::unexpected("bad baud rate");
                     s.baud = static_cast<std::uint32_t>(baud);
                     const auto fa = attrs.find("framing");
                     const std::string framing = fa == attrs.end() ? "line" : to_string(fa->second);
                     const auto f = parse_framing(framing);
                     if (!f)
                         return std::unexpected("unknown framing `" + framing + "`");
                     s.framing = *f;
                     Bytes eol{'\n'};
                     if (const auto ea = attrs.find("eol"); ea != attrs.end()) {
                         std::string e;
                         if (const StringPtr *str = ea->second.get_if<StringPtr>())
                             e = *str ? **str : std::string();
                         else
                             e = replace_all(replace_all(to_string(ea->second), "\\r", "\r"), "\\n",
                                             "\n");
                         eol.assign(e.begin(), e.end());
                     }
                     Ports p = Ports{}
                                   .hot("write", PortType::Any, "text, bytes or byte list")
                                   .outlet("read", PortType::Any, "line (string) or frame (bytes)")
                                   .outlet("status", PortType::Symbol, "open, closed, error");
                     return Instance::make<Serial>(std::move(p), std::move(s), std::move(eol));
                 });
    registry.add(NodeDoc("serial.ports", "device", "Lists serial ports on any input."),
                 [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
                     return Instance::make<SerialPorts>(
                         Ports{}
                             .hot("bang", PortType::Any, "list the ports")
                             .outlet("ports", PortType::List, "list of serial ports"));
                 });
}

} // namespace hy::io_serial
