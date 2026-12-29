// `http.request` (QNetworkAccessManager), `http.server` (a minimal HTTP/1.1 on QTcpServer: no
// QtHttpServer, 01 §4) and `ws.client` (QWebSocket), all on the IO thread. Texts follow
// rust:crates/hy-io-net/src/lib.rs.
#include "hy/io_net/nodes.hpp"

#include <algorithm>
#include <cctype>
#include <deque>
#include <memory>
#include <mutex>

#include <QHostAddress>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTcpServer>
#include <QTcpSocket>
#include <QWebSocket>

#include "hy/io_net/body.hpp"
#include "hy/io_runtime/mailbox.hpp"
#include "hy/io_runtime/qt_task.hpp"

namespace hy::io_net {

namespace {

std::string text_arg(const Value &v)
{
    if (const StringPtr *s = v.get_if<StringPtr>())
        return *s ? **s : std::string();
    return to_string(v);
}

QByteArray qbytes(const Bytes &b)
{
    return QByteArray(reinterpret_cast<const char *>(b.data()), static_cast<qsizetype>(b.size()));
}

Bytes bytes_of(const QByteArray &a)
{
    const auto *p = reinterpret_cast<const std::uint8_t *>(a.constData());
    return Bytes(p, p + a.size());
}

// ------------------------------------------------------------------------------ http.request

struct Request
{
    std::string url, method;
    std::chrono::milliseconds timeout;
    std::optional<Body> body;
};

struct HttpMsg
{
    bool ok = false;
    int status = 0;
    Bytes body;
    std::string error;
};

constexpr qint64 max_response = qint64{16} << 20;

class HttpTask final : public io::QtTask
{
public:
    explicit HttpTask(std::shared_ptr<io::Mailbox<Request>> box)
        : box_(std::move(box))
    {}

private:
    void on_start() override
    {
        nam_ = std::make_unique<QNetworkAccessManager>();
        box_->attach(nam_.get(), [this](Request r) { request(std::move(r)); });
    }
    void on_stop() override
    {
        box_->detach();
        nam_.reset(); // aborts what is in flight
    }

    void request(Request r)
    {
        QNetworkRequest req{QUrl(QString::fromStdString(r.url))};
        req.setTransferTimeout(static_cast<int>(r.timeout.count()));
        QByteArray data;
        if (r.body) {
            req.setHeader(QNetworkRequest::ContentTypeHeader,
                          r.body->json ? "application/json" : "text/plain");
            data = qbytes(r.body->bytes);
        }
        QNetworkReply *reply =
            nam_->sendCustomRequest(req, QByteArray::fromStdString(r.method), data);
        QObject::connect(reply, &QNetworkReply::finished, [this, reply] {
            reply->deleteLater();
            const QVariant code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute);
            if (code.isValid()) { // an HTTP answer, whatever its status
                if (reply->bytesAvailable() > max_response) {
                    send(HttpMsg{false, 0, {}, "response body larger than 16 MiB"});
                    return;
                }
                send(HttpMsg{true, code.toInt(), bytes_of(reply->readAll()), {}});
            } else {
                send(HttpMsg{false, 0, {}, reply->errorString().toStdString()});
            }
        });
    }

    std::shared_ptr<io::Mailbox<Request>> box_;
    std::unique_ptr<QNetworkAccessManager> nam_;
};

class HttpRequest final : public Node
{
public:
    HttpRequest(std::string url, std::string method, std::chrono::milliseconds timeout)
        : url_(std::move(url))
        , method_(std::move(method))
        , timeout_(timeout)
    {}

    void on_start(Ctx &ctx) override { ctx.spawn(std::make_unique<HttpTask>(box_)); }

    void on_input(Ctx &ctx, std::size_t, Value v) override
    {
        if (v.get_if<Bang>()) {
            start(ctx, std::nullopt);
            return;
        }
        if (const std::string t = text_arg(v);
            t.starts_with("http://") || t.starts_with("https://")) {
            url_ = t;
            start(ctx, std::nullopt);
            return;
        }
        auto body = encode_body(v);
        if (!body)
            ctx.error(body.error());
        else
            start(ctx, std::move(*body));
    }

