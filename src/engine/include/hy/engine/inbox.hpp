// The inbox: how other threads reach the scheduler thread (03-engine §2, §6; rules T1, T3).
#pragma once

#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <variant>

#include "hy/core/graph.hpp"
#include "hy/core/value.hpp"
#include "hy/engine/async.hpp"
#include "hy/sys/pi_mutex.hpp"

namespace hy {

class Engine;

/// A message for a node from an IoTask or a thread; dropped if the node's generation changed.
struct AsyncInbox
{
    NodeId node;
    std::uint32_t generation = 0;
    AsyncMsg msg;
};
/// A value for an inlet, delivered as a new cascade.
struct SendInbox
{
    PortRef to;
    Value value;
};
/// Runs between cascades on the scheduler thread (graph edits, hub work, subscriptions).
struct CallInbox
{
    std::move_only_function<void(Engine &)> fn;
};
using InboxMsg = std::variant<AsyncInbox, SendInbox, CallInbox>;

/// Multi-producer, single-consumer queue. The consumer is the scheduler thread; after close() every
/// push fails (the engine is gone). The lock inherits priority (X-47): a sender of normal priority
/// that holds it runs at the scheduler's SCHED_FIFO until it lets go.
class Inbox
{
public:
    /// False if closed.
    bool push(InboxMsg msg);
    /// Non-blocking.
    bool try_pop(InboxMsg &out);
    /// Waits up to `timeout` for a message.
    bool wait_pop(std::chrono::nanoseconds timeout, InboxMsg &out);
    /// Drops what is queued and refuses new messages.
    void close();
    bool closed() const;
    std::size_t size() const;

private:
    mutable sys::PiMutex m_;
    sys::PiCondition cv_;
    std::deque<InboxMsg> q_;
    bool closed_ = false;
};

} // namespace hy
