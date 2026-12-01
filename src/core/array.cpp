#include "hy/core/array.hpp"

namespace hy {

std::size_t Array::size() const noexcept
{
    return std::visit(
        [](const auto &x) -> std::size_t {
            if constexpr (std::is_same_v<std::decay_t<decltype(x)>, BoolVec>) {
                return x.v.size();
            } else {
                return x.size();
            }
        },
        *p_);
}

std::optional<double> Array::get_f64(std::size_t i) const noexcept
{
    if (i >= size())
        return std::nullopt;
    return std::visit(
        [i](const auto &x) -> double {
            if constexpr (std::is_same_v<std::decay_t<decltype(x)>, BoolVec>) {
                return x.v[i] != 0 ? 1.0 : 0.0;
            } else {
                return static_cast<double>(x[i]);
            }
        },
        *p_);
}

} // namespace hy
