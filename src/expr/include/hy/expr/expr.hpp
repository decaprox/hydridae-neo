// Expression language of the `expr` and `formula` nodes (05-nodes §6;
// rust:crates/hy-expr/src/lib.rs). Everything is double; comparisons and logic give 1.0 / 0.0.
// Expressions are parsed once and compiled to a tree; evaluation does not allocate.
#pragma once

#include <cstddef>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace hy::expr {

/// Parse or compile error with a byte offset into the source.
struct ParseError
{
    std::size_t pos = 0;
    std::string message;
    /// `{message} (at {pos})`.
    std::string to_string() const;
    friend bool operator==(const ParseError &, const ParseError &) = default;
};

/// Names of all functions (for documentation and autocompletion).
std::span<const std::string_view> functions() noexcept;

/// A formula as written, for showing it (the typeset `formula` box, 06-editor §7): nothing is
/// compiled, constants keep their names and numbers their spelling.
struct Syntax
{
    enum class Kind { Num, Var, Unary, Binary, Cond, Call };
    Kind kind = Kind::Num;
    std::string text; // Num: as written; Var, Call: the name; Unary, Binary: the operator
    std::vector<Syntax> kids;
    friend bool operator==(const Syntax &, const Syntax &) = default;
};

/// One `name = expression` line.
struct Statement
{
    std::string target;
    Syntax value;
    friend bool operator==(const Statement &, const Statement &) = default;
};

/// The lines of a `formula` (same grammar as Program::compile); unknown functions are not an
/// error here.
std::expected<std::vector<Statement>, ParseError> parse_statements(std::string_view src);
/// One expression (the `expr` node).
std::expected<Syntax, ParseError> parse_syntax(std::string_view src);

namespace detail {
struct Tree;
struct TreeDeleter
{
    void operator()(Tree *) const noexcept;
};
} // namespace detail

/// A single compiled expression.
class Expr
{
public:
    /// Compiles `src`. `order` optionally fixes the order of input variables (`@in a b`).
    static std::expected<Expr, ParseError> compile(std::string_view src,
                                                   std::span<const std::string> order = {});

    /// Input variable names, in inlet order.
    const std::vector<std::string> &inputs() const noexcept { return inputs_; }
    /// Evaluates with one value per input (missing ones are 0).
    double eval(std::span<const double> inputs) const;

private:
    std::vector<std::string> inputs_;
    std::shared_ptr<const detail::Tree> code_;
};

/// Several assignments `name = expression`; assigned names not starting with `_` are outputs.
class Program
{
public:
    static std::expected<Program, ParseError> compile(std::string_view src,
                                                      std::span<const std::string> order = {});

    const std::vector<std::string> &inputs() const noexcept { return inputs_; }
    /// Output names in the order of the first assignment.
    std::vector<std::string> outputs() const;
    /// Runs the program; returns one value per output.
    std::vector<double> eval(std::span<const double> inputs) const;

private:
    struct Stmt
    {
        std::size_t slot;
        std::shared_ptr<const detail::Tree> code;
    };
    std::vector<std::string> inputs_;
    std::vector<std::pair<std::string, std::size_t>> outputs_;
    std::size_t slots_ = 0;
    std::vector<Stmt> stmts_;
};

} // namespace hy::expr
