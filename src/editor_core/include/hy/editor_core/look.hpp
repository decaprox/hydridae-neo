// The colours of the editor (06-editor §13, §13.1): two themes after Gruvbox, "graphite" (dark) and
// "paper" (light). Every colour of the canvas and of the application style comes from here.
// Qt-free: plain RGBA.
#pragma once

#include <array>
#include <cstdint>

#include "hy/core/ports.hpp"

namespace hy::editor {

struct Rgba
{
    std::uint8_t r = 0, g = 0, b = 0, a = 255;
    friend bool operator==(const Rgba &, const Rgba &) = default;
};

enum class Theme { Graphite, Paper };

struct Look
{
    Rgba bg, grid, grid_major, node, frame, text, weak, accent, error;
    Rgba panel, border, hover; // the chrome around the canvas (docks, menus, fields)
    float grid_step = 20;     // patch units
    int grid_major_every = 5; // a thicker line every N cells
    Theme theme = Theme::Graphite;

    static Look graphite();
    static Look paper();
    static Look of(Theme t) { return t == Theme::Graphite ? graphite() : paper(); }
    /// The colour of a port type on this theme (darker on paper).
    Rgba port(PortType t) const;
};

} // namespace hy::editor
