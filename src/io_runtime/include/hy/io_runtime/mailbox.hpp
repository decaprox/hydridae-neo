// Mailbox<T>: what a node hands to its task on the IO thread (07 §3 p. 2: the handler never
// blocks). push() from the scheduler thread; the task attaches a handler on the IO thread and gets
// every item there, in order. Items pushed while nothing is attached wait.
#pragma once

#include <deque>
#include <functional>
#include <memory>
#include <mutex>

#include <QObject>
#include <QPointer>

#include "hy/sys/pi_mutex.hpp"

namespace hy::io {

template <class T>
class Mailbox : public std::enable_shared_from_this<Mailbox<T>>
{
public:
    static std::shared_ptr<Mailbox> make() { return std::shared_ptr<Mailbox>(new Mailbox); }

    /// Any thread.
    void push(T item)
    {
        std::lock_guard lock(m_);
        pending_.push_back(std::move(item));
        wake();
    }

    /// IO thread: deliver to `handler` from now on; `context` (a QObject of the task) carries the
    /// queued calls. Items already waiting are delivered next.
    void attach(QObject *context, std::function<void(T)> handler)
    {
        std::lock_guard lock(m_);
        target_ = context;
        handler_ = std::move(handler);
        if (!pending_.empty())
            wake();
    }

    /// IO thread: stop delivering; later items wait for the next attach.
    void detach()
    {
        std::lock_guard lock(m_);
        target_ = nullptr;
        handler_ = nullptr;
    }

private:
    Mailbox() = default;

    void wake() // under m_
    {
        if (!target_)
            return;
        QMetaObject::invokeMethod(
            target_.data(), [self = this->shared_from_this()] { self->drain(); },
            Qt::QueuedConnection);
    }

    void drain() // IO thread
    {
        std::deque<T> items;
        std::function<void(T)> handler;
        {
            std::lock_guard lock(m_);
            if (!handler_)
                return;
            items.swap(pending_);
            handler = handler_;
        }
        for (T &item : items)
            handler(std::move(item));
    }

    sys::PiMutex m_; // the scheduler thread posts at SCHED_FIFO (X-47)
    std::deque<T> pending_;
    QPointer<QObject> target_;
    std::function<void(T)> handler_;
};

} // namespace hy::io
