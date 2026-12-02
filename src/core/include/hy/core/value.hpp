// `Value`: the type that flows over connections (02-core §2, ADR-0003).
// Immutable; copy is O(1): everything heavy sits behind a shared_ptr<const T>.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "hy/core/array.hpp"
#include "hy/core/symbol.hpp"
#include "hy/core/timestamp.hpp"

namespace hy {

class Value;

struct Bang
{
    friend bool operator==(Bang, Bang) noexcept = default;
};

struct Quantity
{
    double value = 0;
    Unit unit;
    friend bool operator==(const Quantity &, const Quantity &) noexcept = default;
};

using BytesPtr = std::shared_ptr<const std::vector<std::uint8_t>>;

struct Waveform
{
    Timestamp t0;
    double dt = 0; // seconds
    std::optional<Unit> unit;
    Array samples;
    friend bool operator==(const Waveform &, const Waveform &) = default;
};

struct Annotation
{
    std::uint64_t start = 0;
    std::uint64_t end = 0;
    Symbol decoder;
    Symbol row;
    std::string text;
    friend bool operator==(const Annotation &, const Annotation &) = default;
};

struct Digital
{
    Timestamp t0;
    double samplerate = 0; // Hz
    std::vector<Symbol> channels;
    std::uint8_t unit_size = 1; // bytes per sample
    BytesPtr data;
    std::optional<std::shared_ptr<const std::vector<Annotation>>> annotations;

    std::size_t sample_count() const noexcept
    {
        return data ? data->size() / std::max<std::size_t>(unit_size, 1) : 0;
    }
    /// Bit of channel `c` in sample `i`; false when out of range.
    bool bit(std::size_t i, std::size_t c) const noexcept;
    friend bool operator==(const Digital &, const Digital &);
};

enum class PixelFormat : std::uint8_t { Gray8, Gray16, Rgb8, Bgr8, Rgba8, F32 };
std::string_view pixel_format_name(PixelFormat f) noexcept;

struct Image
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t stride = 0;
    PixelFormat format = PixelFormat::Gray8;
    Timestamp timestamp;
    std::uint64_t frame = 0;
    BytesPtr data;
    friend bool operator==(const Image &, const Image &);
};

struct ErrorValue
{
    std::string message;
    std::optional<Symbol> source;
    friend bool operator==(const ErrorValue &, const ErrorValue &) = default;
};

using StringPtr = std::shared_ptr<const std::string>;
using ListPtr = std::shared_ptr<const std::vector<Value>>;
using DictPtr = std::shared_ptr<const std::map<Symbol, Value>>;
using WaveformPtr = std::shared_ptr<const Waveform>;
using DigitalPtr = std::shared_ptr<const Digital>;
using ImagePtr = std::shared_ptr<const Image>;
using ErrorPtr = std::shared_ptr<const ErrorValue>;

class Value
{
public:
    /// The order of alternatives is the variant number in postcard (02-core §4). DO NOT CHANGE.
    using Variant = std::variant<Bang,         // 0
                                 bool,         // 1
                                 std::int64_t, // 2  Int
                                 double,       // 3  Float
                                 Quantity,     // 4
                                 Symbol,       // 5
                                 StringPtr,    // 6
                                 ListPtr,      // 7
                                 DictPtr,      // 8
                                 Array,        // 9
                                 WaveformPtr,  // 10
                                 DigitalPtr,   // 11
                                 ImagePtr,     // 12
                                 BytesPtr,     // 13
                                 Timestamp,    // 14
                                 ErrorPtr>;    // 15

    Value() noexcept // Bang
        : v_()
    {}
    explicit Value(Variant v) noexcept(std::is_nothrow_move_constructible_v<Variant>)
        : v_(std::move(v))
    {}
    // Copy and move as the variant does, but a scalar (number, symbol, timestamp, bang) is copied
    // as it is and never destroyed: a Value moves several times per delivery, and the variant's
    // own move and destructor are an indirect call each, even for a double.
    Value(const Value &o)
        : v_(o.v_)
    {}
    Value(Value &&o) noexcept
        : v_(take(o.v_))
    {}
    Value &operator=(const Value &o)
    {
        if (this == &o)
            return *this;
        if (scalar(o.v_.index())) {
            drop();
            std::construct_at(&v_, copy_scalar(o.v_));
        } else if (scalar(v_.index())) {
            std::construct_at(&v_, o.v_);
        } else {
            v_ = o.v_;
        }
        return *this;
    }
    Value &operator=(Value &&o) noexcept
    {
        if (this == &o)
            return *this;
        if (scalar(o.v_.index())) {
            drop();
            std::construct_at(&v_, take(o.v_));
        } else if (scalar(v_.index())) {
            std::construct_at(&v_, std::move(o.v_));
        } else {
            v_ = std::move(o.v_);
        }
        return *this;
    }
    ~Value() { drop(); } // a scalar alternative has a trivial destructor: its lifetime just ends

