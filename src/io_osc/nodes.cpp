// `osc.recv` (QUdpSocket on the IO thread) and `osc.send` (a plain UDP socket: sendto does not
// block). Texts follow rust:crates/hy-io-osc/src/lib.rs.
#include "hy/io_osc/nodes.hpp"

#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <unordered_map>

#include <QHostAddress>
#include <QNetworkDatagram>
#include <QUdpSocket>

#include "hy/io_osc/codec.hpp"
#include "hy/io_runtime/qt_task.hpp"

namespace hy::io_osc {

namespace {

using Timed = std::vector<std::pair<std::optional<Timestamp>, Value>>;

struct Msg
{
    enum class Kind { Packet, Error, Bound } kind = Kind::Packet;
    Timed packet;
    std::string text;
};

class RecvTask final : public io::QtTask
{
public:
    RecvTask(std::string host, std::uint16_t port)
        : host_(std::move(host))
        , port_(port)
    {}

private:
    void on_start() override
    {
        sock_ = std::make_unique<QUdpSocket>();
        const std::string bind = host_ + ":" + std::to_string(port_);
        QHostAddress addr;
        if (host_ == "localhost")
            addr = QHostAddress::LocalHost;
        else if (!addr.setAddress(QString::fromStdString(host_))) {
            send(Msg{Msg::Kind::Error, {}, "cannot listen on " + bind + ": invalid address"});
            return;
        }
        if (!sock_->bind(addr, port_)) {
            send(Msg{Msg::Kind::Error,
                     {},
                     "cannot listen on " + bind + ": " + sock_->errorString().toStdString()});
            return;
        }
        const QString local = sock_->localAddress().toString();
        send(Msg{Msg::Kind::Bound,
                 {},
                 (sock_->localAddress().protocol() == QAbstractSocket::IPv6Protocol
                      ? "[" + local.toStdString() + "]"
                      : local.toStdString()) +
                     ":" + std::to_string(sock_->localPort())});
        QObject::connect(sock_.get(), &QUdpSocket::readyRead, [this] { read(); });
    }
    void on_stop() override { sock_.reset(); }

    void read()
    {
        while (sock_ && sock_->hasPendingDatagrams()) {
            const QNetworkDatagram d = sock_->receiveDatagram();
            const QByteArray data = d.data();
            auto m =
                decode_timed(std::span(reinterpret_cast<const std::uint8_t *>(data.constData()),
                                       static_cast<std::size_t>(data.size())));
            const bool alive = m ? send(Msg{Msg::Kind::Packet, std::move(*m), {}})
                                 : send(Msg{Msg::Kind::Error, {}, m.error()});
            if (!alive)
                return;
        }
    }

    std::string host_;
    std::uint16_t port_;
    std::unique_ptr<QUdpSocket> sock_;
};

class Recv final : public Node
{
public:
    Recv(std::string host, std::uint16_t port)
        : host_(std::move(host))
        , port_(port)
    {}

    void on_start(Ctx &ctx) override { ctx.spawn(std::make_unique<RecvTask>(host_, port_)); }

    void on_timer(Ctx &ctx, std::uint64_t token) override
    {
        if (const auto it = pending_.find(token); it != pending_.end()) {
            Value v = std::move(it->second);
            pending_.erase(it);
            ctx.emit(0, std::move(v));
        }
    }

    void on_async(Ctx &ctx, AsyncMsg msg) override
    {
        const Msg *m = payload_cast<Msg>(msg);
        if (!m)
            return;
        switch (m->kind) {
        case Msg::Kind::Packet: {
            ctx.clear_error();
            const Timestamp now = ctx.wall_time();
            for (const auto &[at, v] : m->packet) {
                if (at && at->ns_since_epoch > now.ns_since_epoch) {
                    // a future bundle is delivered at its time, in logical time
                    pending_.emplace(++next_token_, v);
                    ctx.schedule_in(
                        std::chrono::nanoseconds(at->ns_since_epoch - now.ns_since_epoch),
                        next_token_);
                } else {
                    ctx.emit(0, v);
                }
            }
            break;
        }
        case Msg::Kind::Bound:
            ctx.set_status("listening on " + m->text);
            break;
        case Msg::Kind::Error:
            ctx.error(m->text);
            break;
        }
    }

private:
    std::string host_;
    std::uint16_t port_;
    std::unordered_map<std::uint64_t, Value> pending_;
    std::uint64_t next_token_ = 0;
};

/// `host:port`, `[v6]:port`.
std::optional<std::pair<std::string, std::string>> split_target(const std::string &t)
{
    const auto colon = t.rfind(':');
    if (colon == std::string::npos || colon + 1 == t.size())
        return std::nullopt;
    std::string host = t.substr(0, colon);
    if (host.size() >= 2 && host.front() == '[' && host.back() == ']')
        host = host.substr(1, host.size() - 2);
    return std::pair{host, t.substr(colon + 1)};
}

class Send final : public Node
{
public:
    explicit Send(std::string target)
        : target_(std::move(target))
    {}
    ~Send() override
    {
        if (fd_ >= 0)
            ::close(fd_);
    }

