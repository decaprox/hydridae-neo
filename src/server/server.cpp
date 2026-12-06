#include "hy/server/server.hpp"

#include <algorithm>
#include <cmath>

#include <QAbstractSocket>
#include <QByteArray>
#include <QElapsedTimer>
#include <QRegularExpression>
#include <QTcpServer>
#include <QTcpSocket>
#include <QWebSocket>
#include <QWebSocketServer>

#ifdef __linux__
#include <linux/sockios.h>
#include <sys/ioctl.h>
#endif

#include "hy/protocol/codec.hpp"
#include "hy/sys/pi_mutex.hpp"

namespace hy::server {

using namespace protocol;

std::atomic<std::uint64_t> Server::next_client_{1};

void run_engine(Engine &engine, hub::Hub &hub, const std::atomic<bool> &stop)
{
    engine.run_realtime(
        stop, [&hub](std::vector<EngineEvent> events) { hub.on_events(std::move(events)); });
}

namespace {

/// A comparison that takes the same time whatever the first difference is.
bool same_token(const std::optional<std::string> &want, const std::optional<std::string> &got)
{
    if (!want)
        return true;
    if (!got)
        return false;
    unsigned char diff = want->size() == got->size() ? 0 : 1;
    const std::size_t n = std::min(want->size(), got->size());
    for (std::size_t i = 0; i < n; ++i)
        diff |= static_cast<unsigned char>((*want)[i] ^ (*got)[i]);
    return diff == 0;
}

QHostAddress plain(const QHostAddress &a)
{
    bool v4 = false;
    const quint32 ip = a.toIPv4Address(&v4); // also of ::ffff:a.b.c.d
    return v4 ? QHostAddress(ip) : a;
}

QByteArray to_qt(const std::vector<std::uint8_t> &bytes)
{
    return QByteArray(reinterpret_cast<const char *>(bytes.data()),
                      static_cast<qsizetype>(bytes.size()));
}

/// X-41: what the kernel holds of the socket and has not sent yet. Qt hands everything to the
/// kernel at once, and its buffer grows to megabytes: on a slow link the frames of charts and
/// video would wait there (a picture seconds late) instead of in the queue, where the newer
/// ones replace them. 0 when it cannot be told.
std::size_t kernel_unsent([[maybe_unused]] qintptr fd)
{
#if defined(__linux__) && defined(SIOCOUTQNSD)
    int n = 0;
    if (fd < 0 || ioctl(static_cast<int>(fd), SIOCOUTQNSD, &n) != 0 || n < 0)
        return 0;
    return static_cast<std::size_t>(n);
#else
    return 0;
#endif
}

/// Data, series and video wait while the kernel holds more than this unsent (≈ 60 ms at
/// 4 Mbit/s; a LAN empties it at once).
constexpr std::size_t unsent_limit = 32 * 1024;
/// X-41: frames from this size on are compressed for a client that asked for it.
constexpr std::size_t compress_from = 512;

} // namespace

/// What the engine thread puts messages into and the Qt thread takes them out of.
class Server::Outbox
{
public:
    explicit Outbox(std::size_t control_limit)
        : queue(control_limit)
    {}
    sys::PiMutex mutex; // the engine thread puts at SCHED_FIFO (X-47)
    SendQueue queue;
    bool wake_pending = false;
    bool closed = false;
    bool compress = false; // X-41
};

struct Server::Conn
{
    std::uint64_t id = 0;
    QWebSocket *socket = nullptr;
    qintptr fd = -1; // X-41: of the TCP connection under it (-1: unknown)
    QTimer hello_timer;
    bool joined = false;
    std::shared_ptr<Outbox> outbox;
    QString peer;
    QHostAddress addr;
    QElapsedTimer heard; // X-46: since its last message or pong
};

Server::Server(hub::Hub &hub_ref, EngineHandle engine, ServerConfig config, QObject *parent)
    : QObject(parent)
    , hub_(&hub_ref)
    , engine_(std::move(engine))
    , config_(std::move(config))
    , ws_(new QWebSocketServer(QStringLiteral("hyd"), QWebSocketServer::NonSecureMode, this))
    , tcp_(new QTcpServer(this))
{
    ws_->setMaxPendingConnections(64);
    tcp_->setMaxPendingConnections(64);
    connect(ws_, &QWebSocketServer::newConnection, this, &Server::on_new_connection);
    connect(tcp_, &QTcpServer::pendingConnectionAvailable, this, [this] {
        while (QTcpSocket *t = tcp_->nextPendingConnection()) {
            const std::pair key{t->peerAddress().toString(), t->peerPort()};
            const qintptr fd = t->socketDescriptor();
            accepted_[key] = fd;
            // a connection that never finishes the handshake leaves no entry behind
            connect(t, &QTcpSocket::disconnected, this, [this, key, fd] {
                if (const auto it = accepted_.find(key); it != accepted_.end() && it->second == fd)
                    accepted_.erase(it);
            });
            ws_->handleConnection(t);
        }
    });
    ticker_.setInterval(static_cast<int>(flush_period.count()));
    ticker_.setTimerType(Qt::PreciseTimer);
    connect(&ticker_, &QTimer::timeout, this, [this] {
        // a call that is still waiting is not repeated: the flush is a "latest wins" job
        hub::Hub *h = hub_;
        if (!engine_.call([h](Engine &e) { h->flush(e); }))
            ticker_.stop();
        // what waits for the kernel to send, or for the next round of a slow client (X-41)
        std::vector<std::uint64_t> waiting;
        for (const auto &[id, c] : conns_) {
            const std::lock_guard lock(c->outbox->mutex);
            if (c->outbox->queue.has_updates())
                waiting.push_back(id);
        }
        for (const std::uint64_t id : waiting)
            drain(id);
    });
    if (config_.ping_period.count() > 0) {
        pinger_.setInterval(static_cast<int>(config_.ping_period.count()));
        connect(&pinger_, &QTimer::timeout, this, [this] {
            std::vector<std::uint64_t> silent;
            for (const auto &[id, c] : conns_) {
                if (!c->joined)
                    continue;
                if (c->heard.elapsed() > config_.silence.count())
                    silent.push_back(id);
                else
                    c->socket->ping();
            }
            for (const std::uint64_t id : silent) {
                if (config_.log)
                    if (const Conn *c = find(id))
                        config_.log("dropped " + c->peer.toStdString() + ": no answer for " +
                                    std::to_string(config_.silence.count() / 1000) + " s");
                drop(id, QStringLiteral("no answer"));
            }
        });
    }
}

Server::~Server()
{
    close_clients();
}

void Server::close_clients()
{
    ticker_.stop();
    pinger_.stop();
    tcp_->close();
    ws_->close();
    for (auto &[id, c] : conns_) {
        {
            const std::lock_guard lock(c->outbox->mutex);
            c->outbox->closed = true;
        }
        if (c->joined) {
            hub::Hub *h = hub_;
            const std::uint64_t cid = id;
            engine_.call([h, cid](Engine &e) { h->leave(e, cid); });
        }
        c->socket->disconnect(this);
        c->socket->close();
        delete c->socket;
    }
    conns_.clear();
    clients_ = 0;
}

bool Server::listen(const QHostAddress &address, quint16 port)
{
    if (!tcp_->listen(address, port))
        return false;
    ticker_.start();
    if (config_.ping_period.count() > 0)
        pinger_.start();
    return true;
}

quint16 Server::port() const
{
    return tcp_->serverPort();
}

QString Server::error() const
{
    return tcp_->errorString();
}

Server::Conn *Server::find(std::uint64_t id)
{
    const auto it = conns_.find(id);
    return it == conns_.end() ? nullptr : it->second.get();
}

std::expected<std::vector<std::pair<QHostAddress, int>>, std::string>
parse_trusted(std::string_view text)
{
    std::vector<std::pair<QHostAddress, int>> out;
    const QStringList items =
        QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()))
            .split(QRegularExpression(QStringLiteral("[\\s,]+")), Qt::SkipEmptyParts);
    for (const QString &item : items) {
        if (item == QLatin1String("loopback")) {
            out.emplace_back(QHostAddress(QStringLiteral("127.0.0.0")), 8);
            out.emplace_back(QHostAddress::LocalHostIPv6, 128);
            continue;
        }
        auto net = item.contains(QLatin1Char('/'))
                       ? QHostAddress::parseSubnet(item)
                       : std::pair<QHostAddress, int>{QHostAddress(item), -1};
        if (net.first.isNull())
            return std::unexpected("not an address or a subnet: '" + item.toStdString() + "'");
        net.first = plain(net.first);
        if (net.second < 0)
            net.second = net.first.protocol() == QAbstractSocket::IPv4Protocol ? 32 : 128;
        out.push_back(net);
    }
    return out;
}

