// QtTask: a base for IoTasks built from Qt objects (07 §3): the sender, a stopped flag and the
// reconnect timer every device node needs. Lives on the IO thread.
#pragma once

#include <chrono>
#include <functional>
#include <memory>

#include <QObject>
#include <QTimer>

#include "hy/engine/devices.hpp"
#include "hy/engine/io.hpp"

namespace hy::io {

class QtTask : public IoTask
{
public:
    void start(NodeSender out) final
    {
        out_ = std::move(out);
        stopped_ = false;
        on_start();
    }
    void stop() final
    {
        if (stopped_)
            return;
        stopped_ = true;
        reconnect_.reset();
        on_stop();
    }

protected:
    /// Create the Qt objects and begin (IO thread).
    virtual void on_start() = 0;
    /// Close and drop the Qt objects (IO thread). Called once.
    virtual void on_stop() {}

    /// Sends a message to the node; nothing after stop().
    template <class T>
    bool send(T payload) const
    {
        return !stopped_ && out_.send_value(std::move(payload));
    }
    bool stopped() const noexcept { return stopped_; }

    /// Calls `fn` once after `delay` (default: devices::reconnect_interval), unless stopped first;
    /// a second call replaces the first.
    void reconnect_later(std::function<void()> fn,
                         std::chrono::milliseconds delay = devices::reconnect_interval)
    {
        reconnect_ = std::make_unique<QTimer>();
        reconnect_->setSingleShot(true);
        QObject::connect(reconnect_.get(), &QTimer::timeout, [this, fn = std::move(fn)] {
            if (!stopped_)
                fn();
        });
        reconnect_->start(delay);
    }
    bool reconnect_pending() const noexcept { return reconnect_ && reconnect_->isActive(); }

private:
    NodeSender out_;
    bool stopped_ = true;
    std::unique_ptr<QTimer> reconnect_;
};

} // namespace hy::io
