// Thread-safe entry points into the engine and the IO runtime boundary (01-architecture §2, §2.1).
#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

#include "hy/engine/inbox.hpp"

namespace hy {

/// Sends messages to one node from any thread; they arrive in Node::on_async as the start of a new
/// cascade, if the node is alive and its generation is unchanged (otherwise silently dropped).
/// Holds only a weak reference to the inbox: it never keeps the engine alive.
class NodeSender
{
public:
    NodeSender() = default;
    NodeSender(NodeId node, std::uint32_t generation, std::weak_ptr<Inbox> inbox)
        : node_(node)
        , generation_(generation)
        , inbox_(std::move(inbox))
    {}
    /// False if the engine is gone.
    bool send(AsyncMsg msg) const;
    /// Convenience: wraps `payload` (any type) into a PayloadBox; read it with payload_cast<T>.
    template <class T>
    bool send_value(T payload) const
    {
        return send(std::make_unique<PayloadBox<T>>(std::move(payload)));
    }
    NodeId node() const noexcept { return node_; }
    std::uint32_t generation() const noexcept { return generation_; }

private:
    NodeId node_;
    std::uint32_t generation_ = 0;
    std::weak_ptr<Inbox> inbox_;
};

/// Copyable, thread-safe: values and calls for the scheduler thread.
class EngineHandle
{
public:
    EngineHandle() = default;
    explicit EngineHandle(std::weak_ptr<Inbox> inbox)
        : inbox_(std::move(inbox))
    {}
    /// Delivers `value` to an inlet as a new cascade. False if the engine is gone.
    bool send(PortRef to, Value value) const;
    /// Runs `fn` on the scheduler thread between cascades. False if the engine is gone.
    bool call(std::move_only_function<void(Engine &)> fn) const;

private:
    std::weak_ptr<Inbox> inbox_;
};

/// An IO task of a node. start() and stop() run on the IO thread; so does the destructor.
class IoTask
{
public:
    virtual ~IoTask() = default;
    /// Create sockets and timers and start reading; `out` carries results back to the node.
    virtual void start(NodeSender out) = 0;
    /// Idempotent. After stop(), out.send() must not be called.
    virtual void stop() = 0;
};

/// Cancels a task; thread-safe. The analogue of tokio's AbortHandle.
class IoHandleImpl
{
public:
    virtual ~IoHandleImpl() = default;
    /// Queues stop() on the IO thread; idempotent.
    virtual void cancel() = 0;
    /// The task has been stopped (or never started because it was cancelled first).
    virtual bool finished() const = 0;
};

class IoHandle
{
public:
    IoHandle() = default;
    explicit IoHandle(std::shared_ptr<IoHandleImpl> impl)
        : impl_(std::move(impl))
    {}
    /// An invalid handle means "no runtime" (NullIoRuntime).
    bool valid() const noexcept { return impl_ != nullptr; }
    void cancel() const
    {
        if (impl_)
            impl_->cancel();
    }
    bool finished() const { return !impl_ || impl_->finished(); }

private:
    std::shared_ptr<IoHandleImpl> impl_;
};

/// The engine does not know Qt: IO nodes get this abstraction. QtIoRuntime comes with M4/M9.
class IoRuntime
{
public:
    virtual ~IoRuntime() = default;
    /// Hands the task to the IO thread together with the sender it receives in start().
    /// An invalid handle means the runtime cannot run tasks.
    virtual IoHandle run(std::unique_ptr<IoTask> task, NodeSender out) = 0;
    /// Runs `fn` on the IO thread. Thread-safe.
    virtual void post(std::move_only_function<void()> fn) = 0;
};

/// "engine has no async runtime": run() returns an invalid handle, post() drops the function.
class NullIoRuntime final : public IoRuntime
{
public:
    IoHandle run(std::unique_ptr<IoTask>, NodeSender) override { return {}; }
    void post(std::move_only_function<void()>) override {}
};

/// For tests: tasks and posted functions run on the thread that calls step(). Thread-safe.
class ManualIoRuntime final : public IoRuntime
{
public:
    ~ManualIoRuntime() override;
    IoHandle run(std::unique_ptr<IoTask> task, NodeSender out) override;
    void post(std::move_only_function<void()> fn) override;

    /// Runs everything queued: start() of new tasks, stop() of cancelled ones, posted functions.
    /// Returns how many items ran.
    std::size_t step();
    /// T6: after this, run() refuses tasks; every started task gets stop() (on this thread).
    void shutdown();

    std::size_t started() const;
    std::size_t stopped() const;

private:
    struct Entry;
    mutable std::mutex m_;
    std::vector<std::shared_ptr<Entry>> entries_;
    std::vector<std::move_only_function<void()>> posted_;
    bool shut_down_ = false;
    std::size_t started_ = 0, stopped_ = 0;
};

} // namespace hy