bool is_trusted(const std::vector<std::pair<QHostAddress, int>> &nets, const QHostAddress &addr)
{
    const QHostAddress a = plain(addr);
    return std::ranges::any_of(nets, [&a](const auto &n) { return a.isInSubnet(n); });
}

void Server::on_new_connection()
{
    while (QWebSocket *s = ws_->nextPendingConnection()) {
        s->setParent(nullptr);
        s->setMaxAllowedIncomingMessageSize(static_cast<quint64>(config_.max_message));
        auto c = std::make_unique<Conn>();
        c->id = next_client_.fetch_add(1);
        c->socket = s;
        c->peer = QStringLiteral("%1:%2").arg(s->peerAddress().toString()).arg(s->peerPort());
        c->addr = s->peerAddress();
        c->heard.start();
        if (const auto it = accepted_.find({s->peerAddress().toString(), s->peerPort()});
            it != accepted_.end()) {
            c->fd = it->second;
            accepted_.erase(it);
        }
        c->outbox = std::make_shared<Outbox>(config_.control_limit);
        const std::uint64_t id = c->id;
        Conn *raw = c.get();
        conns_.emplace(id, std::move(c));

        raw->hello_timer.setSingleShot(true);
        raw->hello_timer.setInterval(static_cast<int>(config_.hello_timeout.count()));
        connect(&raw->hello_timer, &QTimer::timeout, this, [this, id] {
            if (Conn *conn = find(id); conn && !conn->joined)
                drop(id, QStringLiteral("no hello"));
        });
        raw->hello_timer.start();
        connect(s, &QWebSocket::binaryMessageReceived, this, [this, id](const QByteArray &frame) {
            if (Conn *conn = find(id)) {
                conn->heard.restart();
                on_binary(*conn, frame);
            }
        });
        connect(s, &QWebSocket::pong, this, [this, id](quint64, const QByteArray &) {
            if (Conn *conn = find(id))
                conn->heard.restart();
        });
        connect(s, &QWebSocket::bytesWritten, this, [this, id](qint64) { drain(id); });
        connect(s, &QWebSocket::disconnected, this, [this, id] { drop(id, QString()); });
    }
}

