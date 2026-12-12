#include "hy/core/patch.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

#include "hy/core/number_format.hpp"
#include "json_internal.hpp"

namespace hy {
namespace {

using J = nlohmann::json;
using Err = std::unexpected<PatchError>;

constexpr int max_sub_depth = 40; // serde_json's limit of 128 JSON levels, ~3 per subpatch level

Err fail(PatchError::Kind k, std::string msg)
{
    return Err(PatchError{k, std::move(msg), 0});
}

Err json_error(const std::string &msg)
{
    return fail(PatchError::Kind::Json, "invalid JSON: " + msg);
}

// ---------------------------------------------------------------------------------------------
// Migrations v(N) -> v(N+1); element i upgrades version i + 1.

using Migration = std::function<std::expected<J, PatchError>(J)>;

// v2 added embedded subpatches (`patch` in a node) and `meta.args`: nothing to rewrite, but a v1
// engine must refuse the new files instead of failing on an unknown field.
std::expected<J, PatchError> v1_to_v2(J raw)
{
    return raw;
}

const std::vector<Migration> &migrations()
{
    static const std::vector<Migration> m{v1_to_v2};
    return m;
}

/// Checks format/version and upgrades `raw` to patch_version.
std::expected<J, PatchError> migrate(J raw)
{
    const J *format = raw.is_object() && raw.contains("format") ? &raw["format"] : nullptr;
    if (!format || !format->is_string()) {
        return fail(PatchError::Kind::WrongFormat, "not a hydridae patch (format field is None)");
    }
    if (format->get_ref<const std::string &>() != patch_format) {
        return fail(PatchError::Kind::WrongFormat,
                    "not a hydridae patch (format field is Some(" +
                        to_string(Value::string(format->get_ref<const std::string &>())) + "))");
    }
    if (!raw.contains("version") || !raw["version"].is_number_unsigned())
        return fail(PatchError::Kind::NoVersion, "missing or invalid `version`");
    std::uint64_t version = raw["version"].get<std::uint64_t>();
    if (version == 0)
        return fail(PatchError::Kind::NoVersion, "missing or invalid `version`");
    if (version > patch_version) {
        PatchError e{PatchError::Kind::TooNew,
                     "patch version " + std::to_string(version) +
                         " is newer than supported version " + std::to_string(patch_version),
                     version};
        return std::unexpected(std::move(e));
    }
    while (version < patch_version) {
        auto next = migrations()[version - 1](std::move(raw));
        if (!next)
            return next;
        raw = std::move(*next);
        ++version;
        raw["version"] = version;
    }
    return raw;
}

// ---------------------------------------------------------------------------------------------
// Reading: typed extraction by hand with serde-like errors.

std::string quoted_list(std::initializer_list<std::string_view> names)
{
    std::string s;
    for (const auto n : names) {
        if (!s.empty())
            s += ", ";
        s += '`';
        s += n;
        s += '`';
    }
    return s;
}

std::string type_name(const J &j)
{
    switch (j.type()) {
    case J::value_t::null:
        return "null";
    case J::value_t::boolean:
        return "boolean";
    case J::value_t::string:
        return "string";
    case J::value_t::array:
        return "sequence";
    case J::value_t::object:
        return "map";
    default:
        return "number";
    }
}

Err invalid(std::string_view what, const J &j)
{
    return json_error("invalid type: " + type_name(j) + ", expected " + std::string(what));
}

/// deny_unknown_fields.
std::expected<void, PatchError> check_fields(const J &obj,
                                             std::initializer_list<std::string_view> allowed)
{
    for (auto it = obj.begin(); it != obj.end(); ++it) {
        bool ok = false;
        for (const auto a : allowed)
            ok = ok || a == it.key();
        if (!ok)
            return json_error("unknown field `" + it.key() + "`, expected one of " +
                              quoted_list(allowed));
    }
    return {};
}

std::expected<std::uint64_t, PatchError> as_uint(const J &j, std::uint64_t max,
                                                 std::string_view what)
{
    if (!j.is_number_unsigned())
        return invalid(what, j);
    const auto v = j.get<std::uint64_t>();
    if (v > max)
        return json_error("invalid value: integer `" + std::to_string(v) + "`, expected " +
                          std::string(what));
    return v;
}

std::expected<std::string, PatchError> as_string(const J &j)
{
    if (!j.is_string())
        return invalid("a string", j);
    return j.get<std::string>();
}

std::expected<float, PatchError> as_f32(const J &j)
{
    if (j.is_number_unsigned())
        return static_cast<float>(j.get<std::uint64_t>());
    if (j.is_number_integer())
        return static_cast<float>(j.get<std::int64_t>());
    if (j.is_number_float())
        return static_cast<float>(j.get<double>()); // f64 first, then `as f32`, like serde_json
    return invalid("f32", j);
}

std::expected<std::array<float, 2>, PatchError> as_f32x2(const J &j)
{
    if (!j.is_array())
        return invalid("an array of 2 numbers", j);
    if (j.size() != 2)
        return json_error("invalid length " + std::to_string(j.size()) +
                          ", expected an array of length 2");
    std::array<float, 2> r{};
    for (std::size_t i = 0; i < 2; ++i) {
        auto f = as_f32(j[i]);
        if (!f)
            return std::unexpected(f.error());
        r[i] = *f;
    }
    return r;
}

struct PortPair
{
    std::uint32_t node;
    std::uint16_t port;
};

std::expected<PortPair, PatchError> as_port(const J &j)
{
    if (!j.is_array())
        return invalid("a tuple of size 2", j);
    if (j.size() != 2)
        return json_error("invalid length " + std::to_string(j.size()) +
                          ", expected a tuple of size 2");
    auto n = as_uint(j[0], std::numeric_limits<std::uint32_t>::max(), "u32");
    if (!n)
        return std::unexpected(n.error());
    auto p = as_uint(j[1], std::numeric_limits<std::uint16_t>::max(), "u16");
    if (!p)
        return std::unexpected(p.error());
    return PortPair{static_cast<std::uint32_t>(*n), static_cast<std::uint16_t>(*p)};
}

std::expected<Value, PatchError> as_value(const J &j)
{
    auto v = value_from_nlohmann(j);
    if (!v)
        return json_error(v.error().message);
    return std::move(*v);
}

std::expected<Graph, PatchError> graph_from_json(const J &nodes, const J *conns, int depth);

std::expected<NodeDef, PatchError> node_from_json(const J &j, int depth)
{
    if (!j.is_object())
        return invalid("struct NodeFile", j);
    if (auto r = check_fields(j, {"id", "type", "args", "attrs", "pos", "panel", "patch"}); !r)
        return std::unexpected(r.error());
    for (const char *req : {"id", "type", "pos"})
        if (!j.contains(req))
            return json_error(std::string("missing field `") + req + "`");

    NodeDef d;
    auto id = as_uint(j["id"], std::numeric_limits<std::uint32_t>::max(), "u32");
    if (!id)
        return std::unexpected(id.error());
    d.id = NodeId{static_cast<std::uint32_t>(*id)};
    auto ty = as_string(j["type"]);
    if (!ty)
        return std::unexpected(ty.error());
    d.ty = std::move(*ty);

    if (j.contains("args")) {
        const J &a = j["args"];
        if (!a.is_array())
            return invalid("a sequence", a);
        for (const J &e : a) {
            auto v = as_value(e);
            if (!v)
                return std::unexpected(v.error());
            d.args.push_back(std::move(*v));
        }
    }
    if (j.contains("attrs")) {
        const J &a = j["attrs"];
        if (!a.is_object())
            return invalid("a map", a);
        for (auto it = a.begin(); it != a.end(); ++it) {
            auto v = as_value(it.value());
            if (!v)
                return std::unexpected(v.error());
            d.attrs.insert_or_assign(it.key(), std::move(*v));
        }
    }
    auto pos = as_f32x2(j["pos"]);
    if (!pos)
        return std::unexpected(pos.error());
    d.pos = *pos;

    if (j.contains("panel") && !j["panel"].is_null()) {
        const J &p = j["panel"];
        if (!p.is_object())
            return invalid("struct PanelPlacement", p);
        // As in Rust: PanelPlacement does not deny unknown fields.
        for (const char *req : {"pos", "size"})
            if (!p.contains(req))
                return json_error(std::string("missing field `") + req + "`");
        auto pp = as_f32x2(p["pos"]);
        auto ps = as_f32x2(p["size"]);
        if (!pp)
            return std::unexpected(pp.error());
        if (!ps)
            return std::unexpected(ps.error());
        d.panel = PanelPlacement{*pp, *ps};
    }
    if (j.contains("patch") && !j["patch"].is_null()) {
        const J &s = j["patch"];
        if (!s.is_object())
            return invalid("struct SubFile", s);
        if (auto r = check_fields(s, {"nodes", "connections"}); !r)
            return std::unexpected(r.error());
        if (depth + 1 > max_sub_depth)
            return json_error("recursion limit exceeded");
        static const J empty = J::array();
        auto sub =
            graph_from_json(s.contains("nodes") ? s["nodes"] : empty,
                            s.contains("connections") ? &s["connections"] : nullptr, depth + 1);
        if (!sub)
            return std::unexpected(sub.error());
        d.sub = std::make_shared<const Graph>(std::move(*sub));
    }
    return d;
}

Err graph_error(const GraphError &e)
{
    return fail(PatchError::Kind::Graph, "graph error: " + e.message());
}

std::expected<Graph, PatchError> graph_from_json(const J &nodes, const J *conns, int depth)
{
    if (!nodes.is_array())
        return invalid("a sequence", nodes);
    // Typed reading comes first, then the graph is built (as serde does).
    std::vector<NodeDef> defs;
    for (const J &n : nodes) {
        auto d = node_from_json(n, depth);
        if (!d)
            return std::unexpected(d.error());
        defs.push_back(std::move(*d));
    }
    std::vector<Connection> cs;
    if (conns) {
        if (!conns->is_array())
            return invalid("a sequence", *conns);
        for (const J &c : *conns) {
            if (!c.is_object())
                return invalid("struct ConnFile", c);
            if (auto r = check_fields(c, {"from", "to", "order"}); !r)
                return std::unexpected(r.error());
            for (const char *req : {"from", "to", "order"})
                if (!c.contains(req))
                    return json_error(std::string("missing field `") + req + "`");
            auto from = as_port(c["from"]);
            auto to = as_port(c["to"]);
            auto order = as_uint(c["order"], std::numeric_limits<std::uint32_t>::max(), "u32");
            if (!from)
                return std::unexpected(from.error());
            if (!to)
                return std::unexpected(to.error());
            if (!order)
                return std::unexpected(order.error());
            cs.push_back({{NodeId{from->node}, from->port},
                          {NodeId{to->node}, to->port},
                          static_cast<std::uint32_t>(*order)});
        }
    }
    Graph g;
    for (NodeDef &d : defs)
        if (auto r = g.insert_node(std::move(d)); !r)
            return graph_error(r.error());
    for (const Connection &c : cs)
        if (auto r = g.insert_connection(c); !r)
            return graph_error(r.error());
    return g;
}

// ---------------------------------------------------------------------------------------------
// Writing: serde_json::to_string_pretty layout, written by hand.

class Out
{
public:
    std::string s;

