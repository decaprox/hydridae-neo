#include "hy/client_qt/websocket_transport.hpp"

#include <QUrl>

#include "hy/protocol/codec.hpp"

namespace hy::client_qt {

QString normalize_url(const QString &addr)
{
    const QString a = addr.trimmed();
    if (a.startsWith(QStringLiteral("ws://")) || a.startsWith(QStringLiteral("wss://")))
        return a;
    if (a.contains(QLatin1Char(':')))
        return QStringLiteral("ws://") + a;
    return QStringLiteral("ws://%1:%2").arg(a).arg(protocol::default_port);
}

WebSocketTransport::WebSocketTransport(const QString &addr, protocol::Hello hello,
                                       std::optional<protocol::Options> options, QObject *parent)
    : QObject(parent)
    , hello_(std::move(hello))
    , options_(std::move(options))
{
    socket_.setMaxAllowedIncomingMessageSize(std::uint64_t{64} << 20);
    connect(&socket_, &QWebSocket::connected, this, [this] { on_connected(); });
    connect(&socket_, &QWebSocket::binaryMessageReceived, this, [this](const QByteArray &b) {
        on_frame(b);
        Q_EMIT readable();
    });
    connect(&socket_, &QWebSocket::disconnected, this, [this] {
        if (!closed_) {
            closed_ = true;
            inbox_.emplace_back(client::NetClosed{"the connection was closed"});
            Q_EMIT readable();
        }
    });
    connect(&socket_, &QWebSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        if (!closed_) {
            closed_ = true;
            inbox_.emplace_back(client::NetClosed{socket_.errorString().toStdString()});
            Q_EMIT readable();
        }
    });
    socket_.open(QUrl(normalize_url(addr)));
}

WebSocketTransport::~WebSocketTransport()
{
    socket_.disconnect(this);
    socket_.close();
}

void WebSocketTransport::on_frame(const QByteArray &b)
{
    const std::span<const std::uint8_t> bytes(reinterpret_cast<const std::uint8_t *>(b.constData()),
                                              static_cast<std::size_t>(b.size()));
    auto m = protocol::decode_server(bytes);
    if (!m) {
        qWarning("%s", m.error().to_string().c_str()); // a bad frame is skipped
        return;
    }
    if (const auto *p = std::get_if<protocol::Packed>(&*m)) { // X-41
        const QByteArray inner = qUncompress(reinterpret_cast<const uchar *>(p->zlib.data()),
                                             static_cast<qsizetype>(p->zlib.size()));
        if (inner.isEmpty()) {
            qWarning("a packed frame that does not unpack is skipped");
            return;
        }
        on_frame(inner);
        return;
    }
    inbox_.emplace_back(std::move(*m));
}

void WebSocketTransport::on_connected()
{
    const auto send_now = [this](const protocol::ClientMsg &msg) {
        const auto bytes = protocol::encode(msg);
        socket_.sendBinaryMessage(QByteArray(reinterpret_cast<const char *>(bytes.data()),
                                             static_cast<qsizetype>(bytes.size())));
    };
    send_now(hello_);
    if (options_)
        send_now(*options_);
    flush_out();
}

void WebSocketTransport::flush_out()
{
    while (!outbox_.empty()) {
        const auto &b = outbox_.front();
        socket_.sendBinaryMessage(
            QByteArray(reinterpret_cast<const char *>(b.data()), static_cast<qsizetype>(b.size())));
        outbox_.pop_front();
    }
}

void WebSocketTransport::send(protocol::ClientMsg msg)
{
    outbox_.push_back(protocol::encode(msg));
    if (connected())
        flush_out();
}

std::optional<client::NetEvent> WebSocketTransport::poll()
{
    if (inbox_.empty())
        return std::nullopt;
    client::NetEvent e = std::move(inbox_.front());
    inbox_.pop_front();
    return e;
}

} // namespace hy::client_qt
