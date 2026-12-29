// `mqtt.sub` and `mqtt.pub` on libmosquitto: each node owns a client whose network thread
// (mosquitto_loop_start) reconnects by itself every 2 s and reports to the node through its
// NodeSender. Texts follow rust:crates/hy-io-mqtt/src/lib.rs.
#include "hy/io_mqtt/nodes.hpp"

#include <unistd.h>

#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>

#include <mosquitto.h>

#include "hy/engine/devices.hpp"
#include "hy/io_mqtt/payload.hpp"

namespace hy::io_mqtt {

namespace {

void init_library()
{
    static std::once_flag once;
    std::call_once(once, [] { mosquitto_lib_init(); });
}

std::atomic<std::uint64_t> next_id{1};

struct Conn
{
    std::string host;
    int port = 1883;
    std::optional<std::string> user;
    int qos = 0;

    static std::expected<Conn, std::string> from_attrs(const Attrs &attrs)
    {
        Conn c;
        const auto b = attrs.find("broker");
        const std::string broker = b == attrs.end() ? "localhost:1883" : to_string(b->second);
        if (const auto colon = broker.rfind(':'); colon != std::string::npos) {
            c.host = broker.substr(0, colon);
            const std::string p = broker.substr(colon + 1);
            char *end = nullptr;
            const unsigned long port = std::strtoul(p.c_str(), &end, 10);
            if (p.empty() || *end != '\0' || port > 65535 || p[0] == '-' || p[0] == '+')
                return std::unexpected("bad broker port in `" + broker + "`");
            c.port = static_cast<int>(port);
        } else {
            c.host = broker;
        }
        if (const auto q = attrs.find("qos"); q != attrs.end() && q->second.is_number()) {
            const std::int64_t qos = q->second.to_i64_lossy();
            if (qos < 0 || qos > 2)
                return std::unexpected("qos must be 0, 1 or 2, got " + std::to_string(qos));
            c.qos = static_cast<int>(qos);
        }
        if (const auto u = attrs.find("user"); u != attrs.end())
            c.user = to_string(u->second);
        return c;
    }
};

struct Msg
{
    enum class Kind { Message, Status } kind = Kind::Message;
    std::string topic;
    std::vector<std::uint8_t> payload;
    std::string status;
};

/// One libmosquitto client and its network thread.
class Client
{
public:
    Client(const Conn &conn, std::optional<std::string> subscribe, NodeSender out)
        : conn_(conn)
        , sub_(std::move(subscribe))
        , out_(std::move(out))
    {
        init_library();
        const std::string id =
            "hydridae-" + std::to_string(::getpid()) + "-" + std::to_string(next_id.fetch_add(1));
        m_ = mosquitto_new(id.c_str(), true, this);
        if (!m_) {
            status(std::string("error: ") + std::strerror(errno));
            return;
        }
        mosquitto_connect_callback_set(m_, &Client::on_connect);
        mosquitto_disconnect_callback_set(m_, &Client::on_disconnect);
        mosquitto_message_callback_set(m_, &Client::on_message);
        const auto retry = static_cast<unsigned>(
            std::chrono::duration_cast<std::chrono::seconds>(devices::reconnect_interval).count());
        mosquitto_reconnect_delay_set(m_, retry, retry, false);
        if (conn_.user) {
            const auto password = devices::secret_from_env("HYD_MQTT_PASSWORD");
            mosquitto_username_pw_set(m_, conn_.user->c_str(), password ? password->c_str() : "");
        }
        const int rc = mosquitto_connect_async(m_, conn_.host.c_str(), conn_.port, 10);
        if (rc != MOSQ_ERR_SUCCESS)
            status("error: " + error_text(rc));
        if (const int lrc = mosquitto_loop_start(m_); lrc != MOSQ_ERR_SUCCESS)
            status("error: " + error_text(lrc));
        else
            looping_ = true;
    }

    ~Client()
    {
        if (!m_)
            return;
        mosquitto_disconnect(m_);
        if (looping_)
            mosquitto_loop_stop(m_, true);
        mosquitto_destroy(m_);
    }

    Client(const Client &) = delete;
    Client &operator=(const Client &) = delete;

    std::optional<std::string> publish(const std::string &topic,
                                       const std::vector<std::uint8_t> &payload, bool retain)
    {
        if (!m_)
            return "publish: no client";
        const int rc =
            mosquitto_publish(m_, nullptr, topic.c_str(), static_cast<int>(payload.size()),
                              payload.data(), conn_.qos, retain);
        if (rc != MOSQ_ERR_SUCCESS)
            return "publish: " + error_text(rc);
        return std::nullopt;
    }

private:
    static std::string error_text(int rc)
    {
        if (rc == MOSQ_ERR_ERRNO)
            return std::strerror(errno);
        return mosquitto_strerror(rc);
    }

    void status(std::string s) { out_.send_value(Msg{Msg::Kind::Status, {}, {}, std::move(s)}); }

    static void on_connect(mosquitto *m, void *self_, int rc)
    {
        auto *self = static_cast<Client *>(self_);
        if (rc != 0) {
            self->status(std::string("error: ") + mosquitto_connack_string(rc));
            return;
        }
        if (self->sub_) {
            const int s = mosquitto_subscribe(m, nullptr, self->sub_->c_str(), self->conn_.qos);
            if (s != MOSQ_ERR_SUCCESS)
                self->status("error: subscribe: " + error_text(s));
        }
        self->status("connected");
    }

