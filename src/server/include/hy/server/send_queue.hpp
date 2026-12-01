// The send queue of one client (04-protocol-server §8). Qt-free: the server feeds it from the
// engine thread (under its own lock) and drains it on the socket thread.
//
// Four classes, no change to the wire format:
//   control  Welcome, Rejected, Reply, Snapshot, Diff, Log, NodeStatus, NodeInfo, NodeTypes, Lock:
//            reliable, in order, first, never dropped;
//   values   Values and UiStates with scalars and small values: merged per key (SubId / NodeId),
//            only the latest value is kept;
//   data     the same with arrays, waveforms, captures and lists of them: merged, sent only when
//            the socket is idle;
//   video    the same with images: merged, last, only when the socket is idle.
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <vector>

#include "hy/protocol/codec.hpp"

namespace hy::server {

enum class SendClass : std::uint8_t { Control, Values, Data, Video };

/// The class of a value: images are video, arrays and structures with arrays are data.
SendClass classify(const Value &v);

class SendQueue
{
public:
    /// `control_limit`: the bytes of control messages a client may fall behind by; past it the
    /// queue is `overflowed()` and the client is to be disconnected.
    explicit SendQueue(std::size_t control_limit = std::size_t{256} << 20)
        : control_limit_(control_limit)
    {}

    void push(protocol::ServerMsg msg);

    /// The next frame to send, or nullopt. `socket_idle`: nothing is waiting in the socket's own
    /// buffer, so `data` and `video` may go.
    std::optional<std::vector<std::uint8_t>> pop(bool socket_idle);

    bool empty() const noexcept;
    bool overflowed() const noexcept { return control_bytes_ > control_limit_; }
    std::size_t control_bytes() const noexcept { return control_bytes_; }
    /// Values waiting in a class (merged), for tests and statistics.
    std::size_t pending(SendClass c) const noexcept;

private:
    using SubMap = std::map<protocol::SubId, Value>;
    using NodeMap = std::map<NodeId, Value>;
    struct Merged
    {
        SubMap subs;
        NodeMap nodes;
    };
    Merged &merged(SendClass c);
    std::optional<std::vector<std::uint8_t>> pop_merged(Merged &m);

    std::deque<std::vector<std::uint8_t>> control_;
    std::size_t control_bytes_ = 0;
    std::size_t control_limit_;
    Merged values_, data_, video_;
};

} // namespace hy::server
