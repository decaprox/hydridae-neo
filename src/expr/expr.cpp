#include "hy/expr/expr.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <variant>

namespace hy::expr {

std::string ParseError::to_string() const
{
    return message + " (at " + std::to_string(pos) + ")";
}

namespace {

using Err = std::unexpected<ParseError>;

Err err(std::size_t pos, std::string message)
{
    return Err(ParseError{pos, std::move(message)});
}

// ------------------------------------------------------------------ lexer

enum class T { Num, Ident, Dollar, Op, LParen, RParen, Comma, Question, Colon, Assign, Sep };

struct Tok
{
    Tok(T k, std::size_t p)
        : kind(k)
        , pos(p)
    {}
    T kind;
    std::size_t pos;
    double num = 0;        // Num
    std::string text;      // Ident, Op
    std::size_t index = 0; // Dollar
};

constexpr std::array<std::string_view, 16> kOps{"==", "!=", "<=", ">=", "&&", "||", "**", "+",
                                                "-",  "*",  "/",  "%",  "^",  "<",  ">",  "!"};

bool is_digit(char c)
{
    return c >= '0' && c <= '9';
}
bool is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
}
// Letters of any alphabet are allowed in identifiers; bytes of UTF-8 sequences count as letters.
bool is_ident_start(char c)
{
    return std::isalpha(static_cast<unsigned char>(c)) || c == '_' ||
           static_cast<unsigned char>(c) >= 0x80;
}
bool is_ident_part(char c)
{
    return is_ident_start(c) || is_digit(c);
}

std::string rust_f64(double v)
{
    char buf[400];
    const auto r = std::to_chars(buf, buf + sizeof buf, v, std::chars_format::fixed);
    return std::string(buf, r.ptr);
}

std::expected<std::vector<Tok>, ParseError> lex(std::string_view src)
{
    std::vector<Tok> out;
    std::size_t i = 0;
    const auto at = [&](std::size_t k) { return k < src.size() ? src[k] : '\0'; };
    while (i < src.size()) {
        const char c = src[i];
        if (c == '#') {
            while (i < src.size() && src[i] != '\n')
                ++i;
            continue;
        }
        if (c == '\n' || c == ';') {
            out.push_back({T::Sep, i});
            ++i;
            continue;
        }
        if (is_space(c)) {
            ++i;
            continue;
        }
        const std::size_t start = i;
        if (is_digit(c) || (c == '.' && is_digit(at(i + 1)))) {
            while (i < src.size() && (is_digit(src[i]) || src[i] == '.'))
                ++i;
            if (i < src.size() && (src[i] == 'e' || src[i] == 'E')) {
                std::size_t j = i + 1;
                if (j < src.size() && (src[j] == '+' || src[j] == '-'))
                    ++j;
                if (j < src.size() && is_digit(src[j])) {
                    i = j;
                    while (i < src.size() && is_digit(src[i]))
                        ++i;
                }
            }
            const std::string_view text = src.substr(start, i - start);
            double v = 0;
            const auto r = std::from_chars(text.data(), text.data() + text.size(), v);
            if (r.ec != std::errc() || r.ptr != text.data() + text.size())
                return err(start, "bad number `" + std::string(text) + "`");
            Tok t{T::Num, start};
            t.num = v;
            t.text = std::string(text); // the spelling, for display
            out.push_back(std::move(t));
            continue;
        }
        if (is_ident_start(c)) {
            while (i < src.size() && is_ident_part(src[i]))
                ++i;
            Tok t{T::Ident, start};
            t.text = std::string(src.substr(start, i - start));
            out.push_back(std::move(t));
            continue;
        }
        if (c == '$') {
            ++i;
            if (i < src.size() &&
                (src[i] == 'f' || src[i] == 'i' || src[i] == 'F' || src[i] == 'I'))
                ++i;
            const std::size_t ds = i;
            while (i < src.size() && is_digit(src[i]))
                ++i;
            std::size_t n = 0;
            const auto r = std::from_chars(src.data() + ds, src.data() + i, n);
            if (ds == i || r.ec != std::errc() || n < 1)
                return err(start, "expected `$1`, `$f1` or `$i1`");
            Tok t{T::Dollar, start};
            t.index = n;
            out.push_back(std::move(t));
            continue;
        }
        std::optional<T> simple;
        switch (c) {
        case '(':
            simple = T::LParen;
            break;
        case ')':
            simple = T::RParen;
            break;
        case ',':
            simple = T::Comma;
            break;
        case '?':
            simple = T::Question;
            break;
        case ':':
            simple = T::Colon;
            break;
        case '=':
            if (at(i + 1) != '=')
                simple = T::Assign;
            break;
        default:
            break;
        }
        if (simple) {
            out.push_back({*simple, start});
            ++i;
            continue;
        }
        const auto op = std::ranges::find_if(
            kOps, [&](std::string_view o) { return src.substr(i).starts_with(o); });
        if (op == kOps.end()) {
            // the whole UTF-8 character in the message
            std::size_t len = 1;
            while (i + len < src.size() &&
                   (static_cast<unsigned char>(src[i + len]) & 0xC0) == 0x80)
                ++len;
            return err(start, "unexpected `" + std::string(src.substr(i, len)) + "`");
        }
        Tok t{T::Op, start};
        t.text = std::string(*op);
        out.push_back(std::move(t));
        i += op->size();
    }
    return out;
}

std::string describe(const Tok &t)
{
    switch (t.kind) {
    case T::Num:
        return "number " + rust_f64(t.num);
    case T::Ident:
        return "`" + t.text + "`";
    case T::Dollar:
        return "`$" + std::to_string(t.index) + "`";
    case T::Op:
        return "`" + t.text + "`";
    case T::LParen:
        return "`(`";
    case T::RParen:
        return "`)`";
    case T::Comma:
        return "`,`";
    case T::Question:
        return "`?`";
    case T::Colon:
        return "`:`";
    case T::Assign:
        return "`=`";
    case T::Sep:
        return "end of line";
    }
    return {};
}

// ------------------------------------------------------------------ AST

struct Ast;
using AstPtr = std::unique_ptr<Ast>;

enum class A { Num, Var, Unary, Binary, Cond, Call };

struct Ast
{
    A kind = A::Num;
    double num = 0;
    std::string name; // Var, Call; operator for Unary / Binary
    std::vector<AstPtr> kids;
    std::size_t pos = 0; // Call
};

AstPtr make(A kind)
{
    auto a = std::make_unique<Ast>();
    a->kind = kind;
    return a;
}

using AstResult = std::expected<AstPtr, ParseError>;

class Parser
{
public:
    /// `keep_names`: constants stay variables named `pi`, `e`… (for display).
    Parser(std::vector<Tok> toks, std::size_t end, bool keep_names = false)
        : toks_(std::move(toks))
        , end_(end)
        , keep_names_(keep_names)
    {}

