// DenseIdMap: NodeId -> T for the engine's hot path (03-engine §5). A delivery looks up its node
// once; with a hash map that lookup (and two more) was a measurable part of every delivery.
//
// Ids of the document are small and dense (Graph hands them out in order), hidden ids start at
// `hidden_base` and are dense above it: each range is a vector indexed by the id. An id beyond
// `dense_limit` in its range (a hand-written patch with `"id": 4000000000`) goes to a hash map, so
// a sparse id never costs memory. Values are heap cells: a reference stays valid while other ids
// come and go, only erasing its own id invalidates it.
#pragma once

#include <algorithm>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

#include "hy/core/graph.hpp"

namespace hy {

template <class T>
class DenseIdMap
{
public:
    static constexpr std::uint32_t high_base = 0x8000'0000; // = hidden_base
    static constexpr std::uint32_t dense_limit = 1u << 20;  // per range

    T *find(NodeId id) noexcept
    {
        const std::unique_ptr<T> *c = cell(id);
        return c ? c->get() : nullptr;
    }
    const T *find(NodeId id) const noexcept
    {
        const std::unique_ptr<T> *c = cell(id);
        return c ? c->get() : nullptr;
    }
    bool contains(NodeId id) const noexcept { return find(id) != nullptr; }
    std::size_t size() const noexcept { return size_; }
    bool empty() const noexcept { return size_ == 0; }

    /// Inserts or replaces; returns the stored value.
    T &put(NodeId id, T value)
    {
        std::unique_ptr<T> &c = make_cell(id);
        if (c)
            *c = std::move(value);
        else {
            c = std::make_unique<T>(std::move(value));
            ++size_;
        }
        return *c;
    }

    /// Removes and returns the value; null if there was none.
    std::unique_ptr<T> take(NodeId id)
    {
        std::unique_ptr<T> out;
        if (id.v >= high_base) {
            const std::uint32_t i = id.v - high_base;
            if (i < high_.size())
                out = std::move(high_[i]);
            else if (const auto it = other_.find(id.v); it != other_.end()) {
                out = std::move(it->second);
                other_.erase(it);
            }
        } else if (id.v < low_.size()) {
            out = std::move(low_[id.v]);
        } else if (const auto it = other_.find(id.v); it != other_.end()) {
            out = std::move(it->second);
            other_.erase(it);
        }
        if (out)
            --size_;
        return out;
    }

    void clear()
    {
        low_.clear();
        high_.clear();
        other_.clear();
        size_ = 0;
    }

    /// Every entry in ascending id order: `f(NodeId, T&)`.
    template <class F>
    void for_each(F f) // called once per entry: taken by value, not forwarded
    {
        std::vector<std::uint32_t> big_low, big_high;
        for (const auto &[v, p] : other_)
            (v >= high_base ? big_high : big_low).push_back(v);
        std::ranges::sort(big_low);
        std::ranges::sort(big_high);
        for (std::size_t i = 0; i < low_.size(); ++i)
            if (low_[i])
                f(NodeId{static_cast<std::uint32_t>(i)}, *low_[i]);
        for (const std::uint32_t v : big_low)
            f(NodeId{v}, *other_.at(v));
        for (std::size_t i = 0; i < high_.size(); ++i)
            if (high_[i])
                f(NodeId{high_base + static_cast<std::uint32_t>(i)}, *high_[i]);
        for (const std::uint32_t v : big_high)
            f(NodeId{v}, *other_.at(v));
    }

private:
    const std::unique_ptr<T> *cell(NodeId id) const noexcept
    {
        if (id.v >= high_base) {
            const std::uint32_t i = id.v - high_base;
            if (i < high_.size())
                return &high_[i];
        } else if (id.v < low_.size()) {
            return &low_[id.v];
        }
        if (other_.empty())
            return nullptr;
        const auto it = other_.find(id.v);
        return it == other_.end() ? nullptr : &it->second;
    }

    std::unique_ptr<T> &make_cell(NodeId id)
    {
        const bool high = id.v >= high_base;
        const std::uint32_t i = high ? id.v - high_base : id.v;
        if (i >= dense_limit)
            return other_[id.v];
        std::vector<std::unique_ptr<T>> &v = high ? high_ : low_;
        if (i >= v.size())
            v.resize(std::max<std::size_t>(i + 1, v.size() * 2));
        return v[i];
    }

    std::vector<std::unique_ptr<T>> low_, high_;
    std::unordered_map<std::uint32_t, std::unique_ptr<T>> other_;
    std::size_t size_ = 0;
};

} // namespace hy
