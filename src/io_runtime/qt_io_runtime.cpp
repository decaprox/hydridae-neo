#include "hy/io_runtime/qt_io_runtime.hpp"

#include <mutex>
#include <utility>
#include <vector>

#include <QCoreApplication>
#include <QObject>
#include <QThread>

#include "hy/sys/pi_mutex.hpp"

namespace hy::io {

namespace {

struct Entry;

} // namespace

struct QtIoRuntime::Core
{
    sys::PiMutex m; // the scheduler thread queues at SCHED_FIFO (X-47)
    bool shut_down = false;
    QThread thread;
    QObject *context = nullptr; // lives on `thread`; queued calls go through it
    std::vector<std::shared_ptr<IoHandleImpl>> entries;
    std::size_t running = 0;

    /// Queues `fn` on the IO thread; false once shut down.
    bool queue(std::move_only_function<void()> fn)
    {
        std::lock_guard lock(m);
        if (shut_down || !context)
            return false;
        auto shared = std::make_shared<std::move_only_function<void()>>(std::move(fn));
        QMetaObject::invokeMethod(context, [shared] { (*shared)(); }, Qt::QueuedConnection);
        return true;
    }
};

namespace {

/// One task: its state is guarded by `m`; the task itself is touched only on the IO thread.
struct Entry final : IoHandleImpl, std::enable_shared_from_this<Entry>
{
    std::weak_ptr<QtIoRuntime::Core> core;
    std::unique_ptr<IoTask> task;
    NodeSender out;
    mutable sys::PiMutex m;
    bool started = false, cancelled = false, stopped = false;

    void cancel() override
    {
        {
            std::lock_guard lock(m);
            if (cancelled)
                return;
            cancelled = true;
        }
        if (auto c = core.lock())
            c->queue([self = shared_from_this()] { self->finish(); });
    }
    bool finished() const override
    {
        std::lock_guard lock(m);
        return stopped;
    }

    /// IO thread: start unless cancelled first.
    void begin()
    {
        {
            std::lock_guard lock(m);
            if (cancelled || stopped)
                return; // finish() follows (queued by cancel or shutdown)
            started = true;
        }
        if (auto c = core.lock()) {
            std::lock_guard lock(c->m);
            ++c->running;
        }
        task->start(out);
    }

    /// IO thread: stop (if started) and destroy the task. Idempotent.
    void finish()
    {
        bool was_started = false;
        {
            std::lock_guard lock(m);
            if (stopped)
                return;
            stopped = true;
            was_started = started;
        }
        if (was_started)
            task->stop();
        task.reset(); // the destructor runs on the IO thread
        if (auto c = core.lock()) {
            std::lock_guard lock(c->m);
            if (was_started)
                --c->running;
            std::erase_if(c->entries, [this](const auto &e) { return e.get() == this; });
        }
    }
};

} // namespace

QtIoRuntime::QtIoRuntime()
    : core_(std::make_shared<Core>())
{
    core_->thread.setObjectName("hy-io");
    core_->context = new QObject;
    core_->context->moveToThread(&core_->thread);
    core_->thread.start();
}

QtIoRuntime::~QtIoRuntime()
{
    shutdown();
}

IoHandle QtIoRuntime::run(std::unique_ptr<IoTask> task, NodeSender out)
{
    auto e = std::make_shared<Entry>();
    e->core = core_;
    e->task = std::move(task);
    e->out = std::move(out);
    {
        std::lock_guard lock(core_->m);
        if (core_->shut_down)
            return {};
        core_->entries.push_back(e);
    }
    if (!core_->queue([e] { e->begin(); }))
        return {};
    return IoHandle(e);
}

void QtIoRuntime::post(std::move_only_function<void()> fn)
{
    core_->queue(std::move(fn));
}

void QtIoRuntime::shutdown()
{
    std::vector<std::shared_ptr<IoHandleImpl>> entries;
    QObject *ctx = nullptr;
    {
        // From here on run() and post() queue nothing more; what is already queued runs before
        // the stop below.
        std::lock_guard lock(core_->m);
        if (core_->shut_down)
            return;
        core_->shut_down = true;
        entries = core_->entries;
        ctx = core_->context;
    }
    // Stop everything on the IO thread and wait for it.
    QMetaObject::invokeMethod(
        ctx,
        [&entries] {
            for (auto &h : entries) {
                auto *e = static_cast<Entry *>(h.get());
                {
                    std::lock_guard lock(e->m);
                    e->cancelled = true;
                }
                e->finish();
            }
        },
        Qt::BlockingQueuedConnection);
    {
        std::lock_guard lock(core_->m);
        core_->context = nullptr;
    }
    core_->thread.quit();
    core_->thread.wait();
    delete ctx; // its thread has finished: nothing else can touch it
}

QThread *QtIoRuntime::thread() const noexcept
{
    return &core_->thread;
}

std::size_t QtIoRuntime::running() const
{
    std::lock_guard lock(core_->m);
    return core_->running;
}

} // namespace hy::io
