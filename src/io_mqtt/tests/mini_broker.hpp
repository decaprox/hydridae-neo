// A minimal MQTT 3.1.1 broker for the tests (07 §7: used when `mosquitto` is not in PATH):
// CONNECT, SUBSCRIBE with + and #, PUBLISH QoS 0/1 (delivered at QoS 0), retained messages,
// PINGREQ, DISCONNECT. One thread, poll(), 127.0.0.1 on a free port.
#pragma once

#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace hy::test {

class MiniBroker
{
public:
    MiniBroker();
    ~MiniBroker();
    MiniBroker(const MiniBroker &) = delete;
    MiniBroker &operator=(const MiniBroker &) = delete;

    std::uint16_t port() const noexcept { return port_; }
    /// The user name and password of the last CONNECT that had them.
    std::pair<std::string, std::string> last_credentials() const;

private:
    struct Client
    {
        int fd = -1;
        std::vector<std::uint8_t> in;
        std::vector<std::string> filters;
    };
    void run();
    void handle(Client &c, std::uint8_t header, const std::vector<std::uint8_t> &body);
    void deliver(const std::string &topic, const std::vector<std::uint8_t> &payload);

    int listen_fd_ = -1;
    int wake_[2] = {-1, -1};
    std::uint16_t port_ = 0;
    std::atomic<bool> stop_{false};
    std::vector<Client> clients_;
    std::map<std::string, std::vector<std::uint8_t>> retained_;
    mutable std::mutex m_;
    std::pair<std::string, std::string> creds_;
    std::thread thread_;
};

} // namespace hy::test
