// `esp32 <port>`, `esp32s3 <port>`, `blackpill <port>`, `pico2 <port>`: an ESP32, an ESP32-S3, a
// Black Pill (STM32F411, on its own USB) or a Pico 2 (RP2350, on its own USB) on a serial port
// running a firmware generated from the node's hidden
// `code` attribute (a JSON config, hy/esp32/config.hpp). They are one node; the board of the
// config decides the rest. Inlets are the outputs of the board (out, pwm, dac, servo), outlets its
// inputs (in, adc, touch, sensor fields), in config order.
//
// The IO task owns the port and the PlatformIO process: SET frames go out as the patch sends
// values, VALUES/FLOATS come back; HELLO is repeated until the board answers with INFO, whose hash
// must be the config's (otherwise the board runs another firmware and nothing goes through).
// The editor's firmware designer sends `build`, `flash` or `cancel` through on_ui() and shows
// ui_state(): the phase, the progress and the tail of PlatformIO's output.
#include "hy/io_esp32/nodes.hpp"

#include <deque>
#include <format>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSerialPort>
#include <QSerialPortInfo>
#include <QTimer>

#include "hy/core/text.hpp"
#include "hy/esp32/config.hpp"
#include "hy/esp32/firmware.hpp"
#include "hy/esp32/wire.hpp"
#include "hy/io_runtime/qt_task.hpp"

namespace hy::io_esp32 {

namespace {

using esp32::Config;
using Bytes = esp32::wire::Bytes;

struct Command
{
    enum class Kind { Write, Build, Flash, Cancel } kind = Kind::Write;
    Bytes bytes;
    Config config;
};

/// What the IO side sends to the node.
struct Msg
{
    enum class Kind { Frame, Status, Log, Phase, Done } kind = Kind::Frame;
    esp32::wire::Message frame;
    std::string text;
    int progress = -1;
    bool ok = false;
};

/// Commands waiting for the IO thread (as the `serial` node's write queue).
struct Queue
{
    std::mutex m;
    std::deque<Command> pending;
    QPointer<QObject> target;
    std::function<void()> drain;

    void push(Command c)
    {
        std::lock_guard lock(m);
        pending.push_back(std::move(c));
        if (target)
            QMetaObject::invokeMethod(
                target.data(),
                [this] {
                    if (drain)
                        drain();
                },
                Qt::QueuedConnection);
    }
    std::deque<Command> take()
    {
        std::lock_guard lock(m);
        return std::exchange(pending, {});
    }
};

class Esp32Task final : public io::QtTask
{
public:
    Esp32Task(std::string path, std::uint32_t baud, bool native_usb, std::shared_ptr<Queue> q)
        : path_(std::move(path))
        , baud_(baud)
        , native_usb_(native_usb)
        , q_(std::move(q))
    {}

private:
    void on_start() override
    {
        wake_ = std::make_unique<QObject>();
        {
            std::lock_guard lock(q_->m);
            q_->target = wake_.get();
            q_->drain = [this] { drain(); };
        }
        hello_ = std::make_unique<QTimer>();
        QObject::connect(hello_.get(), &QTimer::timeout, [this] { send_hello(); });
        // while the board is ready: a PING every 0.5 s (it keeps the board's failsafe away), and
        // silence for 2 s means the board is gone (hung, cut off) though the port is open
        ping_ = std::make_unique<QTimer>();
        QObject::connect(ping_.get(), &QTimer::timeout, [this] { ping(); });
        ping_->start(500);
        open();
        drain(); // what came before the task was there (a `flash` right after a new config)
    }

    void on_stop() override
    {
        {
            std::lock_guard lock(q_->m);
            q_->target = nullptr;
            q_->drain = nullptr;
        }
        if (proc_) {
            proc_->disconnect();
            proc_->kill();
            proc_->waitForFinished(2000);
            proc_.reset();
        }
        hello_.reset();
        ping_.reset();
        port_.reset();
        wake_.reset();
    }

    void status(std::string text)
    {
        if (text == last_status_)
            return;
        last_status_ = text;
        Msg m;
        m.kind = Msg::Kind::Status;
        m.text = std::move(text);
        send(std::move(m));
    }

