#include "hy/editor_core/look.hpp"

#include "hy/editor_core/geometry.hpp"

namespace hy::editor {

namespace {

constexpr Rgba grey(std::uint8_t v)
{
    return {v, v, v};
}

/// The hues of data of one theme; the fields of `Look` are assigned from them.
struct Hues
{
    Rgba green, yellow, orange, red, blue, pink, lime, coral, violet, grey;
};

void set_data(Look &l, const Hues &h)
{
    l.data_number = h.green;
    l.data_bang = h.yellow;
    l.data_bool = h.pink;
    l.data_text = h.violet;
    l.data_list = h.orange;
    l.data_array = h.blue;
    l.data_error = h.red;
    l.data_any = h.grey;
    l.series = {h.green, h.orange, h.blue, h.pink, h.yellow, h.red, h.lime, h.coral};
}

} // namespace

// The table of M12-00 §4.11 (see docs/work/M12-assets/T1-tokens.png): a near-black theme and a
// light-grey one with white windows.
Look Look::dark()
{
    Look l;
    l.theme = Theme::Dark;
    l.bg = grey(0x0B);
    l.grid = grey(0x17);
    l.grid_major = grey(0x2E);
    l.grid_widget = grey(0x26);
    l.panel = grey(0x14);
    l.hover = grey(0x22);
    l.border = grey(0x2E);
    l.window_frame = grey(0x6A);
    l.scroll = grey(0x44);
    l.node = l.bg;
    l.frame = grey(0xD9);
    l.selection = grey(0xFF);
    l.guide = grey(0xC8);
    l.text = grey(0xF3);
    l.weak = grey(0xA6);
    l.dim = grey(0x8B);
    l.error = grey(0xFF);
    set_data(l, {.green = {0x6A, 0xA1, 0x5F},
                 .yellow = {0xC9, 0xA9, 0x3A},
                 .orange = {0xC8, 0x8A, 0x46},
                 .red = {0xE0, 0x60, 0x5C},
                 .blue = {0x6E, 0x8C, 0xF5},
                 .pink = {0xD9, 0x7A, 0xB8},
                 .lime = {0xA8, 0xC9, 0x4A},
                 .coral = {0xF0, 0x9A, 0x86},
                 .violet = {0xB8, 0x8A, 0xE0},
                 .grey = grey(0x8F)});
    return l;
}

Look Look::light()
{
    Look l;
    l.theme = Theme::Light;
    l.bg = grey(0xF2);
    l.grid = grey(0xE8);
    l.grid_major = grey(0xD2);
    l.grid_widget = grey(0xE0);
    l.panel = grey(0xFF);
    l.hover = grey(0xE6);
    l.border = grey(0xD2);
    l.window_frame = grey(0xAF);
    l.scroll = grey(0xBD);
    l.node = l.bg;
    l.frame = grey(0x2B);
    l.selection = grey(0x00);
    l.guide = grey(0x4A);
    l.text = grey(0x16);
    l.weak = grey(0x55);
    l.dim = grey(0x62);
    l.error = grey(0x00);
    set_data(l, {.green = {0x37, 0x74, 0x2F},
                 .yellow = {0x87, 0x69, 0x00},
                 .orange = {0xA9, 0x57, 0x0F},
                 .red = {0xC0, 0x30, 0x2C},
                 .blue = {0x2A, 0x4B, 0xCC},
                 .pink = {0xB0, 0x40, 0x8C},
                 .lime = {0x58, 0x74, 0x08},
                 .coral = {0xAA, 0x4A, 0x3A},
                 .violet = {0x8A, 0x4F, 0xC0},
                 .grey = grey(0x6B)});
    return l;
}

Rgba Look::port(PortType t) const
{
    switch (port_class(t)) {
    case PortClass::Number:
        return data_number;
    case PortClass::Bang:
        return data_bang;
    case PortClass::Bool:
        return data_bool;
    case PortClass::Text:
        return data_text;
    case PortClass::List:
        return data_list;
    case PortClass::Array:
        return data_array;
    case PortClass::Error:
        return data_error;
    case PortClass::Any:
        break;
    }
    return data_any;
}

} // namespace hy::editor
