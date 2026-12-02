#include "hy/editor_core/math_layout.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <unordered_map>

#include "hy/editor_core/inspector_model.hpp"

namespace hy::editor {
namespace {

using expr::Syntax;
using Kind = Syntax::Kind;

// ------------------------------------------------------------------ metrics (em)

constexpr float ascent = 0.72f, descent = 0.22f; // of a line of text
constexpr float axis = 0.25f;                    // the maths axis above the baseline
constexpr float rule = 0.05f;                    // fraction bar, radical
constexpr float bin_space = 0.22f;               // around + − · (TeX medmuskip)
constexpr float rel_space = 0.28f;               // around = < ≤ (TeX thickmuskip)
constexpr float thin = 0.17f;                    // TeX thinmuskip
constexpr float script = 0.7f;                   // size of scripts

std::uint32_t next_cp(std::string_view s, std::size_t &i)
{
    const auto c = static_cast<unsigned char>(s[i]);
    int n = c < 0x80 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
    std::uint32_t cp = n == 0 ? c : n == 1 ? (c & 0x1F) : n == 2 ? (c & 0x0F) : (c & 0x07);
    ++i;
    while (n-- > 0 && i < s.size())
        cp = (cp << 6) | (static_cast<unsigned char>(s[i++]) & 0x3F);
    return cp;
}

/// Advance of one character of a serif math face, in em.
float advance(std::uint32_t c)
{
    if (c >= '0' && c <= '9')
        return 0.5f;
    if (c >= 'a' && c <= 'z') {
        switch (c) {
        case 'i':
        case 'j':
        case 'l':
            return 0.3f;
        case 'f':
        case 't':
        case 'r':
            return 0.38f;
        case 'm':
            return 0.86f;
        case 'w':
            return 0.72f;
        default:
            return 0.52f;
        }
    }
    if (c >= 'A' && c <= 'Z')
        return c == 'M' || c == 'W' ? 0.92f : c == 'I' ? 0.4f : 0.72f;
    if (c >= 0x3B1 && c <= 0x3C9) // Greek small
        return 0.56f;
    if (c >= 0x391 && c <= 0x3A9) // Greek capital
        return 0.72f;
    switch (c) {
    case '.':
    case ',':
    case 0x00B7: // ·
    case '|':
        return 0.28f;
    case '(':
    case ')':
        return 0.39f;
    case 0x221E: // ∞
        return 1.0f;
    case '$':
        return 0.5f;
    case '_':
        return 0.5f;
    default:
        return 0.78f; // operators and relations
    }
}

float text_width(std::string_view s)
{
    float w = 0;
    for (std::size_t i = 0; i < s.size();)
        w += advance(next_cp(s, i));
    return w;
}

// ------------------------------------------------------------------ boxes

/// A laid-out piece: origin at the left of its baseline, y down.
struct Box
{
    float w = 0, asc = 0, desc = 0;
    std::vector<MathRun> runs;
    std::vector<MathRule> rules;
    std::vector<MathDelim> delims;
    bool starts_digit = false, ends_digit = false; // to choose `2·3` over `23`

