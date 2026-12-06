// Language servers on the engine's machine for its clients (X-34): the editor's LSP messages come
// through the session (`LspSend`) and the server's go back (`LspMessage`), so completion sees the
// engine's Python, its venv and its packages. One server process per client, started on its first
// message and killed when the client leaves. The first candidate that answers is kept: one that
// ends before it has said anything is followed by the next, which gets the messages again.
// POSIX (posix_spawn, pipes); a thread per server reads its output.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace hy::hub {

struct LspConfig
{
    /// A command line of the user's, tried first ($HY_PYTHON_LSP, else the engine's settings).
    std::vector<std::string> own;
    /// Command lines to try after it, in order (each: the program and its arguments).
    std::vector<std::vector<std::string>> candidates;
    /// Directories put first on the servers' PYTHONPATH (the venv's site-packages).
    std::vector<std::string> pythonpath;
    /// The SDK source, written as `hydridae/__init__.py` into a directory on PYTHONPATH (empty:
    /// none).
    std::string sdk;
    /// Lines for the engine's log: which server started for which client, which failed (empty:
    /// none). Called from the servers' reader threads too.
    std::function<void(const std::string &)> log;
};

/// A command line split at spaces, with double quotes around an argument with spaces.
std::vector<std::string> split_command(const std::string &line);

/// The usual candidates: $HY_PYTHON_LSP (else `command`), pylsp, jedi-language-server from PATH,
/// then our own server on jedi with python3; with a venv, its pylsp and its python first.
LspConfig default_lsp_config(const std::string &venv = {}, const std::string &venv_packages = {},
                             std::string sdk = {}, const std::string &command = {});

class LspHost
{
public:
    explicit LspHost(LspConfig config);
    ~LspHost();
    LspHost(const LspHost &) = delete;
    LspHost &operator=(const LspHost &) = delete;

    /// Whether a candidate would run here (its program found; a Python for the jedi server with
    /// jedi importable); false: the client is refused and completes with its own server.
    bool available();
    /// What was looked for and found, a line each (for the log): every candidate, found or not,
    /// and for our server on jedi whether its Python has jedi. Runs the Pythons once to see.
    std::vector<std::string> describe();
    /// The server that would start now: its command line, shortly ("" when none is there).
    std::string chosen();
    /// A new command line of the user's (empty: none) for the servers started from now on;
    /// $HY_PYTHON_LSP still wins.
    void set_command(const std::string &line);
    /// A message (the JSON body) from a client to its server; the server starts if it is not
    /// running. Called on the engine thread.
    void send(std::uint64_t client, std::string body);
    /// The messages the servers have written since the last call, with their clients.
    std::vector<std::pair<std::uint64_t, std::string>> take();
    /// The client left: its server goes.
    void drop(std::uint64_t client);

private:
    struct Session;
    std::vector<std::vector<std::string>> tries() const; // `own` first, then the candidates
    /// Whether a candidate can run: its program is there, and our server's Python has jedi.
    bool usable(const std::vector<std::string> &cmd);
    LspConfig config_;
    std::map<std::string, bool> jedi_; // a Python -> whether it imports jedi
    std::string sdk_dir_;              // where the SDK was written (once)
    std::map<std::uint64_t, std::unique_ptr<Session>> sessions_;
};

} // namespace hy::hub