    bool done() const { return i_ >= toks_.size(); }
    const Tok &peek_tok() const { return toks_[i_]; }
    std::size_t pos() const { return i_ < toks_.size() ? toks_[i_].pos : end_; }

    AstResult expr()
    {
        auto c = or_();
        if (!c)
            return c;
        if (eat(T::Question)) {
            auto a = expr();
            if (!a)
                return a;
            if (!eat(T::Colon))
                return err(pos(), "expected `:` in `c ? a : b`");
            auto b = expr();
            if (!b)
                return b;
            auto n = make(A::Cond);
            n->kids.push_back(std::move(*c));
            n->kids.push_back(std::move(*a));
            n->kids.push_back(std::move(*b));
            return n;
        }
        return c;
    }

private:
    bool eat(T k)
    {
        if (i_ < toks_.size() && toks_[i_].kind == k) {
            ++i_;
            return true;
        }
        return false;
    }
    std::optional<std::string> eat_op(std::initializer_list<std::string_view> ops)
    {
        if (i_ < toks_.size() && toks_[i_].kind == T::Op &&
            std::ranges::find(ops, std::string_view(toks_[i_].text)) != ops.end())
            return toks_[i_++].text;
        return std::nullopt;
    }
    static AstPtr binary(std::string op, AstPtr l, AstPtr r)
    {
        auto n = make(A::Binary);
        n->name = std::move(op);
        n->kids.push_back(std::move(l));
        n->kids.push_back(std::move(r));
        return n;
    }