    // Constructors (02 §2.1)
    static Value bang() noexcept { return Value(); }
    static Value from(bool b) { return Value(Variant(std::in_place_index<1>, b)); }
    static Value from(std::int64_t i) { return Value(Variant(std::in_place_index<2>, i)); }
    static Value from(int i) { return from(static_cast<std::int64_t>(i)); }
    static Value from(double d) { return Value(Variant(std::in_place_index<3>, d)); }
    static Value from(Symbol s) { return Value(Variant(std::in_place_index<5>, s)); }
    static Value quantity(double v, Unit u)
    {
        return Value(Variant(std::in_place_index<4>, Quantity{v, u}));
    }
    static Value symbol(std::string_view s) { return from(Symbol::intern(s)); }
    static Value string(std::string_view s);
    static Value list(std::vector<Value> items);
    static Value list(std::initializer_list<Value> items)
    {
        return list(std::vector<Value>(items));
    }
    static Value dict(std::map<Symbol, Value> items);
    static Value array(Array a) { return Value(Variant(std::in_place_index<9>, std::move(a))); }
    static Value waveform(Waveform w);
    static Value digital(Digital d);
    static Value image(Image i);
    static Value bytes(std::vector<std::uint8_t> b);
    static Value timestamp(Timestamp t) { return Value(Variant(std::in_place_index<14>, t)); }
    static Value error(std::string_view message, std::optional<Symbol> source = std::nullopt);

    /// One value from the tail of a list (02 §2.2): 0 items -> Bang, 1 -> the item, >=2 -> List.
    static Value rest_of(std::span<const Value> items);

    const Variant &variant() const noexcept { return v_; }
    std::size_t index() const noexcept { return v_.index(); }
    template <class T>
    const T *get_if() const noexcept
    {
        return std::get_if<T>(&v_);
    }

    // Accessors (02 §2.1)
    std::string_view type_name() const noexcept;
    std::optional<double> as_f64() const noexcept;
    std::optional<std::int64_t> as_i64() const noexcept;
    std::int64_t to_i64_lossy() const noexcept;
    bool is_number() const noexcept;
    bool is_truthy() const noexcept;

    /// Deep structural equality: `Int(1) != Float(1.0)`, `Symbol("a") != String("a")`, NaN != NaN.
    friend bool operator==(const Value &a, const Value &b);

private:
    /// Alternatives with trivial copy and destructor (static_asserts below).
    static constexpr bool scalar(std::size_t i) noexcept { return i <= 5 || i == 14; }
    /// What a move leaves behind is what std::variant's move leaves: the same scalar, or the
    /// moved-from pointer.
    static Variant take(Variant &v) noexcept
    {
        if (scalar(v.index()))
            return copy_scalar(v);
        return std::move(v);
    }
    /// A scalar alternative, copied without a visit. Only for scalar(v.index()).
    static Variant copy_scalar(const Variant &v) noexcept
    {
        switch (v.index()) {
        case 0:
            return Variant(std::in_place_index<0>);
        case 1:
            return Variant(std::in_place_index<1>, *std::get_if<1>(&v));
        case 2:
            return Variant(std::in_place_index<2>, *std::get_if<2>(&v));
        case 3:
            return Variant(std::in_place_index<3>, *std::get_if<3>(&v));
        case 4:
            return Variant(std::in_place_index<4>, *std::get_if<4>(&v));
        case 5:
            return Variant(std::in_place_index<5>, *std::get_if<5>(&v));
        default: // 14
            return Variant(std::in_place_index<14>, *std::get_if<14>(&v));
        }
    }
    /// Ends the current alternative before a new one is constructed in its place.
    void drop() noexcept
    {
        if (!scalar(v_.index()))
            v_.~Variant();
    }

    union
    { // one member: the union only lets the destructor skip scalars
        Variant v_;
    };
};

static_assert(sizeof(Value) <= 24, "02-core §2: sizeof(Value) <= 24");
static_assert(std::is_trivially_copyable_v<Bang> && std::is_trivially_copyable_v<Quantity> &&
                  std::is_trivially_copyable_v<Symbol> && std::is_trivially_copyable_v<Timestamp>,
              "Value::scalar: these alternatives are copied as they are and never destroyed");
static_assert(std::is_nothrow_move_constructible_v<Value>);
static_assert(std::is_nothrow_move_assignable_v<Value>);

/// Numbers compare as f64; Symbol and String compare by text; otherwise `==`.
bool loose_eq(const Value &a, const Value &b);

/// Text form (Rust `Display`, 02 §3.1).
std::string to_string(const Value &v);

using Attrs = std::map<std::string, Value>; // keys by bytes, like BTreeMap<String, _>

} // namespace hy
