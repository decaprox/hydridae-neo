// The `formula` box typeset like TeX (06-editor §7): its `name = expression` lines as math, with
// fractions, powers, roots, stretched brackets and cases, aligned on `=`.
//
// Qt-free: the layout is in em (the math font size), y down, origin at the top left of the
// block, so that the canvas geometry (hit tests, ports, wires) and the painter agree on the size.
// Glyph widths are estimates of a serif math face; the painter centres each run in its cell.
#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "hy/expr/expr.hpp"
#include "hy/protocol/messages.hpp"

namespace hy::editor {

struct MathRun
{
    enum class Style { Italic, Upright };
    std::string text; // UTF-8
    float x = 0;      // left of the cell
    float y = 0;      // baseline
    float w = 0;      // width of the cell
    float size = 1;   // em of this run (scripts are smaller)
    Style style = Style::Italic;
};

/// A straight stroke: fraction bars, the radical sign and its bar.
struct MathRule
{
    float x1 = 0, y1 = 0, x2 = 0, y2 = 0;
    float width = 0.05f;
};

/// A bracket that stretches to what it encloses.
struct MathDelim
{
    enum class Kind { LParen, RParen, Bar, LBrace, LFloor, RFloor, LCeil, RCeil };
    Kind kind = Kind::LParen;
    float x = 0, top = 0, bottom = 0, w = 0;
};

struct MathLayout
{
    float w = 0, h = 0; // the block, in em
    std::vector<MathRun> runs;
    std::vector<MathRule> rules;
    std::vector<MathDelim> delims;
};

/// Typesets `formula` lines (the node's code); null if the code does not parse.
std::shared_ptr<const MathLayout> typeset_statements(std::string_view code);
/// The same from parsed lines.
MathLayout typeset(const std::vector<expr::Statement> &lines);

/// Pixels per em of the math at zoom 1 (patch units).
inline constexpr float math_em = 15;
/// Room around the math inside the box (patch units).
inline constexpr float math_pad_x = 8, math_pad_y = 5;

/// The typeset code of a `formula` node, or null when it is shown as an ordinary box (another
/// type, an error, code that does not parse). Cached by code text.
std::shared_ptr<const MathLayout> formula_layout(const protocol::NodeView &n);

} // namespace hy::editor
