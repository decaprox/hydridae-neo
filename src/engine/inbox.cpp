#include "hy/engine/inbox.hpp"

namespace hy {

bool Inbox::push(InboxMsg msg)
{
    {
        std::lock_guard lock(m_);
        if (closed_)
            return false;
        q_.push_back(std::move(msg));
    }
    cv_.notify_one();
    return true;
}

bool Inbox::try_pop(InboxMsg &out)
{
    std::lock_guard lock(m_);
    if (q_.empty())
        return false;
    out = std::move(q_.front());
    q_.pop_front();
    return true;
}

bool Inbox::wait_pop(std::chrono::nanoseconds timeout, InboxMsg &out)
{
    std::unique_lock lock(m_);
    if (!cv_.wait_for(lock, timeout, [this] { return !q_.empty() || closed_; }) || q_.empty())
        return false;
    out = std::move(q_.front());
    q_.pop_front();
    return true;
}

void Inbox::close()
{
    std::deque<InboxMsg> dropped;
    {
        std::lock_guard lock(m_);
        closed_ = true;
        dropped.swap(q_);
    }
    cv_.notify_all();
    // `dropped` is destroyed outside the lock: payload destructors may be slow
}

bool Inbox::closed() const
{
    std::lock_guard lock(m_);
    return closed_;
}

std::size_t Inbox::size() const
{
    std::lock_guard lock(m_);
    return q_.size();
}

} // namespace hy