void Server::reject(Conn &c, std::string reason)
{
    if (config_.log)
        config_.log("refused " + c.peer.toStdString() + ": " + reason);
    const auto bytes = encode(ServerMsg(Rejected{std::move(reason)}));
    c.socket->sendBinaryMessage(to_qt(bytes));
    c.socket->close();
}

void Server::on_binary(Conn &c, const QByteArray &frame)
{
    const std::span<const std::uint8_t> bytes(
        reinterpret_cast<const std::uint8_t *>(frame.constData()),
        static_cast<std::size_t>(frame.size()));
    auto msg = decode_client(bytes);
    if (!c.joined) {
        const auto *hello = msg ? std::get_if<Hello>(&*msg) : nullptr;
        if (!hello) {
            drop(c.id, QStringLiteral("first message must be Hello"));
            return;
        }
        on_hello(c, *hello);
        return;
    }
    if (!msg) {
        // an undecodable frame is skipped, the connection stays (as in the Rust server)
        qWarning("client %s: %s", qUtf8Printable(c.peer), msg.error().to_string().c_str());
        return;
    }
    if (const auto *o = std::get_if<Options>(&*msg)) { // X-41: the hub takes the rest
        const std::lock_guard lock(c.outbox->mutex);
        c.outbox->compress = o->compress;
        const float hz = o->max_rate_hz;
        c.outbox->queue.set_min_interval(
            hz > 0 && std::isfinite(hz)
                ? std::chrono::nanoseconds(static_cast<std::int64_t>(1e9 / std::max(hz, 0.1f)))
                : std::chrono::nanoseconds(0));
    }
    hub::Hub *hub = hub_;
    const std::uint64_t id = c.id;
    engine_.call(
        [hub, id, m = std::move(*msg)](Engine &e) mutable { hub->handle(e, id, std::move(m)); });
}