    void on_async(Ctx &ctx, AsyncMsg msg) override
    {
        const HttpMsg *m = payload_cast<HttpMsg>(msg);
        if (!m)
            return;
        if (!m->ok) {
            ctx.set_status("error");
            ctx.error(m->error);
            return;
        }
        ctx.set_status("HTTP " + std::to_string(m->status));
        if (m->status >= 400)
            ctx.error("HTTP " + std::to_string(m->status));
        else
            ctx.clear_error();
        ctx.emit(1, Value::from(m->status));
        ctx.emit(0, decode_body(m->body));
    }

private:
    void start(Ctx &ctx, std::optional<Body> body)
    {
        const std::string method = body && method_ == "GET" ? "POST" : method_;
        ctx.set_status(method + " \xe2\x80\xa6");
        box_->push(Request{url_, method, timeout_, std::move(body)});
    }

    std::string url_, method_;
    std::chrono::milliseconds timeout_;
    std::shared_ptr<io::Mailbox<Request>> box_ = io::Mailbox<Request>::make();
};

// ------------------------------------------------------------------------------ http.server

/// The value served to GET, shared between the node and the IO thread.
struct Current
{
    std::mutex m;
    Body body{Bytes{'n', 'u', 'l', 'l'}, true};
};

struct Incoming
{
    std::string method, path;
    Bytes body;
};

struct ServerStatus
{
    std::string text;
    bool error = false;
};

constexpr qsizetype max_request = qsizetype{16} << 20;

class ServerTask final : public io::QtTask
{
public:
    ServerTask(std::string host, std::uint16_t port, std::shared_ptr<Current> current)
        : host_(std::move(host))
        , port_(port)
        , current_(std::move(current))
    {}

private:
    void on_start() override
    {
        server_ = std::make_unique<QTcpServer>();
        const std::string bind = host_ + ":" + std::to_string(port_);
        QHostAddress addr;
        if (host_ == "localhost")
            addr = QHostAddress::LocalHost;
        else if (!addr.setAddress(QString::fromStdString(host_))) {
            send(ServerStatus{"cannot listen on " + bind + ": invalid address", true});
            return;
        }
        if (!server_->listen(addr, port_)) {
            send(ServerStatus{
                "cannot listen on " + bind + ": " + server_->errorString().toStdString(), true});
            return;
        }
        send(ServerStatus{"listening on " + bind, false});
        QObject::connect(server_.get(), &QTcpServer::newConnection, [this] {
            while (QTcpSocket *s = server_->nextPendingConnection())
                serve(s);
        });
    }
    void on_stop() override { server_.reset(); } // its sockets are its children

    void serve(QTcpSocket *s)
    {
        auto buf = std::make_shared<QByteArray>();
        QObject::connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
        QObject::connect(s, &QTcpSocket::readyRead, s, [this, s, buf] {
            buf->append(s->readAll());
            if (buf->size() > max_request) {
                s->abort();
                return;
            }
            const auto end = buf->indexOf("\r\n\r\n");
            if (end < 0)
                return;
            const QByteArray head = buf->left(end);
            const QList<QByteArray> lines = head.split('\n');
            const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
            if (first.size() < 2) {
                s->abort();
                return;
            }
            qsizetype length = 0;
            for (qsizetype i = 1; i < lines.size(); ++i) {
                const QByteArray line = lines[i].trimmed();
                const auto colon = line.indexOf(':');
                if (colon > 0 && line.left(colon).trimmed().toLower() == "content-length")
                    length = line.mid(colon + 1).trimmed().toLongLong();
            }
            if (buf->size() < end + 4 + length)
                return; // the body is still coming
            const std::string method = first[0].toStdString();
            const std::string path = first[1].toStdString();
            const QByteArray body = buf->mid(end + 4, length);
            Body reply{Bytes{'{', '"', 'o', 'k', '"', ':', 't', 'r', 'u', 'e', '}'}, true};
            if (method == "GET") {
                std::lock_guard lock(current_->m);
                reply = current_->body;
            }
            QByteArray out = "HTTP/1.1 200 OK\r\nContent-Type: ";
            out += reply.json ? "application/json" : "text/plain; charset=utf-8";
            out += "\r\nContent-Length: " + QByteArray::number(qint64(reply.bytes.size()));
            out += "\r\nConnection: close\r\n\r\n";
            out += qbytes(reply.bytes);
            s->write(out);
            s->disconnectFromHost();
            buf->clear();
            if (method != "GET")
                send(Incoming{method, path, bytes_of(body)});
        });
    }

