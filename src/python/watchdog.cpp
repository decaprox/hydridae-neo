#include "hy/python/watchdog.hpp"

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

#include "hy/python/runtime.hpp"

namespace hy::python {

namespace {

std::atomic<std::int64_t> timeout_ms{0};

/// One call at a time is watched (the scheduler thread).
class Dog
{
public:
    static Dog &get()
    {
        static Dog *d = new Dog; // never destroyed: the thread runs to the end of the process
        return *d;
    }

    unsigned long long arm(unsigned long thread, std::chrono::milliseconds t)
    {
        std::lock_guard l(m_);
        armed_ = true;
        fired_ = false;
        thread_ = thread;
        deadline_ = std::chrono::steady_clock::now() + t;
        ++generation_;
        cv_.notify_all();
        return generation_;
    }
    /// Whether it fired for `generation`.
    bool disarm(unsigned long long generation)
    {
        std::lock_guard l(m_);
        const bool fired = fired_ && generation == generation_;
        if (generation == generation_)
            armed_ = false;
        return fired;
    }

private:
    Dog()
    {
        std::thread([this] { run(); }).detach();
    }

    void run()
    {
        std::unique_lock l(m_);
        while (true) {
            cv_.wait(l, [this] { return armed_; });
            const auto gen = generation_;
            cv_.wait_until(l, deadline_, [&] { return !armed_ || generation_ != gen; });
            if (!armed_ || generation_ != gen)
                continue;
            // The call is still running: take the GIL (the interpreter hands it over between
            // bytecodes) and check again: a call disarms under the GIL, so if it is still armed
            // now, it is still inside Python.
            l.unlock();
            {
                py::gil_scoped_acquire gil;
                std::lock_guard again(m_);
                if (armed_ && generation_ == gen && !fired_) {
                    PyThreadState_SetAsyncExc(thread_, sdk().timeout.ptr());
                    fired_ = true;
                }
            }
            l.lock();
            cv_.wait(l, [&] { return !armed_ || generation_ != gen; });
        }
    }

    std::mutex m_;
    std::condition_variable cv_;
    bool armed_ = false, fired_ = false;
    unsigned long thread_ = 0;
    std::chrono::steady_clock::time_point deadline_;
    unsigned long long generation_ = 0;
};

} // namespace

void set_call_timeout(std::chrono::milliseconds timeout)
{
    timeout_ms = std::max<std::int64_t>(timeout.count(), 0);
}

std::chrono::milliseconds call_timeout()
{
    return std::chrono::milliseconds(timeout_ms.load());
}

namespace detail {

Watch::Watch()
{
    const auto t = call_timeout();
    if (t.count() <= 0)
        return;
    armed_ = true;
    generation_ = Dog::get().arm(PyThread_get_thread_ident(), t);
}

bool Watch::disarm()
{
    if (!armed_)
        return fired_;
    armed_ = false;
    fired_ = Dog::get().disarm(generation_);
    return fired_;
}

Watch::~Watch()
{
    if (armed_)
        disarm();
    if (fired_ && !PyErr_Occurred()) // fired, but the call ended first: drop the pending raise
        PyThreadState_SetAsyncExc(PyThread_get_thread_ident(), nullptr);
}

} // namespace detail
} // namespace hy::python
