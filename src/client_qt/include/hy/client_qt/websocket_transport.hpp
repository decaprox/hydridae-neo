// The QWebSocket transport of the client session (04-protocol-server §1, §9; the Rust equivalent
// is hy-editor/src/net.rs). It lives in the Qt thread: the socket's signals fill an inbox that
// `poll()` empties (the GUI polls once per frame).
#pragma once

#include <deque>
#include <string>

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>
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
    /// Connects to `addr` and sends `hello` as soon as the socket is open, then `options` (X-41)
    /// when given. `Packed` frames are unpacked here: the session never sees them.
    WebSocketTransport(const QString &addr, protocol::Hello hello,
                       std::optional<protocol::Options> options = std::nullopt,
                       QObject *parent = nullptr);
    ~WebSocketTransport() override;

    /// Sends now, or when the connection is up (messages sent before it are kept in order).
    void send(protocol::ClientMsg msg) override;
    std::optional<client::NetEvent> poll() override;
    bool connected() const { return socket_.state() == QAbstractSocket::ConnectedState; }

    /// X-46: how a dead link is told from a quiet one. No connection after `connect_ms`, or
    /// nothing at all from the engine (it answers the pings) for `silence_ms`: the connection is
    /// closed with a NetClosed saying so.
    struct Timing
    {
        int connect_ms = 5000;
        int ping_ms = 2000;
        int silence_ms = 6000;
    };
    void set_timing(Timing t) { timing_ = t; }

Q_SIGNALS:
    /// Something is there to `poll()` (a GUI may wake up on it).
    void readable();

private:
    void on_connected();
    void flush_out();
    void watch();
    void fail(const std::string &why);

    QWebSocket socket_;
    void on_frame(const QByteArray &b);

    protocol::Hello hello_;
    std::optional<protocol::Options> options_;
    std::deque<std::vector<std::uint8_t>> outbox_; // before the socket is open
    std::deque<client::NetEvent> inbox_;
    bool closed_ = false;
    Timing timing_;
    QTimer watch_;
    QElapsedTimer since_open_, heard_, pinged_;
};

} // namespace hy::client_qt
