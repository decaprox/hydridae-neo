// The colours of the editor (06-editor §13, §13.1; M12-01): two themes, dark and light. The
// interface is neutral grey (R = G = B); only data is coloured: wires, ports, live values and chart
// series. The colours of data are yellow, orange, green, red, blue, pink, lime, coral, violet and
// grey; there is no teal and no light blue (cyan) anywhere. Every colour of the canvas and of the
// application style comes from here. Qt-free: plain RGBA.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "hy/core/ports.hpp"

namespace hy::editor {

struct Rgba
{
    std::uint8_t r = 0, g = 0, b = 0, a = 255;
    friend bool operator==(const Rgba &, const Rgba &) = default;
};

enum class Theme { Dark, Light };

// The three widths of a line (editor-style §4.12.1): the role of a line is told by its width.
// Screen pixels, whatever the zoom is.
inline constexpr float line_thin = 1.0f;   // grid, dimension and guide lines, hairlines, fields
inline constexpr float line_normal = 1.4f; // wires, chart series, ports, icons, hops
inline constexpr float line_heavy = 2.2f;  // outlines of nodes and widgets, axes, rules

struct Look
{
    // the canvas
    Rgba bg;          // the canvas
    Rgba grid;        // the fine grid of the canvas
    Rgba grid_major;  // the coarse grid of the canvas (the same grey as the hairlines)
    Rgba grid_widget; // the grid inside widgets
    // the chrome around the canvas: floating windows, menus, fields
    Rgba panel;  // windows and menus
    Rgba hover;  // hover and active fill
    Rgba border; // thin lines
    Rgba rule;   // heavy rules of windows and trays, the underline of a field
    Rgba scroll; // the handle of a scroll bar
    // objects of the patch
    Rgba node;      // the fill of a block
    Rgba frame;     // the outline of a block
    Rgba selection; // dimensions of what is selected, marks; also the ink of widget marks
    Rgba guide;     // guide lines and distances (M12-06)
    // text
    Rgba text, weak, dim; // text, weak text, dim text (captions of sections)
    Rgba error;           // error text and the marker of an error (not red: it keeps to the grey)
    // data: the only colours; one per class of port type (`port_class`, 06 §5)
    Rgba data_number; // Int, Float, Number, Quantity: wires, ports, live values (green)
    Rgba data_bang;   // Bang (yellow)
    Rgba data_bool;   // Bool (pink)
    Rgba data_text;   // Symbol, String (violet)
    Rgba data_list;   // List, Dict (orange)
    Rgba data_array;  // Array, Waveform, Digital, Image, Bytes (blue)
    Rgba data_error;  // the type Error (red; the *state* of an error is told by `error`)
    Rgba data_any;    // Any, Timestamp (grey)
    /// Chart series, in this order: green (numbers), orange, blue, pink, yellow, red, lime, coral.
    std::array<Rgba, 8> series;

    float grid_step = 20;     // patch units
    int grid_major_every = 5; // a thicker line every N cells
    Theme theme = Theme::Dark;

    static Look dark();
    static Look light();
    static Look of(Theme t) { return t == Theme::Dark ? dark() : light(); }
    /// The colour of a port type on this theme: the colour of data of its class.
    Rgba port(PortType t) const;
    /// The colour of chart series `k` (the colours repeat after the eighth).
    Rgba series_color(std::size_t k) const { return series[k % series.size()]; }
};

} // namespace hy::editor
