// A mutex with priority inheritance and its condition variable (X-47). The scheduler thread may run
// at SCHED_FIFO (`hyd --rt`) and shares a few short locks with threads of normal priority (the
// inbox, the IO runtime's queues, the server's outbox). With a plain std::mutex a low-priority
// holder preempted by a third thread would keep the scheduler waiting for as long as that thread
// runs (priority inversion); with PTHREAD_PRIO_INHERIT the holder runs at the waiter's priority
// until it unlocks. Without contention it costs what a std::mutex does (one atomic in user space).
#pragma once

#include <chrono>
#include <mutex>

#include <pthread.h>

namespace hy::sys {

/// Lockable (std::lock_guard, std::unique_lock); not recursive.
class PiMutex
{
public:
    PiMutex();
    ~PiMutex();
    PiMutex(const PiMutex &) = delete;
    PiMutex &operator=(const PiMutex &) = delete;
    PiMutex(PiMutex &&) = delete;
    PiMutex &operator=(PiMutex &&) = delete;

    void lock();
    bool try_lock();
    void unlock();
    pthread_mutex_t *native_handle() noexcept { return &m_; }

private:
    pthread_mutex_t m_{};
};

/// A condition variable for PiMutex; timed waits are on CLOCK_MONOTONIC (a change of the wall
/// clock does not move them).
class PiCondition
{
public:
    PiCondition();
    ~PiCondition();
    PiCondition(const PiCondition &) = delete;
    PiCondition &operator=(const PiCondition &) = delete;
    PiCondition(PiCondition &&) = delete;
    PiCondition &operator=(PiCondition &&) = delete;

    void notify_one() noexcept;
    void notify_all() noexcept;
    void wait(std::unique_lock<PiMutex> &lock);
    /// False when `timeout` passed (or a spurious wake-up came at its very end).
    bool wait_until_mono(std::unique_lock<PiMutex> &lock, const timespec &deadline);

    template <class Pred>
    void wait(std::unique_lock<PiMutex> &lock, Pred pred)
    {
        while (!pred())
            wait(lock);
    }
    /// pred() at the end, as std::condition_variable::wait_for.
    template <class Pred>
    bool wait_for(std::unique_lock<PiMutex> &lock, std::chrono::nanoseconds timeout, Pred pred)
    {
        const timespec deadline = deadline_after(timeout);
        while (!pred())
            if (!wait_until_mono(lock, deadline))
                return pred();
        return true;
    }

    /// CLOCK_MONOTONIC now + `d` (negative: now).
    static timespec deadline_after(std::chrono::nanoseconds d) noexcept;

private:
    pthread_cond_t c_{};
};

} // namespace hy::sys
