// `mdns.browse` and `mdns.advertise`: a minimal mDNS (RFC 6762, DNS-SD RFC 6763) on a QUdpSocket of
// the IO thread, multicast 224.0.0.251:5353 shared with any system responder. Chosen over Avahi
// (M9-07): no system dependency, it works without avahi-daemon, and the Rust version (mdns-sd) was
// self-contained too. Texts follow rust:crates/hy-io-net/src/lib.rs.
#include <algorithm>
#include <map>
#include <memory>
#include <set>

#include <QHostAddress>
#include <QHostInfo>
#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QTimer>
#include <QUdpSocket>
#include <QVariant>

#include "hy/io_net/dns.hpp"
#include "hy/io_net/nodes.hpp"
#include "hy/io_runtime/qt_task.hpp"

namespace hy::io_net {

namespace {

const QHostAddress group("224.0.0.251");
constexpr quint16 mdns_port = 5353;

std::string text_arg(const Value &v)
{
    if (const StringPtr *s = v.get_if<StringPtr>())
        return *s ? **s : std::string();
    return to_string(v);
}

/// A socket on 5353 joined to the group; `on_message` gets every decodable message.
class MdnsSocket
{
public:
    std::optional<std::string> open(std::function<void(const dns::Message &)> on_message)
    {
        sock_ = std::make_unique<QUdpSocket>();
        if (!sock_->bind(QHostAddress::AnyIPv4, mdns_port,
                         QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint))
            return "mDNS: " + sock_->errorString().toStdString();
        if (!sock_->joinMulticastGroup(group))
            return "mDNS: cannot join 224.0.0.251: " + sock_->errorString().toStdString();
        sock_->setSocketOption(QAbstractSocket::MulticastLoopbackOption, QVariant(1));
        sock_->setSocketOption(QAbstractSocket::MulticastTtlOption, QVariant(255));
        QObject::connect(sock_.get(), &QUdpSocket::readyRead, [this, on_message] {
            while (sock_ && sock_->hasPendingDatagrams()) {
                const QByteArray d = sock_->receiveDatagram().data();
                const auto *p = reinterpret_cast<const std::uint8_t *>(d.constData());
                if (auto m = dns::decode(std::span(p, static_cast<std::size_t>(d.size()))))
                    on_message(*m);
            }
        });
        return std::nullopt;
    }
    void send(const dns::Message &m)
    {
        if (!sock_)
            return;
        const dns::Bytes b = dns::encode(m);
        sock_->writeDatagram(reinterpret_cast<const char *>(b.data()),
                             static_cast<qint64>(b.size()), group, mdns_port);
    }
    void close() { sock_.reset(); }

private:
    std::unique_ptr<QUdpSocket> sock_;
};

// ------------------------------------------------------------------------------ browse

struct Found
{
    Value info;
};
struct Removed
{
    std::string name;
};
struct Failed
{
    std::string error;
};

class BrowseTask final : public io::QtTask
{
public:
    explicit BrowseTask(std::string type)
        : type_(std::move(type))
    {}

private:
    struct Instance
    {
        std::string host;
        std::uint16_t port = 0;
        bool has_srv = false;
        std::vector<std::string> txt;
        bool emitted = false;
        std::string emitted_key;
    };

    void on_start() override
    {
        if (auto e = sock_.open([this](const dns::Message &m) { receive(m); })) {
            send(Failed{*e});
            return;
        }
        timer_ = std::make_unique<QTimer>();
        timer_->setSingleShot(true);
        QObject::connect(timer_.get(), &QTimer::timeout, [this] { query(); });
        query();
    }
    void on_stop() override
    {
        timer_.reset();
        sock_.close();
    }

