#include "hy/editor_widgets/python_lsp.hpp"

#include "hy/protocol/jedi_server.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcessEnvironment>
#include <QSignalBlocker>
#include <QStandardPaths>

namespace hy::editor_widgets {

namespace {

/// A language server of our own: enough of LSP for completion, on jedi.
using protocol::jedi_server;

constexpr int initialize_id = 1;

} // namespace

PythonLsp::PythonLsp(QObject *parent)
    : QObject(parent)
{
    connect(&proc_, &QProcess::readyReadStandardOutput, this, &PythonLsp::on_output);
    // a server that does not start or stops before it answered `initialize` (a pylsp whose
    // environment is gone, python3 without jedi): the next one is tried
    connect(&proc_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError err) {
        if (err == QProcess::FailedToStart)
            QMetaObject::invokeMethod(this, [this] { gone(); }, Qt::QueuedConnection);
    });
    connect(&proc_, &QProcess::finished, this, [this](int, QProcess::ExitStatus) {
        QMetaObject::invokeMethod(this, [this] { gone(); }, Qt::QueuedConnection);
    });
}

void PythonLsp::gone()
{
    if (proc_.state() != QProcess::NotRunning)
        return;
    const bool was_ready = std::exchange(ready_, false);
    buffer_.clear();
    if (!was_ready && !candidates_.isEmpty()) {
        launch_next();
        return;
    }
    failed_ = true; // nothing works: no completion
    if (auto done = std::exchange(done_, nullptr))
        done({});
    if (auto hd = std::exchange(hover_done_, nullptr))
        hd({});
}

PythonLsp::~PythonLsp()
{
    if (proc_.state() != QProcess::NotRunning) {
        disconnect(&proc_, nullptr, this, nullptr);
        if (ready_) {
            send(QJsonObject{{"jsonrpc", "2.0"}, {"id", next_id_++}, {"method", "shutdown"}});
            send(QJsonObject{{"jsonrpc", "2.0"}, {"method", "exit"}});
        }
        proc_.closeWriteChannel();
        if (!proc_.waitForFinished(500))
            proc_.kill();
        proc_.waitForFinished(500);
    }
}

QString PythonLsp::prelude()
{
    // what `_Inline` puts in the namespace of an inline node (python/hydridae/__init__.py)
    return QStringLiteral(
        "import hydridae\n"
        "from hydridae import emit, post, error, schedule, now, inlet, bang, Quantity, Waveform\n"
        "args: list = []\n"
        "attrs: dict = {}\n"
        "state: dict = {}\n");
}

void PythonLsp::start()
{
    started_ = true;
    // the engine's own server when it has one: its Python, its venv, its packages (X-34)
    if (engine_allowed_ && remote_ && !remote_->lsp_refused && remote_->supports_panel_batch()) {
        remote_active_ = true;
        server_ = QStringLiteral("on the engine");
        send_initialize();
        next_id_ = initialize_id + 1;
        return;
    }
    if (!sdk_dir_.isValid()) {
        failed_ = true;
        return;
    }
    QDir(sdk_dir_.path()).mkpath(QStringLiteral("hydridae"));
    QFile sdk(sdk_dir_.path() + QStringLiteral("/hydridae/__init__.py"));
    if (sdk.open(QIODevice::WriteOnly)) {
        const std::string_view text = sdk_source();
        sdk.write(text.data(), static_cast<qint64>(text.size()));
    }
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    const QString path = env.value(QStringLiteral("PYTHONPATH"));
    env.insert(QStringLiteral("PYTHONPATH"),
               path.isEmpty() ? sdk_dir_.path() : sdk_dir_.path() + QLatin1Char(':') + path);
    proc_.setProcessEnvironment(env);
    proc_.setProcessChannelMode(QProcess::SeparateChannels);
    proc_.setReadChannel(QProcess::StandardOutput);
    proc_.setStandardErrorFile(QProcess::nullDevice());

    if (const QString own = env.value(QStringLiteral("HY_PYTHON_LSP")); !own.isEmpty())
        candidates_.push_back(QProcess::splitCommand(own));
    else if (!command_.trimmed().isEmpty())
        candidates_.push_back(QProcess::splitCommand(command_));
    for (const char *name : {"pylsp", "jedi-language-server"})
        if (const QString p = QStandardPaths::findExecutable(QString::fromLatin1(name));
            !p.isEmpty())
            candidates_.push_back({p});
    if (const QString py = QStandardPaths::findExecutable(QStringLiteral("python3")); !py.isEmpty())
        candidates_.push_back({py, QStringLiteral("-c"), QString::fromUtf8(jedi_server)});
    launch_next();
}