    void open()
    {
        if (flashing_ || port_)
            return;
        if (path_.empty()) {
            status("no port");
            return;
        }
        port_ = std::make_unique<QSerialPort>();
        port_->setPortName(QString::fromStdString(path_));
        port_->setBaudRate(static_cast<qint32>(baud_));
        if (!port_->open(QIODevice::ReadWrite)) {
            status("error: " + path_ + ": " + port_->errorString().toStdString());
            port_.reset();
            reconnect_later([this] { open(); });
            return;
        }
        // DTR/RTS low: on a DevKit they drive EN and GPIO0 (the auto-reset circuit). On the chip's
        // own USB (STM32duino's, Arduino-Pico's CDC) DTR high says a terminal is there: the board
        // writes then.
        port_->setDataTerminalReady(native_usb_);
        port_->setRequestToSend(false);
        deframer_ = {};
        QObject::connect(port_.get(), &QSerialPort::readyRead, [this] { read(); });
        QObject::connect(port_.get(), &QSerialPort::errorOccurred,
                         [this](QSerialPort::SerialPortError e) {
                             if (e != QSerialPort::NoError && e != QSerialPort::TimeoutError)
                                 closed(port_->errorString().toStdString());
                         });
        status("open");
        answered_ = false;
        hunt();
        send_hello();
        hello_->start(1000); // until the board answers
    }

    void ping()
    {
        if (!port_ || flashing_ || !answered_ || !pings_)
            return;
        if (heard_.elapsed() > silence_ms) {
            answered_ = false;
            status(std::format("silent: no answer for {} s", silence_ms / 1000));
            hunt();
            send_hello();
            hello_->start(1000); // until it answers again
            return;
        }
        esp32::wire::Message m;
        m.type = esp32::wire::Type::Ping;
        write(esp32::wire::encode(m));
    }

    /// From here on the board is asked HELLO until it answers.
    void hunt()
    {
        hunting_.restart();
        junk_ = 0;
    }

    void send_hello()
    {
        if (answered_) {
            hello_->stop();
            return;
        }
        // bytes come but not one frame: the line is read at another speed than the board's
        // (seen after the board came back on USB). Opening the port again sets the speed again.
        if (port_ && junk_ > 0 && hunting_.elapsed() > junk_ms) {
            hello_->stop();
            status(std::format("closed: {} bytes but no frame at {} baud", junk_, baud_));
            port_->close();
            port_.reset();
            reconnect_later([this] { open(); }, std::chrono::milliseconds(300));
            return;
        }
        esp32::wire::Message m;
        m.type = esp32::wire::Type::Hello;
        write(esp32::wire::encode(m));
    }

    void write(const Bytes &b)
    {
        if (!port_ || flashing_)
            return; // dropped while closed or flashing
        const auto n =
            port_->write(reinterpret_cast<const char *>(b.data()), static_cast<qint64>(b.size()));
        if (n != static_cast<qint64>(b.size()))
            closed("write: " + port_->errorString().toStdString());
    }

    void read()
    {
        if (!port_)
            return;
        const QByteArray data = port_->readAll();
        const auto *p = reinterpret_cast<const std::uint8_t *>(data.constData());
        junk_ += static_cast<std::size_t>(data.size()); // until a frame comes out of them
        for (const Bytes &f : deframer_.push(std::span(p, static_cast<std::size_t>(data.size())))) {
            auto m = esp32::wire::decode(f);
            if (!m)
                continue;
            junk_ = 0;
            heard_.restart();
            if (m->type == esp32::wire::Type::Pong)
                continue;
            if (m->type == esp32::wire::Type::Info) {
                answered_ = true;
                pings_ = m->info.version == esp32::wire::version; // an old firmware has no PONG
                hello_->stop();
                last_status_.clear(); // the node says "ready": a later status is news again
            }
            Msg out;
            out.kind = Msg::Kind::Frame;
            out.frame = std::move(*m);
            if (!send(std::move(out)))
                return;
        }
    }

    void closed(const std::string &why)
    {
        if (!port_)
            return;
        hello_->stop();
        status("closed: " + why);
        port_.release()->deleteLater(); // not inside the port's own signal
        reconnect_later([this] { open(); });
    }

