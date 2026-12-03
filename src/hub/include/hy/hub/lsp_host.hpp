// Language servers on the engine's machine for its clients (X-34): the editor's LSP messages come
// through the session (`LspSend`) and the server's go back (`LspMessage`), so completion sees the
// engine's Python, its venv and its packages. One server process per client, started on its first
// message and killed when the client leaves. The first candidate that answers is kept: one that
// ends before it has said anything is followed by the next, which gets the messages again.
// POSIX (posix_spawn, pipes); a thread per server reads its output.
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace hy::hub {

struct LspConfig
{
    /// Command lines to try, in order (each: the program and its arguments).
    std::vector<std::vector<std::string>> candidates;
    /// Directories put first on the servers' PYTHONPATH (the venv's site-packages).
    std::vector<std::string> pythonpath;
    /// The SDK source, written as `hydridae/__init__.py` into a directory on PYTHONPATH (empty:
    /// none).
    std::string sdk;
};

/// The usual candidates: $HY_PYTHON_LSP, pylsp, jedi-language-server from PATH, then our own
/// server on jedi with python3; with a venv, its pylsp and its python first.
LspConfig default_lsp_config(const std::string &venv = {}, const std::string &venv_packages = {},
                             std::string sdk = {});

class LspHost
{
public:
    explicit LspHost(LspConfig config);
    ~LspHost();
    LspHost(const LspHost &) = delete;
    LspHost &operator=(const LspHost &) = delete;

    /// Whether any candidate exists here (a program found); false: completion stays local.
    bool available() const;
    /// A message (the JSON body) from a client to its server; the server starts if it is not
    /// running. Called on the engine thread.
    void send(std::uint64_t client, std::string body);
    /// The messages the servers have written since the last call, with their clients.
    std::vector<std::pair<std::uint64_t, std::string>> take();
    /// The client left: its server goes.
    void drop(std::uint64_t client);

private:
    struct Session;
    LspConfig config_;
    std::string sdk_dir_; // where the SDK was written (once)
    std::map<std::uint64_t, std::unique_ptr<Session>> sessions_;
};

} // namespace hy::hub
