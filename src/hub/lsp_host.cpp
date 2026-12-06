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

} // namespace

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

namespace {

/// A command line for the log: our jedi server's script is long, it shows as `-c <jedi server>`.
std::string show(const std::vector<std::string> &cmd)
{
    std::string out;
    for (std::size_t i = 0; i < cmd.size(); ++i) {
        if (!out.empty())
            out += ' ';
        out += (i > 0 && cmd[i - 1] == "-c" && cmd[i].size() > 40) ? "<jedi server>" : cmd[i];
    }
    return out;
}

bool is_jedi_server(const std::vector<std::string> &cmd)
{
    return cmd.size() == 3 && cmd[1] == "-c" && cmd[2] == protocol::jedi_server;
}

/// Runs a program with these arguments and environment; its exit code (-1: it did not run).
int run_quietly(const std::string &prog, std::vector<std::string> args,
                std::vector<std::string> env)
{
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    std::vector<char *> argv{const_cast<char *>(prog.c_str())};
    for (std::string &a : args)
        argv.push_back(a.data());
    argv.push_back(nullptr);
    std::vector<char *> envp;
    for (std::string &e : env)
        envp.push_back(e.data());
    envp.push_back(nullptr);
    pid_t p = -1;
    const int rc = posix_spawn(&p, prog.c_str(), &fa, nullptr, argv.data(), envp.data());
    posix_spawn_file_actions_destroy(&fa);
    if (rc != 0)
        return -1;
    int status = 0;
    if (::waitpid(p, &status, 0) < 0)
        return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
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
                             std::string sdk, const std::string &command)
{
    LspConfig c;
    c.sdk = std::move(sdk);
    if (!venv_packages.empty())
        c.pythonpath.push_back(venv_packages);
    const std::string script = protocol::jedi_server;
    if (const char *own = std::getenv("HY_PYTHON_LSP"); own && *own)
        c.own = split_command(own);
    else
        c.own = split_command(command);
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
    std::uint64_t client = 0;
    std::function<void(const std::string &)> log;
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
            if (prog.empty()) {
                say("not found: " + show(cmd));
                continue;
            }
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
                say("cannot start " + show(cmd) + ": " + std::strerror(rc));
                continue;
            }
            say("started " + show(cmd) + " (" + prog + ", pid " + std::to_string(p) + ")");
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
        if (!spawn_next(from)) {
            say("no language server could start: completion stays in the editor");
            return;
        }
        std::string buf;
        char tmp[8192];
        while (!stop) {
            const auto k = ::read(from, tmp, sizeof tmp);
            if (k <= 0) { // the server ended
                ::close(from);
                int status = 0;
                pid_t was = -1;
                {
                    std::lock_guard l(m);
                    ::close(in);
                    in = -1;
                    ::waitpid(pid, &status, 0);
                    was = std::exchange(pid, -1);
                }
                if (stop)
                    return;
                say("server pid " + std::to_string(was) + " ended (" +
                    (WIFEXITED(status)     ? "exit " + std::to_string(WEXITSTATUS(status))
                     : WIFSIGNALED(status) ? "signal " + std::to_string(WTERMSIG(status))
                                           : std::string("?")) +
                    (answered ? ")" : ") before it answered: the next one"));
                if (answered)
                    return; // a server that had answered is not replaced
                if (!spawn_next(from)) {
                    say("no language server could start: completion stays in the editor");
                    return;
                }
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
                if (!answered)
                    say("the server answers");
                answered = true;
                replay.clear();
                buf.erase(0, head + 4 + length);
            }
        }
    }

    void say(const std::string &text) const
    {
        if (log)
            log("lsp: client " + std::to_string(client) + ": " + text);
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

std::vector<std::vector<std::string>> LspHost::tries() const
{
    std::vector<std::vector<std::string>> all;
    if (!config_.own.empty())
        all.push_back(config_.own);
    all.insert(all.end(), config_.candidates.begin(), config_.candidates.end());
    return all;
}

bool LspHost::available()
{
    // as the start-up log says: a Python without jedi runs no server (it would end at once, and
    // the client would wait for an answer instead of starting its own)
    for (const auto &c : tries())
        if (usable(c))
            return true;
    return false;
}

bool LspHost::usable(const std::vector<std::string> &cmd)
{
    if (cmd.empty())
        return false;
    const std::string prog = find_program(cmd[0]);
    if (prog.empty())
        return false;
    if (!is_jedi_server(cmd))
        return true;
    if (const auto it = jedi_.find(prog); it != jedi_.end())
        return it->second;
    std::vector<std::string> env;
    std::string pp;
    for (const std::string &p : config_.pythonpath)
        pp += (pp.empty() ? "" : ":") + p;
    for (char **e = environ; e && *e; ++e)
        if (std::strncmp(*e, "PYTHONPATH=", 11) != 0)
            env.emplace_back(*e);
        else if ((*e)[11])
            pp += (pp.empty() ? "" : ":") + std::string(*e + 11);
    if (!pp.empty())
        env.push_back("PYTHONPATH=" + pp);
    const bool ok = run_quietly(prog, {"-c", "import jedi"}, std::move(env)) == 0;
    jedi_[prog] = ok;
    return ok;
}

std::vector<std::string> LspHost::describe()
{
    std::vector<std::string> lines;
    if (!config_.pythonpath.empty()) {
        std::string pp;
        for (const std::string &p : config_.pythonpath)
            pp += (pp.empty() ? "" : ":") + p;
        lines.push_back("lsp: PYTHONPATH of the servers starts with " + pp);
    }
    bool first = true;
    for (const auto &cmd : tries()) {
        if (cmd.empty())
            continue;
        const std::string prog = find_program(cmd[0]);
        std::string line = "lsp: " + show(cmd) + ": ";
        if (prog.empty()) {
            line += "not found";
        } else if (is_jedi_server(cmd)) {
            const bool jedi = usable(cmd);
            line += prog + (jedi ? ", jedi found" : ", no jedi (pip install jedi)");
            if (jedi && first) {
                line += " <- used";
                first = false;
            }
        } else {
            line += prog;
            if (first) {
                line += " <- used";
                first = false;
            }
        }
        lines.push_back(std::move(line));
    }
    if (first)
        lines.push_back("lsp: no language server here: the editors complete with their own");
    return lines;
}

std::string LspHost::chosen()
{
    for (const auto &cmd : tries())
        if (usable(cmd))
            return show(cmd);
    return {};
}

void LspHost::set_command(const std::string &line)
{
    if (const char *own = std::getenv("HY_PYTHON_LSP"); own && *own)
        return; // the variable wins
    config_.own = split_command(line);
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
        s->client = client;
        s->log = config_.log;
        s->candidates = tries();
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
    if (const auto it = sessions_.find(client); it != sessions_.end()) {
        it->second->say("the client left: its server stops");
        sessions_.erase(it);
    }
}

} // namespace hy::hub