    void place(const Box &b, float dx, float dy)
    {
        for (MathRun r : b.runs) {
            r.x += dx;
            r.y += dy;
            runs.push_back(std::move(r));
        }
        for (MathRule r : b.rules) {
            r.x1 += dx, r.x2 += dx, r.y1 += dy, r.y2 += dy;
            rules.push_back(r);
        }
        for (MathDelim d : b.delims) {
            d.x += dx, d.top += dy, d.bottom += dy;
            delims.push_back(d);
        }
    }
    /// Appends `b` on the baseline after `gap` em.
    void append(const Box &b, float gap = 0)
    {
        const bool first = runs.empty() && rules.empty() && delims.empty();
        place(b, w + gap, 0);
        w += gap + b.w;
        asc = std::max(asc, b.asc);
        desc = std::max(desc, b.desc);
        if (first)
            starts_digit = b.starts_digit;
        ends_digit = b.ends_digit;
    }
};

Box text(std::string s, MathRun::Style style, float size)
{
    Box b;
    b.w = text_width(s) * size;
    b.asc = ascent * size;
    b.desc = descent * size;
    const bool digits = !s.empty() && s.front() >= '0' && s.front() <= '9';
    b.starts_digit = b.ends_digit = digits;
    b.runs.push_back({std::move(s), 0, 0, b.w, size, style});
    return b;
}

Box upright(std::string s, float size)
{
    return text(std::move(s), MathRun::Style::Upright, size);
}

/// An operator with space around it (none in scripts, as in TeX).
Box op(std::string s, float space, float size)
{
    Box b = upright(std::move(s), size);
    const float sp = size < 1 ? 0.0f : space * size;
    for (MathRun &r : b.runs)
        r.x += sp;
    b.w += 2 * sp;
    b.starts_digit = b.ends_digit = false;
    return b;
}

Box hbox(std::initializer_list<const Box *> parts)
{
    Box b;
    for (const Box *p : parts)
        b.append(*p);
    return b;
}

Box delimited(const Box &inner, MathDelim::Kind l, MathDelim::Kind r, float size)
{
    const float top = -std::max(inner.asc, ascent * size) - 0.06f * size;
    const float bottom = std::max(inner.desc, descent * size) + 0.06f * size;
    const float dw = (l == MathDelim::Kind::Bar ? 0.28f : 0.39f) * size;
    Box b;
    b.delims.push_back({l, 0, top, bottom, dw});
    b.place(inner, dw, 0);
    b.delims.push_back({r, dw + inner.w, top, bottom, dw});
    b.w = 2 * dw + inner.w;
    b.asc = -top;
    b.desc = bottom;
    return b;
}

Box parens(const Box &inner, float size)
{
    return delimited(inner, MathDelim::Kind::LParen, MathDelim::Kind::RParen, size);
}

Box fraction(const Box &num, const Box &den, float size)
{
    const float pad = 0.12f * size, gap = 0.14f * size;
    const float w = std::max(num.w, den.w) + 2 * pad;
    const float bar = -axis * size;
    const float num_base = bar - gap - num.desc;
    const float den_base = bar + gap + den.asc;
    Box b;
    b.place(num, (w - num.w) / 2, num_base);
    b.place(den, (w - den.w) / 2, den_base);
    b.rules.push_back({0.06f * size, bar, w - 0.06f * size, bar, rule * size});
    b.w = w;
    b.asc = num.asc - num_base;
    b.desc = den_base + den.desc;
    return b;
}

Box superscript(const Box &base, const Box &sup, float size)
{
    const float raise = std::max(0.42f * size, base.asc - 0.38f * size);
    Box b = base;
    b.place(sup, base.w + 0.04f * size, -raise);
    b.w = base.w + 0.04f * size + sup.w;
    b.asc = std::max(base.asc, raise + sup.asc);
    b.desc = std::max(base.desc, sup.desc - raise);
    b.ends_digit = false;
    return b;
}

Box subscript(const Box &base, const Box &sub, float size)
{
    const float lower = 0.2f * size;
    Box b = base;
    b.place(sub, base.w + 0.02f * size, lower);
    b.w = base.w + 0.02f * size + sub.w;
    b.desc = std::max(base.desc, lower + sub.desc);
    b.ends_digit = false;
    return b;
}

Box radical(const Box &inner, const Box *index, float size)
{
    const float gap = 0.12f * size;
    const float top = -(inner.asc + gap + rule * size);
    const float bottom = inner.desc;
    const float sign_w = 0.56f * size;
    const float lead = index ? std::max(0.0f, index->w - 0.25f * size) : 0.0f;
    Box b;
    const float x0 = lead, mid = (top + bottom) / 2 + 0.12f * size;
    // the tick, the long stroke down, the stroke up, the bar over the content
    b.rules.push_back({x0, mid, x0 + 0.12f * size, mid - 0.06f * size, rule * size});
    b.rules.push_back(
        {x0 + 0.12f * size, mid - 0.06f * size, x0 + 0.27f * size, bottom, 1.6f * rule * size});
    b.rules.push_back({x0 + 0.27f * size, bottom, x0 + sign_w, top, rule * size});
    b.rules.push_back({x0 + sign_w, top, x0 + sign_w + inner.w + 0.08f * size, top, rule * size});
    if (index)
        b.place(*index, 0, mid - 0.18f * size);
    b.place(inner, x0 + sign_w + 0.04f * size, 0);
    b.w = x0 + sign_w + inner.w + 0.12f * size;
    b.asc = -top + 0.04f * size;
    b.desc = bottom;
    if (index)
        b.asc = std::max(b.asc, -(mid - 0.18f * size) + index->asc);
    return b;
}

// ------------------------------------------------------------------ names

std::string greek(std::string_view name)
{
    static const std::unordered_map<std::string_view, std::string_view> table{
        {"alpha", "α"},  {"beta", "β"},    {"gamma", "γ"},  {"delta", "δ"}, {"epsilon", "ε"},
        {"zeta", "ζ"},   {"eta", "η"},     {"theta", "θ"},  {"iota", "ι"},  {"kappa", "κ"},
        {"lambda", "λ"}, {"mu", "μ"},      {"nu", "ν"},     {"xi", "ξ"},    {"omicron", "ο"},
        {"pi", "π"},     {"rho", "ρ"},     {"sigma", "σ"},  {"tau", "τ"},   {"upsilon", "υ"},
        {"phi", "φ"},    {"chi", "χ"},     {"psi", "ψ"},    {"omega", "ω"}, {"Gamma", "Γ"},
        {"Delta", "Δ"},  {"Theta", "Θ"},   {"Lambda", "Λ"}, {"Xi", "Ξ"},    {"Pi", "Π"},
        {"Sigma", "Σ"},  {"Upsilon", "Υ"}, {"Phi", "Φ"},    {"Psi", "Ψ"},   {"Omega", "Ω"}};
    const auto it = table.find(name);
    return it == table.end() ? std::string() : std::string(it->second);
}

bool all_digits(std::string_view s)
{
    return !s.empty() && std::ranges::all_of(s, [](char c) { return c >= '0' && c <= '9'; });
}

/// One name: `x`, `alpha` → α, `x_1` → x₁, `v_max` → v with an upright `max`, `pi` → π.
Box name_box(std::string_view name, float size)
{
    if (name == "inf")
        return upright("∞", size);
    if (name == "nan")
        return upright("NaN", size);
    if (name.starts_with('$'))
        return upright(std::string(name), size);
    const auto us = name.find('_');
    if (us != std::string_view::npos && us > 0 && us + 1 < name.size()) {
        const Box base = name_box(name.substr(0, us), size);
        const std::string_view rest = name.substr(us + 1);
        Box sub;
        if (all_digits(rest))
            sub = upright(std::string(rest), size * script);
        else if (rest.size() > 1 && greek(rest).empty())
            sub = upright(std::string(rest), size * script); // a word: `max`, `in`
        else
            sub = name_box(rest, size * script);
        return subscript(base, sub, size);
    }
    if (const std::string g = greek(name); !g.empty())
        return text(g, MathRun::Style::Italic, size);
    return text(std::string(name), MathRun::Style::Italic, size);
}

/// `1e-3` → 1·10⁻³; other spellings as written.
Box number_box(const std::string &s, float size)
{
    const auto e = s.find_first_of("eE");
    if (e == std::string::npos || e == 0 || e + 1 >= s.size())
        return upright(s, size);
    std::string exp = s.substr(e + 1);
    if (!exp.empty() && exp.front() == '+')
        exp.erase(0, 1);
    if (!exp.empty() && exp.front() == '-')
        exp = "−" + exp.substr(1);
    const Box mant = upright(s.substr(0, e), size);
    const Box dot = op("·", 0.1f, size);
    const Box ten = upright("10", size);
    Box b = hbox({&mant, &dot});
    b.append(superscript(ten, upright(exp, size * script), size));
    b.starts_digit = true;
    return b;
}

// ------------------------------------------------------------------ expressions

int prec(const Syntax &s)
{
    switch (s.kind) {
    case Kind::Cond:
        return 0;
    case Kind::Binary:
        if (s.text == "||")
            return 1;
        if (s.text == "&&")
            return 2;
        if (s.text == "+" || s.text == "-")
            return 4;
        if (s.text == "*" || s.text == "%")
            return 5;
        if (s.text == "/")
            return 8; // a fraction groups itself
        if (s.text == "^")
            return 7;
        return 3; // comparisons
    case Kind::Unary:
        return 6;
    default:
        return 8;
    }
}

Box layout(const Syntax &s, float size);

Box maybe_parens(const Syntax &s, bool need, float size)
{
    Box b = layout(s, size);
    return need ? parens(b, size) : b;
}

Box args_box(const std::vector<Syntax> &args, float size)
{
    Box b;
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (i > 0) {
            b.append(upright(",", size));
            b.w += thin * size;
        }
        b.append(layout(args[i], size));
    }
    return parens(b, size);
}

Box function(const Syntax &s, float size)
{
    const std::string &f = s.text;
    const auto &a = s.kids;
    if (a.size() == 1 && f == "sqrt")
        return radical(layout(a[0], size), nullptr, size);
    if (a.size() == 1 && f == "cbrt") {
        const Box idx = upright("3", size * 0.55f);
        return radical(layout(a[0], size), &idx, size);
    }
    if (a.size() == 1 && f == "abs")
        return delimited(layout(a[0], size), MathDelim::Kind::Bar, MathDelim::Kind::Bar, size);
    if (a.size() == 1 && f == "floor")
        return delimited(layout(a[0], size), MathDelim::Kind::LFloor, MathDelim::Kind::RFloor,
                         size);
    if (a.size() == 1 && f == "ceil")
        return delimited(layout(a[0], size), MathDelim::Kind::LCeil, MathDelim::Kind::RCeil, size);
    if (a.size() == 1 && f == "exp")
        return superscript(text("e", MathRun::Style::Italic, size), layout(a[0], size * script),
                           size);
    if (a.size() == 2 && f == "pow")
        return superscript(maybe_parens(a[0], prec(a[0]) < 8 || a[0].kind == Kind::Binary, size),
                           layout(a[1], size * script), size);
    if (a.size() == 2 && f == "hypot") {
        const Syntax two{Kind::Num, "2", {}};
        const Syntax sum{
            Kind::Binary,
            "+",
            {Syntax{Kind::Binary, "^", {a[0], two}}, Syntax{Kind::Binary, "^", {a[1], two}}}};
        return radical(layout(sum, size), nullptr, size);
    }
    Box name;
    if (f == "log10" || f == "log2")
        name = subscript(upright("log", size), upright(f.substr(3), size * script), size);
    else
        name = upright(f, size);
    // `sin x` for a plain argument, `sin(x + 1)` otherwise
    if (a.size() == 1 && (a[0].kind == Kind::Var || a[0].kind == Kind::Num)) {
        Box b = name;
        b.append(layout(a[0], size), thin * size);
        return b;
    }
    Box b = name;
    b.append(args_box(a, size));
    return b;
}

Box cases(const Syntax &s, float size)
{
    // c ? a : b  →  { a, c
    //                 b  otherwise     (nested conditions in the else branch become more rows)
    std::vector<std::pair<Box, Box>> rows;
    const Syntax *cur = &s;
    while (cur->kind == Kind::Cond) {
        rows.emplace_back(layout(cur->kids[1], size), layout(cur->kids[0], size));
        cur = &cur->kids[2];
    }
    rows.emplace_back(layout(*cur, size), upright("otherwise", size));
    float value_w = 0, cond_w = 0;
    for (const auto &[v, c] : rows) {
        value_w = std::max(value_w, v.w);
        cond_w = std::max(cond_w, c.w);
    }
    const float col_gap = 0.9f * size, row_gap = 0.25f * size;
    std::vector<float> baselines;
    float y = 0;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const float asc = std::max(rows[i].first.asc, rows[i].second.asc);
        if (i > 0) {
            const float prev_desc = std::max(rows[i - 1].first.desc, rows[i - 1].second.desc);
            y += std::max(prev_desc + row_gap + asc, 1.3f * size);
        }
        baselines.push_back(y);
    }
    const float first_asc = std::max(rows.front().first.asc, rows.front().second.asc);
    const float last_desc = std::max(rows.back().first.desc, rows.back().second.desc);
    // centre the rows on the axis
    const float top = -first_asc, bottom = baselines.back() + last_desc;
    const float shift = -axis * size - (top + bottom) / 2;
    Box body;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        body.place(rows[i].first, 0, baselines[i] + shift);
        body.place(rows[i].second, value_w + col_gap, baselines[i] + shift);
    }
    body.w = value_w + col_gap + cond_w;
    body.asc = -(top + shift);
    body.desc = bottom + shift;
    const float brace_w = 0.5f * size;
    Box b;
    b.delims.push_back(
        {MathDelim::Kind::LBrace, 0, -body.asc - 0.05f * size, body.desc + 0.05f * size, brace_w});
    b.place(body, brace_w + 0.12f * size, 0);
    b.w = brace_w + 0.12f * size + body.w;
    b.asc = body.asc + 0.05f * size;
    b.desc = body.desc + 0.05f * size;
    return b;
}

