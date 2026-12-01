#include "hy/editor_core/look.hpp"

#include "hy/editor_core/geometry.hpp"

namespace hy::editor {

Look Look::graphite()
{
    Look l;
    l.theme = Theme::Graphite;
    l.bg = {0x1F, 0x22, 0x26};
    l.grid = {255, 255, 255, 14};
    l.grid_major = {255, 255, 255, 30};
    l.node = {0x2A, 0x2E, 0x33};
    l.frame = {0xB4, 0xBC, 0xC6};
    l.text = {0xE6, 0xEA, 0xEE};
    l.weak = {0xE6, 0xEA, 0xEE, 153};
    l.accent = {0x4F, 0xA3, 0xF7};
    l.error = {220, 60, 60};
    return l;
}

Look Look::paper()
{
    Look l;
    l.theme = Theme::Paper;
    l.bg = {0xF3, 0xF0, 0xE6};
    l.grid = {0, 0, 0, 16};
    l.grid_major = {0, 0, 0, 36};
    l.node = {0xFA, 0xF8, 0xF1};
    l.frame = {0x3A, 0x3F, 0x46};
    l.text = {0x1E, 0x22, 0x28};
    l.weak = {0x1E, 0x22, 0x28, 153};
    l.accent = {0x1F, 0x6F, 0xD0};
    l.error = {200, 40, 40};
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
