// The session server: QWebSocketServer in front of the Hub (04-protocol-server §1, §4, §8, §10;
// rust:crates/hy-server/src/lib.rs).
//
// Threads: the engine runs on its own thread (`run_engine`); every client message is executed
// there through EngineHandle::call, so the Hub and the engine are only touched from that thread.
// The Server and its sockets live in the Qt thread. A client's messages go through a SendQueue
// with priorities (control first, merged values, data and video only on an idle socket).
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <QHostAddress>
#include <QObject>
#include <QTimer>

#include "hy/engine/engine.hpp"
#include "hy/hub/hub.hpp"
#include "hy/server/send_queue.hpp"

class QTcpServer;
class QWebSocket;
class QWebSocketServer;

namespace hy::server {

struct ServerConfig
{
    /// If set, clients must present this token in `Hello` (compared in constant time).
    std::optional<std::string> token;
    /// Clients from these networks join without the token (address, prefix length).
    std::vector<std::pair<QHostAddress, int>> trusted;
    /// At most this many clients at once; the next one is rejected.
    std::size_t max_clients = 32;
    /// How long a new connection may stay silent before its `Hello`.
    std::chrono::milliseconds hello_timeout{5000};
    /// The limit of an incoming message (a snapshot of a big patch, video frames, arrays).
    std::size_t max_message = std::size_t{64} << 20;
    /// Fall behind by this many bytes of control messages and the client is disconnected.
    std::size_t control_limit = std::size_t{256} << 20;
    /// X-46: every client is pinged this often; one silent (no message, no pong) for `silence` is
    /// dropped, so a client cut off without a goodbye does not keep the edit lock. Zero: off.
    std::chrono::milliseconds ping_period{5000};
    std::chrono::milliseconds silence{15000};
    /// Lines for the engine's log: connections refused (empty: none).
    std::function<void(const std::string &)> log{};
};

/// Networks for ServerConfig::trusted from text: addresses or subnets separated by spaces or
/// commas ("127.0.0.1 ::1 192.168.1.0/24"); `loopback` is 127.0.0.0/8 and ::1. An error names
/// the first one that does not parse.
std::expected<std::vector<std::pair<QHostAddress, int>>, std::string>
parse_trusted(std::string_view text);
/// Whether an address is in one of the networks (an IPv4-mapped IPv6 address as IPv4).
bool is_trusted(const std::vector<std::pair<QHostAddress, int>> &nets, const QHostAddress &addr);

/// How often subscription values and logs are flushed to clients.
inline constexpr std::chrono::milliseconds flush_period{16};

/// Runs the engine on the current thread until `stop`, forwarding its events to the hub.
void run_engine(Engine &engine, hub::Hub &hub, const std::atomic<bool> &stop);

class Server : public QObject
{
    Q_OBJECT
public:
    /// `hub` and `engine` must outlive the server; the hub is only used on the engine thread.
    Server(hub::Hub &hub, EngineHandle engine, ServerConfig config, QObject *parent = nullptr);
    ~Server() override;

    bool listen(const QHostAddress &address, quint16 port);
    quint16 port() const;
    QString error() const;
    /// Stops listening and disconnects every client; they leave the hub (the engine thread must
    /// still be running to hear it). The destructor does the same.
    void close_clients();
    /// The number of clients that passed the handshake.
    std::size_t client_count() const noexcept { return clients_; }

private Q_SLOTS:
    void on_new_connection();

private:
    struct Conn;
    class Outbox;
    void on_binary(Conn &c, const QByteArray &frame);
    void on_hello(Conn &c, protocol::Hello hello);
    void reject(Conn &c, std::string reason);
    void drain(std::uint64_t id);
    void drop(std::uint64_t id, const QString &why);
    Conn *find(std::uint64_t id);

    hub::Hub *hub_;
    EngineHandle engine_;
    ServerConfig config_;
    QWebSocketServer *ws_;
    /// X-41: the server takes the TCP connections itself and hands them to `ws_`, to know each
    /// one's descriptor (what the kernel has not sent yet); by peer, until the handshake is done.
    QTcpServer *tcp_;
    std::map<std::pair<QString, quint16>, qintptr> accepted_;
    QTimer ticker_;
    QTimer pinger_; // X-46
    std::map<std::uint64_t, std::unique_ptr<Conn>> conns_;
    std::size_t clients_ = 0;
    static std::atomic<std::uint64_t> next_client_;
};

} // namespace hy::server