    void drain()
    {
        for (Command &c : q_->take()) {
            switch (c.kind) {
            case Command::Kind::Write:
                write(c.bytes);
                break;
            case Command::Kind::Build:
            case Command::Kind::Flash:
                build(c.config, c.kind == Command::Kind::Flash);
                break;
            case Command::Kind::Cancel:
                if (proc_)
                    proc_->kill();
                break;
            }
        }
    }

    void phase(std::string p)
    {
        Msg m;
        m.kind = Msg::Kind::Phase;
        m.text = std::move(p);
        send(std::move(m));
    }

    void done(bool ok, std::string text)
    {
        Msg m;
        m.kind = Msg::Kind::Done;
        m.ok = ok;
        m.text = std::move(text);
        send(std::move(m));
    }

    void log(std::string line, int progress = -1)
    {
        Msg m;
        m.kind = Msg::Kind::Log;
        m.text = std::move(line);
        m.progress = progress;
        send(std::move(m));
    }

    void build(const Config &config, bool flash)
    {
        if (proc_) {
            log("PlatformIO is still running: wait or cancel");
            return;
        }
        if (const auto p = esp32::problems(config); !p.empty()) {
            done(false, "the firmware has problems: " + p.front());
            return;
        }
        const auto pio = esp32::find_pio();
        if (!pio) {
            done(false, "PlatformIO not found: install it in the engine's Python venv "
                        "(<venv>/bin/pip install platformio), or set HYD_PIO");
            return;
        }
        const auto dir = esp32::write_project(config, esp32::project_dir(config));
        if (!dir) {
            done(false, dir.error());
            return;
        }
        QStringList args{"run", "-d", QString::fromStdString(dir->string())};
        const std::string upload = esp32::upload_of(config);
        if (flash) {
            args << "-t" << "upload";
            // DFU, ST-Link and a Debug Probe find the board themselves; picotool gets the port to
            // reset the board into its boot loader through (1200 baud)
            if (!path_.empty() && (upload.empty() || upload == "picotool"))
                args << "--upload-port" << QString::fromStdString(path_);
            if (upload == "picotool")
                log("picotool: the board is reset into its boot loader through the port; if it is "
                    "not running a firmware with USB, hold BOOTSEL while plugging it in");
            else if (upload == "cmsis-dap")
                log("Debug Probe: on the SWD header at the board's end (SWCLK, GND, SWDIO)");
            else if (upload == "dfu")
                log("DFU: the board must be in its boot loader: hold BOOT0, press and release "
                    "NRST, release BOOT0 (then it is 0483:df11 on USB, not the serial port)");
            else if (upload == "stlink")
                log("ST-Link: on the SWD pins at the board's end (3V3, DIO, CLK, GND)");
        }
        log("$ " + pio->string() + " " + args.join(' ').toStdString());
        phase("building");
        flash_ = flash;
        proc_ = std::make_unique<QProcess>();
        proc_->setProcessChannelMode(QProcess::MergedChannels);
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("PLATFORMIO_NO_ANSI", "true");
        env.insert("PYTHONUNBUFFERED", "1");
        env.insert("TERM", "dumb");
        proc_->setProcessEnvironment(env);
        QObject::connect(proc_.get(), &QProcess::readyRead, [this] { output(); });
        QObject::connect(proc_.get(), &QProcess::finished,
                         [this](int code, QProcess::ExitStatus st) { finished(code, st); });
        QObject::connect(proc_.get(), &QProcess::errorOccurred, [this](QProcess::ProcessError e) {
            if (e == QProcess::FailedToStart)
                finished(-1, QProcess::CrashExit);
        });
        proc_->start(QString::fromStdString(pio->string()), args);
    }

    void output()
    {
        if (!proc_)
            return;
        pending_ += proc_->readAll();
        static const QRegularExpression percent(QStringLiteral(R"(\((\d+) ?%\))"));
        for (;;) {
            const qsizetype nl = pending_.indexOf('\n'), cr = pending_.indexOf('\r');
            qsizetype at = nl < 0 ? cr : cr < 0 ? nl : std::min(nl, cr);
            if (at < 0)
                break;
            const QString line = QString::fromUtf8(pending_.left(at)).trimmed();
            pending_.remove(0, at + 1);
            if (line.isEmpty())
                continue;
            if (flash_ && !uploading_ &&
                (line.startsWith("Uploading") || line.startsWith("Configuring upload") ||
                 line.startsWith("Auto-detected"))) {
                // the port goes to esptool now: the board resets into its boot loader
                uploading_ = true;
                release_port();
                phase("flashing");
            }
            int progress = -1;
            static const QRegularExpression dfu(QStringLiteral(R"(^Download\s.*?(\d+)%)"));
            if (const auto m = percent.match(line); m.hasMatch() && line.contains("Writing at"))
                progress = m.captured(1).toInt();
            else if (const auto d = dfu.match(line); d.hasMatch()) // dfu-util
                progress = d.captured(1).toInt();
            log(line.toStdString(), progress);
        }
    }

