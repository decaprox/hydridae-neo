#include "hy/server/send_queue.hpp"

namespace hy::server {

using namespace protocol;

SendClass classify(const Value &v)
{
    if (v.get_if<ImagePtr>())
        return SendClass::Video;
    if (v.get_if<Array>() || v.get_if<WaveformPtr>() || v.get_if<DigitalPtr>() ||
        v.get_if<BytesPtr>())
        return SendClass::Data;
    if (const auto *l = v.get_if<ListPtr>()) {
        SendClass worst = SendClass::Values;
        for (const Value &x : **l)
            worst = std::max(worst, classify(x));
        return worst;
    }
    if (const auto *d = v.get_if<DictPtr>()) {
        SendClass worst = SendClass::Values;
        for (const auto &[k, x] : **d)
            worst = std::max(worst, classify(x));
        return worst;
    }
    return SendClass::Values;
}

SendQueue::Merged &SendQueue::merged(SendClass c)
{
    switch (c) {
    case SendClass::Data:
        return data_;
    case SendClass::Video:
        return video_;
    default:
        return values_;
    }
}

void SendQueue::push(ServerMsg msg)
{
    if (auto *v = std::get_if<Values>(&msg)) {
        for (auto &[sub, value] : v->items)
            merged(classify(value)).subs.insert_or_assign(sub, std::move(value));
        return;
    }
    if (auto *u = std::get_if<UiStates>(&msg)) {
        for (auto &[node, value] : u->items)
            merged(classify(value)).nodes.insert_or_assign(node, std::move(value));
        return;
    }
    auto bytes = encode(msg);
    control_bytes_ += bytes.size();
    control_.push_back(std::move(bytes));
}

std::optional<std::vector<std::uint8_t>> SendQueue::pop_merged(Merged &m)
{
    if (!m.subs.empty()) {
        Values out;
        for (auto &[sub, v] : m.subs)
            out.items.emplace_back(sub, std::move(v));
        m.subs.clear();
        return encode(ServerMsg(std::move(out)));
    }
    if (!m.nodes.empty()) {
        UiStates out;
        for (auto &[node, v] : m.nodes)
            out.items.emplace_back(node, std::move(v));
        m.nodes.clear();
        return encode(ServerMsg(std::move(out)));
    }
    return std::nullopt;
}

std::optional<std::vector<std::uint8_t>> SendQueue::pop(bool socket_idle)
{
    if (!control_.empty()) {
        auto frame = std::move(control_.front());
        control_.pop_front();
        control_bytes_ -= frame.size();
        return frame;
    }
    if (auto f = pop_merged(values_))
        return f;
    if (!socket_idle)
        return std::nullopt;
    if (auto f = pop_merged(data_))
        return f;
    return pop_merged(video_);
}

bool SendQueue::empty() const noexcept
{
    return control_.empty() && values_.subs.empty() && values_.nodes.empty() &&
           data_.subs.empty() && data_.nodes.empty() && video_.subs.empty() && video_.nodes.empty();
}

std::size_t SendQueue::pending(SendClass c) const noexcept
{
    switch (c) {
    case SendClass::Control:
        return control_.size();
    case SendClass::Values:
        return values_.subs.size() + values_.nodes.size();
    case SendClass::Data:
        return data_.subs.size() + data_.nodes.size();
    case SendClass::Video:
        return video_.subs.size() + video_.nodes.size();
    }
    return 0;
}

} // namespace hy::server
