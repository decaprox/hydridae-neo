// `ow18b` and `ble.scan` on Qt Bluetooth (QBluetoothDeviceDiscoveryAgent, QLowEnergyController) in
// QtTasks on the IO thread. Texts and statuses follow rust:crates/hy-io-ble/src/lib.rs. Not tried
// on a real meter here: the tests check the decoder and that the nodes come up without one.
#include "hy/io_ble/nodes.hpp"

#include <map>

#include <QBluetoothDeviceDiscoveryAgent>
#include <QBluetoothLocalDevice>
#include <QLowEnergyController>
#include <QLowEnergyService>

#include "hy/io_ble/owon.hpp"
#include "hy/io_runtime/qt_task.hpp"

namespace hy::io_ble {

namespace {

const QBluetoothUuid owon_char(QStringLiteral("0000fff4-0000-1000-8000-00805f9b34fb"));
constexpr std::chrono::milliseconds scan_time{15000};
constexpr std::chrono::milliseconds retry{3000};

struct Msg
{
    enum class Kind { Status, Reading, Devices } kind = Kind::Status;
    std::string status;
    Reading reading;
    std::vector<Value> devices;
};

struct Target
{
    std::optional<std::string> address;
    std::string name = "BDM";

    bool matches(const QBluetoothDeviceInfo &d) const
    {
        if (address)
            return QString::fromStdString(*address).compare(d.address().toString(),
                                                            Qt::CaseInsensitive) == 0;
        return d.name().startsWith(QString::fromStdString(name));
    }
};

/// One meter: scan, connect, subscribe to fff4; reconnects after 3 s.
class MeterTask final : public io::QtTask
{
public:
    explicit MeterTask(Target t)
        : t_(std::move(t))
    {}

private:
    void on_start() override { session(); }
    void on_stop() override { drop(); }

    void status(std::string s) { send(Msg{Msg::Kind::Status, std::move(s), {}, {}}); }

    void drop()
    {
        if (service_) {
            service_->disconnect();
            service_.release()->deleteLater();
        }
        if (controller_) {
            controller_->disconnect();
            controller_->disconnectFromDevice();
            controller_.release()->deleteLater();
        }
        if (agent_) {
            agent_->disconnect();
            agent_->stop();
            agent_.release()->deleteLater();
        }
    }

    void fail(const std::string &e)
    {
        drop();
        status("error: " + e);
        status("disconnected");
        reconnect_later([this] { session(); }, retry);
    }

    void session()
    {
        if (QBluetoothLocalDevice::allDevices().isEmpty()) {
            fail("no bluetooth adapter");
            return;
        }
        status("scanning");
        agent_ = std::make_unique<QBluetoothDeviceDiscoveryAgent>();
        agent_->setLowEnergyDiscoveryTimeout(static_cast<int>(scan_time.count()));
        QObject::connect(agent_.get(), &QBluetoothDeviceDiscoveryAgent::deviceDiscovered,
                         [this](const QBluetoothDeviceInfo &d) {
                             if (!controller_ && t_.matches(d))
                                 connect_to(d);
                         });
        QObject::connect(agent_.get(), &QBluetoothDeviceDiscoveryAgent::finished, [this] {
            if (!controller_)
                fail(t_.address ? "device " + *t_.address + " not found"
                                : "no device named " + t_.name + "* found");
        });
        QObject::connect(agent_.get(), &QBluetoothDeviceDiscoveryAgent::errorOccurred,
                         [this](QBluetoothDeviceDiscoveryAgent::Error) {
                             fail("scan: " + agent_->errorString().toStdString());
                         });
        agent_->start(QBluetoothDeviceDiscoveryAgent::LowEnergyMethod);
    }

    void connect_to(const QBluetoothDeviceInfo &d)
    {
        agent_->stop();
        status("connecting");
        controller_.reset(QLowEnergyController::createCentral(d));
        QObject::connect(controller_.get(), &QLowEnergyController::connected,
                         [this] { controller_->discoverServices(); });
        QObject::connect(controller_.get(), &QLowEnergyController::errorOccurred,
                         [this](QLowEnergyController::Error) {
                             fail("connect: " + controller_->errorString().toStdString());
                         });
        QObject::connect(controller_.get(), &QLowEnergyController::disconnected,
                         [this] { fail("connection lost"); });
        QObject::connect(controller_.get(), &QLowEnergyController::discoveryFinished, [this] {
            pending_ = controller_->services();
            next_service();
        });
        controller_->connectToDevice();
    }