    static void on_disconnect(mosquitto *, void *self_, int rc)
    {
        if (rc != 0) // 0: we asked for it
            static_cast<Client *>(self_)->status("error: connection lost: " + error_text(rc));
    }

    static void on_message(mosquitto *, void *self_, const mosquitto_message *m)
    {
        auto *self = static_cast<Client *>(self_);
        const auto *p = static_cast<const std::uint8_t *>(m->payload);
        self->out_.send_value(Msg{Msg::Kind::Message,
                                  m->topic ? m->topic : "",
                                  std::vector<std::uint8_t>(p, p + (p ? m->payloadlen : 0)),
                                  {}});
    }

    Conn conn_;
    std::optional<std::string> sub_;
    NodeSender out_;
    mosquitto *m_ = nullptr;
    bool looping_ = false;
};

void status(Ctx &ctx, const std::string &s, std::size_t outlet)
{
    if (s.starts_with("error"))
        ctx.error(s);
    else
        ctx.clear_error();
    ctx.set_status(s);
    ctx.emit(outlet, Value::symbol(s.substr(0, s.find(':'))));
}

class Sub final : public Node
{
public:
    Sub(Conn c, std::string topic)
        : conn_(std::move(c))
        , topic_(std::move(topic))
    {}
    void on_start(Ctx &ctx) override
    {
        ctx.set_status("connecting");
        client_ = std::make_unique<Client>(conn_, topic_, ctx.sender());
    }
    void on_async(Ctx &ctx, AsyncMsg msg) override
    {
        const Msg *m = payload_cast<Msg>(msg);
        if (!m)
            return;
        if (m->kind == Msg::Kind::Message) {
            ctx.emit(1, Value::symbol(m->topic));
            ctx.emit(0, decode(m->payload));
        } else {
            status(ctx, m->status, 2);
        }
    }
    void on_stop() override { client_.reset(); }

private:
    Conn conn_;
    std::string topic_;
    std::unique_ptr<Client> client_;
};

class Pub final : public Node
{
public:
    Pub(Conn c, std::string topic, bool retain)
        : conn_(std::move(c))
        , topic_(std::move(topic))
        , retain_(retain)
    {}
    void on_start(Ctx &ctx) override
    {
        ctx.set_status("connecting");
        client_ = std::make_unique<Client>(conn_, std::nullopt, ctx.sender());
    }
    void on_input(Ctx &ctx, std::size_t inlet, Value v) override
    {
        if (inlet == 1) {
            topic_ = to_string(v);
            return;
        }
        if (!client_)
            return;
        auto payload = encode(v);
        if (!payload) {
            ctx.error(payload.error());
            return;
        }
        if (auto e = client_->publish(topic_, *payload, retain_))
            ctx.error(*e);
    }
    void on_async(Ctx &ctx, AsyncMsg msg) override
    {
        if (const Msg *m = payload_cast<Msg>(msg); m && m->kind == Msg::Kind::Status)
            status(ctx, m->status, 0);
    }
    void on_stop() override { client_.reset(); }

private:
    Conn conn_;
    std::string topic_;
    bool retain_;
    std::unique_ptr<Client> client_;
};

std::expected<std::string, std::string> topic_arg(std::span<const Value> args)
{
    if (args.empty())
        return std::unexpected("topic expected");
    if (const StringPtr *s = args[0].get_if<StringPtr>())
        return *s ? **s : std::string();
    return to_string(args[0]);
}

} // namespace

void register_nodes(Registry &registry)
{
    NodeDoc sub("mqtt.sub", "net",
                "Subscribes to an MQTT topic (wildcards + and # allowed). Outputs the payload "
                "(JSON → values), the topic and the connection status. @broker host:port @qos "
                "@user (password: HYD_MQTT_PASSWORD).");
    sub.args = "<topic> [@broker localhost:1883]";
    registry.add(std::move(sub),
                 [](std::span<const Value> args,
                    const Attrs &attrs) -> std::expected<Instance, std::string> {
                     auto conn = Conn::from_attrs(attrs);
                     if (!conn)
                         return std::unexpected(conn.error());
                     auto topic = topic_arg(args);
                     if (!topic)
                         return std::unexpected(topic.error());
                     return Instance::make<Sub>(
                         Ports{}
                             .outlet("payload", PortType::Any, "the message")
                             .outlet("topic", PortType::Symbol, "the topic")
                             .outlet("status", PortType::Symbol, "connected, error"),
                         std::move(*conn), std::move(*topic));
                 });
    NodeDoc pub("mqtt.pub", "net",
                "Publishes inputs to an MQTT topic: text as is, numbers/lists/dicts as JSON. Right "
                "inlet changes the topic. @retain @qos @broker.");
    pub.args = "<topic> [@retain] [@broker localhost:1883]";
    registry.add(std::move(pub),
                 [](std::span<const Value> args,
                    const Attrs &attrs) -> std::expected<Instance, std::string> {
                     auto conn = Conn::from_attrs(attrs);
                     if (!conn)
                         return std::unexpected(conn.error());
                     auto topic = topic_arg(args);
                     if (!topic)
                         return std::unexpected(topic.error());
                     const auto r = attrs.find("retain");
                     return Instance::make<Pub>(
                         Ports{}
                             .hot("payload", PortType::Any, "the message")
                             .cold("topic", PortType::Any, "the topic")
                             .outlet("status", PortType::Symbol, "connected, error"),
                         std::move(*conn), std::move(*topic),
                         r != attrs.end() && r->second.is_truthy());
                 });
}

} // namespace hy::io_mqtt
