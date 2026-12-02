// QtIoRuntime: the IO thread of the engine (01-architecture §2, §2.1). A QThread with its own event
// loop; IoTask::start, stop and the task's destructor run there, so the Qt objects a task creates
// (sockets, timers) live and die on that thread (T4).
#pragma once

#include <cstddef>
#include <memory>

#include "hy/engine/io.hpp"

class QThread;

namespace hy::io {

class QtIoRuntime final : public IoRuntime
{
public:
    /// Starts the IO thread. A QCoreApplication must exist (Qt's event loops need one).
    QtIoRuntime();
    /// shutdown().
    ~QtIoRuntime() override;
    QtIoRuntime(const QtIoRuntime &) = delete;
    QtIoRuntime &operator=(const QtIoRuntime &) = delete;

    IoHandle run(std::unique_ptr<IoTask> task, NodeSender out) override;
    void post(std::move_only_function<void()> fn) override;

    /// T6: refuses new tasks, stops every task on the IO thread (stop(), then the destructor),
    /// ends the thread and waits for it. Idempotent. Not from the IO thread itself.
    void shutdown();

    /// The IO thread (tests check where code runs).
    QThread *thread() const noexcept;
    /// Tasks started and not yet stopped.
    std::size_t running() const;

    struct Core; // shared with the handles, which may outlive the runtime

private:
    std::shared_ptr<Core> core_;
};

} // namespace hy::io
