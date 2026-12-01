#include "hy/engine/io.hpp"

#include <algorithm>

namespace hy {

bool NodeSender::send(AsyncMsg msg) const
{
    const auto inbox = inbox_.lock();
    return inbox && inbox->push(AsyncInbox{node_, generation_, std::move(msg)});
}

bool EngineHandle::send(PortRef to, Value value) const
{
    const auto inbox = inbox_.lock();
    return inbox && inbox->push(SendInbox{to, std::move(value)});
}

bool EngineHandle::call(std::move_only_function<void(Engine &)> fn) const
{
    const auto inbox = inbox_.lock();
    return inbox && inbox->push(CallInbox{std::move(fn)});
}

// ----------------------------------------------------------------------------- ManualIoRuntime

struct ManualIoRuntime::Entry final : IoHandleImpl
{
    std::unique_ptr<IoTask> task;
    NodeSender out;
    mutable std::mutex m; // guards the flags; the handle may outlive the runtime
    bool started = false;
    bool cancelled = false;
    bool stopped = false;

    void cancel() override
    {
        std::lock_guard lock(m);
        cancelled = true;
    }
    bool finished() const override
    {
        std::lock_guard lock(m);
        return stopped;
    }
};

ManualIoRuntime::~ManualIoRuntime()
{
    shutdown();
}

IoHandle ManualIoRuntime::run(std::unique_ptr<IoTask> task, NodeSender out)
{
    auto e = std::make_shared<Entry>();
    e->task = std::move(task);
    e->out = std::move(out);
    std::lock_guard lock(m_);
    if (shut_down_)
        return {};
    entries_.push_back(e);
    return IoHandle(e);
}

void ManualIoRuntime::post(std::move_only_function<void()> fn)
{
    std::lock_guard lock(m_);
    if (!shut_down_)
        posted_.push_back(std::move(fn));
}

std::size_t ManualIoRuntime::step()
{
    std::size_t ran = 0;
    // Snapshot under the lock, run outside it: tasks may call back into the runtime.
    std::vector<std::move_only_function<void()>> posted;
    std::vector<std::shared_ptr<Entry>> entries;
    {
        std::lock_guard lock(m_);
        posted.swap(posted_);
        entries = entries_;
    }
    for (auto &f : posted) {
        f();
        ++ran;
    }
    for (auto &e : entries) {
        bool start = false;
        {
            std::lock_guard lock(e->m);
            if (!e->started && !e->cancelled && !e->stopped) {
                e->started = true;
                start = true;
            }
        }
        if (start) {
            {
                std::lock_guard lock(m_);
                ++started_;
            }
            e->task->start(e->out);
            ++ran;
        }
    }
    for (auto &e : entries) {
        bool stop = false, was_started = false;
        {
            std::lock_guard lock(e->m);
            if (e->cancelled && !e->stopped) {
                e->stopped = true;
                stop = true;
                was_started = e->started;
            }
        }
        if (stop) {
            if (was_started) {
                e->task->stop();
                std::lock_guard lock(m_);
                ++stopped_;
            }
            e->task.reset(); // the destructor runs here, "on the IO thread"
            ++ran;
        }
    }
    {
        std::lock_guard lock(m_);
        std::erase_if(entries_, [](const auto &e) {
            std::lock_guard l(e->m);
            return e->stopped;
        });
    }
    return ran;
}

void ManualIoRuntime::shutdown()
{
    {
        std::lock_guard lock(m_);
        shut_down_ = true;
        for (auto &e : entries_) {
            std::lock_guard l(e->m);
            e->cancelled = true;
        }
        posted_.clear();
    }
    step();
}

std::size_t ManualIoRuntime::started() const
{
    std::lock_guard lock(m_);
    return started_;
}

std::size_t ManualIoRuntime::stopped() const
{
    std::lock_guard lock(m_);
    return stopped_;
}

} // namespace hy
