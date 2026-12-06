#include "hy/server/send_queue.hpp"

#include <algorithm>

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

namespace {

/// Drops the points with x < keep_from (a chart's scrolled-out ones).
void trim(SeriesPoints &p, double keep_from)
{
    const auto it = std::ranges::lower_bound(p.x, keep_from);
    const auto n = it - p.x.begin();
    if (n <= 0)
        return;
    p.x.erase(p.x.begin(), it);
    p.y.erase(p.y.begin(), p.y.begin() + std::min<std::ptrdiff_t>(n, std::ssize(p.y)));
}

} // namespace

void SendQueue::push_series(UiSeries msg)
{
    series_f32_ = msg.f32;
    for (SeriesUpdate &u : msg.items) {
        const auto it = series_.find(u.node);
        if (u.reset || it == series_.end() || it->second.series.size() != u.series.size()) {
            series_.insert_or_assign(u.node, std::move(u));
            continue;
        }
        // appended to what waits (a reset stays one: with more points)
        SeriesUpdate &w = it->second;
        w.keep_from = u.keep_from;
        for (std::size_t i = 0; i < u.series.size(); ++i) {
            auto &to = w.series[i];
            auto &from = u.series[i];
            to.x.insert(to.x.end(), from.x.begin(), from.x.end());
            to.y.insert(to.y.end(), from.y.begin(), from.y.end());
            trim(to, w.keep_from);
        }
    }
}

void SendQueue::push(ServerMsg msg)
{
    if (auto *u = std::get_if<UiSeries>(&msg)) {
        push_series(std::move(*u));
        return;
    }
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

std::optional<std::vector<std::uint8_t>> SendQueue::pop_updates(bool socket_idle)
{
    if (auto f = pop_merged(values_))
        return f;
    if (!socket_idle)
        return std::nullopt;
    if (auto f = pop_merged(data_))
        return f;
    if (!series_.empty()) {
        UiSeries out{series_f32_, {}};
        for (auto &[node, u] : series_)
            out.items.push_back(std::move(u));
        series_.clear();
        return encode(ServerMsg(std::move(out)));
    }
    return pop_merged(video_);
}

std::optional<std::vector<std::uint8_t>> SendQueue::pop(bool socket_idle, Clock::time_point now)
{
    if (!control_.empty()) {
        auto frame = std::move(control_.front());
        control_.pop_front();
        control_bytes_ -= frame.size();
        return frame;
    }
    if (min_interval_.count() <= 0)
        return pop_updates(socket_idle);
    // X-41: a round sends what waits now; the next one starts min_interval later
    if (!in_round_) {
        if (!has_updates() || (round_start_ && now - *round_start_ < min_interval_))
            return std::nullopt;
        in_round_ = true;
        round_start_ = now;
    }
    auto f = pop_updates(socket_idle);
    if (!f && (socket_idle || !has_updates()))
        in_round_ = false;
    return f;
}

bool SendQueue::has_updates() const noexcept
{
    return !values_.subs.empty() || !values_.nodes.empty() || !data_.subs.empty() ||
           !data_.nodes.empty() || !series_.empty() || !video_.subs.empty() ||
           !video_.nodes.empty();
}

bool SendQueue::empty() const noexcept
{
    return control_.empty() && !has_updates();
}

std::size_t SendQueue::pending(SendClass c) const noexcept
{
    switch (c) {
    case SendClass::Control:
        return control_.size();
    case SendClass::Values:
        return values_.subs.size() + values_.nodes.size();
    case SendClass::Data:
        return data_.subs.size() + data_.nodes.size() + series_.size();
    case SendClass::Video:
        return video_.subs.size() + video_.nodes.size();
    }
    return 0;
}

} // namespace hy::server