    void release_port()
    {
        flashing_ = true;
        hello_->stop();
        if (port_) {
            port_->close();
            port_.reset();
            status("flashing");
        }
    }

    void finished(int code, QProcess::ExitStatus st)
    {
        if (!proc_)
            return;
        output();
        if (!pending_.isEmpty())
            log(QString::fromUtf8(pending_).trimmed().toStdString());
        pending_.clear();
        proc_.release()->deleteLater();
        const bool ok = code == 0 && st == QProcess::NormalExit;
        const bool flashed = uploading_;
        const bool released = flashing_;
        flashing_ = false;
        uploading_ = false;
        done(ok, ok         ? (flashed ? "flashed" : "built")
                 : code < 0 ? "PlatformIO did not start or was stopped"
                            : std::format("PlatformIO failed (exit code {})", code));
        if (released) // the board boots the (new) firmware: give it a moment
            reconnect_later([this] { open(); }, std::chrono::milliseconds(800));
    }

    std::string path_;
    std::uint32_t baud_;
    bool native_usb_;
    std::shared_ptr<Queue> q_;
    std::unique_ptr<QObject> wake_;
    std::unique_ptr<QSerialPort> port_;
    std::unique_ptr<QTimer> hello_;
    std::unique_ptr<QTimer> ping_;
    QElapsedTimer heard_; // since the last frame from the board
    static constexpr qint64 silence_ms = 2000;
    QElapsedTimer hunting_; // since HELLO began to be sent (the port opened, the board fell silent)
    std::size_t junk_ = 0;  // bytes read since the last frame
    static constexpr qint64 junk_ms = 3000;
    bool pings_ = false;
    std::unique_ptr<QProcess> proc_;
    QByteArray pending_;
    esp32::wire::Deframer deframer_;
    std::string last_status_;
    bool answered_ = false;
    bool flash_ = false, uploading_ = false, flashing_ = false;
};

enum class BoardState { Absent, Open, Ready, Other };

std::string wire_reset_symbol(std::uint8_t reason);

class Esp32 final : public Node
{
public:
    Esp32(std::string type, std::string port, Config cfg, std::vector<std::string> problems)
        : type_(std::move(type))
        , port_(std::move(port))
        , cfg_(std::move(cfg))
        , problems_(std::move(problems))
        , channels_(esp32::channels(cfg_))
        , hash_(esp32::config_hash(cfg_))
    {
        for (std::size_t i = 0; i < channels_.size(); ++i) {
            if (channels_[i].output)
                inlets_.push_back(i);
            outlet_of_.push_back(channels_[i].output ? -1 : outlets_++);
        }
        last_.resize(channels_.size());
        link_outlet_ = static_cast<std::size_t>(outlets_);
    }

    void on_start(Ctx &ctx) override
    {
        if (!problems_.empty())
            ctx.error(problems_.front());
        if (const auto pio = esp32::find_pio())
            pio_ = pio->string();
        q_ = std::make_shared<Queue>();
        const esp32::Board *b = esp32::board(cfg_.board);
        ctx.spawn(std::make_unique<Esp32Task>(port_, cfg_.baud,
                                              b && b->family != esp32::Family::Esp32, q_));
    }

    void on_input(Ctx &ctx, std::size_t inlet, Value v) override
    {
        if (inlet >= inlets_.size())
            return;
        const esp32::Channel &ch = channels_[inlets_[inlet]];
        auto x = v.as_f64();
        const bool event = ch.stepper == esp32::StepperPort::Zero ||
                           ch.bridge == esp32::BridgePort::Tare || ch.command >= 0;
        if (event)
            x = 1; // a bang, whatever it carries
        if (!x) {
            ctx.error(std::format("{}: a number expected", ch.name));
            return;
        }
        const std::uint32_t raw = esp32::to_wire(cfg_, ch, *x);
        if (!event) // an event is not a state to send again
            last_[ch.id] = raw;
        if (board_ == BoardState::Ready)
            push({{ch.id, raw}});
    }

