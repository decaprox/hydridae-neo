// What a port of an image node is for, by its name (the nodes are made from tables).
#pragma once

#include <array>
#include <string>
#include <string_view>
#include <utility>

namespace hy::cv {

inline std::string port_help(std::string_view name)
{
    using P = std::pair<std::string_view, std::string_view>;
    static constexpr std::array table{
        P{"amount", "how strong, stored"},
        P{"brightness", "mean brightness, 0..255"},
        P{"circles", "list of {x y r}, pixels"},
        P{"contours", "list of {x y w h area cx cy}, the largest first"},
        P{"corners", "list of `x y`"},
        P{"count", "how many"},
        P{"coverage", "share of the picture, 0..1"},
        P{"diff", "what has changed"},
        P{"foreground", "share of the picture, 0..1"},
        P{"height", "new height, 0 keeps the proportions"},
        P{"histogram", "a list of counts per channel"},
        P{"image", "the picture"},
        P{"k", "size of the kernel, pixels"},
        P{"ksize", "size of the kernel, pixels, odd"},
        P{"level", "brightness, 0..255"},
        P{"lines", "list of `x1 y1 x2 y2`"},
        P{"lo", "the low threshold"},
        P{"mask", "white where it is so, black elsewhere"},
        P{"match", "{x y score} of the best place"},
        P{"motion", "how much moves"},
        P{"other", "the second picture, stored"},
        P{"out", "the new picture"},
        P{"radius", "radius, pixels"},
        P{"rects", "`x y w h`, or a list of them"},
        P{"roi", "part of the picture, `x y w h`"},
        P{"stats", "{mean, min, max} of each channel"},
        P{"template", "the picture to look for, stored"},
        P{"text", "the text of the code"},
        P{"width", "new width, pixels"},
    };
    for (const auto &[n, text] : table)
        if (n == name)
            return std::string(text);
    return {};
}

} // namespace hy::cv
