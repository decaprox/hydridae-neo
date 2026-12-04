// sigrok / DSLogic through `sigrok-cli` (07 §5, docs/devices/dslogic.md). Port of
// rust:crates/hy-io-sigrok.
#pragma once

#include <chrono>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "hy/core/value.hpp"
#include "hy/engine/node.hpp"

namespace hy::io_sigrok {

struct Config
{
    std::string driver = "demo";
    std::optional<std::string> conn;
    std::vector<std::string> channels;
    std::string samplerate = "1m";
    std::uint64_t samples = 10000;
    std::optional<std::string> trigger;
    std::vector<std::string> config;
    std::optional<std::string> decoder;
    std::optional<std::string> annotations;
    std::chrono::milliseconds timeout{30000};

    static Config from_attrs(const Attrs &attrs);
    std::vector<std::string> capture_args(const std::string &out) const;
};

/// `1-106 uart-1: Frame error`.
std::optional<Annotation> parse_annotation(std::string_view line);
/// `--show`: samplerate, logic unit size, logic channel names.
std::tuple<std::optional<double>, std::optional<std::uint8_t>, std::vector<std::string>>
parse_show(std::string_view out);

/// `--list-supported`: the entries of one section ("Supported hardware drivers:", "Supported
/// protocol decoders:"), the id as the value and the description as the label.
std::vector<Choice> parse_supported(std::string_view out, std::string_view section);

void register_nodes(Registry &registry);

} // namespace hy::io_sigrok
