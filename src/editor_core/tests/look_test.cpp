// The two themes of the editor (editor-style §4.11): the table of tokens, the contrast of text and
// data, no blue or teal, and nothing coloured but data.
#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <string>

#include "catch_amalgamated.hpp"
#include "hy/editor_core/geometry.hpp"
#include "hy/editor_core/look.hpp"

using namespace hy;
using namespace hy::editor;

namespace {

double linear(std::uint8_t v)
{
    const double c = v / 255.0;
    return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

double luminance(Rgba c)
{
    return 0.2126 * linear(c.r) + 0.7152 * linear(c.g) + 0.0722 * linear(c.b);
}

/// The WCAG contrast ratio of two opaque colours.
double contrast(Rgba a, Rgba b)
{
    const double la = luminance(a), lb = luminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

/// The hue in degrees, 0..360; a grey has none (-1).
double hue(Rgba c)
{
    const double r = c.r / 255.0, g = c.g / 255.0, b = c.b / 255.0;
    const double mx = std::max({r, g, b}), mn = std::min({r, g, b}), d = mx - mn;
    if (d == 0)
        return -1;
    double h = 0;
    if (mx == r)
        h = std::fmod((g - b) / d, 6.0);
    else if (mx == g)
        h = (b - r) / d + 2;
    else
        h = (r - g) / d + 4;
    h *= 60;
    return h < 0 ? h + 360 : h;
}

bool neutral(Rgba c)
{
    return c.r == c.g && c.g == c.b;
}

std::uint32_t hex(Rgba c)
{
    return (static_cast<std::uint32_t>(c.r) << 16) | (static_cast<std::uint32_t>(c.g) << 8) | c.b;
}

struct Named
{
    const char *name;
    Rgba Look::*field;
};

const Named neutrals[] = {
    {"bg", &Look::bg},
    {"grid", &Look::grid},
    {"grid_major", &Look::grid_major},
    {"grid_widget", &Look::grid_widget},
    {"panel", &Look::panel},
    {"hover", &Look::hover},
    {"border", &Look::border},
    {"rule", &Look::rule},
    {"scroll", &Look::scroll},
    {"node", &Look::node},
    {"frame", &Look::frame},
    {"selection", &Look::selection},
    {"guide", &Look::guide},
    {"text", &Look::text},
    {"weak", &Look::weak},
    {"dim", &Look::dim},
    {"error", &Look::error},
    {"data_any", &Look::data_any},
};

const Named data[] = {
    {"data_number", &Look::data_number}, {"data_bang", &Look::data_bang},
    {"data_bool", &Look::data_bool},     {"data_text", &Look::data_text},
    {"data_list", &Look::data_list},     {"data_array", &Look::data_array},
    {"data_error", &Look::data_error},   {"data_any", &Look::data_any},
};

// text and lines that must be readable on the canvas and on a window
const Named readable[] = {
    {"text", &Look::text},   {"weak", &Look::weak},           {"dim", &Look::dim},
    {"frame", &Look::frame}, {"selection", &Look::selection}, {"guide", &Look::guide},
    {"error", &Look::error},
};

std::vector<std::pair<std::string, Look>> themes()
{
    return {{"dark", Look::dark()}, {"light", Look::light()}};
}

} // namespace

TEST_CASE("the tokens are the table of the mock-up", "[look]")
{
    const Look d = Look::dark(), l = Look::light();
    REQUIRE(d.theme == Theme::Dark);
    REQUIRE(l.theme == Theme::Light);
    REQUIRE(hex(d.bg) == 0x0B0B0B);
    REQUIRE(hex(d.panel) == 0x141414);
    REQUIRE(hex(d.hover) == 0x222222);
    REQUIRE(hex(d.border) == 0x2E2E2E);
    REQUIRE(hex(d.grid) == 0x171717);
    REQUIRE(hex(d.grid_widget) == 0x262626);
    REQUIRE(hex(d.rule) == 0x7A7A7A);
    REQUIRE(hex(d.scroll) == 0x444444);
    REQUIRE(hex(d.text) == 0xF3F3F3);
    REQUIRE(hex(d.weak) == 0xA6A6A6);
    REQUIRE(hex(d.dim) == 0x8B8B8B);
    REQUIRE(hex(d.frame) == 0xD9D9D9);
    REQUIRE(hex(d.selection) == 0xFFFFFF);
    REQUIRE(hex(d.guide) == 0xC8C8C8);
    REQUIRE(hex(d.error) == 0xFFFFFF);
    // data: green, yellow, grey and the second series (orange) are the mock-up's
    REQUIRE(hex(d.data_number) == 0x6AA15F);
    REQUIRE(hex(d.data_bang) == 0xC9A93A);
    REQUIRE(hex(d.data_any) == 0x8F8F8F);
    REQUIRE(hex(d.series[1]) == 0xC88A46);
    REQUIRE(hex(d.data_list) == 0xC88A46);
    REQUIRE(hex(d.data_error) == 0xE0605C);
    REQUIRE(hex(d.data_array) == 0x6E8CF5);
    REQUIRE(hex(d.data_bool) == 0xD97AB8);
    REQUIRE(hex(d.data_text) == 0xB88AE0);
    REQUIRE(hex(d.series[6]) == 0xA8C94A); // lime
    REQUIRE(hex(d.series[7]) == 0xF09A86); // coral

    REQUIRE(hex(l.bg) == 0xF2F2F2);
    REQUIRE(hex(l.panel) == 0xFFFFFF);
    REQUIRE(hex(l.hover) == 0xE6E6E6);
    REQUIRE(hex(l.border) == 0xD2D2D2);
    REQUIRE(hex(l.grid) == 0xE8E8E8);
    REQUIRE(hex(l.grid_widget) == 0xE0E0E0);
    REQUIRE(hex(l.rule) == 0x858585);
    REQUIRE(hex(l.scroll) == 0xBDBDBD);
    REQUIRE(hex(l.text) == 0x161616);
    REQUIRE(hex(l.weak) == 0x555555);
    REQUIRE(hex(l.dim) == 0x626262);
    REQUIRE(hex(l.frame) == 0x2B2B2B);
    REQUIRE(hex(l.selection) == 0x000000);
    REQUIRE(hex(l.guide) == 0x4A4A4A);
    REQUIRE(hex(l.error) == 0x000000);
    REQUIRE(hex(l.data_number) == 0x37742F);
    REQUIRE(hex(l.data_bang) == 0x876900);
    REQUIRE(hex(l.data_any) == 0x6B6B6B);
    REQUIRE(hex(l.series[1]) == 0xA9570F);
    REQUIRE(hex(l.data_list) == 0xA9570F);
    REQUIRE(hex(l.data_error) == 0xC0302C);
    REQUIRE(hex(l.data_array) == 0x2A4BCC);
    REQUIRE(hex(l.data_bool) == 0xB0408C);
    REQUIRE(hex(l.data_text) == 0x8A4FC0);
    REQUIRE(hex(l.series[6]) == 0x587408);
    REQUIRE(hex(l.series[7]) == 0xAA4A3A);

    // the coarse grid is the same grey as the hairlines
    REQUIRE(d.grid_major == d.border);
    REQUIRE(l.grid_major == l.border);
    REQUIRE(Look::of(Theme::Dark).bg == d.bg);
    REQUIRE(Look::of(Theme::Light).bg == l.bg);
}

TEST_CASE("text and data are readable on the canvas and on a window (>= 4.5:1)", "[look]")
{
    for (const auto &[name, look] : themes()) {
        INFO(name);
        for (const Rgba ground : {look.bg, look.panel}) {
            for (const auto &n : readable) {
                INFO(n.name);
                REQUIRE(contrast(look.*n.field, ground) >= 4.5);
            }
            for (const auto &n : data) {
                INFO(n.name);
                REQUIRE(contrast(look.*n.field, ground) >= 4.5);
            }
            for (std::size_t k = 0; k < look.series.size(); ++k) {
                INFO("series " << k);
                REQUIRE(contrast(look.series[k], ground) >= 4.5);
            }
        }
    }
}

TEST_CASE("the rules of the drawing are seen on the canvas (>= 3:1), three widths", "[look]")
{
    // 4.6 : 1 on the dark canvas, 3.3 : 1 on the light one (editor-style §4.11, T1)
    REQUIRE(contrast(Look::dark().rule, Look::dark().bg) >= 4.5);
    REQUIRE(contrast(Look::light().rule, Look::light().bg) >= 3.0);
    REQUIRE(line_thin == 1.0f);
    REQUIRE(line_normal == 1.4f);
    REQUIRE(line_heavy == 2.2f);
}

TEST_CASE("data has blue, but no teal and no light blue", "[look]")
{
    for (const auto &[name, look] : themes()) {
        INFO(name);
        std::vector<Rgba> all;
        for (const auto &n : data)
            all.push_back(look.*n.field);
        all.insert(all.end(), look.series.begin(), look.series.end());
        for (const Rgba c : all) {
            const double h = hue(c);
            INFO("#" << std::hex << hex(c));
            const bool teal_or_cyan = h >= 150 && h <= 210; // teal, cyan, light blue
            REQUIRE_FALSE(teal_or_cyan);
        }
        // the owner's "blue" is a real blue (hue 215..245), the type of arrays and the 3rd series
        REQUIRE(hue(look.data_array) >= 215);
        REQUIRE(hue(look.data_array) <= 245);
        REQUIRE(look.series[2] == look.data_array);
    }
}

TEST_CASE("the interface is grey: only data is coloured", "[look]")
{
    for (const auto &[name, look] : themes()) {
        INFO(name);
        for (const auto &n : neutrals) {
            INFO(n.name);
            REQUIRE(neutral(look.*n.field));
            REQUIRE((look.*n.field).a == 255);
        }
        // the colours of data are not grey, but `any`
        for (const auto &n : data)
            if (std::string(n.name) != "data_any")
                REQUIRE_FALSE(neutral(look.*n.field));
        for (const Rgba c : look.series)
            REQUIRE_FALSE(neutral(c));
    }
}

TEST_CASE("the series are told apart and start with the colour of numbers", "[look]")
{
    for (const auto &[name, look] : themes()) {
        INFO(name);
        REQUIRE(look.series.size() == 8); // `chart` has up to eight series
        REQUIRE(look.series[0] == look.data_number);
        REQUIRE(look.series[1] == look.data_list); // orange
        for (std::size_t i = 0; i < look.series.size(); ++i)
            for (std::size_t j = i + 1; j < look.series.size(); ++j)
                REQUIRE(look.series[i] != look.series[j]);
        REQUIRE(look.series_color(0) == look.series[0]);
        REQUIRE(look.series_color(8) == look.series[0]); // the colours repeat
        REQUIRE(look.series_color(9) == look.series[1]);
    }
}

TEST_CASE("every class of port type has a colour of its own", "[look]")
{
    for (const auto &[name, look] : themes()) {
        INFO(name);
        // one representative per class; the eight colours differ pairwise
        const PortType reps[] = {PortType::Float,  PortType::Bang, PortType::Bool,
                                 PortType::Symbol, PortType::List, PortType::Array,
                                 PortType::Error,  PortType::Any};
        for (std::size_t i = 0; i < std::size(reps); ++i)
            for (std::size_t j = i + 1; j < std::size(reps); ++j)
                REQUIRE(look.port(reps[i]) != look.port(reps[j]));
        // the types of a class share it
        REQUIRE(look.port(PortType::Int) == look.port(PortType::Quantity));
        REQUIRE(look.port(PortType::String) == look.port(PortType::Symbol));
        REQUIRE(look.port(PortType::Dict) == look.port(PortType::List));
        REQUIRE(look.port(PortType::Waveform) == look.port(PortType::Bytes));
        REQUIRE(look.port(PortType::Timestamp) == look.port(PortType::Any));
        // the colours of the table
        REQUIRE(look.port(PortType::Float) == look.data_number);
        REQUIRE(look.port(PortType::Bang) == look.data_bang);
        REQUIRE(look.port(PortType::Bool) == look.data_bool);
        REQUIRE(look.port(PortType::Error) == look.data_error);
        // every port type shows on the canvas
        for (int i = 0; i <= static_cast<int>(PortType::Error); ++i)
            REQUIRE(contrast(look.port(static_cast<PortType>(i)), look.bg) >= 4.5);
    }
}