    void nl(int depth)
    {
        s += '\n';
        s.append(static_cast<std::size_t>(depth) * 2, ' ');
    }
};

/// An object whose braces sit on the line of depth `depth`; members are one level deeper.
class Obj
{
public:
    Obj(Out &o, int depth)
        : o_(o)
        , depth_(depth)
    {
        o_.s += '{';
    }
    /// Writes `"key": ` and returns the depth of the line the key is on.
    int key(std::string_view k)
    {
        if (!first_)
            o_.s += ',';
        first_ = false;
        o_.nl(depth_ + 1);
        write_json_string(o_.s, k);
        o_.s += ": ";
        return depth_ + 1;
    }
    void end()
    {
        if (!first_)
            o_.nl(depth_);
        o_.s += '}';
    }

private:
    Out &o_;
    int depth_;
    bool first_ = true;
};

class Arr
{
public:
    Arr(Out &o, int depth)
        : o_(o)
        , depth_(depth)
    {
        o_.s += '[';
    }
    /// Starts an element; returns the depth of its line.
    int item()
    {
        if (!first_)
            o_.s += ',';
        first_ = false;
        o_.nl(depth_ + 1);
        return depth_ + 1;
    }
    void end()
    {
        if (!first_)
            o_.nl(depth_);
        o_.s += ']';
    }

private:
    Out &o_;
    int depth_;
    bool first_ = true;
};

std::expected<void, PatchError> write_f32(Out &o, float x)
{
    const auto s = fmt_json(x);
    if (!s)
        return fail(PatchError::Kind::NotSerializable,
                    "value of type `non-finite float` cannot be stored in a patch");
    o.s += *s;
    return {};
}

std::expected<void, PatchError> write_f32x2(Out &o, int depth, const std::array<float, 2> &a)
{
    Arr arr(o, depth);
    for (const float x : a) {
        arr.item();
        if (auto r = write_f32(o, x); !r)
            return r;
    }
    arr.end();
    return {};
}

std::expected<void, PatchError> write_value(Out &o, int depth, const Value &v)
{
    if (auto r = write_json(v, o.s, {.pretty = true, .depth = depth}); !r)
        return fail(PatchError::Kind::NotSerializable, r.error().message);
    return {};
}

std::expected<void, PatchError> write_graph(Out &o, int depth, const Graph &g);

std::expected<void, PatchError> write_node(Out &o, int depth, const NodeDef &n)
{
    Obj obj(o, depth);
    obj.key("id");
    o.s += std::to_string(n.id.v);
    obj.key("type");
    write_json_string(o.s, n.ty);
    if (!n.args.empty()) {
        const int d = obj.key("args");
        Arr arr(o, d);
        for (const Value &v : n.args) {
            const int vd = arr.item();
            if (auto r = write_value(o, vd, v); !r)
                return r;
        }
        arr.end();
    }
    if (!n.attrs.empty()) {
        const int d = obj.key("attrs");
        Obj attrs(o, d);
        for (const auto &[k, v] : n.attrs) {
            const int vd = attrs.key(k);
            if (auto r = write_value(o, vd, v); !r)
                return r;
        }
        attrs.end();
    }
    {
        const int d = obj.key("pos");
        if (auto r = write_f32x2(o, d, n.pos); !r)
            return r;
    }
    if (n.panel) {
        const int d = obj.key("panel");
        Obj p(o, d);
        const int d1 = p.key("pos");
        if (auto r = write_f32x2(o, d1, n.panel->pos); !r)
            return r;
        const int d2 = p.key("size");
        if (auto r = write_f32x2(o, d2, n.panel->size); !r)
            return r;
        p.end();
    }
    if (n.sub) {
        const int d = obj.key("patch");
        if (auto r = write_graph(o, d, *n.sub); !r)
            return r;
    }
    obj.end();
    return {};
}

void write_port(Out &o, int depth, std::uint32_t node, std::uint16_t port)
{
    Arr a(o, depth);
    a.item();
    o.s += std::to_string(node);
    a.item();
    o.s += std::to_string(port);
    a.end();
}

std::expected<void, PatchError> write_nodes_and_connections(Out &o, Obj &obj, const Graph &g)
{
    {
        const int d = obj.key("nodes");
        Arr arr(o, d);
        for (const auto &[id, n] : g.nodes()) {
            const int nd = arr.item();
            if (auto r = write_node(o, nd, n); !r)
                return r;
        }
        arr.end();
    }
    {
        const int d = obj.key("connections");
        Arr arr(o, d);
        for (const Connection &c : g.sorted_connections()) {
            const int cd = arr.item();
            Obj co(o, cd);
            write_port(o, co.key("from"), c.from.node.v, c.from.port);
            write_port(o, co.key("to"), c.to.node.v, c.to.port);
            co.key("order");
            o.s += std::to_string(c.order);
            co.end();
        }
        arr.end();
    }
    return {};
}

std::expected<void, PatchError> write_graph(Out &o, int depth, const Graph &g)
{
    Obj obj(o, depth);
    if (auto r = write_nodes_and_connections(o, obj, g); !r)
        return r;
    obj.end();
    return {};
}

} // namespace

std::expected<Patch, PatchError> Patch::from_json_str(std::string_view text)
{
    J raw;
    try {
        raw = J::parse(text.begin(), text.end());
    } catch (const J::exception &e) {
        return json_error(e.what());
    }
    auto migrated = migrate(std::move(raw));
    if (!migrated)
        return std::unexpected(migrated.error());
    const J &j = *migrated;
    if (!j.is_object())
        return invalid("struct PatchFile", j);
    if (auto r = check_fields(
            j, {"format", "version", "meta", "nodes", "connections", "panel", "presets"});
        !r)
        return std::unexpected(r.error());

    Patch p;
    if (j.contains("meta")) {
        const J &m = j["meta"];
        if (!m.is_object())
            return invalid("struct Meta", m);
        if (auto r = check_fields(m, {"name", "description", "args", "saved_with"}); !r)
            return std::unexpected(r.error());
        const std::pair<const char *, std::string *> fields[] = {
            {"name", &p.meta.name},
            {"description", &p.meta.description},
            {"args", &p.meta.args},
            {"saved_with", &p.meta.saved_with}};
        for (const auto &[key, dst] : fields) {
            if (!m.contains(key))
                continue;
            auto s = as_string(m[key]);
            if (!s)
                return std::unexpected(s.error());
            *dst = std::move(*s);
        }
    }
    if (j.contains("panel") && !j["panel"].is_null()) {
        const J &pj = j["panel"];
        if (!pj.is_object())
            return invalid("struct PanelSettings", pj);
        if (auto r = check_fields(pj, {"size"}); !r)
            return std::unexpected(r.error());
        if (!pj.contains("size"))
            return json_error("missing field `size`");
        auto size = as_f32x2(pj["size"]);
        if (!size)
            return std::unexpected(size.error());
        p.panel = PanelSettings{*size};
    }
    static const J empty = J::array();
    auto g = graph_from_json(j.contains("nodes") ? j["nodes"] : empty,
                             j.contains("connections") ? &j["connections"] : nullptr, 0);
    if (!g)
        return std::unexpected(g.error());
    p.graph = std::move(*g);
    if (j.contains("presets") && !j["presets"].is_null()) {
        const J &ps = j["presets"];
        if (!ps.is_array())
            return invalid("a sequence of presets", ps);
        for (const J &pj : ps) {
            if (!pj.is_object())
                return invalid("struct Preset", pj);
            if (auto r = check_fields(pj, {"name", "values"}); !r)
                return std::unexpected(r.error());
            Preset pr;
            if (pj.contains("name")) {
                auto s = as_string(pj["name"]);
                if (!s)
                    return std::unexpected(s.error());
                pr.name = std::move(*s);
            }
            if (pj.contains("values")) {
                const J &vs = pj["values"];
                if (!vs.is_array())
                    return invalid("a sequence of preset values", vs);
                for (const J &vj : vs) {
                    if (!vj.is_object())
                        return invalid("struct PresetValue", vj);
                    if (auto r = check_fields(vj, {"node", "value"}); !r)
                        return std::unexpected(r.error());
                    if (!vj.contains("node") || !vj["node"].is_array() || vj["node"].empty())
                        return json_error("a preset value needs `node`: a path of node ids");
                    PresetValue pv;
                    for (const J &idj : vj["node"]) {
                        auto id = as_uint(idj, 0xFFFFFFFFu, "u32");
                        if (!id)
                            return std::unexpected(id.error());
                        pv.path.push_back(NodeId{static_cast<std::uint32_t>(*id)});
                    }
                    if (!vj.contains("value"))
                        return json_error("missing field `value`");
                    auto v = as_value(vj["value"]);
                    if (!v)
                        return std::unexpected(v.error());
                    pv.value = std::move(*v);
                    pr.values.push_back(std::move(pv));
                }
            }
            p.presets.push_back(std::move(pr));
        }
    }
    return p;
}

std::expected<std::string, PatchError> Patch::to_json_string() const
{
    Out o;
    Obj root(o, 0);
    root.key("format");
    write_json_string(o.s, patch_format);
    root.key("version");
    o.s += std::to_string(patch_version);
    {
        const int d = root.key("meta");
        Obj m(o, d);
        m.key("name");
        write_json_string(o.s, meta.name);
        m.key("description");
        write_json_string(o.s, meta.description);
        if (!meta.args.empty()) {
            m.key("args");
            write_json_string(o.s, meta.args);
        }
        m.key("saved_with");
        write_json_string(o.s, meta.saved_with);
        m.end();
    }
    if (auto r = write_nodes_and_connections(o, root, graph); !r)
        return std::unexpected(r.error());
    if (panel) {
        const int d = root.key("panel");
        Obj pn(o, d);
        const int sd = pn.key("size");
        if (auto r = write_f32x2(o, sd, panel->size); !r)
            return std::unexpected(r.error());
        pn.end();
    }
    if (!presets.empty()) {
        const int d = root.key("presets");
        Arr arr(o, d);
        for (const Preset &pr : presets) {
            Obj po(o, arr.item());
            po.key("name");
            write_json_string(o.s, pr.name);
            const int vd = po.key("values");
            Arr va(o, vd);
            for (const PresetValue &pv : pr.values) {
                Obj vo(o, va.item());
                const int nd = vo.key("node");
                o.s += '[';
                for (std::size_t i = 0; i < pv.path.size(); ++i) {
                    if (i)
                        o.s += ", ";
                    o.s += std::to_string(pv.path[i].v);
                }
                o.s += ']';
                (void)nd;
                const int valued = vo.key("value");
                if (auto r = write_value(o, valued, pv.value); !r)
                    return std::unexpected(r.error());
                vo.end();
            }
            va.end();
            po.end();
        }
        arr.end();
    }
    root.end();
    o.s += '\n';
    return std::move(o.s);
}

std::expected<std::string, std::string> fragment_json(const Graph &g, std::span<const NodeId> ids)
{
    Patch frag;
    for (const NodeId id : ids)
        if (const NodeDef *d = g.node(id))
            if (auto ok = frag.graph.insert_node(*d); !ok)
                return std::unexpected(ok.error().message());
    for (const Connection &c : g.connections())
        if (std::ranges::contains(ids, c.from.node) && std::ranges::contains(ids, c.to.node))
            if (auto ok = frag.graph.insert_connection(c); !ok)
                return std::unexpected(ok.error().message());
    auto text = frag.to_json_string();
    if (!text)
        return std::unexpected(text.error().message);
    return std::move(*text);
}

} // namespace hy