    void on_async(Ctx &ctx, AsyncMsg msg) override
    {
        const Msg *m = payload_cast<Msg>(msg);
        if (!m)
            return;
        switch (m->kind) {
        case Msg::Kind::Frame:
            frame(ctx, m->frame);
            return;
        case Msg::Kind::Status:
            if (m->text.starts_with("error") || m->text.starts_with("closed") ||
                m->text.starts_with("silent") || m->text == "flashing" || m->text == "no port")
                board_ = BoardState::Absent;
            else if (m->text == "open")
                board_ = BoardState::Open;
            show(ctx, m->text);
            set_link(ctx);
            return;
        case Msg::Kind::Log:
            log_.push_back(m->text);
            while (log_.size() > 300)
                log_.pop_front();
            if (m->progress >= 0)
                progress_ = m->progress;
            ctx.ui_changed();
            return;
        case Msg::Kind::Phase:
            phase_ = m->text;
            progress_ = -1;
            ctx.ui_changed();
            return;
        case Msg::Kind::Done:
            phase_ = m->ok ? "done" : "failed";
            if (m->ok && m->text == "flashed")
                progress_ = 100;
            log_.push_back((m->ok ? "✓ " : "✗ ") + m->text);
            ctx.post(type_ + ": " + m->text);
            ctx.ui_changed();
            return;
        }
    }

    void on_ui(Ctx &ctx, Value v) override
    {
        const Symbol *s = v.get_if<Symbol>();
        if (!s || !q_)
            return;
        Command c;
        if (s->view() == "build")
            c.kind = Command::Kind::Build;
        else if (s->view() == "flash")
            c.kind = Command::Kind::Flash;
        else if (s->view() == "cancel")
            c.kind = Command::Kind::Cancel;
        else
            return;
        if (c.kind != Command::Kind::Cancel) {
            log_.clear();
            progress_ = -1;
            phase_ = "building";
        }
        c.config = cfg_;
        q_->push(std::move(c));
        ctx.ui_changed();
    }

    std::optional<Value> ui_state() override
    {
        std::string log;
        for (const std::string &l : log_)
            log += l + "\n";
        const char *board = board_ == BoardState::Ready   ? "ready"
                            : board_ == BoardState::Other ? "other"
                            : board_ == BoardState::Open  ? "open"
                                                          : "absent";
        std::map<Symbol, Value> d{
            {Symbol::intern("phase"), Value::symbol(phase_)},
            {Symbol::intern("progress"), Value::from(static_cast<std::int64_t>(progress_))},
            {Symbol::intern("log"), Value::string(log)},
            {Symbol::intern("board"), Value::symbol(board)},
            {Symbol::intern("status"), Value::string(status_)},
            {Symbol::intern("hash"), Value::string(std::format("{:08x}", hash_))},
            {Symbol::intern("pio"), Value::string(pio_)},
        };
        return Value::dict(std::move(d));
    }

    bool on_attr(Ctx &, std::string_view name, const Value &) override
    {
        return name == "size" || name == "label";
    }

private:
    void push(std::vector<esp32::wire::Sample> samples)
    {
        esp32::wire::Message m;
        m.type = esp32::wire::Type::Set;
        m.values = std::move(samples);
        Command c;
        c.kind = Command::Kind::Write;
        c.bytes = esp32::wire::encode(m);
        q_->push(std::move(c));
    }

    void show(Ctx &ctx, std::string text)
    {
        status_ = text;
        if (board_ == BoardState::Other)
            ctx.error("the board runs another firmware: flash it (middle click on the node)");
        else if (text.starts_with("error") || text.starts_with("closed") ||
                 text.starts_with("silent"))
            ctx.error(text);
        else if (problems_.empty())
            ctx.clear_error();
        ctx.set_status(text);
        ctx.ui_changed();
    }

