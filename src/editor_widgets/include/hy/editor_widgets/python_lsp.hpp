// Completion for the code of `py` nodes (06 §9): a Language Server Protocol client over the
// standard streams of a server process. The first one that starts and answers is used, in this
// order: `$HY_PYTHON_LSP` (a command line), `pylsp`, `jedi-language-server` from PATH, a small
// server of our own on `jedi` run by `python3` (the engine of pylsp; Debian: python3-jedi). The SDK
// of the engine is written to a temporary directory on the server's PYTHONPATH, and the names an
// inline node sees (`emit`, `attrs`, `state`…) come from a prelude put before the code: so they
// complete too.
#pragma once

#include <functional>
#include <map>
#include <optional>
#include <string_view>

#include <QByteArray>
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>

#include "hy/client/session.hpp"

namespace hy::editor_widgets {

/// The SDK text, embedded at build time from python/hydridae/__init__.py.
std::string_view sdk_source() noexcept;

struct CompletionItem
{
    QString label;  // what is shown
    QString insert; // what goes in place of the word being typed
    QString detail; // a signature or a type
};

class PythonLsp : public QObject
{
    Q_OBJECT
public:
    explicit PythonLsp(QObject *parent = nullptr);
    ~PythonLsp() override;

    /// The lines put before the code of an inline `py` node (they bring its names in).
    static QString prelude();
    /// Completions at `line`/`column` (0-based, in `code`, without the prelude). `done` is called
    /// once, on the GUI thread, unless a later request replaced this one; an empty list when there
    /// is no server.
    void complete(const QString &code, int line, int column,
                  std::function<void(QList<CompletionItem>)> done);
    /// The documentation of the name at `line`/`column` (0-based, in `code`): its signature and
    /// docstring as the server says them (`textDocument/hover`), as plain text; "" when it says
    /// nothing. `done` is called once, unless a later request replaced this one.
    void hover(const QString &code, int line, int column, std::function<void(QString)> done);
    /// The server that runs (its program and arguments), empty before the first request or when
    /// none could be started.
    QString server() const { return server_; }
    /// Whether a server could be started (false after it failed).
    bool available() const noexcept { return !failed_; }
    /// The session of an engine that may run the server on its machine (X-34; null: none). The
    /// server there sees the engine's Python and venv; when the engine runs none, one is started
    /// here as before.
    void set_remote(client::Session *session);
    /// Takes what the engine's server said (call after polling the session).
    void poll();
    /// Whether the server in use runs on the engine's machine.
    bool remote() const noexcept { return remote_active_; }
    /// The editor's settings: a server of the user's to start here (a command line, tried first;
    /// `$HY_PYTHON_LSP` still wins), and whether the engine's server may be used. A change stops
    /// the server in use: the next request starts the right one.
    void configure(const QString &command, bool engine_allowed);
    QString command() const { return command_; }
    bool engine_allowed() const noexcept { return engine_allowed_; }

private:
    void start();
    void send_initialize();
    QString uri() const;
    void launch_next();
    void gone();
    void send(const QJsonObject &message);
    void on_output();
    void on_message(const QJsonObject &message);
    void flush_pending();
    void restart();

    QProcess proc_;
    client::Session *remote_ = nullptr;
    QString command_;
    bool engine_allowed_ = true;
    bool remote_active_ = false;
    QTemporaryDir sdk_dir_;
    QString server_;
    QList<QStringList> candidates_; // the servers not tried yet
    bool started_ = false, ready_ = false, failed_ = false;
    QByteArray buffer_;
    int next_id_ = 1, version_ = 0;
    int completion_id_ = 0; // the request whose answer is still wanted
    std::function<void(QList<CompletionItem>)> done_;
    // a request made before the server was ready: only the newest is kept
    struct Pending
    {
        QString code;
        int line = 0, column = 0;
    };
    std::optional<Pending> pending_;
    std::optional<Pending> hover_pending_;
    int hover_id_ = 0;
    std::function<void(QString)> hover_done_;
    void flush_hover();
};

} // namespace hy::editor_widgets