    template <class Next>
    AstResult left_assoc(std::initializer_list<std::string_view> ops, Next next)
    {
        auto l = (this->*next)();
        if (!l)
            return l;
        while (auto op = eat_op(ops)) {
            auto r = (this->*next)();
            if (!r)
                return r;
            l = binary(std::move(*op), std::move(*l), std::move(*r));
        }
        return l;
    }

    AstResult or_() { return left_assoc({"||"}, &Parser::and_); }
    AstResult and_() { return left_assoc({"&&"}, &Parser::cmp); }
    AstResult cmp()
    {
        auto l = add();
        if (!l)
            return l;
        if (auto op = eat_op({"==", "!=", "<", "<=", ">", ">="})) {
            auto r = add();
            if (!r)
                return r;
            return binary(std::move(*op), std::move(*l), std::move(*r));
        }
        return l;
    }
    AstResult add() { return left_assoc({"+", "-"}, &Parser::mul); }
    AstResult mul() { return left_assoc({"*", "/", "%"}, &Parser::unary); }
    AstResult unary()
    {
        if (auto op = eat_op({"-", "!", "+"})) {
            auto inner = unary();
            if (!inner)
                return inner;
            if (*op == "+")
                return inner;
            auto n = make(A::Unary);
            n->name = std::move(*op);
            n->kids.push_back(std::move(*inner));
            return n;
        }
        return power();
    }
    AstResult power()
    {
        auto base = atom();
        if (!base)
            return base;
        if (eat_op({"^", "**"})) {
            auto e = unary();
            if (!e)
                return e;
            return binary("^", std::move(*base), std::move(*e));
        }
        return base;
    }
    AstResult atom()
    {
        const std::size_t p = pos();
        if (done())
            return err(p, "unexpected end of expression");
        const Tok t = toks_[i_++];
        switch (t.kind) {
        case T::Num: {
            auto n = make(A::Num);
            n->num = t.num;
            n->name = t.text;
            return n;
        }
        case T::Dollar: {
            auto n = make(A::Var);
            n->name = "$" + std::to_string(t.index);
            return n;
        }
        case T::Ident: {
            if (eat(T::LParen)) {
                auto call = make(A::Call);
                call->name = t.text;
                call->pos = p;
                if (!eat(T::RParen)) {
                    for (;;) {
                        auto a = expr();
                        if (!a)
                            return a;
                        call->kids.push_back(std::move(*a));
                        if (eat(T::RParen))
                            break;
                        if (!eat(T::Comma))
                            return err(pos(), "expected `,` or `)`");
                    }
                }
                return call;
            }
            auto n = make(A::Num);
            if (keep_names_) {
                n->kind = A::Var;
                n->name = t.text;
            } else if (t.text == "pi")
                n->num = std::numbers::pi;
            else if (t.text == "e")
                n->num = std::numbers::e;
            else if (t.text == "inf")
                n->num = std::numeric_limits<double>::infinity();
            else if (t.text == "nan")
                n->num = std::numeric_limits<double>::quiet_NaN();
            else {
                n->kind = A::Var;
                n->name = t.text;
            }
            return n;
        }
        case T::LParen: {
            auto e = expr();
            if (!e)
                return e;
            if (!eat(T::RParen))
                return err(pos(), "expected `)`");
            return e;
        }
        default:
            return err(p, "unexpected " + describe(t));
        }
    }