    void frame(Ctx &ctx, const esp32::wire::Message &m)
    {
        using esp32::wire::Type;
        switch (m.type) {
        case Type::Info: {
            const bool same = m.info.version == esp32::wire::version && m.info.hash == hash_;
            board_ = same ? BoardState::Ready : BoardState::Other;
            // a new boot (not the board heard again after a silence or a reconnection): its
            // steppers count from 0 now, so their old targets are not sent again
            const bool rebooted = same && boot_ != 0 && m.info.boot != boot_;
            if (same)
                boot_ = m.info.boot;
            if (rebooted) {
                const std::string why(esp32::wire::reset_name(m.info.reset));
                ctx.post(type_ + ": the board restarted (" + why +
                         "): stepper positions start from 0");
                for (std::size_t i = 0; i < channels_.size(); ++i)
                    if (channels_[i].stepper == esp32::StepperPort::Target)
                        last_[i].reset();
            }
            show(ctx, same ? "ready"
                           : std::format("another firmware ({:08x}, this one {:08x})", m.info.hash,
                                         hash_));
            set_link(ctx);
            if (rebooted)
                ctx.emit(link_outlet_ + 1, Value::symbol(wire_reset_symbol(m.info.reset)));
            if (same) { // the board starts from what the patch sent while it was away
                std::vector<esp32::wire::Sample> all;
                for (const std::size_t i : inlets_)
                    if (last_[i])
                        all.push_back({channels_[i].id, *last_[i]});
                if (!all.empty())
                    push(std::move(all));
            }
            return;
        }
        case Type::Values:
            if (board_ != BoardState::Ready)
                return;
            for (const esp32::wire::Sample &s : m.values) {
                if (s.ch >= channels_.size() || outlet_of_[s.ch] < 0)
                    continue;
                const esp32::Channel &ch = channels_[s.ch];
                const double v = esp32::from_wire(cfg_, ch, s.raw);
                const bool whole =
                    ch.stepper != esp32::StepperPort::None || ch.mode == esp32::Mode::In ||
                    ch.mode == esp32::Mode::Touch ||
                    (ch.mode == esp32::Mode::Adc &&
                     cfg_.pins[static_cast<std::size_t>(ch.pin)].units == esp32::Units::Raw);
                ctx.emit(static_cast<std::size_t>(outlet_of_[s.ch]),
                         whole ? Value::from(static_cast<std::int64_t>(v)) : Value::from(v));
            }
            return;
        case Type::Floats:
            if (board_ != BoardState::Ready)
                return;
            for (const esp32::wire::FSample &s : m.floats)
                if (s.ch < channels_.size() && outlet_of_[s.ch] >= 0)
                    ctx.emit(static_cast<std::size_t>(outlet_of_[s.ch]),
                             esp32::is_flag(cfg_, channels_[s.ch])
                                 ? Value::from(static_cast<std::int64_t>(s.value != 0))
                                 : Value::from(static_cast<double>(s.value)));
            return;
        case Type::Text:
            ctx.post(type_ + ": " + m.text);
            return;
        default:
            return;
        }
    }

    /// The `link` outlet: 1 while the board answers, 0 when it does not; on change.
    void set_link(Ctx &ctx)
    {
        const bool up = board_ == BoardState::Ready;
        if (link_ && *link_ == up)
            return;
        link_ = up;
        ctx.emit(link_outlet_, Value::from(static_cast<std::int64_t>(up)));
    }