    void query()
    {
        sock_.send(dns::Message{false, {{type_, dns::PTR}}, {}});
        timer_->start(interval_);
        interval_ = std::min(interval_ * 2, std::chrono::milliseconds(60'000));
    }

    void receive(const dns::Message &m)
    {
        if (!m.response)
            return;
        std::set<std::string> touched;
        for (const dns::Record &r : m.records) {
            if (r.type == dns::PTR && dns::same_name(r.name, type_)) {
                if (r.ttl == 0) {
                    if (const auto it = instances_.find(r.target); it != instances_.end()) {
                        if (it->second.emitted)
                            send(Removed{r.target});
                        instances_.erase(it);
                    }
                } else {
                    instances_[r.target];
                    touched.insert(r.target);
                }
            }
        }
        for (const dns::Record &r : m.records) {
            for (auto &[name, inst] : instances_) {
                if (!dns::same_name(r.name, name))
                    continue;
                if (r.type == dns::SRV) {
                    inst.host = r.target;
                    inst.port = r.port;
                    inst.has_srv = true;
                    touched.insert(name);
                } else if (r.type == dns::TXT) {
                    inst.txt = r.txt;
                    touched.insert(name);
                }
            }
            if (r.type == dns::A && r.ttl > 0) {
                auto &set = addresses_[lower(r.name)];
                set.insert(std::to_string(r.a[0]) + "." + std::to_string(r.a[1]) + "." +
                           std::to_string(r.a[2]) + "." + std::to_string(r.a[3]));
                for (auto &[name, inst] : instances_)
                    if (inst.has_srv && dns::same_name(inst.host, r.name))
                        touched.insert(name);
            }
        }
        for (const std::string &name : touched)
            resolve(name);
    }

    static std::string lower(std::string s)
    {
        std::ranges::transform(s, s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        if (!s.empty() && s.back() != '.')
            s += '.';
        return s;
    }

    void resolve(const std::string &name)
    {
        Instance &inst = instances_[name];
        if (!inst.has_srv)
            return;
        const auto a = addresses_.find(lower(inst.host));
        if (a == addresses_.end() || a->second.empty()) {
            sock_.send(dns::Message{false, {{inst.host, dns::A}}, {}});
            return;
        }
        std::vector<Value> addrs;
        for (const std::string &s : a->second) // a std::set: sorted, as in Rust
            addrs.push_back(Value::symbol(s));
        std::map<Symbol, Value> txt;
        for (const std::string &kv : inst.txt) {
            const auto eq = kv.find('=');
            txt.insert_or_assign(Symbol::intern(kv.substr(0, eq)),
                                 Value::string(eq == std::string::npos ? "" : kv.substr(eq + 1)));
        }
        Value info = Value::dict({
            {Symbol::intern("name"), Value::string(name)},
            {Symbol::intern("host"), Value::string(inst.host)},
            {Symbol::intern("port"), Value::from(std::int64_t{inst.port})},
            {Symbol::intern("addresses"), Value::list(std::move(addrs))},
            {Symbol::intern("txt"), Value::dict(std::move(txt))},
        });
        const std::string key = to_string(info);
        if (inst.emitted && key == inst.emitted_key)
            return; // nothing new
        inst.emitted = true;
        inst.emitted_key = key;
        send(Found{std::move(info)});
    }

    std::string type_;
    MdnsSocket sock_;
    std::unique_ptr<QTimer> timer_;
    std::chrono::milliseconds interval_{1000};
    std::map<std::string, Instance> instances_;
    std::map<std::string, std::set<std::string>> addresses_; // host (lowercase) -> IPv4
};

class Browse final : public Node
{
public:
    explicit Browse(std::string type)
        : type_(std::move(type))
    {}
    void on_start(Ctx &ctx) override
    {
        if (ctx.spawn(std::make_unique<BrowseTask>(type_)))
            ctx.set_status("browsing " + type_);
    }
    void on_async(Ctx &ctx, AsyncMsg msg) override
    {
        if (const Found *f = payload_cast<Found>(msg))
            ctx.emit(0, f->info);
        else if (const Removed *r = payload_cast<Removed>(msg))
            ctx.emit(1, Value::string(r->name));
        else if (const Failed *e = payload_cast<Failed>(msg))
            ctx.error(e->error);
    }

private:
    std::string type_;
};

// ------------------------------------------------------------------------------ advertise

class AdvertiseTask final : public io::QtTask
{
public:
    AdvertiseTask(std::string type, std::string name, std::uint16_t port,
                  std::vector<std::string> txt)
        : type_(std::move(type))
        , instance_(name + "." + type_)
        , host_(replace_spaces(name) + ".local.")
        , port_(port)
        , txt_(std::move(txt))
    {}

private:
    static std::string replace_spaces(std::string s)
    {
        std::ranges::replace(s, ' ', '-');
        return s;
    }

    void on_start() override
    {
        if (auto e = sock_.open([this](const dns::Message &m) { receive(m); })) {
            send(Failed{"mDNS register: " + *e});
            return;
        }
        // RFC 6762 §8.3: announce twice, a second apart
        announce(120);
        timer_ = std::make_unique<QTimer>();
        timer_->setSingleShot(true);
        QObject::connect(timer_.get(), &QTimer::timeout, [this] { announce(120); });
        timer_->start(1000);
    }
    void on_stop() override
    {
        timer_.reset();
        announce(0); // goodbye
        sock_.close();
    }

    std::vector<dns::Record> records(std::uint32_t ttl) const
    {
        std::vector<dns::Record> out;
        out.push_back(dns::Record{type_, dns::PTR, ttl, instance_, 0, {}, {}});
        out.push_back(dns::Record{instance_, dns::SRV, ttl, host_, port_, {}, {}});
        out.push_back(dns::Record{instance_, dns::TXT, ttl, {}, 0, txt_, {}});
        for (const QHostAddress &a : local_ipv4()) {
            dns::Record r{host_, dns::A, ttl, {}, 0, {}, {}};
            const quint32 v = a.toIPv4Address();
            r.a = {std::uint8_t(v >> 24), std::uint8_t(v >> 16), std::uint8_t(v >> 8),
                   std::uint8_t(v)};
            out.push_back(r);
        }
        return out;
    }

    static std::vector<QHostAddress> local_ipv4()
    {
        std::vector<QHostAddress> out;
        for (const QHostAddress &a : QNetworkInterface::allAddresses())
            if (a.protocol() == QAbstractSocket::IPv4Protocol && !a.isLoopback())
                out.push_back(a);
        if (out.empty())
            out.emplace_back(QHostAddress::LocalHost);
        return out;
    }

    void announce(std::uint32_t ttl) { sock_.send(dns::Message{true, {}, records(ttl)}); }

    void receive(const dns::Message &m)
    {
        if (m.response)
            return;
        for (const dns::Question &q : m.questions) {
            const bool any = q.type == dns::ANY;
            if (dns::same_name(q.name, type_) && (any || q.type == dns::PTR)) {
                announce(120);
                return;
            }
            if (dns::same_name(q.name, instance_) &&
                (any || q.type == dns::SRV || q.type == dns::TXT)) {
                announce(120);
                return;
            }
            if (dns::same_name(q.name, host_) && (any || q.type == dns::A)) {
                announce(120);
                return;
            }
        }
    }

    std::string type_, instance_, host_;
    std::uint16_t port_;
    std::vector<std::string> txt_;
    MdnsSocket sock_;
    std::unique_ptr<QTimer> timer_;
};

class Advertise final : public Node
{
public:
    Advertise(std::string type, std::string name, std::uint16_t port, std::vector<std::string> txt)
        : type_(std::move(type))
        , name_(std::move(name))
        , port_(port)
        , txt_(std::move(txt))
    {}
    void on_start(Ctx &ctx) override
    {
        if (ctx.spawn(std::make_unique<AdvertiseTask>(type_, name_, port_, txt_)))
            ctx.set_status("advertising " + type_ + " on port " + std::to_string(port_));
    }
    void on_async(Ctx &ctx, AsyncMsg msg) override
    {
        if (const Failed *e = payload_cast<Failed>(msg))
            ctx.error(e->error);
    }

private:
    std::string type_, name_;
    std::uint16_t port_;
    std::vector<std::string> txt_;
};

} // namespace

void register_mdns_nodes(Registry &registry)
{
    NodeDoc browse("mdns.browse", "net",
                   "Finds services on the LAN via mDNS (e.g. _osc._udp, _hydridae._udp): outputs "
                   "{name, host, port, addresses, txt} when found, the name when gone.");
    browse.args = "<service-type>";
    registry.add(
        std::move(browse),
        [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
            if (args.empty())
                return std::unexpected("service type expected, e.g. _osc._udp");
            return Instance::make<Browse>(
                Ports{}
                    .outlet("found", PortType::Dict, "{name, host, port, addresses, txt}")
                    .outlet("removed", PortType::String, "name of the service that has gone"),
                dns::service_type(text_arg(args[0])));
        });
    NodeDoc adv("mdns.advertise", "net",
                "Announces a service via mDNS so devices (ESP32) can find this engine. Extra "
                "arguments key=value go into TXT.");
    adv.args = "<service-type> <instance-name> <port> [key=value…]";
    registry.add(
        std::move(adv),
        [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
            if (args.empty())
                return std::unexpected("service type expected");
            const std::string type = dns::service_type(text_arg(args[0]));
            if (args.size() < 2)
                return std::unexpected("instance name expected");
            const std::string name = text_arg(args[1]);
            if (args.size() < 3 || !args[2].is_number() || args[2].to_i64_lossy() < 0 ||
                args[2].to_i64_lossy() > 65535)
                return std::unexpected("port expected");
            std::vector<std::string> txt;
            for (const Value &a : args.subspan(3))
                if (const std::string t = text_arg(a); t.find('=') != std::string::npos)
                    txt.push_back(t);
            return Instance::make<Advertise>(Ports{}, type, name,
                                             static_cast<std::uint16_t>(args[2].to_i64_lossy()),
                                             std::move(txt));
        });
}

} // namespace hy::io_net
