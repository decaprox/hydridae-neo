// A transport that connects a client Session to a Hub directly, without sockets (04 §9): requests
// are handled at once, on the caller's thread, with the engine on a virtual clock.
#pragma once

#include <deque>

#include "hy/client/session.hpp"
#include "hy/hub/hub.hpp"

namespace hy::client::testing {

class LoopbackTransport final : public Transport
{
public:
    LoopbackTransport(hub::Hub &hub, Engine &engine, std::uint64_t id, protocol::Role role,
                      std::string name = "test")
        : hub_(&hub)
        , engine_(&engine)
        , id_(id)
    {
        hub.join(engine, id,
                 protocol::Hello{protocol::protocol_version, std::move(name), std::nullopt, role},
                 [this](protocol::ServerMsg m) { inbox_.emplace_back(std::move(m)); });
    }
    ~LoopbackTransport() override { hub_->leave(*engine_, id_); }

    void send(protocol::ClientMsg msg) override
    {
        hub_->handle(*engine_, id_, std::move(msg));
        hub_->on_events(engine_->drain_events());
    }
    std::optional<NetEvent> poll() override
    {
        if (inbox_.empty())
            return std::nullopt;
        NetEvent e = std::move(inbox_.front());
        inbox_.pop_front();
        return e;
    }
    void close(std::string reason) { inbox_.emplace_back(NetClosed{std::move(reason)}); }

private:
    hub::Hub *hub_;
    Engine *engine_;
    std::uint64_t id_;
    std::deque<NetEvent> inbox_;
};

} // namespace hy::client::testing