    std::vector<Tok> toks_;
    std::size_t i_ = 0;
    std::size_t end_;
    bool keep_names_ = false;
};

Syntax to_syntax(const Ast &a)
{
    Syntax s;
    switch (a.kind) {
    case A::Num:
        s.kind = Syntax::Kind::Num;
        break;
    case A::Var:
        s.kind = Syntax::Kind::Var;
        break;
    case A::Unary:
        s.kind = Syntax::Kind::Unary;
        break;
    case A::Binary:
        s.kind = Syntax::Kind::Binary;
        break;
    case A::Cond:
        s.kind = Syntax::Kind::Cond;
        break;
    case A::Call:
        s.kind = Syntax::Kind::Call;
        break;
    }
    s.text = a.name;
    for (const AstPtr &k : a.kids)
        s.kids.push_back(to_syntax(*k));
    return s;
}

// ------------------------------------------------------------------ functions

using Fn1 = double (*)(double);
using Fn2 = double (*)(double, double);

Fn1 fn1(std::string_view name)
{
    // Lambdas without captures decay to function pointers; library overloads need wrapping.
    static const std::map<std::string_view, Fn1> table{
        {"sin", [](double x) { return std::sin(x); }},
        {"cos", [](double x) { return std::cos(x); }},
        {"tan", [](double x) { return std::tan(x); }},
        {"asin", [](double x) { return std::asin(x); }},
        {"acos", [](double x) { return std::acos(x); }},
        {"atan", [](double x) { return std::atan(x); }},
        {"sinh", [](double x) { return std::sinh(x); }},
        {"cosh", [](double x) { return std::cosh(x); }},
        {"tanh", [](double x) { return std::tanh(x); }},
        {"sqrt", [](double x) { return std::sqrt(x); }},
        {"cbrt", [](double x) { return std::cbrt(x); }},
        {"abs", [](double x) { return std::fabs(x); }},
        {"exp", [](double x) { return std::exp(x); }},
        {"ln", [](double x) { return std::log(x); }},
        {"log", [](double x) { return std::log(x); }},
        {"log10", [](double x) { return std::log10(x); }},
        {"log2", [](double x) { return std::log2(x); }},
        {"floor", [](double x) { return std::floor(x); }},
        {"ceil", [](double x) { return std::ceil(x); }},
        {"round", [](double x) { return std::round(x); }}, // half away from zero, like f64::round
        {"trunc", [](double x) { return std::trunc(x); }},
        {"frac", [](double x) { return x - std::trunc(x); }},
        {"sign", [](double x) { return x > 0.0   ? 1.0
                                       : x < 0.0 ? -1.0
                                                 : 0.0; }},
        {"deg", [](double x) { return x * (180.0 / std::numbers::pi); }},
        {"rad", [](double x) { return x * (std::numbers::pi / 180.0); }},
        {"db", [](double x) { return 20.0 * std::log10(std::fabs(x)); }},
        {"undb", [](double x) { return std::pow(10.0, x / 20.0); }},
    };
    const auto it = table.find(name);
    return it == table.end() ? nullptr : it->second;
}

Fn2 fn2(std::string_view name)
{
    static const std::map<std::string_view, Fn2> table{
        {"atan2", [](double a, double b) { return std::atan2(a, b); }},
        {"pow", [](double a, double b) { return std::pow(a, b); }},
        {"hypot", [](double a, double b) { return std::hypot(a, b); }},
        {"fmod", [](double a, double b) { return std::fmod(a, b); }},
        {"step", [](double edge, double x) { return x >= edge ? 1.0 : 0.0; }},
    };
    const auto it = table.find(name);
    return it == table.end() ? nullptr : it->second;
}

constexpr std::array<std::string_view, 36> kFunctions{
    "sin",   "cos",  "tan",   "asin",  "acos", "atan", "atan2", "sinh",  "cosh",
    "tanh",  "sqrt", "cbrt",  "abs",   "exp",  "ln",   "log",   "log10", "log2",
    "floor", "ceil", "round", "trunc", "frac", "sign", "deg",   "rad",   "db",
    "undb",  "pow",  "hypot", "fmod",  "step", "min",  "max",   "clamp", "lerp"};

} // namespace

std::span<const std::string_view> functions() noexcept
{
    return kFunctions;
}

// ------------------------------------------------------------------ compiled tree

namespace detail {

enum class Op {
    Num,
    Var,
    Neg,
    Not,
    Add,
    Sub,
    Mul,
    Div,
    Rem,
    Pow,
    Eq,
    Ne,
    Lt,
    Le,
    Gt,
    Ge,
    And,
    Or,
    Cond,
    F1,
    F2,
    Min,
    Max,
    Clamp,
    Lerp
};

struct Tree
{
    Op op = Op::Num;
    double num = 0;
    std::size_t slot = 0;
    Fn1 f1 = nullptr;
    Fn2 f2 = nullptr;
    std::vector<std::unique_ptr<Tree>> kids;

