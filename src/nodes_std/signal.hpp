// Shared helpers for numeric data: numbers, arrays, waveforms and lists of numbers
// (05-nodes §3; rust:crates/hy-nodes-std/src/signal.rs). Not installed.
#pragma once

#include <expected>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "hy/core/value.hpp"

namespace hy::nodes_std {

/// Time base of a waveform (kept when an operation preserves the sampling).
struct Meta
{
    Timestamp t0;
    double dt = 0;
    std::optional<Unit> unit;
    friend bool operator==(const Meta &, const Meta &) = default;
};

/// Numeric data in one of its shapes.
struct Data
{
    // Scalar: samples is empty and `scalar` is set
    std::optional<double> scalar;
    std::vector<double> samples;
    std::optional<Meta> meta;

    static Data of_scalar(double x) { return {x, {}, std::nullopt}; }
    static Data of_samples(std::vector<double> s, std::optional<Meta> m = std::nullopt)
    {
        return {std::nullopt, std::move(s), std::move(m)};
    }
    bool is_scalar() const noexcept { return scalar.has_value(); }

    static std::optional<Data> from_value(const Value &v);
    Value into_value() const;
    friend bool operator==(const Data &, const Data &) = default;
};

/// Samples of an array, waveform or numeric list (a non-empty list of numbers); nullopt otherwise.
std::optional<std::pair<std::vector<double>, std::optional<Meta>>> samples(const Value &v);

Value to_value(std::vector<double> s, const std::optional<Meta> &meta);

/// Applies `f` to every number of a scalar / array / waveform / numeric list.
std::optional<Value> map_numeric(const Value &v, const std::function<double(double)> &f);

/// Evaluates `f` element-wise over operands; scalars broadcast. All arrays must have one length.
/// The time base of the first waveform operand is kept. For zero-length arrays `f` is called once
/// on zeros to learn the number of outputs.
std::expected<std::vector<Data>, std::string>
broadcast(std::span<const Data> ops,
          const std::function<std::vector<double>(std::span<const double>)> &f);

} // namespace hy::nodes_std