void PythonLsp::launch_next()
{
    if (candidates_.isEmpty()) {
        failed_ = true;
        if (auto done = std::exchange(done_, nullptr))
            done({});
        if (auto hd = std::exchange(hover_done_, nullptr))
            hd({});
        return;
    }
    QStringList command = candidates_.takeFirst();
    server_ = command.size() > 2 && command[1] == QStringLiteral("-c")
                  ? command[0] + QStringLiteral(" (jedi, built in)")
                  : command.join(QLatin1Char(' '));
    proc_.start(command.takeFirst(), command);
    send_initialize();
}

void PythonLsp::send_initialize()
{
    send(QJsonObject{
        {"jsonrpc", "2.0"},
        {"id", initialize_id},
        {"method", "initialize"},
        {"params",
         QJsonObject{
             {"processId", static_cast<qint64>(QCoreApplication::applicationPid())},
             {"rootUri", QJsonValue::Null},
             {"capabilities",
              QJsonObject{{"textDocument",
                           QJsonObject{{"completion", QJsonObject{{"completionItem",
                                                                   QJsonObject{{"snippetSupport",
                                                                                false}}}}}}}}}}}});
    next_id_ = initialize_id + 1;
}

void PythonLsp::send(const QJsonObject &message)
{
    const QByteArray body = QJsonDocument(message).toJson(QJsonDocument::Compact);
    if (remote_active_) { // through the session, to the server on the engine's machine (X-34)
        remote_->lsp_send(body.toStdString());
        return;
    }
    proc_.write("Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
}

void PythonLsp::configure(const QString &command, bool engine_allowed)
{
    if (command == command_ && engine_allowed == engine_allowed_)
        return;
    command_ = command;
    engine_allowed_ = engine_allowed;
    restart();
}

void PythonLsp::restart()
{
    if (proc_.state() != QProcess::NotRunning) { // quietly: its end is not a failure to report
        const QSignalBlocker quiet(&proc_);
        proc_.kill();
        proc_.waitForFinished(500);
    }
    remote_active_ = false;
    started_ = ready_ = failed_ = false;
    candidates_.clear();
    buffer_.clear();
    server_.clear();
    pending_.reset();
    hover_pending_.reset();
    hover_done_ = nullptr;
    version_ = 0; // the new server has opened no document yet
    if (auto done = std::exchange(done_, nullptr))
        done({});
}

void PythonLsp::set_remote(client::Session *session)
{
    if (session == remote_)
        return;
    remote_ = session;
    if (remote_active_) { // the engine it talked to is gone: start again on the next request
        remote_active_ = false;
        started_ = ready_ = failed_ = false;
    }
}

void PythonLsp::poll()
{
    if (!remote_active_ || !remote_)
        return;
    if (remote_->lsp_refused) { // the engine runs no language server: one of our own
        remote_active_ = false;
        started_ = ready_ = false;
        if (done_ || pending_)
            start();
        return;
    }
    while (!remote_->lsp_in.empty()) {
        const QJsonDocument doc =
            QJsonDocument::fromJson(QByteArray::fromStdString(remote_->lsp_in.front()));
        remote_->lsp_in.pop_front();
        if (doc.isObject())
            on_message(doc.object());
    }
}

QString PythonLsp::uri() const
{
    return remote_active_
               ? QStringLiteral("file:///hydridae/node.py")
               : QStringLiteral("file://") + sdk_dir_.path() + QStringLiteral("/node.py");
}

void PythonLsp::complete(const QString &code, int line, int column,
                         std::function<void(QList<CompletionItem>)> done)
{
    if (!started_)
        start();
    if (failed_) {
        done({});
        return;
    }
    done_ = std::move(done);
    pending_ = Pending{code, line, column};
    if (ready_)
        flush_pending();
}

void PythonLsp::hover(const QString &code, int line, int column, std::function<void(QString)> done)
{
    if (!started_)
        start();
    if (failed_) {
        done({});
        return;
    }
    hover_done_ = std::move(done);
    hover_pending_ = Pending{code, line, column};
    if (ready_)
        flush_hover();
}

void PythonLsp::flush_hover()
{
    if (!hover_pending_)
        return;
    const Pending p = *std::exchange(hover_pending_, std::nullopt);
    send(QJsonObject{
        {"jsonrpc", "2.0"},
        {"method", "textDocument/didChange"},
        {"params",
         QJsonObject{{"textDocument", QJsonObject{{"uri", uri()}, {"version", ++version_}}},
                     {"contentChanges", QJsonArray{QJsonObject{{"text", prelude() + p.code}}}}}}});
    hover_id_ = next_id_++;
    const int prelude_lines = static_cast<int>(prelude().count(QLatin1Char('\n')));
    send(QJsonObject{
        {"jsonrpc", "2.0"},
        {"id", hover_id_},
        {"method", "textDocument/hover"},
        {"params", QJsonObject{{"textDocument", QJsonObject{{"uri", uri()}}},
                               {"position", QJsonObject{{"line", p.line + prelude_lines},
                                                        {"character", p.column}}}}}});
}

namespace {

/// The text of a hover's `contents`: a MarkupContent, a MarkedString or a list of them.
QString hover_text(const QJsonValue &c)
{
    if (c.isString())
        return c.toString();
    if (c.isArray()) {
        QStringList parts;
        for (const QJsonValue &v : c.toArray())
            if (const QString t = hover_text(v); !t.isEmpty())
                parts << t;
        return parts.join(QStringLiteral("\n\n"));
    }
    return c.toObject().value(QStringLiteral("value")).toString();
}

} // namespace

void PythonLsp::flush_pending()
{
    if (!pending_)
        return;
    const Pending p = *std::exchange(pending_, std::nullopt);
    const QString uri = this->uri();
    const QString text = prelude() + p.code;
    send(QJsonObject{
        {"jsonrpc", "2.0"},
        {"method", "textDocument/didChange"},
        {"params", QJsonObject{{"textDocument", QJsonObject{{"uri", uri}, {"version", ++version_}}},
                               {"contentChanges", QJsonArray{QJsonObject{{"text", text}}}}}}});
    completion_id_ = next_id_++;
    const int prelude_lines = static_cast<int>(prelude().count(QLatin1Char('\n')));
    send(QJsonObject{
        {"jsonrpc", "2.0"},
        {"id", completion_id_},
        {"method", "textDocument/completion"},
        {"params", QJsonObject{{"textDocument", QJsonObject{{"uri", uri}}},
                               {"position", QJsonObject{{"line", p.line + prelude_lines},
                                                        {"character", p.column}}}}}});
}

void PythonLsp::on_output()
{
    buffer_ += proc_.readAllStandardOutput();
    while (true) {
        const qsizetype head = buffer_.indexOf("\r\n\r\n");
        if (head < 0)
            return;
        qsizetype length = -1;
        for (const QByteArray &line : buffer_.left(head).split('\n')) {
            const QByteArray l = line.trimmed();
            if (l.toLower().startsWith("content-length:"))
                length = l.mid(15).trimmed().toLongLong();
        }
        if (length < 0) { // not LSP: drop what is there
            buffer_.clear();
            return;
        }
        if (buffer_.size() < head + 4 + length)
            return;
        const QByteArray body = buffer_.mid(head + 4, length);
        buffer_.remove(0, head + 4 + length);
        const QJsonDocument doc = QJsonDocument::fromJson(body);
        if (doc.isObject())
            on_message(doc.object());
    }
}

void PythonLsp::on_message(const QJsonObject &m)
{
    if (!m.contains(QStringLiteral("id")) || m.contains(QStringLiteral("method")))
        return; // a notification or a request of the server: nothing to answer for completion
    const int id = m.value(QStringLiteral("id")).toInt();
    if (id == initialize_id) {
        ready_ = true;
        send(QJsonObject{{"jsonrpc", "2.0"}, {"method", "initialized"}, {"params", QJsonObject{}}});
        send(QJsonObject{
            {"jsonrpc", "2.0"},
            {"method", "textDocument/didOpen"},
            {"params", QJsonObject{{"textDocument", QJsonObject{{"uri", uri()},
                                                                {"languageId", "python"},
                                                                {"version", ++version_},
                                                                {"text", prelude()}}}}}});
        flush_pending();
        flush_hover();
        return;
    }
    if (id == hover_id_ && hover_id_ != 0) {
        if (auto done = std::exchange(hover_done_, nullptr)) {
            const QJsonValue r = m.value(QStringLiteral("result"));
            QString text = r.isObject() ? hover_text(r.toObject().value(QStringLiteral("contents")))
                                        : QString();
            // pylsp gives Markdown with the signature fenced: plain text is shown
            text.remove(QStringLiteral("```python\n")).remove(QStringLiteral("```"));
            done(text.trimmed());
        }
        return;
    }
    if (id != completion_id_ || !done_)
        return; // an answer nobody waits for any more
    const QJsonValue result = m.value(QStringLiteral("result"));
    const QJsonArray items = result.isArray()
                                 ? result.toArray()
                                 : result.toObject().value(QStringLiteral("items")).toArray();
    QList<CompletionItem> out;
    for (const QJsonValue &v : items) {
        const QJsonObject o = v.toObject();
        CompletionItem c;
        c.label = o.value(QStringLiteral("label")).toString();
        c.detail = o.value(QStringLiteral("detail")).toString();
        if (const QJsonValue t = o.value(QStringLiteral("textEdit")); t.isObject())
            c.insert = t.toObject().value(QStringLiteral("newText")).toString();
        else if (o.contains(QStringLiteral("insertText")))
            c.insert = o.value(QStringLiteral("insertText")).toString();
        else
            c.insert = c.label;
        if (c.label.startsWith(QLatin1Char('_')) && !c.label.startsWith(QStringLiteral("__")))
            continue; // the private names of the SDK
        out.push_back(std::move(c));
    }
    std::exchange(done_, nullptr)(std::move(out));
}

} // namespace hy::editor_widgets