    double eval(const double *s) const
    {
        const auto k = [&](std::size_t i) { return kids[i]->eval(s); };
        const auto b = [](bool x) { return x ? 1.0 : 0.0; };
        switch (op) {
        case Op::Num:
            return num;
        case Op::Var:
            return s[slot];
        case Op::Neg:
            return -k(0);
        case Op::Not:
            return b(k(0) == 0.0);
        case Op::Add:
            return k(0) + k(1);
        case Op::Sub:
            return k(0) - k(1);
        case Op::Mul:
            return k(0) * k(1);
        case Op::Div:
            return k(0) / k(1);
        case Op::Rem:
            return std::fmod(k(0), k(1));
        case Op::Pow:
            return std::pow(k(0), k(1));
        case Op::Eq:
            return b(k(0) == k(1));
        case Op::Ne:
            return b(k(0) != k(1));
        case Op::Lt:
            return b(k(0) < k(1));
        case Op::Le:
            return b(k(0) <= k(1));
        case Op::Gt:
            return b(k(0) > k(1));
        case Op::Ge:
            return b(k(0) >= k(1));
        case Op::And: {
            const double l = k(0);
            const double r = k(1);
            return b(l != 0.0 && r != 0.0);
        }
        case Op::Or: {
            const double l = k(0);
            const double r = k(1);
            return b(l != 0.0 || r != 0.0);
        }
        case Op::Cond:
            return k(0) != 0.0 ? k(1) : k(2);
        case Op::F1:
            return f1(k(0));
        case Op::F2: {
            const double a = k(0);
            return f2(a, k(1));
        }
        case Op::Min:
        case Op::Max: {
            double acc = op == Op::Min ? std::numeric_limits<double>::infinity()
                                       : -std::numeric_limits<double>::infinity();
            for (const auto &c : kids) {
                const double v = c->eval(s);
                acc = op == Op::Min ? std::fmin(acc, v) : std::fmax(acc, v);
            }
            return acc;
        }
        case Op::Clamp: {
            const double x = k(0);
            const double lo = k(1);
            const double hi = k(2);
            return std::fmin(std::fmax(x, lo), hi);
        }
        case Op::Lerp: {
            const double a = k(0);
            const double c = k(1);
            return a + (c - a) * k(2);
        }
        }
        return 0.0;
    }
};

void TreeDeleter::operator()(Tree *t) const noexcept
{
    delete t;
}

} // namespace detail

namespace {

using detail::Op;
using detail::Tree;
using TreePtr = std::unique_ptr<Tree>;
using Slots = std::map<std::string, std::size_t>;

std::expected<TreePtr, ParseError> compile_ast(const Ast &ast, const Slots &slots)
{
    auto t = std::make_unique<Tree>();
    if (ast.kind == A::Num) {
        t->num = ast.num;
        return t;
    }
    if (ast.kind == A::Var) {
        t->op = Op::Var;
        t->slot = slots.at(ast.name);
        return t;
    }
    for (const auto &c : ast.kids) {
        auto k = compile_ast(*c, slots);
        if (!k)
            return std::unexpected(k.error());
        t->kids.push_back(std::move(*k));
    }
    switch (ast.kind) {
    case A::Unary:
        t->op = ast.name == "-" ? Op::Neg : Op::Not;
        return t;
    case A::Cond:
        t->op = Op::Cond;
        return t;
    case A::Binary: {
        static const std::map<std::string_view, Op> ops{
            {"+", Op::Add}, {"-", Op::Sub}, {"*", Op::Mul},  {"/", Op::Div}, {"%", Op::Rem},
            {"^", Op::Pow}, {"==", Op::Eq}, {"!=", Op::Ne},  {"<", Op::Lt},  {"<=", Op::Le},
            {">", Op::Gt},  {">=", Op::Ge}, {"&&", Op::And}, {"||", Op::Or}};
        t->op = ops.at(ast.name);
        return t;
    }
    default:
        break;
    }
    // Call
    const std::string &name = ast.name;
    const std::size_t n = t->kids.size();
    const auto arity = [&](std::size_t want) -> std::expected<TreePtr, ParseError> {
        if (n == want)
            return TreePtr{};
        return err(ast.pos, "`" + name + "` takes " + std::to_string(want) + " argument(s), got " +
                                std::to_string(n));
    };
    if (const Fn1 f = fn1(name)) {
        if (auto a = arity(1); !a)
            return std::unexpected(a.error());
        t->op = Op::F1;
        t->f1 = f;
    } else if (const Fn2 g = fn2(name)) {
        if (auto a = arity(2); !a)
            return std::unexpected(a.error());
        t->op = Op::F2;
        t->f2 = g;
    } else if (name == "min" || name == "max") {
        if (n == 0)
            return err(ast.pos, "`" + name + "` needs at least one argument");
        t->op = name == "min" ? Op::Min : Op::Max;
    } else if (name == "clamp" || name == "lerp") {
        if (auto a = arity(3); !a)
            return std::unexpected(a.error());
        t->op = name == "clamp" ? Op::Clamp : Op::Lerp;
    } else {
        return err(ast.pos, "unknown function `" + name + "`");
    }
    return t;
}

void collect_vars(const Ast &ast, std::vector<std::string> &out)
{
    if (ast.kind == A::Var) {
        if (std::ranges::find(out, ast.name) == out.end())
            out.push_back(ast.name);
        return;
    }
    for (const auto &c : ast.kids)
        collect_vars(*c, out);
}

bool contains(const std::vector<std::string> &v, const std::string &s)
{
    return std::ranges::find(v, s) != v.end();
}

/// Orders input names: `$1..$n` first (gaps filled), then named ones by first appearance.
std::vector<std::string> order_inputs(const std::vector<std::string> &found)
{
    std::size_t max_dollar = 0;
    for (const auto &v : found) {
        if (v.size() > 1 && v[0] == '$') {
            std::size_t n = 0;
            const auto r = std::from_chars(v.data() + 1, v.data() + v.size(), n);
            if (r.ec == std::errc() && r.ptr == v.data() + v.size())
                max_dollar = std::max(max_dollar, n);
        }
    }
    std::vector<std::string> out;
    for (std::size_t n = 1; n <= max_dollar; ++n)
        out.push_back("$" + std::to_string(n));
    for (const auto &v : found)
        if (!v.starts_with('$'))
            out.push_back(v);
    return out;
}

/// Applies an explicit input order (`@in a b`): listed names first, then the rest.
std::vector<std::string> with_order(const std::vector<std::string> &inputs,
                                    std::span<const std::string> order)
{
    std::vector<std::string> out(order.begin(), order.end());
    for (const auto &v : inputs)
        if (!contains(out, v))
            out.push_back(v);
    return out;
}

Slots slots_of(const std::vector<std::string> &names)
{
    Slots s;
    for (std::size_t i = 0; i < names.size(); ++i)
        s.emplace(names[i], i);
    return s;
}

} // namespace

