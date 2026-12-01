// The payload type of messages that reach a node from another thread (Node::on_async).
#pragma once

#include <memory>

namespace hy {

/// Base of what an async task or another thread sends to a node; the node downcasts it.
struct AsyncPayload
{
    virtual ~AsyncPayload() = default;
};
using AsyncMsg = std::unique_ptr<AsyncPayload>;

/// Carries any value as a payload: `send_value(42)` on the sender side, `payload_cast<int>(msg)`
/// on the node side.
template <class T>
struct PayloadBox final : AsyncPayload
{
    explicit PayloadBox(T v)
        : value(std::move(v))
    {}
    T value;
};

/// The value inside a PayloadBox<T>; null if `msg` is empty or carries something else.
template <class T>
const T *payload_cast(const AsyncMsg &msg) noexcept
{
    const auto *box = dynamic_cast<const PayloadBox<T> *>(msg.get());
    return box ? &box->value : nullptr;
}

} // namespace hy