Box binary(const Syntax &s, float size)
{
    const std::string &o = s.text;
    const Syntax &l = s.kids[0];
    const Syntax &r = s.kids[1];
    if (o == "/")
        return fraction(layout(l, size), layout(r, size), size);
    if (o == "^") {
        const bool atom = l.kind == Kind::Var || l.kind == Kind::Num || l.kind == Kind::Call;
        return superscript(maybe_parens(l, !atom, size), layout(r, size * script), size);
    }
    const int p = prec(s);
    // left-associative: the right operand needs brackets at the same level (a − (b − c));
    // comparisons do not chain; a negative right operand is bracketed (a − (−b))
    const bool non_assoc = o == "-" || o == "%" || p == 3;
    const Box left = maybe_parens(l, prec(l) < p || (p == 3 && prec(l) == 3), size);
    const Box right =
        maybe_parens(r, prec(r) < p || (prec(r) == p && non_assoc) || r.kind == Kind::Unary, size);
    Box b = left;
    if (o == "*") {
        // 2x, a b, 2·3, x·2
        if (right.starts_digit) {
            b.append(op("·", bin_space, size));
        } else {
            // a word next to anything (`gain`, `sin`) keeps a thin space, letters touch: `2πft`
            const auto wordy = [](const Syntax &x) {
                return x.kind == Kind::Call ||
                       (x.kind == Kind::Var && x.text.find('_') == std::string::npos &&
                        greek(x.text).empty() && text_width(x.text) > 0.9f);
            };
            b.w += (wordy(l) || wordy(r) ? thin : 0.03f) * size;
        }
        b.append(right);
        return b;
    }
    static const std::unordered_map<std::string_view, std::pair<std::string_view, bool>> sym{
        {"+", {"+", false}}, {"-", {"−", false}},  {"%", {"mod", true}}, {"==", {"=", true}},
        {"!=", {"≠", true}}, {"<", {"<", true}},   {"<=", {"≤", true}},  {">", {">", true}},
        {">=", {"≥", true}}, {"&&", {"∧", false}}, {"||", {"∨", false}}};
    const auto it = sym.find(o);
    const std::string glyph = it == sym.end() ? o : std::string(it->second.first);
    const bool rel = it != sym.end() && it->second.second;
    b.append(op(glyph, rel ? rel_space : bin_space, size));
    b.append(right);
    return b;
}