void Server::on_hello(Conn &c, Hello hello)
{
    c.hello_timer.stop();
    if (hello.protocol != protocol_version) {
        reject(c, "protocol version mismatch: engine " + std::to_string(protocol_version) +
                      ", client " + std::to_string(hello.protocol));
        return;
    }
    if (!is_trusted(config_.trusted, c.addr) && !same_token(config_.token, hello.token)) {
        reject(c, "invalid token");
        return;
    }
    if (clients_ >= config_.max_clients) {
        reject(c, "too many clients");
        return;
    }
    c.joined = true;
    ++clients_;
    hello.client += " (" + c.peer.toStdString() + ")";
    hub::Hub *hub = hub_;
    const std::uint64_t id = c.id;
    const std::shared_ptr<Outbox> outbox = c.outbox;
    // the sink runs on the engine thread: queue the message, wake the Qt thread once
    hub::Sink sink = [this, id, outbox](ServerMsg m) {
        bool wake = false;
        {
            const std::lock_guard lock(outbox->mutex);
            if (outbox->closed)
                return;
            outbox->queue.push(std::move(m));
            wake = !outbox->wake_pending;
            outbox->wake_pending = true;
        }
        if (wake)
            QMetaObject::invokeMethod(this, [this, id] { drain(id); }, Qt::QueuedConnection);
    };
    engine_.call([hub, id, h = std::move(hello), sink = std::move(sink)](Engine &e) mutable {
        hub->join(e, id, std::move(h), std::move(sink));
    });
}

void Server::drain(std::uint64_t id)
{
    Conn *c = find(id);
    if (!c)
        return;
    const auto outbox = c->outbox;
    for (;;) {
        std::optional<std::vector<std::uint8_t>> frame;
        bool overflow = false;
        bool compress = false;
        const bool idle = c->socket->bytesToWrite() == 0 && kernel_unsent(c->fd) < unsent_limit;
        {
            const std::lock_guard lock(outbox->mutex);
            frame = outbox->queue.pop(idle, SendQueue::Clock::now());
            overflow = outbox->queue.overflowed();
            compress = outbox->compress;
            if (!frame)
                outbox->wake_pending = false;
        }
        if (overflow) {
            drop(id, QStringLiteral("too far behind"));
            return;
        }
        if (!frame)
            return;
        QByteArray bytes = to_qt(*frame);
        if (compress && frame->size() >= compress_from) {
            QByteArray z = qCompress(bytes, 6);
            if (z.size() + 8 < bytes.size()) {
                Packed p;
                p.zlib.assign(z.begin(), z.end());
                bytes = to_qt(encode(ServerMsg(std::move(p))));
            }
        }
        c->socket->sendBinaryMessage(bytes);
    }
}

void Server::drop(std::uint64_t id, const QString &why)
{
    const auto it = conns_.find(id);
    if (it == conns_.end())
        return;
    std::unique_ptr<Conn> c = std::move(it->second);
    conns_.erase(it);
    if (!why.isEmpty())
        qWarning("client %s: %s", qUtf8Printable(c->peer), qUtf8Printable(why));
    {
        const std::lock_guard lock(c->outbox->mutex);
        c->outbox->closed = true;
    }
    if (c->joined) {
        --clients_;
        hub::Hub *hub = hub_;
        engine_.call([hub, id](Engine &e) { hub->leave(e, id); });
    }
    c->socket->disconnect(this);
    c->socket->close();
    c->socket->deleteLater();
}

} // namespace hy::server