    std::string host_;
    std::uint16_t port_;
    std::shared_ptr<Current> current_;
    std::unique_ptr<QTcpServer> server_;
};

class HttpServer final : public Node
{
public:
    HttpServer(std::string host, std::uint16_t port)
        : host_(std::move(host))
        , port_(port)
    {}
    void on_start(Ctx &ctx) override
    {
        ctx.spawn(std::make_unique<ServerTask>(host_, port_, current_));
    }
    void on_input(Ctx &ctx, std::size_t, Value v) override
    {
        auto b = encode_body(v);
        if (!b) {
            ctx.error(b.error());
            return;
        }
        std::lock_guard lock(current_->m);
        current_->body = std::move(*b);
    }
    void on_async(Ctx &ctx, AsyncMsg msg) override
    {
        if (const Incoming *in = payload_cast<Incoming>(msg)) {
            ctx.emit(2, Value::symbol(in->method));
            ctx.emit(1, Value::symbol(in->path));
            ctx.emit(0, decode_body(in->body));
        } else if (const ServerStatus *st = payload_cast<ServerStatus>(msg)) {
            if (st->error)
                ctx.error(st->text);
            else
                ctx.set_status(st->text);
        }
    }

private:
    std::string host_;
    std::uint16_t port_;
    std::shared_ptr<Current> current_ = std::make_shared<Current>();
};

// ------------------------------------------------------------------------------ ws.client

struct WsOut
{
    bool binary = false;
    Bytes data;
};

struct WsMsg
{
    bool status = false;
    Value data;
    std::string text;
};

class WsTask final : public io::QtTask
{
public:
    WsTask(std::string url, std::shared_ptr<io::Mailbox<WsOut>> box)
        : url_(std::move(url))
        , box_(std::move(box))
    {}

private:
    void on_start() override
    {
        context_ = std::make_unique<QObject>();
        box_->attach(context_.get(), [this](WsOut m) {
            queue_.push_back(std::move(m));
            flush();
        });
        open();
    }
    void on_stop() override
    {
        box_->detach();
        if (ws_)
            ws_->disconnect(); // no more signals: a closing socket must not reconnect
        ws_.reset();
        context_.reset();
    }

    void status(std::string s) { send(WsMsg{true, {}, std::move(s)}); }

    void open()
    {
        connected_ = false;
        ws_ = std::make_unique<QWebSocket>();
        QObject::connect(ws_.get(), &QWebSocket::connected, [this] {
            connected_ = true;
            status("connected");
            flush();
        });
        QObject::connect(ws_.get(), &QWebSocket::textMessageReceived, [this](const QString &t) {
            const QByteArray u = t.toUtf8();
            send(WsMsg{false, decode_body(bytes_of(u)), {}});
        });
        QObject::connect(
            ws_.get(), &QWebSocket::binaryMessageReceived,
            [this](const QByteArray &b) { send(WsMsg{false, Value::bytes(bytes_of(b)), {}}); });
        QObject::connect(ws_.get(), &QWebSocket::errorOccurred,
                         [this](QAbstractSocket::SocketError) {
                             if (connected_)
                                 return; // `disconnected` follows
                             status("error: " + ws_->errorString().toStdString());
                             lost();
                         });
        QObject::connect(ws_.get(), &QWebSocket::disconnected, [this] { lost(); });
        ws_->open(QUrl(QString::fromStdString(url_)));
    }

    void lost()
    {
        if (reconnect_pending())
            return; // already handled (error and disconnected both report)
        connected_ = false;
        status("disconnected");
        if (ws_) {
            ws_->disconnect();
            ws_.release()->deleteLater(); // not inside its own signal
        }
        reconnect_later([this] { open(); });
    }

    void flush()
    {
        if (!connected_ || !ws_)
            return;
        for (WsOut &m : queue_) {
            if (m.binary)
                ws_->sendBinaryMessage(qbytes(m.data));
            else
                ws_->sendTextMessage(QString::fromUtf8(qbytes(m.data)));
        }
        queue_.clear();
    }