    void on_start(Ctx &ctx) override { resolve(ctx); }

    void on_input(Ctx &ctx, std::size_t inlet, Value v) override
    {
        if (inlet == 1) {
            target_ = to_string(v);
            resolve(ctx);
            return;
        }
        if (fd_ < 0) {
            ctx.error("no target (" + target_ + ")");
            return;
        }
        auto bytes = encode(v);
        if (!bytes) {
            ctx.error(bytes.error());
            return;
        }
        if (::sendto(fd_, bytes->data(), bytes->size(), MSG_DONTWAIT,
                     reinterpret_cast<const sockaddr *>(&addr_), addr_len_) < 0)
            ctx.error("send to " + target_ + ": " + std::strerror(errno));
        else
            ctx.clear_error();
    }

private:
    /// Resolved once (a name lookup can block), again when the target changes.
    void resolve(Ctx &ctx)
    {
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
        const auto parts = split_target(target_);
        addrinfo hints{};
        hints.ai_socktype = SOCK_DGRAM;
        addrinfo *res = nullptr;
        if (!parts ||
            ::getaddrinfo(parts->first.c_str(), parts->second.c_str(), &hints, &res) != 0 || !res) {
            ctx.error("cannot resolve " + target_);
            return;
        }
        std::memcpy(&addr_, res->ai_addr, res->ai_addrlen);
        addr_len_ = res->ai_addrlen;
        fd_ = ::socket(res->ai_family, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        char host[NI_MAXHOST], port[NI_MAXSERV];
        ::getnameinfo(res->ai_addr, res->ai_addrlen, host, sizeof host, port, sizeof port,
                      NI_NUMERICHOST | NI_NUMERICSERV);
        const bool v6 = res->ai_family == AF_INET6;
        ::freeaddrinfo(res);
        if (fd_ < 0) {
            ctx.error(std::string("socket: ") + std::strerror(errno));
            return;
        }
        ctx.set_status("to " + (v6 ? "[" + std::string(host) + "]" : std::string(host)) + ":" +
                       port);
    }

    std::string target_;
    int fd_ = -1;
    sockaddr_storage addr_{};
    socklen_t addr_len_ = 0;
};

} // namespace

void register_nodes(Registry &registry)
{
    NodeDoc recv("osc.recv", "net",
                 "Receives OSC over UDP; outputs `/address args…` lists (bundles are flattened). "
                 "@bind host (default 0.0.0.0).");
    recv.args = "<port> [@bind 0.0.0.0]";
    registry.add(std::move(recv),
                 [](std::span<const Value> args,
                    const Attrs &attrs) -> std::expected<Instance, std::string> {
                     if (args.empty() || !args[0].is_number())
                         return std::unexpected("port expected");
                     const std::int64_t port = args[0].to_i64_lossy();
                     if (port < 0 || port > 65535)
                         return std::unexpected("port expected");
                     const auto b = attrs.find("bind");
                     std::string host = b == attrs.end() ? "0.0.0.0" : to_string(b->second);
                     return Instance::make<Recv>(
                         Ports{}.outlet("message", PortType::List, "`/address args…`"),
                         std::move(host), static_cast<std::uint16_t>(port));
                 });
    NodeDoc send("osc.send", "net",
                 "Sends `/address args…` as OSC over UDP. Right inlet: `host:port` to change the "
                 "target.");
    send.args = "<host> <port>";
    registry.add(
        std::move(send),
        [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
            if (args.empty())
                return std::unexpected("host expected");
            if (args.size() < 2 || !args[1].is_number())
                return std::unexpected("port expected");
            return Instance::make<Send>(Ports{}
                                            .hot("message", PortType::Any, "`/address args…`")
                                            .cold("target", PortType::Any, "host:port"),
                                        to_string(args[0]) + ":" +
                                            std::to_string(args[1].to_i64_lossy()));
        });
}

} // namespace hy::io_osc