    std::string type_; // "esp32", "blackpill"
    std::string port_;
    Config cfg_;
    std::vector<std::string> problems_;
    std::vector<esp32::Channel> channels_;
    std::uint32_t hash_;
    std::vector<std::size_t> inlets_; // inlet -> channel index
    std::vector<int> outlet_of_;      // channel index -> outlet, -1 for an output
    int outlets_ = 0;
    std::vector<std::optional<std::uint32_t>> last_; // what the patch last sent, per channel
    std::size_t link_outlet_ = 0;                    // then `reset`
    std::optional<bool> link_;
    std::uint32_t boot_ = 0; // the board's boot id when it was last ready (0: not yet)
    std::shared_ptr<Queue> q_;
    BoardState board_ = BoardState::Absent;
    std::string status_;
    std::string phase_ = "idle";
    std::string pio_; // where PlatformIO is ("": not found)
    int progress_ = -1;
    std::deque<std::string> log_;
};

std::string text_of(const Value &v)
{
    if (const StringPtr *s = v.get_if<StringPtr>())
        return *s ? **s : std::string();
    return to_string(v);
}

std::string wire_reset_symbol(std::uint8_t reason)
{
    std::string s(esp32::wire::reset_name(reason));
    std::ranges::replace(s, ' ', '_');
    return s;
}

PortType port_type(const esp32::Channel &ch, const Config &c)
{
    if (esp32::is_flag(c, ch))
        return PortType::Int;
    using esp32::Mode;
    using SP = esp32::StepperPort;
    if (ch.bridge != esp32::BridgePort::None)
        return ch.bridge == esp32::BridgePort::Tare ? PortType::Any : PortType::Float;
    if (ch.command >= 0)
        return PortType::Any;
    switch (ch.stepper) {
    case SP::None:
        break;
    case SP::Speed:
        return PortType::Number;
    case SP::Zero:
        return PortType::Any;
    default:
        return PortType::Int;
    }
    switch (ch.mode) {
    case Mode::In:
    case Mode::Out:
    case Mode::Touch:
        return PortType::Int;
    case Mode::Adc:
        return c.pins[static_cast<std::size_t>(ch.pin)].units == esp32::Units::Raw
                   ? PortType::Int
                   : PortType::Float;
    default:
        return ch.output ? PortType::Number : PortType::Float;
    }
}

std::string port_doc(const esp32::Channel &ch, const Config &c)
{
    using esp32::Mode;
    const esp32::Board *bd = esp32::board(c.board);
    const auto pn = [bd](int g) { return bd ? bd->pin_name(g) : std::format("GPIO {}", g); };
    if (ch.stepper != esp32::StepperPort::None) {
        const auto &b = c.buses[static_cast<std::size_t>(ch.bus)];
        switch (ch.stepper) {
        case esp32::StepperPort::Target:
            return std::format("stepper (STEP {}, DIR {}): the position to go to, steps",
                               pn(b.step), pn(b.dir));
        case esp32::StepperPort::Speed:
            return std::format("stepper: top speed, steps/s (at boot {})", b.max_speed);
        case esp32::StepperPort::Enable:
            return std::format("stepper: the driver on 1 / off 0 (EN {})", pn(b.en));
        case esp32::StepperPort::Zero:
            return "stepper: anything: the position here becomes 0";
        case esp32::StepperPort::Position:
            return std::format("stepper: where it is, steps ({} Hz while moving)", b.rate_hz);
        case esp32::StepperPort::Home:
            return std::format("stepper: the home switch ({}), 1 closed; going down onto it "
                               "stops there and makes the position 0",
                               pn(b.home));
        case esp32::StepperPort::None:
            break;
        }
        return {};
    }
    if (ch.bridge != esp32::BridgePort::None) {
        const auto &b = c.buses[static_cast<std::size_t>(ch.bus)];
        if (ch.bridge == esp32::BridgePort::Tare)
            return "bridge ADC: anything: the next reading becomes 0";
        const esp32::BridgeChip *chip = esp32::bridge_chip(b.chip);
        return std::format(
            "{} (DOUT {}, SCK {}): {}, (count − {}) × {}{}, {} Hz, each the mean of the readings "
            "since the last",
            chip ? chip->title : b.chip, pn(b.dout), pn(b.sck),
            chip ? chip->inputs[static_cast<std::size_t>(std::clamp(b.pulses - 25, 0, 2))]
                 : std::string_view("?"),
            b.offset, b.scale, b.unit.empty() ? "" : " " + b.unit, b.rate_hz);
    }
    if (ch.pin < 0 && c.buses[static_cast<std::size_t>(ch.bus)].kind == "uart") {
        const auto &b = c.buses[static_cast<std::size_t>(ch.bus)];
        const auto &d = b.devices[static_cast<std::size_t>(ch.device)];
        const esp32::UartSensorType *t = esp32::uart_sensor_type(d.type);
        if (!t)
            return {};
        if (ch.command >= 0)
            return std::format("{}: anything: {}", t->title,
                               t->command_docs[static_cast<std::size_t>(ch.command)]);
        const std::string_view doc = t->field_docs[static_cast<std::size_t>(ch.field)];
        return std::format("{} (TX {}, RX {}), {}, {} Hz{}{}", t->title, pn(b.tx), pn(b.rx),
                           t->units[static_cast<std::size_t>(ch.field)], d.rate_hz,
                           doc.empty() ? "" : ": ", doc);
    }
    if (ch.pin < 0) {
        const auto &d =
            c.buses[static_cast<std::size_t>(ch.bus)].devices[static_cast<std::size_t>(ch.device)];
        const esp32::SensorType *t = esp32::sensor_type(d.type);
        return t ? std::format("{}, {}", t->title, t->units[static_cast<std::size_t>(ch.field)])
                 : std::string();
    }
    const auto &p = c.pins[static_cast<std::size_t>(ch.pin)];
    switch (ch.mode) {
    case Mode::In:
        return std::format("{}: 0/1 on change", pn(p.gpio));
    case Mode::Out:
        return std::format("{}: 0/1", pn(p.gpio));
    case Mode::Adc:
        return std::format("{}: {} at {} Hz", pn(p.gpio),
                           p.units == esp32::Units::Volts ? "volts"
                           : p.units == esp32::Units::Raw ? "0..4095"
                                                          : "0..1",
                           p.rate_hz);
    case Mode::Pwm:
        return std::format("{}: duty 0..1 ({} Hz, {} bits)", pn(p.gpio), p.pwm_freq, p.pwm_bits);
    case Mode::Dac:
        return std::format("{}: 0..1 (0..3.3 V)", pn(p.gpio));
    case Mode::Touch:
        return std::format("{}: touch reading at {} Hz ({}: touched)", pn(p.gpio), p.rate_hz,
                           bd && bd->touch_rises ? "higher" : "lower");
    case Mode::Servo:
        return std::format("{}: angle 0..180", pn(p.gpio));
    case Mode::Off:
        break;
    }
    return {};
}

} // namespace

void register_nodes(Registry &registry)
{
    const auto ports = [] {
        std::vector<Choice> out;
        for (const QSerialPortInfo &p : QSerialPortInfo::availablePorts()) {
            std::string label = p.systemLocation().toStdString();
            const QString what = !p.description().isEmpty() ? p.description() : p.manufacturer();
            if (!what.isEmpty())
                label += " — " + what.toStdString();
            out.push_back({p.systemLocation().toStdString(), std::move(label)});
        }
        return out;
    };
    for (const esp32::Board &board : esp32::boards()) {
        const std::string type(board.node);
        registry.add_choices(type, "0", ports);
        NodeDoc doc(type, "device", std::string(board.doc));
        doc.args = "[port]";
        registry.add(
            std::move(doc),
            [type, id = std::string(board.id)](std::span<const Value> args, const Attrs &attrs)
                -> std::expected<Instance, std::string> {
                std::string port = args.empty() ? std::string() : text_of(args[0]);
                Config cfg = esp32::default_config(id);
                if (const auto it = attrs.find("code"); it != attrs.end()) {
                    auto parsed = esp32::parse_config(text_of(it->second));
                    if (parsed)
                        cfg = std::move(*parsed);
                    else
                        return std::unexpected(parsed.error());
                }
                std::vector<std::string> problems = esp32::problems(cfg);
                if (const esp32::Board *b = esp32::board(cfg.board); b && b->node != type)
                    problems.insert(
                        problems.begin(),
                        std::format("the firmware is for the {} (a `{}` node)", b->title, b->node));
                Ports p;
                const auto chans = esp32::channels(cfg);
                for (const esp32::Channel &ch : chans)
                    if (ch.output)
                        p = std::move(p).hot(ch.name, port_type(ch, cfg), port_doc(ch, cfg));
                for (const esp32::Channel &ch : chans)
                    if (!ch.output)
                        p = std::move(p).outlet(ch.name, port_type(ch, cfg), port_doc(ch, cfg));
                p = std::move(p)
                        .outlet("link", PortType::Int,
                                "1 while the board answers, 0 when it does not (on change)")
                        .outlet("reset", PortType::Symbol,
                                "the board restarted: why (power_on, reset_pin, crash, "
                                "watchdog, brownout…); stepper targets are not sent again");
                return Instance::make<Esp32>(std::move(p), type, std::move(port), std::move(cfg),
                                             std::move(problems))
                    .with_ui();
            });
    }
}

} // namespace hy::io_esp32
