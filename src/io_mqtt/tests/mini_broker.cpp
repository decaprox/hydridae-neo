#include "mini_broker.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include "hy/io_mqtt/payload.hpp"

namespace hy::test {

namespace {

void send_all(int fd, const std::vector<std::uint8_t> &b)
{
    std::size_t at = 0;
    while (at < b.size()) {
        const auto n = ::send(fd, b.data() + at, b.size() - at, MSG_NOSIGNAL);
        if (n <= 0)
            return;
        at += static_cast<std::size_t>(n);
    }
}

std::vector<std::uint8_t> packet(std::uint8_t header, const std::vector<std::uint8_t> &body)
{
    std::vector<std::uint8_t> out{header};
    std::size_t len = body.size();
    do {
        std::uint8_t b = len % 128;
        len /= 128;
        if (len)
            b |= 0x80;
        out.push_back(b);
    } while (len);
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

std::string read_str(const std::vector<std::uint8_t> &b, std::size_t &at)
{
    if (at + 2 > b.size())
        return {};
    const std::size_t n = (std::size_t{b[at]} << 8) | b[at + 1];
    at += 2;
    if (at + n > b.size())
        return {};
    std::string s(b.begin() + static_cast<std::ptrdiff_t>(at),
                  b.begin() + static_cast<std::ptrdiff_t>(at + n));
    at += n;
    return s;
}

void put_str(std::vector<std::uint8_t> &out, const std::string &s)
{
    out.push_back(static_cast<std::uint8_t>(s.size() >> 8));
    out.push_back(static_cast<std::uint8_t>(s.size()));
    out.insert(out.end(), s.begin(), s.end());
}

} // namespace

MiniBroker::MiniBroker()
{
    listen_fd_ = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ::bind(listen_fd_, reinterpret_cast<sockaddr *>(&a), sizeof a);
    ::listen(listen_fd_, 16);
    socklen_t len = sizeof a;
    ::getsockname(listen_fd_, reinterpret_cast<sockaddr *>(&a), &len);
    port_ = ntohs(a.sin_port);
    if (::pipe(wake_) != 0)
        wake_[0] = wake_[1] = -1;
    thread_ = std::thread([this] { run(); });
}

MiniBroker::~MiniBroker()
{
    stop_ = true;
    if (wake_[1] >= 0)
        (void)!::write(wake_[1], "x", 1);
    thread_.join();
    for (Client &c : clients_)
        ::close(c.fd);
    ::close(listen_fd_);
    ::close(wake_[0]);
    ::close(wake_[1]);
}

std::pair<std::string, std::string> MiniBroker::last_credentials() const
{
    std::lock_guard l(m_);
    return creds_;
}

void MiniBroker::run()
{
    while (!stop_) {
        std::vector<pollfd> fds{{listen_fd_, POLLIN, 0}, {wake_[0], POLLIN, 0}};
        for (const Client &c : clients_)
            fds.push_back({c.fd, POLLIN, 0});
        if (::poll(fds.data(), fds.size(), 200) <= 0)
            continue;
        if (fds[0].revents & POLLIN) {
            const int fd = ::accept4(listen_fd_, nullptr, nullptr, SOCK_CLOEXEC);
            if (fd >= 0)
                clients_.push_back(Client{fd, {}, {}});
        }
        for (std::size_t i = 2; i < fds.size(); ++i) {
            if (!(fds[i].revents & (POLLIN | POLLHUP | POLLERR)))
                continue;
            Client &c = clients_[i - 2];
            std::uint8_t buf[4096];
            const auto n = ::recv(c.fd, buf, sizeof buf, 0);
            if (n <= 0) {
                ::close(c.fd);
                c.fd = -1;
                continue;
            }
            c.in.insert(c.in.end(), buf, buf + n);
            while (c.fd >= 0 && c.in.size() >= 2) {
                std::size_t len = 0, mult = 1, at = 1;
                bool complete = false;
                while (at < c.in.size() && at < 5) {
                    len += (c.in[at] & 0x7Fu) * mult;
                    mult *= 128;
                    if (!(c.in[at++] & 0x80)) {
                        complete = true;
                        break;
                    }
                }
                if (!complete || c.in.size() < at + len)
                    break;
                const std::uint8_t header = c.in[0];
                std::vector<std::uint8_t> body(c.in.begin() + static_cast<std::ptrdiff_t>(at),
                                               c.in.begin() +
                                                   static_cast<std::ptrdiff_t>(at + len));
                c.in.erase(c.in.begin(), c.in.begin() + static_cast<std::ptrdiff_t>(at + len));
                handle(c, header, body);
            }
        }
        std::erase_if(clients_, [](const Client &c) { return c.fd < 0; });
    }
}

void MiniBroker::handle(Client &c, std::uint8_t header, const std::vector<std::uint8_t> &body)
{
    switch (header >> 4) {
    case 1: { // CONNECT
        std::size_t at = 0;
        read_str(body, at); // "MQTT"
        at += 1;            // level
        const std::uint8_t flags = at < body.size() ? body[at] : 0;
        at += 3;            // flags, keep alive
        read_str(body, at); // client id
        if (flags & 0x04) { // will
            read_str(body, at);
            read_str(body, at);
        }
        std::string user, pass;
        if (flags & 0x80)
            user = read_str(body, at);
        if (flags & 0x40)
            pass = read_str(body, at);
        if (flags & 0xC0) {
            std::lock_guard l(m_);
            creds_ = {user, pass};
        }
        send_all(c.fd, packet(0x20, {0, 0}));
        break;
    }
    case 3: { // PUBLISH
        const int qos = (header >> 1) & 3;
        const bool retain = header & 1;
        std::size_t at = 0;
        const std::string topic = read_str(body, at);
        std::uint16_t pid = 0;
        if (qos > 0 && at + 2 <= body.size()) {
            pid = static_cast<std::uint16_t>((body[at] << 8) | body[at + 1]);
            at += 2;
        }
        const std::vector<std::uint8_t> payload(body.begin() + static_cast<std::ptrdiff_t>(at),
                                                body.end());
        if (qos == 1)
            send_all(c.fd, packet(0x40, {static_cast<std::uint8_t>(pid >> 8),
                                         static_cast<std::uint8_t>(pid)}));
        if (retain)
            retained_[topic] = payload;
        deliver(topic, payload);
        break;
    }
    case 8: { // SUBSCRIBE
        std::size_t at = 2;
        std::vector<std::uint8_t> ack{body[0], body[1]};
        std::vector<std::string> added;
        while (at < body.size()) {
            const std::string filter = read_str(body, at);
            ++at; // requested qos
            c.filters.push_back(filter);
            added.push_back(filter);
            ack.push_back(0);
        }
        send_all(c.fd, packet(0x90, ack));
        for (const auto &[topic, payload] : retained_)
            for (const std::string &f : added)
                if (io_mqtt::topic_matches(f, topic)) {
                    std::vector<std::uint8_t> p;
                    put_str(p, topic);
                    p.insert(p.end(), payload.begin(), payload.end());
                    send_all(c.fd, packet(0x31, p));
                    break;
                }
        break;
    }
    case 10: // UNSUBSCRIBE
        send_all(c.fd, packet(0xB0, {body[0], body[1]}));
        break;
    case 12: // PINGREQ
        send_all(c.fd, packet(0xD0, {}));
        break;
    case 14: // DISCONNECT
        ::close(c.fd);
        c.fd = -1;
        break;
    default:
        break;
    }
}

void MiniBroker::deliver(const std::string &topic, const std::vector<std::uint8_t> &payload)
{
    std::vector<std::uint8_t> p;
    put_str(p, topic);
    p.insert(p.end(), payload.begin(), payload.end());
    const auto pkt = packet(0x30, p);
    for (Client &c : clients_)
        for (const std::string &f : c.filters)
            if (c.fd >= 0 && io_mqtt::topic_matches(f, topic)) {
                send_all(c.fd, pkt);
                break;
            }
}

} // namespace hy::test