// ------------------------------------------------------------------ public API

std::expected<Expr, ParseError> Expr::compile(std::string_view src,
                                              std::span<const std::string> order)
{
    auto lexed = lex(src);
    if (!lexed)
        return std::unexpected(lexed.error());
    std::vector<Tok> toks;
    for (auto &t : *lexed)
        if (t.kind != T::Sep)
            toks.push_back(std::move(t));
    Parser p(std::move(toks), src.size());
    auto ast = p.expr();
    if (!ast)
        return std::unexpected(ast.error());
    if (!p.done())
        return err(p.pos(), "unexpected " + describe(p.peek_tok()) + " after the expression");
    std::vector<std::string> found;
    collect_vars(**ast, found);
    Expr e;
    e.inputs_ = with_order(order_inputs(found), order);
    auto tree = compile_ast(**ast, slots_of(e.inputs_));
    if (!tree)
        return std::unexpected(tree.error());
    e.code_ = std::shared_ptr<const Tree>(tree->release(), detail::TreeDeleter{});
    return e;
}

double Expr::eval(std::span<const double> inputs) const
{
    if (inputs.size() >= inputs_.size())
        return code_->eval(inputs.data());
    std::vector<double> v(inputs.begin(), inputs.end());
    v.resize(inputs_.size(), 0.0);
    return code_->eval(v.data());
}

