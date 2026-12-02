// hy::Value <-> HyValue (ADR-0014). Header-only: the host and the plugin SDK share it.
//
// ValueView lends a Value to C code without copying its buffers: strings, arrays, frames and bytes
// are pointers into the Value. It must not outlive the Value it was made from. from_hy copies a
// HyValue into a new Value.
#pragma once

#include <cstring>
#include <deque>
#include <expected>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "hy/core/value.hpp"
#include "hy/plugin/hy_plugin.h"

namespace hy::plugin {

inline HyStr hy_str(std::string_view s) noexcept
{
    return HyStr{reinterpret_cast<const std::uint8_t *>(s.data()), s.size()};
}

inline std::string_view view(HyStr s) noexcept
{
    return s.len == 0 ? std::string_view{}
                      : std::string_view(reinterpret_cast<const char *>(s.ptr), s.len);
}

/// A HyValue that borrows from `value`; nested lists and dictionaries live inside the view.
class ValueView
{
public:
    explicit ValueView(const Value &value) { root_ = make(value); }
    ValueView(const ValueView &) = delete;
    ValueView &operator=(const ValueView &) = delete;

    const HyValue *get() const noexcept { return &root_; }

private:
    HyValue make(const Value &v)
    {
        HyValue out{};
        out.kind = static_cast<std::uint32_t>(v.index());
        std::visit([&](const auto &x) { fill(out, x); }, v.variant());
        return out;
    }

    static HyArray array_of(const Array &a) noexcept
    {
        HyArray out{static_cast<std::uint32_t>(a.kind()), nullptr, 0};
        std::visit(
            [&](const auto &vec) {
                if constexpr (std::is_same_v<std::decay_t<decltype(vec)>, BoolVec>) {
                    out.data = vec.v.data();
                    out.len = vec.v.size();
                } else {
                    out.data = vec.data();
                    out.len = vec.size();
                }
            },
            a.data());
        return out;
    }

    void fill(HyValue &, const Bang &) {}
    void fill(HyValue &o, bool b) { o.u.b = b; }
    void fill(HyValue &o, std::int64_t i) { o.u.i = i; }
    void fill(HyValue &o, double f) { o.u.f = f; }
    void fill(HyValue &o, const Quantity &q)
    {
        o.u.quantity.value = q.value;
        o.u.quantity.unit = hy_str(q.unit.view());
    }
    void fill(HyValue &o, const Symbol &s) { o.u.str = hy_str(s.view()); }
    void fill(HyValue &o, const StringPtr &s) { o.u.str = hy_str(s ? *s : std::string_view{}); }
    void fill(HyValue &o, const ListPtr &l)
    {
        auto &items = lists_.emplace_back(l ? l->size() : 0);
        for (std::size_t i = 0; i < items.size(); ++i)
            items[i] = make((*l)[i]);
        o.u.list = HyList{items.data(), items.size()};
    }
    void fill(HyValue &o, const DictPtr &d)
    {
        const std::size_t n = d ? d->size() : 0;
        auto &keys = strs_.emplace_back(n);
        auto &values = lists_.emplace_back(n);
        std::size_t i = 0;
        if (d)
            for (const auto &[k, v] : *d) {
                keys[i] = hy_str(k.view());
                values[i] = make(v);
                ++i;
            }
        o.u.dict = HyDict{keys.data(), values.data(), n};
    }
    void fill(HyValue &o, const Array &a) { o.u.array = array_of(a); }
    void fill(HyValue &o, const WaveformPtr &w)
    {
        auto &hw = waves_.emplace_back();
        if (w) {
            hw.t0_ns = w->t0.ns_since_epoch;
            hw.dt = w->dt;
            hw.unit = w->unit ? hy_str(w->unit->view()) : HyStr{nullptr, 0};
            hw.samples = array_of(w->samples);
        }
        o.u.waveform = &hw;
    }
    void fill(HyValue &o, const DigitalPtr &d)
    {
        auto &hd = digitals_.emplace_back();
        if (d) {
            auto &channels = strs_.emplace_back(d->channels.size());
            for (std::size_t i = 0; i < channels.size(); ++i)
                channels[i] = hy_str(d->channels[i].view());
            hd.t0_ns = d->t0.ns_since_epoch;
            hd.samplerate = d->samplerate;
            hd.channels = channels.data();
            hd.channel_count = channels.size();
            hd.unit_size = d->unit_size;
            hd.data = d->data ? d->data->data() : nullptr;
            hd.len = d->data ? d->data->size() : 0;
        }
        o.u.digital = &hd;
    }
    void fill(HyValue &o, const ImagePtr &img)
    {
        auto &hi = images_.emplace_back();
        if (img) {
            hi.width = img->width;
            hi.height = img->height;
            hi.stride = img->stride;
            hi.format = static_cast<std::uint32_t>(img->format);
            hi.timestamp_ns = img->timestamp.ns_since_epoch;
            hi.frame = img->frame;
            hi.data = img->data ? img->data->data() : nullptr;
            hi.len = img->data ? img->data->size() : 0;
        }
        o.u.image = &hi;
    }
    void fill(HyValue &o, const BytesPtr &b)
    {
        o.u.str = HyStr{b ? b->data() : nullptr, b ? b->size() : 0};
    }
    void fill(HyValue &o, const Timestamp &t) { o.u.timestamp_ns = t.ns_since_epoch; }
    void fill(HyValue &o, const ErrorPtr &e)
    {
        o.u.error.message = hy_str(e ? std::string_view(e->message) : std::string_view{});
        o.u.error.source = e && e->source ? hy_str(e->source->view()) : HyStr{nullptr, 0};
    }

