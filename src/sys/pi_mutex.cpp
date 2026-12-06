#include "hy/sys/pi_mutex.hpp"

#include <algorithm>
#include <cerrno>
#include <ctime>
#include <system_error>

namespace hy::sys {

namespace {

void check(int rc, const char *what)
{
    if (rc != 0)
        throw std::system_error(rc, std::generic_category(), what);
}

} // namespace

PiMutex::PiMutex()
{
    pthread_mutexattr_t a;
    check(pthread_mutexattr_init(&a), "pthread_mutexattr_init");
    // ENOTSUP where the system has no PI futexes: a plain mutex then
    (void)pthread_mutexattr_setprotocol(&a, PTHREAD_PRIO_INHERIT);
    const int rc = pthread_mutex_init(&m_, &a);
    pthread_mutexattr_destroy(&a);
    check(rc, "pthread_mutex_init");
}

PiMutex::~PiMutex()
{
    pthread_mutex_destroy(&m_);
}

void PiMutex::lock()
{
    check(pthread_mutex_lock(&m_), "pthread_mutex_lock");
}

bool PiMutex::try_lock()
{
    const int rc = pthread_mutex_trylock(&m_);
    if (rc == EBUSY)
        return false;
    check(rc, "pthread_mutex_trylock");
    return true;
}

void PiMutex::unlock()
{
    pthread_mutex_unlock(&m_);
}

PiCondition::PiCondition()
{
    pthread_condattr_t a;
    check(pthread_condattr_init(&a), "pthread_condattr_init");
    check(pthread_condattr_setclock(&a, CLOCK_MONOTONIC), "pthread_condattr_setclock");
    const int rc = pthread_cond_init(&c_, &a);
    pthread_condattr_destroy(&a);
    check(rc, "pthread_cond_init");
}

PiCondition::~PiCondition()
{
    pthread_cond_destroy(&c_);
}

void PiCondition::notify_one() noexcept
{
    pthread_cond_signal(&c_);
}

void PiCondition::notify_all() noexcept
{
    pthread_cond_broadcast(&c_);
}

void PiCondition::wait(std::unique_lock<PiMutex> &lock)
{
    check(pthread_cond_wait(&c_, lock.mutex()->native_handle()), "pthread_cond_wait");
}

bool PiCondition::wait_until_mono(std::unique_lock<PiMutex> &lock, const timespec &deadline)
{
    const int rc = pthread_cond_timedwait(&c_, lock.mutex()->native_handle(), &deadline);
    if (rc == ETIMEDOUT)
        return false;
    check(rc, "pthread_cond_timedwait");
    return true;
}

timespec PiCondition::deadline_after(std::chrono::nanoseconds d) noexcept
{
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    if (d.count() <= 0)
        return t;
    d = std::min<std::chrono::nanoseconds>(d, std::chrono::hours(24 * 365)); // no overflow
    constexpr long long kGiga = 1'000'000'000;
    const long long ns = static_cast<long long>(t.tv_nsec) + d.count() % kGiga;
    t.tv_sec += static_cast<time_t>(d.count() / kGiga + ns / kGiga);
    t.tv_nsec = static_cast<long>(ns % kGiga);
    return t;
}

} // namespace hy::sys
