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
// X-41: strip chart changes (`UiSeries`) go with `data`, after it; the new points of a chart are
// added to those still waiting, a reset replaces them. A client may ask for fewer sends: values,
// data, series and video then go in rounds at most `min_interval` apart.
#pragma once

#include <chrono>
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

    using Clock = std::chrono::steady_clock;

    void push(protocol::ServerMsg msg);

    /// The next frame to send, or nullopt. `socket_idle`: nothing is waiting in the socket's own
    /// buffer, so `data`, series and `video` may go.
    std::optional<std::vector<std::uint8_t>> pop(bool socket_idle, Clock::time_point now = {});

    /// X-41: rounds of values and widget states at least this far apart (0: no limit).
    void set_min_interval(std::chrono::nanoseconds d) noexcept { min_interval_ = d; }

    bool empty() const noexcept;
    /// Something other than control messages waits (the server polls the socket for it).
    bool has_updates() const noexcept;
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
    std::optional<std::vector<std::uint8_t>> pop_updates(bool socket_idle);
    void push_series(protocol::UiSeries msg);

    std::deque<std::vector<std::uint8_t>> control_;
    std::size_t control_bytes_ = 0;
    std::size_t control_limit_;
    Merged values_, data_, video_;
    std::map<NodeId, protocol::SeriesUpdate> series_; // X-41
    bool series_f32_ = false;
    std::chrono::nanoseconds min_interval_{0};
    std::optional<Clock::time_point> round_start_;
    bool in_round_ = false;
};

} // namespace hy::server
