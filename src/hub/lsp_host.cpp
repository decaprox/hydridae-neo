#include "hy/hub/lsp_host.hpp"

#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>

#include "hy/protocol/jedi_server.hpp"

extern char **environ;

namespace hy::hub {

namespace fs = std::filesystem;

namespace {

/// A program by name from PATH, or as given when it has a slash; empty when it is not there.
std::string find_program(const std::string &name)
{
    if (name.find('/') != std::string::npos)
        return ::access(name.c_str(), X_OK) == 0 ? name : std::string();
    const char *path = std::getenv("PATH");
    std::string all = path ? path : "/usr/bin:/bin";
    std::size_t at = 0;
    while (at <= all.size()) {
        const auto colon = all.find(':', at);
        const std::string dir =
            all.substr(at, colon == std::string::npos ? std::string::npos : colon - at);
        if (!dir.empty()) {
            const std::string full = dir + "/" + name;
            if (::access(full.c_str(), X_OK) == 0)
                return full;
        }
        if (colon == std::string::npos)
            break;
        at = colon + 1;
    }
    return {};
}

std::vector<std::string> split_command(const std::string &line)
{
    std::vector<std::string> out;
    std::string cur;
    bool quoted = false;
    for (const char c : line) {
        if (c == '"') {
            quoted = !quoted;
        } else if (c == ' ' && !quoted) {
            if (!cur.empty())
                out.push_back(std::exchange(cur, {}));
        } else {
            cur += c;
        }
    }
    if (!cur.empty())
        out.push_back(cur);
    return out;
}

std::string frame(const std::string &body)
{
    return "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
}

void write_all(int fd, const std::string &data)
{
    std::size_t done = 0;
    while (fd >= 0 && done < data.size()) {
        const auto k = ::write(fd, data.data() + done, data.size() - done);
        if (k <= 0)
            return; // the server is gone: its reader sees it
        done += static_cast<std::size_t>(k);
    }
}

} // namespace

LspConfig default_lsp_config(const std::string &venv, const std::string &venv_packages,
                             std::string sdk)
{
    LspConfig c;
    c.sdk = std::move(sdk);
    if (!venv_packages.empty())
        c.pythonpath.push_back(venv_packages);
    const std::string script = protocol::jedi_server;
    if (const char *own = std::getenv("HY_PYTHON_LSP"); own && *own)
        c.candidates.push_back(split_command(own));
    if (!venv.empty()) {
        c.candidates.push_back({venv + "/bin/pylsp"});
        c.candidates.push_back({venv + "/bin/python", "-c", script});
    }
    c.candidates.push_back({"pylsp"});
    c.candidates.push_back({"jedi-language-server"});
    c.candidates.push_back({"python3", "-c", script});
    return c;
}

struct LspHost::Session
{
    std::mutex m;
    std::vector<std::vector<std::string>> candidates; // those left to try
    std::vector<std::string> env;                     // NAME=value for the servers
    std::vector<std::string> replay;                  // sent before the server said anything
    bool answered = false;
    pid_t pid = -1;
    int in = -1;
    std::deque<std::string> out; // from the server
    std::atomic<bool> stop{false};
    std::thread reader;

    /// Starts the next candidate that runs; false when none is left.
    bool spawn_next(int &from)
    {
        while (!candidates.empty()) {
            std::vector<std::string> cmd = candidates.front();
            candidates.erase(candidates.begin());
            const std::string prog = find_program(cmd.at(0));
            if (prog.empty())
                continue;
            int to[2], back[2];
            if (::pipe2(to, O_CLOEXEC) != 0)
                return false;
            if (::pipe2(back, O_CLOEXEC) != 0) {
                ::close(to[0]);
                ::close(to[1]);
                return false;
            }
            posix_spawn_file_actions_t fa;
            posix_spawn_file_actions_init(&fa);
            posix_spawn_file_actions_adddup2(&fa, to[0], 0);
            posix_spawn_file_actions_adddup2(&fa, back[1], 1);
            posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
            std::vector<char *> argv{const_cast<char *>(prog.c_str())};
            for (std::size_t i = 1; i < cmd.size(); ++i)
                argv.push_back(cmd[i].data());
            argv.push_back(nullptr);
            std::vector<char *> envp;
            for (std::string &e : env)
                envp.push_back(e.data());
            envp.push_back(nullptr);
            pid_t p = -1;
            const int rc = posix_spawn(&p, prog.c_str(), &fa, nullptr, argv.data(), envp.data());
            posix_spawn_file_actions_destroy(&fa);
            ::close(to[0]);
            ::close(back[1]);
            if (rc != 0) {
                ::close(to[1]);
                ::close(back[0]);
                continue;
            }
            std::lock_guard l(m);
            pid = p;
            in = to[1];
            from = back[0];
            for (const std::string &body : replay) // what the client has said so far
                write_all(in, frame(body));
            return true;
        }
        return false;
    }