std::expected<Program, ParseError> Program::compile(std::string_view src,
                                                    std::span<const std::string> order)
{
    auto lexed = lex(src);
    if (!lexed)
        return std::unexpected(lexed.error());
    std::vector<std::vector<Tok>> stmts_src(1);
    for (auto &t : *lexed) {
        if (t.kind == T::Sep)
            stmts_src.emplace_back();
        else
            stmts_src.back().push_back(std::move(t));
    }
    std::vector<std::pair<std::string, AstPtr>> parsed;
    for (auto &toks : stmts_src) {
        if (toks.empty())
            continue;
        const std::size_t pos = toks.front().pos;
        const std::size_t end = toks.back().pos + 1;
        if (toks.size() < 2 || toks[0].kind != T::Ident || toks[1].kind != T::Assign)
            return err(pos, "expected `name = expression`");
        std::string name = toks[0].text;
        Parser p(std::vector<Tok>(toks.begin() + 2, toks.end()), end);
        auto ast = p.expr();
        if (!ast)
            return std::unexpected(ast.error());
        if (!p.done())
            return err(p.pos(), "unexpected " + describe(p.peek_tok()));
        parsed.emplace_back(std::move(name), std::move(*ast));
    }
    if (parsed.empty())
        return err(0, "empty formula: write `name = expression` lines");
    // inputs: variables read before being assigned
    std::vector<std::string> assigned;
    std::vector<std::string> found;
    for (const auto &[name, ast] : parsed) {
        std::vector<std::string> vs;
        collect_vars(*ast, vs);
        for (auto &v : vs)
            if (!contains(assigned, v) && !contains(found, v))
                found.push_back(v);
        if (!contains(assigned, name))
            assigned.push_back(name);
    }
    Program prog;
    prog.inputs_ = with_order(order_inputs(found), order);
    Slots slots = slots_of(prog.inputs_);
    for (const auto &n : assigned)
        slots.emplace(n, slots.size());
    for (const auto &[name, ast] : parsed) {
        auto tree = compile_ast(*ast, slots);
        if (!tree)
            return std::unexpected(tree.error());
        prog.stmts_.push_back(
            {slots.at(name), std::shared_ptr<const Tree>(tree->release(), detail::TreeDeleter{})});
    }
    for (const auto &n : assigned)
        if (!n.starts_with('_'))
            prog.outputs_.emplace_back(n, slots.at(n));
    prog.slots_ = slots.size();
    return prog;
}

std::vector<std::string> Program::outputs() const
{
    std::vector<std::string> out;
    for (const auto &o : outputs_)
        out.push_back(o.first);
    return out;
}

std::vector<double> Program::eval(std::span<const double> inputs) const
{
    std::vector<double> s(slots_, 0.0);
    const std::size_t n = std::min(inputs.size(), inputs_.size());
    std::copy_n(inputs.begin(), n, s.begin());
    for (const auto &st : stmts_)
        s[st.slot] = st.code->eval(s.data());
    std::vector<double> out;
    out.reserve(outputs_.size());
    for (const auto &o : outputs_)
        out.push_back(s[o.second]);
    return out;
}

std::expected<std::vector<Statement>, ParseError> parse_statements(std::string_view src)
{
    auto lexed = lex(src);
    if (!lexed)
        return std::unexpected(lexed.error());
    std::vector<std::vector<Tok>> lines(1);
    for (auto &t : *lexed) {
        if (t.kind == T::Sep)
            lines.emplace_back();
        else
            lines.back().push_back(std::move(t));
    }
    std::vector<Statement> out;
    for (auto &toks : lines) {
        if (toks.empty())
            continue;
        const std::size_t pos = toks.front().pos;
        const std::size_t end = toks.back().pos + 1;
        if (toks.size() < 2 || toks[0].kind != T::Ident || toks[1].kind != T::Assign)
            return err(pos, "expected `name = expression`");
        std::string name = toks[0].text;
        Parser p(std::vector<Tok>(toks.begin() + 2, toks.end()), end, true);
        auto ast = p.expr();
        if (!ast)
            return std::unexpected(ast.error());
        if (!p.done())
            return err(p.pos(), "unexpected " + describe(p.peek_tok()));
        out.push_back({std::move(name), to_syntax(**ast)});
    }
    if (out.empty())
        return err(0, "empty formula: write `name = expression` lines");
    return out;
}

std::expected<Syntax, ParseError> parse_syntax(std::string_view src)
{
    auto lexed = lex(src);
    if (!lexed)
        return std::unexpected(lexed.error());
    std::vector<Tok> toks;
    for (auto &t : *lexed)
        if (t.kind != T::Sep)
            toks.push_back(std::move(t));
    Parser p(std::move(toks), src.size(), true);
    auto ast = p.expr();
    if (!ast)
        return std::unexpected(ast.error());
    if (!p.done())
        return err(p.pos(), "unexpected " + describe(p.peek_tok()));
    return to_syntax(**ast);
}

} // namespace hy::expr