    /// Looks for fff4 in the services one by one.
    void next_service()
    {
        if (pending_.isEmpty()) {
            fail("characteristic fff4 not found: is this an OWON meter?");
            return;
        }
        const QBluetoothUuid uuid = pending_.takeFirst();
        service_.reset(controller_->createServiceObject(uuid));
        if (!service_) {
            next_service();
            return;
        }
        QObject::connect(
            service_.get(), &QLowEnergyService::stateChanged,
            [this](QLowEnergyService::ServiceState s) {
                if (s != QLowEnergyService::RemoteServiceDiscovered)
                    return;
                const QLowEnergyCharacteristic ch = service_->characteristic(owon_char);
                if (!ch.isValid()) {
                    service_->disconnect();
                    service_.release()->deleteLater();
                    next_service();
                    return;
                }
                const QLowEnergyDescriptor cccd = ch.clientCharacteristicConfiguration();
                if (cccd.isValid())
                    service_->writeDescriptor(cccd,
                                              QLowEnergyCharacteristic::CCCDEnableNotification);
                status("connected");
            });
        QObject::connect(service_.get(), &QLowEnergyService::characteristicChanged,
                         [this](const QLowEnergyCharacteristic &c, const QByteArray &v) {
                             if (c.uuid() != owon_char)
                                 return;
                             const auto *p = reinterpret_cast<const std::uint8_t *>(v.constData());
                             if (auto r = decode(std::span(p, static_cast<std::size_t>(v.size()))))
                                 send(Msg{Msg::Kind::Reading, {}, std::move(*r), {}});
                         });
        service_->discoverDetails();
    }