    void read_loop()
    {
        int from = -1;
        if (!spawn_next(from))
            return;
        std::string buf;
        char tmp[8192];
        while (!stop) {
            const auto k = ::read(from, tmp, sizeof tmp);
            if (k <= 0) { // the server ended
                ::close(from);
                int status = 0;
                {
                    std::lock_guard l(m);
                    ::close(in);
                    in = -1;
                    ::waitpid(pid, &status, 0);
                    pid = -1;
                }
                if (stop || answered || !spawn_next(from))
                    return; // a server that had answered is not replaced
                buf.clear();
                continue;
            }
            buf.append(tmp, static_cast<std::size_t>(k));
            while (true) { // whole messages: Content-Length headers, then the body
                const auto head = buf.find("\r\n\r\n");
                if (head == std::string::npos)
                    break;
                std::size_t length = std::string::npos;
                for (std::size_t at = 0; at < head;) {
                    const auto eol = buf.find("\r\n", at);
                    const std::string line =
                        buf.substr(at, (eol == std::string::npos || eol > head ? head : eol) - at);
                    if (line.size() > 15 && strncasecmp(line.c_str(), "content-length:", 15) == 0)
                        length = std::strtoul(line.c_str() + 15, nullptr, 10);
                    if (eol == std::string::npos || eol >= head)
                        break;
                    at = eol + 2;
                }
                if (length == std::string::npos) {
                    buf.clear(); // not LSP
                    break;
                }
                if (buf.size() < head + 4 + length)
                    break;
                std::lock_guard l(m);
                out.push_back(buf.substr(head + 4, length));
                answered = true;
                replay.clear();
                buf.erase(0, head + 4 + length);
            }
        }
    }

    ~Session()
    {
        stop = true;
        {
            std::lock_guard l(m);
            if (pid > 0)
                ::kill(pid, SIGKILL);
            if (in >= 0)
                ::close(in);
            in = -1;
        }
        if (reader.joinable())
            reader.join();
    }
};

LspHost::LspHost(LspConfig config)
    : config_(std::move(config))
{}

LspHost::~LspHost() = default;

bool LspHost::available() const
{
    for (const auto &c : config_.candidates)
        if (!c.empty() && !find_program(c[0]).empty())
            return true;
    return false;
}

void LspHost::send(std::uint64_t client, std::string body)
{
    auto &s = sessions_[client];
    if (!s) {
        if (!config_.sdk.empty() && sdk_dir_.empty()) { // the SDK, importable by the server
            std::error_code ec;
            const fs::path dir =
                fs::temp_directory_path(ec) / ("hydridae-lsp-" + std::to_string(::getpid()));
            fs::create_directories(dir / "hydridae", ec);
            std::ofstream(dir / "hydridae" / "__init__.py") << config_.sdk;
            sdk_dir_ = dir.string();
        }
        s = std::make_unique<Session>();
        s->candidates = config_.candidates;
        std::string pp;
        for (const std::string &p : config_.pythonpath)
            pp += (pp.empty() ? "" : ":") + p;
        if (!sdk_dir_.empty())
            pp += (pp.empty() ? "" : ":") + sdk_dir_;
        for (char **e = environ; e && *e; ++e)
            if (std::strncmp(*e, "PYTHONPATH=", 11) != 0)
                s->env.emplace_back(*e);
            else if ((*e)[11])
                pp += (pp.empty() ? "" : ":") + std::string(*e + 11);
        if (!pp.empty())
            s->env.push_back("PYTHONPATH=" + pp);
        s->replay.push_back(body);
        Session *raw = s.get();
        s->reader = std::thread([raw] { raw->read_loop(); });
        return;
    }
    std::lock_guard l(s->m);
    if (!s->answered)
        s->replay.push_back(body);
    if (s->in >= 0)
        write_all(s->in, frame(body));
}

std::vector<std::pair<std::uint64_t, std::string>> LspHost::take()
{
    std::vector<std::pair<std::uint64_t, std::string>> got;
    for (auto &[client, s] : sessions_) {
        std::lock_guard l(s->m);
        while (!s->out.empty()) {
            got.emplace_back(client, std::move(s->out.front()));
            s->out.pop_front();
        }
    }
    return got;
}

void LspHost::drop(std::uint64_t client)
{
    sessions_.erase(client);
}

} // namespace hy::hub
