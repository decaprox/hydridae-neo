#include <array>
#include <cmath>

#include "common.hpp"
#include "hy/nodes_std/nodes_std.hpp"

namespace hy::nodes_std {
namespace {

// Max semantics: the left inlet is hot, the right one cold, the argument is the initial right
// operand. A list `a b` on the left sets both operands. Arithmetic is always f64 and outputs Float
// (`7 / 2 = 3.5`, `1 / 0 = inf`, IEEE 754). fmin/fmax/fmod/pow have the NaN and sign semantics of
// Rust's f64::min/max/%/powf: std::min/max must not be used here.
enum class Op { Add, Sub, Mul, Div, Rem, Pow, Min, Max, Eq, Ne, Lt, Gt, Le, Ge, And, Or };

struct OpDef
{
    const char *name;
    Op op;
    const char *description;
};

constexpr std::array<OpDef, 16> ops{{
    {"+", Op::Add, "Adds"},
    {"-", Op::Sub, "Subtracts right from left"},
    {"*", Op::Mul, "Multiplies"},
    {"/", Op::Div, "Divides left by right"},
    {"%", Op::Rem, "Remainder of left / right"},
    {"pow", Op::Pow, "Raises left to the power of right"},
    {"min", Op::Min, "Smaller of two numbers"},
    {"max", Op::Max, "Larger of two numbers"},
    {"==", Op::Eq, "Equal"},
    {"!=", Op::Ne, "Not equal"},
    {"<", Op::Lt, "Less than"},
    {">", Op::Gt, "Greater than"},
    {"<=", Op::Le, "Less or equal"},
    {">=", Op::Ge, "Greater or equal"},
    {"&&", Op::And, "Logical and"},
    {"||", Op::Or, "Logical or"},
}};

Value apply(Op op, double a, double b)
{
    switch (op) {
    case Op::Add:
        return Value::from(a + b);
    case Op::Sub:
        return Value::from(a - b);
    case Op::Mul:
        return Value::from(a * b);
    case Op::Div:
        return Value::from(a / b);
    case Op::Rem:
        return Value::from(std::fmod(a, b));
    case Op::Min:
        return Value::from(std::fmin(a, b));
    case Op::Max:
        return Value::from(std::fmax(a, b));
    case Op::Pow:
        return Value::from(std::pow(a, b));
    case Op::Eq:
        return Value::from(a == b);
    case Op::Ne:
        return Value::from(a != b);
    case Op::Lt:
        return Value::from(a < b);
    case Op::Gt:
        return Value::from(a > b);
    case Op::Le:
        return Value::from(a <= b);
    case Op::Ge:
        return Value::from(a >= b);
    case Op::And:
        return Value::from(a != 0.0 && b != 0.0);
    case Op::Or:
        return Value::from(a != 0.0 || b != 0.0);
    }
    return Value();
}

class BinOp final : public Node
{
public:
    BinOp(Op op, double right)
        : op_(op)
        , right_(right)
    {}

    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (inlet == 1) {
            if (const auto n = value.as_f64())
                right_ = *n;
            else
                ctx.error("right operand must be a number, got " + quoted(value));
            return;
        }
        if (value.index() == 0) { // Bang
            compute(ctx);
        } else if (const auto *list = value.get_if<ListPtr>(); list && (*list)->size() == 2) {
            const auto a = (**list)[0].as_f64();
            const auto b = (**list)[1].as_f64();
            if (a && b) {
                left_ = *a;
                right_ = *b;
                compute(ctx);
            } else {
                ctx.error("expected two numbers, got " + quoted(value));
            }
        } else if (const auto a = value.as_f64()) {
            left_ = *a;
            compute(ctx);
        } else {
            ctx.error("left operand must be a number, got " + quoted(value));
        }
    }

private:
    void compute(Ctx &ctx)
    {
        ctx.clear_error();
        ctx.emit(0, apply(op_, left_, right_));
    }

    Op op_;
    double left_ = 0.0;
    double right_;
};

} // namespace

void register_math(Registry &r)
{
    for (const OpDef &def : ops) {
        const bool is_cmp = def.op == Op::Eq || def.op == Op::Ne || def.op == Op::Lt ||
                            def.op == Op::Gt || def.op == Op::Le || def.op == Op::Ge ||
                            def.op == Op::And || def.op == Op::Or;
        r.add(
            NodeDoc(def.name, "math",
                    std::string(def.description) +
                        ". The left inlet computes; the right one stores the second number, "
                        "which is also the argument.")
                .with_args("[right-operand]"),
            [def, is_cmp](std::span<const Value> args,
                          const Attrs &) -> std::expected<Instance, std::string> {
                double right = 0.0;
                if (!args.empty()) {
                    const auto n = args[0].as_f64();
                    if (!n)
                        return std::unexpected("operand must be a number, got " + quoted(args[0]));
                    right = *n;
                }
                return Instance::make<BinOp>(
                    Ports()
                        .hot("left", PortType::Any, "number, `a b` list, or bang to recompute")
                        .cold("right", PortType::Number, "right operand")
                        .outlet("result", is_cmp ? PortType::Bool : PortType::Float, "the result"),
                    def.op, right);
            });
    }
}

} // namespace hy::nodes_std
