// `expr` (one formula) and `formula` (several assignments, several outputs); 05-nodes §6;
// rust:crates/hy-nodes-std/src/expr.rs. Inputs are the variables of the formula: `expr a * x + b`
// has inlets `a` (hot), `x`, `b`. Numbers, arrays and waveforms are accepted; arrays are processed
// element-wise.
#include "hy/expr/expr.hpp"
#include "common.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "signal.hpp"

namespace hy::nodes_std {
namespace {

std::string text_value(const Value &v)
{
    if (const auto *s = v.get_if<StringPtr>())
        return std::string(**s);
    return to_string(v);
}

/// Explicit input order from `@in a b c`.
std::vector<std::string> order_of(const Attrs &attrs)
{
    std::vector<std::string> out;
    const auto it = attrs.find("in");
    if (it == attrs.end())
        return out;
    if (const auto *l = it->second.get_if<ListPtr>()) {
        for (const Value &v : **l)
            out.push_back(to_string(v));
    } else {
        out.push_back(to_string(it->second));
    }
    return out;
}

/// Source text from box arguments (`expr sin(x) * 2`).
std::string text_of(std::span<const Value> args)
{
    std::string out;
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (i > 0)
            out += ' ';
        out += text_value(args[i]);
    }
    return out;
}

/// Code from `@code` (list of lines, like `py`) or the box arguments.
std::string code_of(std::span<const Value> args, const Attrs &attrs)
{
    if (const auto it = attrs.find("code"); it != attrs.end()) {
        if (const auto *lines = it->second.get_if<ListPtr>()) {
            std::string out;
            for (std::size_t i = 0; i < (*lines)->size(); ++i) {
                if (i > 0)
                    out += '\n';
                out += text_value((**lines)[i]);
            }
            return out;
        }
        if (it->second.get_if<StringPtr>())
            return text_value(it->second);
    }
    return text_of(args);
}

bool blank(const std::string &s)
{
    return s.find_first_not_of(" \t\r\n\v\f") == std::string::npos;
}

Ports input_ports(const std::vector<std::string> &names, const char *what)
{
    Ports p;
    if (names.empty())
        return p.hot("bang", PortType::Any, std::string("evaluates the ") + what);
    for (std::size_t i = 0; i < names.size(); ++i) {
        const std::string d = "variable `" + names[i] + "`: number, array or waveform";
        p = i == 0 ? p.hot(names[i], PortType::Any, d) : p.cold(names[i], PortType::Any, d);
    }
    return p;
}

/// Shared input handling: bang re-evaluates, a list on the left inlet fills the inlets.
bool take_input(Ctx &ctx, std::size_t n_vars, std::size_t inlet, Value value)
{
    if (value == Value::bang())
        return inlet == 0;
    if (const auto *list = value.get_if<ListPtr>(); list && inlet == 0 && n_vars > 1) {
        const bool numbers =
            std::ranges::all_of(**list, [](const Value &v) { return v.is_number(); });
        if (numbers) {
            for (std::size_t i = 0; i < (*list)->size() && i < n_vars; ++i)
                ctx.set_input(i, (**list)[i]);
            return true;
        }
    }
    return ctx.accept(inlet, std::move(value));
}

std::expected<std::vector<Data>, std::string> operands(Ctx &ctx, std::size_t n)
{
    std::vector<Data> out;
    for (std::size_t i = 0; i < n; ++i) {
        const Value *v = ctx.input(i);
        if (!v) {
            out.push_back(Data::of_scalar(0.0));
            continue;
        }
        auto d = Data::from_value(*v);
        if (!d)
            return std::unexpected("input " + std::to_string(i) +
                                   ": expected a number or array, got " +
                                   std::string(v->type_name()));
        out.push_back(std::move(*d));
    }
    return out;
}

class ExprNode final : public Node
{
public:
    explicit ExprNode(expr::Expr e)
        : expr_(std::move(e))
    {}
    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (take_input(ctx, expr_.inputs().size(), inlet, std::move(value)))
            fire(ctx, inlet);
    }
    void fire(Ctx &ctx, std::size_t) override
    {
        auto ops = operands(ctx, expr_.inputs().size());
        if (!ops) {
            ctx.error(ops.error());
            return;
        }
        auto out = broadcast(
            *ops, [this](std::span<const double> a) { return std::vector<double>{expr_.eval(a)}; });
        if (!out) {
            ctx.error(out.error());
            return;
        }
        ctx.clear_error();
        ctx.emit(0, (*out)[0].into_value());
    }

private:
    expr::Expr expr_;
};

class FormulaNode final : public Node
{
public:
    explicit FormulaNode(expr::Program p)
        : program_(std::move(p))
    {}
    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (take_input(ctx, program_.inputs().size(), inlet, std::move(value)))
            fire(ctx, inlet);
    }
    void fire(Ctx &ctx, std::size_t) override
    {
        auto ops = operands(ctx, program_.inputs().size());
        if (!ops) {
            ctx.error(ops.error());
            return;
        }
        auto outs = broadcast(*ops, [this](std::span<const double> a) { return program_.eval(a); });
        if (!outs) {
            ctx.error(outs.error());
            return;
        }
        ctx.clear_error();
        // right to left, like other multi-outlet nodes
        for (std::size_t i = outs->size(); i-- > 0;)
            ctx.emit(i, (*outs)[i].into_value());
    }
    bool on_attr(Ctx &, std::string_view name, const Value &) override
    {
        return name == "size" || name == "label";
    }

private:
    expr::Program program_;
};

} // namespace

void register_expr(Registry &r)
{
    r.add(
        NodeDoc("expr", "math",
                "Evaluates a formula; its variables become inlets (first hot). Arrays are "
                "processed element-wise. Functions: sin cos tan asin acos atan atan2 sqrt abs exp "
                "ln log10 log2 pow hypot floor ceil round min max clamp lerp sign deg rad db undb; "
                "constants pi e; operators + - * / % ^ == != < <= > >= && || ! and c ? a : b. "
                "$1/$f1 for Max-style inputs.")
            .with_args("<formula> [@in var…]"),
        [](std::span<const Value> args,
           const Attrs &attrs) -> std::expected<Instance, std::string> {
            const std::string src = text_of(args);
            if (blank(src))
                return std::unexpected("formula expected, e.g. `expr x * 2 + 1`");
            const auto order = order_of(attrs);
            auto e = expr::Expr::compile(src, order);
            if (!e)
                return std::unexpected(e.error().to_string());
            Ports p = input_ports(e->inputs(), "formula")
                          .outlet("result", PortType::Any, "number, or array for array inputs");
            return Instance::make<ExprNode>(std::move(p), std::move(*e));
        });
    r.add(
        NodeDoc("formula", "math",
                "Several `name = expression` lines (code in the inspector). Variables read before "
                "being assigned are inlets; assigned names are outlets, except names starting "
                "with `_`.")
            .with_args("[name = expression; …] [@in var…]"),
        [](std::span<const Value> args,
           const Attrs &attrs) -> std::expected<Instance, std::string> {
            std::string src = code_of(args, attrs);
            if (blank(src))
                src = "y = x";
            const auto order = order_of(attrs);
            auto prog = expr::Program::compile(src, order);
            if (!prog)
                return std::unexpected(prog.error().to_string());
            Ports p = input_ports(prog->inputs(), "formula");
            for (const std::string &name : prog->outputs())
                p = p.outlet(name, PortType::Any, "value of `" + name + "`");
            return Instance::make<FormulaNode>(std::move(p), std::move(*prog));
        });
}

} // namespace hy::nodes_std
