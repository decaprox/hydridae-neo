#include "hy/editor_core/look.hpp"

#include "hy/editor_core/geometry.hpp"

namespace hy::editor {

// Gruvbox: dark `#282828 / #3c3836 / #ebdbb2`, light `#fbf1c7 / #f2e5bc / #3c3836`.
Look Look::graphite()
{
    Look l;
    l.theme = Theme::Graphite;
    l.bg = {0x28, 0x28, 0x28};
    l.grid = {0xEB, 0xDB, 0xB2, 14};
    l.grid_major = {0xEB, 0xDB, 0xB2, 30};
    l.node = {0x32, 0x30, 0x2F};
    l.frame = {0xA8, 0x99, 0x84};
    l.text = {0xEB, 0xDB, 0xB2};
    l.weak = {0xEB, 0xDB, 0xB2, 153};
    l.accent = {0x83, 0xA5, 0x98};
    l.error = {0xFB, 0x49, 0x34};
    l.panel = {0x32, 0x30, 0x2F};
    l.border = {0x50, 0x49, 0x45};
    l.hover = {0x3C, 0x38, 0x36};
    return l;
}

Look Look::paper()
{
    Look l;
    l.theme = Theme::Paper;
    l.bg = {0xFB, 0xF1, 0xC7};
    l.grid = {0x3C, 0x38, 0x36, 18};
    l.grid_major = {0x3C, 0x38, 0x36, 40};
    l.node = {0xF2, 0xE5, 0xBC};
    l.frame = {0x66, 0x5C, 0x54};
    l.text = {0x3C, 0x38, 0x36};
    l.weak = {0x3C, 0x38, 0x36, 153};
    l.accent = {0x07, 0x66, 0x78};
    l.error = {0x9D, 0x00, 0x06};
    l.panel = {0xEB, 0xDB, 0xB2};
    l.border = {0xD5, 0xC4, 0xA1};
    l.hover = {0xE2, 0xD2, 0xA5};
    return l;
}

Rgba Look::port(PortType t) const
{
    const auto c = port_color(t);
    if (theme == Theme::Graphite)
        return {c[0], c[1], c[2]};
    // on paper the colours are darkened, or the lines vanish on the light sheet
    const auto dark = [](std::uint8_t v) { return static_cast<std::uint8_t>(v * 0.62); };
    return {dark(c[0]), dark(c[1]), dark(c[2])};
}

} // namespace hy::editor