    Target t_;
    std::unique_ptr<QBluetoothDeviceDiscoveryAgent> agent_;
    std::unique_ptr<QLowEnergyController> controller_;
    std::unique_ptr<QLowEnergyService> service_;
    QList<QBluetoothUuid> pending_;
};

class Ow18b final : public Node
{
public:
    Ow18b(Target t, bool autoconnect)
        : t_(std::move(t))
        , autoconnect_(autoconnect)
    {}
    void on_start(Ctx &ctx) override
    {
        if (autoconnect_)
            connect(ctx);
    }
    void on_input(Ctx &ctx, std::size_t, Value v) override
    {
        const Symbol *s = v.get_if<Symbol>();
        if (v.get_if<Bang>() || s)
            connect(ctx);
        else
            ctx.error("expected connect or bang, got `" + to_string(v) + "`");
    }
    void on_async(Ctx &ctx, AsyncMsg msg) override
    {
        const Msg *m = payload_cast<Msg>(msg);
        if (!m)
            return;
        if (m->kind == Msg::Kind::Status) {
            if (m->status.starts_with("error"))
                ctx.error(m->status);
            else if (m->status == "connected")
                ctx.clear_error();
            ctx.set_status(m->status);
            ctx.emit(2, Value::symbol(m->status));
            return;
        }
        if (m->kind == Msg::Kind::Reading) {
            const Reading &r = m->reading;
            ctx.emit(
                1, Value::dict({{Symbol::intern("mode"), Value::symbol(function_name(r.function))},
                                {Symbol::intern("display"), Value::string(r.display)},
                                {Symbol::intern("overload"), Value::from(r.overload)},
                                {Symbol::intern("flags"), Value::from(std::int64_t{r.flags})}}));
            ctx.emit(0, Value::quantity(r.value, Symbol::intern(function_unit(r.function))));
        }
    }
    bool on_attr(Ctx &, std::string_view name, const Value &) override
    {
        return name == "size" || name == "label";
    }

private:
    void connect(Ctx &ctx)
    {
        if (running_)
            return;
        running_ = ctx.spawn(std::make_unique<MeterTask>(t_));
    }
    Target t_;
    bool autoconnect_;
    bool running_ = false;
};

/// One scan of `seconds`, then the list.
class ScanTask final : public io::QtTask
{
public:
    explicit ScanTask(double seconds)
        : seconds_(seconds)
    {}

private:
    void on_start() override
    {
        if (QBluetoothLocalDevice::allDevices().isEmpty()) {
            send(Msg{Msg::Kind::Status, "error: no bluetooth adapter", {}, {}});
            return;
        }
        agent_ = std::make_unique<QBluetoothDeviceDiscoveryAgent>();
        agent_->setLowEnergyDiscoveryTimeout(static_cast<int>(seconds_ * 1000));
        QObject::connect(agent_.get(), &QBluetoothDeviceDiscoveryAgent::finished, [this] {
            std::vector<Value> out;
            for (const QBluetoothDeviceInfo &d : agent_->discoveredDevices()) {
                std::map<Symbol, Value> m{
                    {Symbol::intern("address"),
                     Value::symbol(d.address().toString().toStdString())},
                    {Symbol::intern("name"), Value::string(d.name().toStdString())}};
                if (d.rssi() != 0)
                    m[Symbol::intern("rssi")] = Value::from(std::int64_t{d.rssi()});
                out.push_back(Value::dict(std::move(m)));
            }
            send(Msg{Msg::Kind::Devices, {}, {}, std::move(out)});
        });
        QObject::connect(
            agent_.get(), &QBluetoothDeviceDiscoveryAgent::errorOccurred,
            [this](QBluetoothDeviceDiscoveryAgent::Error) {
                send(Msg{
                    Msg::Kind::Status, "error: " + agent_->errorString().toStdString(), {}, {}});
            });
        agent_->start(QBluetoothDeviceDiscoveryAgent::LowEnergyMethod);
    }
    void on_stop() override
    {
        if (agent_) {
            agent_->disconnect();
            agent_->stop();
        }
        agent_.reset();
    }
    double seconds_;
    std::unique_ptr<QBluetoothDeviceDiscoveryAgent> agent_;
};

class Scan final : public Node
{
public:
    explicit Scan(double seconds)
        : seconds_(seconds)
    {}
    void on_input(Ctx &ctx, std::size_t, Value) override
    {
        ctx.spawn(std::make_unique<ScanTask>(seconds_));
    }
    void on_async(Ctx &ctx, AsyncMsg msg) override
    {
        const Msg *m = payload_cast<Msg>(msg);
        if (!m)
            return;
        if (m->kind == Msg::Kind::Devices) {
            ctx.clear_error();
            for (const Value &d : m->devices)
                ctx.post(to_string(d));
            ctx.emit(0, Value::list(m->devices));
        } else if (m->kind == Msg::Kind::Status) {
            ctx.error(m->status);
        }
    }

private:
    double seconds_;
};

} // namespace

void register_nodes(Registry &registry)
{
    NodeDoc ow(
        "ow18b", "device",
        "OWON OW18B / OW18E / B35T+ / B41T+ multimeter over Bluetooth LE. Outputs the reading "
        "as a quantity in SI units (V, A, Ω, F, Hz…), details (mode, display text, overload, "
        "raw flags) and the connection status. Reconnects automatically.");
    ow.args = "[@address AA:BB:…] [@name BDM] [@autoconnect 0]";
    registry.add(
        std::move(ow),
        [](std::span<const Value>, const Attrs &attrs) -> std::expected<Instance, std::string> {
            Target t;
            if (const auto a = attrs.find("address"); a != attrs.end())
                t.address = to_string(a->second);
            if (const auto n = attrs.find("name"); n != attrs.end())
                t.name = to_string(n->second);
            const auto ac = attrs.find("autoconnect");
            const bool autoconnect = ac == attrs.end() || ac->second.is_truthy();
            return Instance::make<Ow18b>(
                Ports{}
                    .hot("control", PortType::Any, "connect (or bang)")
                    .outlet("value", PortType::Quantity, "reading in SI units")
                    .outlet("info", PortType::Dict, "mode, display, overload, flags")
                    .outlet("status", PortType::Symbol,
                            "scanning, connecting, connected, disconnected, error: …"),
                std::move(t), autoconnect);
        });
    NodeDoc scan("ble.scan", "device",
                 "Scans for Bluetooth LE devices on any input; outputs a list of {address, name, "
                 "rssi} and posts them.");
    scan.args = "[seconds=5]";
    registry.add(
        std::move(scan),
        [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
            const double s =
                std::clamp(args.empty() ? 5.0 : args[0].as_f64().value_or(5.0), 0.5, 60.0);
            return Instance::make<Scan>(Ports{}
                                            .hot("bang", PortType::Any, "start a scan")
                                            .outlet("devices", PortType::List, ""),
                                        s);
        });
}

} // namespace hy::io_ble