    HyValue root_{};
    // deques: what is stored never moves
    std::deque<std::vector<HyValue>> lists_;
    std::deque<std::vector<HyStr>> strs_;
    std::deque<HyWaveform> waves_;
    std::deque<HyDigital> digitals_;
    std::deque<HyImage> images_;
};

namespace detail {

template <class T>
std::vector<T> copy_elems(const void *data, std::size_t len)
{
    std::vector<T> v(len);
    if (len)
        std::memcpy(v.data(), data, len * sizeof(T));
    return v;
}

inline std::expected<Array, std::string> array_from(const HyArray &a)
{
    if (a.len && !a.data)
        return std::unexpected("plugin sent an array without data");
    switch (a.kind) {
    case HY_ARRAY_F64:
        return Array::f64(copy_elems<double>(a.data, a.len));
    case HY_ARRAY_F32:
        return Array::f32(copy_elems<float>(a.data, a.len));
    case HY_ARRAY_I64:
        return Array::i64(copy_elems<std::int64_t>(a.data, a.len));
    case HY_ARRAY_U8:
        return Array::u8(copy_elems<std::uint8_t>(a.data, a.len));
    case HY_ARRAY_BOOL: {
        auto v = copy_elems<std::uint8_t>(a.data, a.len);
        for (auto &b : v)
            b = b ? 1 : 0;
        return Array::boolean(std::move(v));
    }
    default:
        return std::unexpected("plugin sent an array of unknown kind " + std::to_string(a.kind));
    }
}

inline BytesPtr bytes_from(const std::uint8_t *p, std::size_t len)
{
    return std::make_shared<const std::vector<std::uint8_t>>(p, p + (p ? len : 0));
}

constexpr int max_depth = 256;

inline std::expected<Value, std::string> from_hy(const HyValue &v, int depth)
{
    if (depth > max_depth)
        return std::unexpected("plugin sent a value nested too deep");
    switch (v.kind) {
    case HY_BANG:
        return Value::bang();
    case HY_BOOL:
        return Value::from(v.u.b);
    case HY_INT:
        return Value::from(v.u.i);
    case HY_FLOAT:
        return Value::from(v.u.f);
    case HY_QUANTITY:
        return Value::quantity(v.u.quantity.value, Symbol::intern(view(v.u.quantity.unit)));
    case HY_SYMBOL:
        return Value::symbol(view(v.u.str));
    case HY_STRING:
        return Value::string(view(v.u.str));
    case HY_LIST: {
        if (v.u.list.len && !v.u.list.items)
            return std::unexpected("plugin sent a list without items");
        std::vector<Value> items;
        items.reserve(v.u.list.len);
        for (std::size_t i = 0; i < v.u.list.len; ++i) {
            auto item = from_hy(v.u.list.items[i], depth + 1);
            if (!item)
                return item;
            items.push_back(std::move(*item));
        }
        return Value::list(std::move(items));
    }
    case HY_DICT: {
        const HyDict &d = v.u.dict;
        if (d.len && (!d.keys || !d.values))
            return std::unexpected("plugin sent a dict without entries");
        std::map<Symbol, Value> items;
        for (std::size_t i = 0; i < d.len; ++i) {
            auto item = from_hy(d.values[i], depth + 1);
            if (!item)
                return item;
            items.insert_or_assign(Symbol::intern(view(d.keys[i])), std::move(*item));
        }
        return Value::dict(std::move(items));
    }
    case HY_ARRAY: {
        auto a = array_from(v.u.array);
        if (!a)
            return std::unexpected(a.error());
        return Value::array(std::move(*a));
    }
    case HY_WAVEFORM: {
        if (!v.u.waveform)
            return std::unexpected("plugin sent a waveform without data");
        const HyWaveform &w = *v.u.waveform;
        auto samples = array_from(w.samples);
        if (!samples)
            return std::unexpected(samples.error());
        std::optional<Unit> unit;
        if (w.unit.len)
            unit = Symbol::intern(view(w.unit));
        return Value::waveform(Waveform{
            .t0 = Timestamp{w.t0_ns}, .dt = w.dt, .unit = unit, .samples = std::move(*samples)});
    }
    case HY_DIGITAL: {
        if (!v.u.digital)
            return std::unexpected("plugin sent digital data without data");
        const HyDigital &d = *v.u.digital;
        if (d.channel_count && !d.channels)
            return std::unexpected("plugin sent digital data without channel names");
        Digital out;
        out.t0 = Timestamp{d.t0_ns};
        out.samplerate = d.samplerate;
        for (std::size_t i = 0; i < d.channel_count; ++i)
            out.channels.push_back(Symbol::intern(view(d.channels[i])));
        out.unit_size = static_cast<std::uint8_t>(d.unit_size);
        out.data = bytes_from(d.data, d.len);
        return Value::digital(std::move(out));
    }
    case HY_IMAGE: {
        if (!v.u.image)
            return std::unexpected("plugin sent an image without data");
        const HyImage &i = *v.u.image;
        if (i.format > HY_PIXEL_F32)
            return std::unexpected("plugin sent an image of unknown pixel format " +
                                   std::to_string(i.format));
        Image out;
        out.width = i.width;
        out.height = i.height;
        out.stride = i.stride;
        out.format = static_cast<PixelFormat>(i.format);
        out.timestamp = Timestamp{i.timestamp_ns};
        out.frame = i.frame;
        out.data = bytes_from(i.data, i.len);
        return Value::image(std::move(out));
    }
    case HY_BYTES: {
        const auto *p = v.u.str.ptr;
        return Value::bytes(std::vector<std::uint8_t>(p, p + (p ? v.u.str.len : 0)));
    }
    case HY_TIMESTAMP:
        return Value::timestamp(Timestamp{v.u.timestamp_ns});
    case HY_ERROR: {
        std::optional<Symbol> source;
        if (v.u.error.source.len)
            source = Symbol::intern(view(v.u.error.source));
        return Value::error(view(v.u.error.message), source);
    }
    default:
        return std::unexpected("plugin sent a value of unknown kind " + std::to_string(v.kind));
    }
}

} // namespace detail

/// A copy of `v`; an error for a malformed value (unknown kind, missing data).
inline std::expected<Value, std::string> from_hy(const HyValue &v)
{
    return detail::from_hy(v, 0);
}

} // namespace hy::plugin