Box layout(const Syntax &s, float size)
{
    switch (s.kind) {
    case Kind::Num:
        return number_box(s.text, size);
    case Kind::Var:
        return name_box(s.text, size);
    case Kind::Unary: {
        const Syntax &k = s.kids[0];
        Box b = upright(s.text == "-" ? "−" : "¬", size);
        b.w += 0.04f * size;
        b.append(maybe_parens(k, prec(k) < 6, size));
        b.starts_digit = false;
        return b;
    }
    case Kind::Binary:
        return binary(s, size);
    case Kind::Cond:
        return cases(s, size);
    case Kind::Call:
        return function(s, size);
    }
    return {};
}

} // namespace

MathLayout typeset(const std::vector<expr::Statement> &lines)
{
    // every line is `target = value`, the `=` signs in one column
    std::vector<Box> targets, values;
    float target_w = 0;
    for (const expr::Statement &st : lines) {
        targets.push_back(name_box(st.target, 1));
        values.push_back(layout(st.value, 1));
        target_w = std::max(target_w, targets.back().w);
    }
    const Box eq = op("=", rel_space, 1);
    MathLayout out;
    float y = 0;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const float asc = std::max(targets[i].asc, values[i].asc);
        const float desc = std::max(targets[i].desc, values[i].desc);
        if (i == 0) {
            y = asc;
        } else {
            const float prev = std::max(targets[i - 1].desc, values[i - 1].desc);
            y += std::max(prev + 0.35f + asc, 1.35f);
        }
        Box line;
        line.place(targets[i], target_w - targets[i].w, 0);
        line.place(eq, target_w, 0);
        line.place(values[i], target_w + eq.w, 0);
        for (MathRun r : line.runs) {
            r.y += y;
            out.runs.push_back(std::move(r));
        }
        for (MathRule r : line.rules) {
            r.y1 += y, r.y2 += y;
            out.rules.push_back(r);
        }
        for (MathDelim d : line.delims) {
            d.top += y, d.bottom += y;
            out.delims.push_back(d);
        }
        out.w = std::max(out.w, target_w + eq.w + values[i].w);
        out.h = y + desc;
    }
    return out;
}

std::shared_ptr<const MathLayout> typeset_statements(std::string_view code)
{
    const auto lines = expr::parse_statements(code);
    if (!lines)
        return nullptr;
    return std::make_shared<const MathLayout>(typeset(*lines));
}

std::shared_ptr<const MathLayout> formula_layout(const protocol::NodeView &n)
{
    if (n.ty != "formula" || n.error)
        return nullptr;
    // the canvas asks for every node on every frame: one typesetting per distinct code
    static std::unordered_map<std::string, std::shared_ptr<const MathLayout>> cache;
    std::string code = code_text(n);
    if (code.find_first_not_of(" \t\r\n") == std::string::npos)
        code = "y = x"; // what the node runs when it has no code
    if (const auto it = cache.find(code); it != cache.end())
        return it->second;
    if (cache.size() > 512)
        cache.clear();
    auto layout = typeset_statements(code);
    cache.emplace(std::move(code), layout);
    return layout;
}

} // namespace hy::editor
