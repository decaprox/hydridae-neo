// The QWebSocket transport of the client session (04-protocol-server §1, §9; the Rust equivalent
// is hy-editor/src/net.rs). It lives in the Qt thread: the socket's signals fill an inbox that
// `poll()` empties (the GUI polls once per frame).
#pragma once

#include <deque>
#include <string>

#include <QObject>
#include <QString>
#include <QWebSocket>

#include "hy/client/session.hpp"

namespace hy::client_qt {

/// `host:port` -> `ws://host:port`; `host` -> `ws://host:7477`; full `ws://`/`wss://` URLs are
/// kept.
QString normalize_url(const QString &addr);

class WebSocketTransport : public QObject, public client::Transport
{
    Q_OBJECT
public:
    /// Connects to `addr` and sends `hello` as soon as the socket is open.
    WebSocketTransport(const QString &addr, protocol::Hello hello, QObject *parent = nullptr);
    ~WebSocketTransport() override;

    /// Sends now, or when the connection is up (messages sent before it are kept in order).
    void send(protocol::ClientMsg msg) override;
    std::optional<client::NetEvent> poll() override;
    bool connected() const { return socket_.state() == QAbstractSocket::ConnectedState; }

Q_SIGNALS:
    /// Something is there to `poll()` (a GUI may wake up on it).
    void readable();

private:
    void on_connected();
    void flush_out();

    QWebSocket socket_;
    protocol::Hello hello_;
    std::deque<std::vector<std::uint8_t>> outbox_; // before the socket is open
    std::deque<client::NetEvent> inbox_;
    bool closed_ = false;
};

} // namespace hy::client_qt
