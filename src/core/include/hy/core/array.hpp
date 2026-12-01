// Typed immutable array (02-core §2). Copy is O(1).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

namespace hy {

/// Bool elements: 0/1 bytes in a contiguous buffer (not `vector<bool>`: NumPy and postcard need
/// it).
struct BoolVec
{
    std::vector<std::uint8_t> v;
    friend bool operator==(const BoolVec &, const BoolVec &) = default;
};

class Array
{
public:
    /// Alternative order = array kind number in the protocol (F64..Bool = 0..4). Do not change.
    using Data = std::variant<std::vector<double>, std::vector<float>, std::vector<std::int64_t>,
                              std::vector<std::uint8_t>, BoolVec>;
    enum class Kind : std::uint8_t { F64, F32, I64, U8, Bool };

    // One shared_ptr to the whole variant (not one per alternative): keeps Array at 16 bytes, so
    // that sizeof(Value) <= 24 (02-core §2).
    static Array f64(std::vector<double> v) { return Array(Data(std::move(v))); }
    static Array f32(std::vector<float> v) { return Array(Data(std::move(v))); }
    static Array i64(std::vector<std::int64_t> v) { return Array(Data(std::move(v))); }
    static Array u8(std::vector<std::uint8_t> v) { return Array(Data(std::move(v))); }
    static Array boolean(std::vector<std::uint8_t> v) { return Array(Data(BoolVec{std::move(v)})); }

    Kind kind() const noexcept { return static_cast<Kind>(p_->index()); }
    const Data &data() const noexcept { return *p_; }
    std::size_t size() const noexcept;

    /// Element as double (any kind); nullopt when out of range.
    std::optional<double> get_f64(std::size_t i) const noexcept;

    /// Deep equality: element-wise, `==` for floats (NaN != NaN); same buffer means equal.
    friend bool operator==(const Array &a, const Array &b)
    {
        return a.p_ == b.p_ || *a.p_ == *b.p_;
    }

private:
    explicit Array(Data d)
        : p_(std::make_shared<const Data>(std::move(d)))
    {}
    std::shared_ptr<const Data> p_;
};

} // namespace hy
