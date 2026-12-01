#include "hy/core/subpatch.hpp"

#include <algorithm>
#include <cmath>
#include <compare>
#include <limits>
#include <map>

#include "hy/core/text.hpp"
#include "utf8.hpp"

namespace hy::subpatch {
namespace {

std::vector<NodeId> ordered(const Graph &g, std::string_view ty)
{
    std::vector<const NodeDef *> v;
    for (const auto &[id, n] : g.nodes())
        if (n.ty == ty)
            v.push_back(&n);
    std::ranges::stable_sort(v, [](const NodeDef *a, const NodeDef *b) {
        const auto c = std::strong_order(a->pos[0], b->pos[0]);
        return c != 0 ? c < 0 : a->id < b->id;
    });
    std::vector<NodeId> ids;
    for (const NodeDef *n : v)
        ids.push_back(n->id);
    return ids;
}

std::string port_name(const NodeDef &n, std::string_view prefix, std::size_t index)
{
    if (!n.args.empty()) {
        if (const auto *s = n.args[0].get_if<Symbol>())
            return std::string(s->view());
        if (const auto *s = n.args[0].get_if<StringPtr>())
            return **s;
    }
    return std::string(prefix) + std::to_string(index);
}

// ---------------------------------------------------------------------------------- arguments

struct Token
{
    enum class Kind { Arg, Instance, Index, Count } kind;
    std::size_t n = 0; // Arg: 1-based
    std::size_t len = 0;
};

bool ascii_digit(char c)
{
    return c >= '0' && c <= '9';
}

/// One `#…` token at the start of `s`.
std::optional<Token> token(std::string_view s)
{
    if (s.empty() || s[0] != '#')
        return std::nullopt;
    const std::string_view rest = s.substr(1);
    std::size_t nd = 0;
    while (nd < rest.size() && ascii_digit(rest[nd]))
        ++nd;
    if (nd > 0) {
        std::size_t n = 0;
        for (std::size_t i = 0; i < nd; ++i) {
            const std::size_t d = static_cast<std::size_t>(rest[i] - '0');
            if (n > (std::numeric_limits<std::size_t>::max() - d) / 10)
                return std::nullopt; // does not fit usize: not a token (Rust: `parse().ok()?`)
            n = n * 10 + d;
        }
        return Token{n == 0 ? Token::Kind::Instance : Token::Kind::Arg, n, 1 + nd};
    }
    if (rest.empty())
        return std::nullopt;
    const char c = rest[0];
    // `#i` and `#n` only as a whole word: `#number` is not `#n`
    if (rest.size() > 1 && detail::is_alnum_approx(detail::decode_utf8(rest, 1).cp))
        return std::nullopt;
    if (c == 'i')
        return Token{Token::Kind::Index, 0, 2};
    if (c == 'n')
        return Token{Token::Kind::Count, 0, 2};
    return std::nullopt;
}

std::string plain(const Value &v)
{
    if (const auto *s = v.get_if<Symbol>())
        return std::string(s->view());
    if (const auto *s = v.get_if<StringPtr>())
        return **s;
    return to_string(v);
}

} // namespace

Interface interface(const Graph &g)
{
    return {ordered(g, inlet_type), ordered(g, outlet_type)};
}

Ports ports(const Graph &g)
{
    const Interface iface = interface(g);
    Ports p;
    for (std::size_t k = 0; k < iface.inlets.size(); ++k) {
        const NodeDef *n = g.node(iface.inlets[k]);
        if (!n)
            continue;
        const std::string name = port_name(*n, "in", k);
        const auto cold = n->attrs.find("cold");
        if (cold != n->attrs.end() && cold->second.is_truthy())
            p = p.cold(name, PortType::Any);
        else
            p = p.hot(name, PortType::Any);
    }
    for (std::size_t k = 0; k < iface.outlets.size(); ++k) {
        const NodeDef *n = g.node(iface.outlets[k]);
        if (!n)
            continue;
        p = p.outlet(port_name(*n, "out", k), PortType::Any);
    }
    return p;
}

std::optional<Value> Subst::text(std::string_view s)
{
    if (s.find('#') == std::string_view::npos)
        return std::nullopt;
    const auto value_of = [this](const Token &t) -> Value {
        switch (t.kind) {
        case Token::Kind::Instance:
            return Value::from(instance);
        case Token::Kind::Index:
            return Value::from(index);
        case Token::Kind::Count:
            return Value::from(count);
        case Token::Kind::Arg:
            if (t.n - 1 < args.size())
                return args[t.n - 1];
            missing.insert(t.n);
            return Value::from(std::int64_t{0});
        }
        return Value();
    };
    if (const auto t = token(s); t && t->len == s.size())
        return value_of(*t);

    std::string out;
    std::string_view rest = s;
    bool changed = false;
    while (true) {
        const auto pos = rest.find('#');
        if (pos == std::string_view::npos)
            break;
        out += rest.substr(0, pos);
        rest.remove_prefix(pos);
        if (const auto t = token(rest)) {
            out += plain(value_of(*t));
            rest.remove_prefix(t->len);
            changed = true;
        } else {
            out += '#';
            rest.remove_prefix(1);
        }
    }
    out += rest;
    if (!changed)
        return std::nullopt;
    return Value::symbol(out);
}

Value Subst::apply(const Value &v)
{
    if (const auto *s = v.get_if<Symbol>()) {
        auto r = text(s->view());
        return r ? std::move(*r) : v;
    }
    if (const auto *s = v.get_if<StringPtr>()) {
        auto r = text(**s);
        if (!r)
            return v;
        if (const auto *t = r->get_if<Symbol>())
            return Value::string(t->view()); // inside a string the result stays a string
        return std::move(*r);
    }
    if (const auto *l = v.get_if<ListPtr>()) {
        std::vector<Value> items;
        items.reserve((*l)->size());
        for (const Value &e : **l)
            items.push_back(apply(e));
        return Value::list(std::move(items));
    }
    return v;
}

Attrs Subst::apply_attrs(const Attrs &attrs)
{
    Attrs out;
    for (const auto &[k, v] : attrs) {
        const bool hidden = std::ranges::find(hidden_attrs, k) != hidden_attrs.end();
        out.emplace(k, hidden ? v : apply(v));
    }
    return out;
}

// ------------------------------------------------------------------------------ encapsulation

std::expected<NodeId, std::string> encapsulate(Graph &g, std::span<const NodeId> ids)
{
    std::set<NodeId> sel;
    for (const NodeId id : ids)
        if (g.node(id))
            sel.insert(id);
    if (sel.empty())
        return std::unexpected("nothing selected");

    const std::vector<Connection> conns = g.sorted_connections();
    const auto inside = [&sel](PortRef p) { return sel.contains(p.node); };
    const auto x_of = [&g](NodeId n) {
        const NodeDef *d = g.node(n);
        return d ? d->pos[0] : 0.0f;
    };
    const auto err = [](const GraphError &e) { return std::unexpected(e.message()); };

    Graph inner;
    for (const NodeId id : sel)
        if (const NodeDef *def = g.node(id))
            if (auto r = inner.insert_node(*def); !r)
                return err(r.error());
    for (const Connection &c : conns)
        if (inside(c.from) && inside(c.to))
            if (auto r = inner.insert_connection(c); !r)
                return err(r.error());

    float min_x = std::numeric_limits<float>::max();
    float min_y = std::numeric_limits<float>::max();
    float max_y = std::numeric_limits<float>::lowest();
    for (const NodeId id : sel) {
        min_x = std::fmin(min_x, x_of(id));
        if (const NodeDef *d = g.node(id)) {
            min_y = std::fmin(min_y, d->pos[1]);
            max_y = std::fmax(max_y, d->pos[1]);
        }
    }

    // distinct inner ports that outside connections reach / start from, left to right
    const auto by_x = [&](PortRef a, PortRef b) {
        const auto c = std::strong_order(x_of(a.node), x_of(b.node));
        return c != 0 ? c < 0 : a < b;
    };
    std::set<PortRef> target_set, source_set;
    for (const Connection &c : conns) {
        if (!inside(c.from) && inside(c.to))
            target_set.insert(c.to);
        if (inside(c.from) && !inside(c.to))
            source_set.insert(c.from);
    }
    std::vector<PortRef> targets(target_set.begin(), target_set.end());
    std::vector<PortRef> sources(source_set.begin(), source_set.end());
    std::ranges::stable_sort(targets, by_x);
    std::ranges::stable_sort(sources, by_x);

    std::map<PortRef, NodeId> inlet_of, outlet_of;
    for (const PortRef &t : targets) {
        NodeDef d{inlet_type};
        d.pos = {x_of(t.node), min_y - 60.0f};
        const NodeId id = inner.add_node(std::move(d));
        if (auto r = inner.connect(PortRef{id, 0}, t); !r)
            return err(r.error());
        inlet_of[t] = id;
    }
    for (const PortRef &s : sources) {
        NodeDef d{outlet_type};
        d.pos = {x_of(s.node), max_y + 60.0f};
        const NodeId id = inner.add_node(std::move(d));
        if (auto r = inner.connect(s, PortRef{id, 0}); !r)
            return err(r.error());
        outlet_of[s] = id;
    }

    // port numbers of the new node, from the finished interface
    const Interface iface = interface(inner);
    const auto index = [](const std::vector<NodeId> &list, NodeId id) {
        const auto it = std::ranges::find(list, id);
        return it == list.end() ? std::size_t{0} : static_cast<std::size_t>(it - list.begin());
    };
    const auto port = [](std::size_t n) {
        return static_cast<std::uint16_t>(std::min<std::size_t>(n, 0xFFFF));
    };

    NodeDef def{subpatch_type};
    def.pos = {min_x, min_y};
    def.sub = std::make_shared<const Graph>(std::move(inner));
    for (const NodeId id : sel)
        (void)g.remove_node(id);
    const NodeId pid = g.add_node(std::move(def));

    for (const Connection &c : conns) {
        if (!inside(c.from) && inside(c.to)) {
            const std::size_t k = index(iface.inlets, inlet_of.at(c.to));
            if (auto r = g.insert_connection({c.from, PortRef{pid, port(k)}, c.order}); !r)
                return err(r.error());
        }
    }
    for (const Connection &c : conns) {
        if (inside(c.from) && !inside(c.to)) {
            const std::size_t k = index(iface.outlets, outlet_of.at(c.from));
            if (auto r = g.insert_connection({PortRef{pid, port(k)}, c.to, c.order}); !r)
                return err(r.error());
        }
    }
    return pid;
}

} // namespace hy::subpatch
