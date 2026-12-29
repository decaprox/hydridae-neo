// What a port with a usual name is for: the descriptions of nodes that are made from tables
// (array, list, wave, dict, scale). A port that needs more has a description of its own.
#pragma once

#include <array>
#include <string>
#include <string_view>
#include <utility>

namespace hy::nodes_std {

inline std::string port_help(std::string_view name)
{
    using P = std::pair<std::string_view, std::string_view>;
    static constexpr std::array table{
        P{"N", "number of samples, stored"},
        P{"array", "the samples"},
        P{"dict", "the dict"},
        P{"dt", "time between samples, s"},
        P{"duration", "length in seconds"},
        P{"end", "where to stop, not included; negative counts from the end"},
        P{"from", "start time, s"},
        P{"has", "true or false"},
        P{"in-hi", "input that gives out-hi"},
        P{"in-lo", "input that gives out-lo"},
        P{"index", "position, 0 is the first; negative counts from the end"},
        P{"item", "the item"},
        P{"key", "the key, stored"},
        P{"keys", "the keys"},
        P{"len", "how many there are"},
        P{"list", "the new list"},
        P{"max", "the largest"},
        P{"mean", "the average"},
        P{"min", "the smallest"},
        P{"missing", "the key that is not there"},
        P{"other", "the second one, stored"},
        P{"out", "the result"},
        P{"out-hi", "output at in-hi"},
        P{"out-lo", "output at in-lo"},
        P{"pairs", "a list of `key value` lists"},
        P{"positions", "where the peaks are: time for a waveform, else index"},
        P{"rms", "root mean square"},
        P{"spectrum", "amplitude by frequency"},
        P{"start", "where to begin; negative counts from the end"},
        P{"std", "standard deviation"},
        P{"step", "difference between neighbours"},
        P{"t0", "start time, ns since 1970"},
        P{"to", "end time, s"},
        P{"unit", "the unit"},
        P{"value", "the value"},
        P{"values", "the values"},
        P{"wave", "the new waveform"},
        P{"waveform", "the samples with their time base"},
    };
    for (const auto &[n, text] : table)
        if (n == name)
            return std::string(text);
    return {};
}

} // namespace hy::nodes_std