    std::string url_;
    std::shared_ptr<io::Mailbox<WsOut>> box_;
    std::unique_ptr<QObject> context_;
    std::unique_ptr<QWebSocket> ws_;
    std::deque<WsOut> queue_; // waits for a connection, as Rust's channel did
    bool connected_ = false;
};

class WsClient final : public Node
{
public:
    explicit WsClient(std::string url)
        : url_(std::move(url))
    {}
    void on_start(Ctx &ctx) override { ctx.spawn(std::make_unique<WsTask>(url_, box_)); }
    void on_input(Ctx &ctx, std::size_t, Value v) override
    {
        if (const BytesPtr *b = v.get_if<BytesPtr>()) {
            box_->push(WsOut{true, *b ? **b : Bytes{}});
            return;
        }
        auto body = encode_body(v);
        if (!body) {
            ctx.error(body.error());
            return;
        }
        box_->push(WsOut{false, std::move(body->bytes)});
    }
    void on_async(Ctx &ctx, AsyncMsg msg) override
    {
        const WsMsg *m = payload_cast<WsMsg>(msg);
        if (!m)
            return;
        if (!m->status) {
            ctx.emit(0, m->data);
            return;
        }
        const std::string &s = m->text;
        if (s.starts_with("error"))
            ctx.error(s);
        else
            ctx.clear_error();
        ctx.set_status(s);
        ctx.emit(1, Value::symbol(s.substr(0, s.find(':'))));
    }

private:
    std::string url_;
    std::shared_ptr<io::Mailbox<WsOut>> box_ = io::Mailbox<WsOut>::make();
};

std::string upper(std::string s)
{
    std::ranges::transform(s, s.begin(),
                           [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return s;
}

} // namespace

void register_nodes(Registry &registry)
{
    NodeDoc req("http.request", "net",
                "HTTP request. Bang requests the URL; a URL symbol changes it and requests; any "
                "other value is sent as the body (POST unless @method). Outputs the body (JSON → "
                "values) and the status code.");
    req.args = "<url> [@method GET] [@timeout 10]";
    registry.add(std::move(req),
                 [](std::span<const Value> args,
                    const Attrs &attrs) -> std::expected<Instance, std::string> {
                     if (args.empty())
                         return std::unexpected("url expected");
                     const auto m = attrs.find("method");
                     std::string method = m == attrs.end() ? "GET" : upper(to_string(m->second));
                     double secs = 10.0;
                     if (const auto t = attrs.find("timeout"); t != attrs.end())
                         secs = t->second.as_f64().value_or(10.0);
                     secs = std::max(secs, 0.1);
                     return Instance::make<HttpRequest>(
                         Ports{}
                             .hot("in", PortType::Any, "bang, url, or body")
                             .outlet("body", PortType::Any, "the body, JSON as values")
                             .outlet("status", PortType::Int, "HTTP status code"),
                         text_arg(args[0]), std::move(method),
                         std::chrono::milliseconds(static_cast<std::int64_t>(secs * 1000.0)));
                 });
    NodeDoc server("http.server", "net",
                   "Tiny REST endpoint: POST/PUT bodies are output (with path and method); GET "
                   "answers with the last value given to the inlet. @bind 0.0.0.0");
    server.args = "<port> [@bind 0.0.0.0]";
    registry.add(std::move(server),
                 [](std::span<const Value> args,
                    const Attrs &attrs) -> std::expected<Instance, std::string> {
                     if (args.empty() || !args[0].is_number())
                         return std::unexpected("port expected");
                     const std::int64_t port = args[0].to_i64_lossy();
                     if (port < 0 || port > 65535)
                         return std::unexpected("port expected");
                     const auto b = attrs.find("bind");
                     return Instance::make<HttpServer>(
                         Ports{}
                             .hot("state", PortType::Any, "value served to GET requests")
                             .outlet("body", PortType::Any, "the body, JSON as values")
                             .outlet("path", PortType::Symbol, "path of the request")
                             .outlet("method", PortType::Symbol, "POST or PUT"),
                         b == attrs.end() ? std::string("0.0.0.0") : to_string(b->second),
                         static_cast<std::uint16_t>(port));
                 });
    NodeDoc ws("ws.client", "net",
               "WebSocket client: sends inputs (text, JSON, bytes), outputs received messages "
               "(JSON → values); reconnects.");
    ws.args = "<ws://host:port/path>";
    registry.add(
        std::move(ws),
        [](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
            if (args.empty())
                return std::unexpected("url expected");
            return Instance::make<WsClient>(
                Ports{}
                    .hot("send", PortType::Any, "text, bytes or a value to send as JSON")
                    .outlet("message", PortType::Any, "what was received")
                    .outlet("status", PortType::Symbol, "connected, disconnected, error"),
                text_arg(args[0]));
        });
    register_mdns_nodes(registry);
}

} // namespace hy::io_net
