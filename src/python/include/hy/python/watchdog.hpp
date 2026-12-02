// The watchdog of synchronous Python calls (07 §1.5, closes H-406) and the stop of the @async
// worker (T6).
#pragma once

#include <chrono>

namespace hy::python {

/// `--python-timeout MS`: a synchronous call on the scheduler thread that runs longer gets
/// `hydridae.Timeout` raised inside it; 0 (the default) turns the watchdog off. Code stuck in a C
/// extension that never returns to the interpreter cannot be interrupted.
void set_call_timeout(std::chrono::milliseconds timeout);
std::chrono::milliseconds call_timeout();

/// Stops the `hy-python` worker and waits for it (T6: before the process ends; jobs still queued
/// are dropped). Idempotent; later @async calls report an error.
void stop_worker();

namespace detail {

/// Brackets one call (under the GIL): arms the watchdog for the calling thread; disarm() says
/// whether the timeout fired, and if it fired while the call was already done, clears the
/// pending exception so that it does not hit the next call.
class Watch
{
public:
    Watch();
    ~Watch();
    Watch(const Watch &) = delete;
    Watch &operator=(const Watch &) = delete;
    bool disarm(); // under the GIL; idempotent
    bool fired() const noexcept { return fired_; }

private:
    bool armed_ = false;
    bool fired_ = false;
    unsigned long long generation_ = 0;
};

} // namespace detail
} // namespace hy::python
