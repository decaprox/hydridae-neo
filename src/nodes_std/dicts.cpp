// Dictionaries (owner, 2026-12-08): `dict.*` take a dict on the left and send a dict, a value or
// a list; the right inlets are cold, set from the arguments first; a bang on the left repeats the
// last input. Keys are symbols: a string or a number as a key is its text. `dict` keeps one and
// is changed by messages.
#include <algorithm>
#include <functional>
#include <map>

#include "common.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "hy/nodes_std/port_help.hpp"

namespace hy::nodes_std {
namespace {

using Result = std::expected<void, std::string>;
using Map = std::map<Symbol, Value>;
using DictFn = std::function<Result(Ctx &, Map, std::span<const Value>)>;

/// A key from a value: a symbol as it is, anything else by its text.
Symbol key_of(const Value &v)
{
    if (const Symbol *s = v.get_if<Symbol>())
        return *s;
    if (const StringPtr *s = v.get_if<StringPtr>(); s && *s)
        return Symbol::intern(**s);
    return Symbol::intern(to_string(v));
}

/// The entries of a dict; an empty list counts as an empty dict.
std::optional<Map> map_of(const Value &v)
{
    if (const DictPtr *d = v.get_if<DictPtr>())
        return *d ? **d : Map{};
    if (const ListPtr *l = v.get_if<ListPtr>(); l && (!*l || (*l)->empty()))
        return Map{};
    return std::nullopt;
}

class DictOp final : public Node
{
public:
    DictOp(std::vector<Value> params, DictFn fn)
        : params_(std::move(params))
        , fn_(std::move(fn))
    {}
    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (inlet > 0) {
            params_[inlet - 1] = std::move(value);
            return;
        }
        if (value == Value::bang()) {
            if (!last_)
                return;
            value = *last_;
        }
        auto m = map_of(value);
        if (!m) {
            ctx.error("expected a dict, got " + std::string(value.type_name()));
            return;
        }
        last_ = std::move(value);
        if (auto r = fn_(ctx, std::move(*m), params_))
            ctx.clear_error();
        else
            ctx.error(r.error());
    }

private:
    std::vector<Value> params_;
    std::optional<Value> last_;
    DictFn fn_;
};

Instance dict_node(std::span<const Value> args, std::vector<std::pair<const char *, Value>> params,
                   std::vector<std::pair<const char *, PortType>> outlets, DictFn fn)
{
    Ports p = Ports().hot("dict", PortType::Any, "a dict; bang repeats");
    std::vector<Value> values;
    for (std::size_t i = 0; i < params.size(); ++i) {
        p = p.cold(params[i].first, PortType::Any, port_help(params[i].first));
        values.push_back(i < args.size() ? args[i] : params[i].second);
    }
    for (const auto &[name, ty] : outlets)
        p = p.outlet(name, ty, port_help(name));
    return Instance::make<DictOp>(std::move(p), std::move(values), std::move(fn));
}

/// The items of a list; anything else is a list of one.
std::vector<Value> items_of(const Value &v)
{
    if (const ListPtr *l = v.get_if<ListPtr>())
        return *l ? **l : std::vector<Value>{};
    return {v};
}

/// A dict from `[k v] [k v]…` or `k v k v…`.
std::expected<Map, std::string> map_from(const Value &v)
{
    if (auto m = map_of(v))
        return *m;
    const auto xs = items_of(v);
    Map out;
    const bool pairs = !xs.empty() && std::ranges::all_of(xs, [](const Value &x) {
        const ListPtr *l = x.get_if<ListPtr>();
        return l && *l && (*l)->size() == 2;
    });
    if (pairs) {
        for (const Value &x : xs) {
            const auto &kv = **x.get_if<ListPtr>();
            out.insert_or_assign(key_of(kv[0]), kv[1]);
        }
        return out;
    }
    if (xs.size() % 2)
        return std::unexpected("expected pairs `[key value]…` or `key value…`, got " +
                               std::to_string(xs.size()) + " items");
    for (std::size_t i = 0; i < xs.size(); i += 2)
        out.insert_or_assign(key_of(xs[i]), xs[i + 1]);
    return out;
}

// ------------------------------------------------------------------------------------ dict

/// Keeps a dict: `set k v`, `remove k`, `clear`, `get k` (out the right), a dict replaces it,
/// a bang sends it.
class Dict final : public Node
{
public:
    explicit Dict(Map m)
        : m_(std::move(m))
    {}
    void on_input(Ctx &ctx, std::size_t inlet, Value value) override
    {
        if (inlet == 1) { // cold: replace without sending
            if (auto m = map_of(value))
                m_ = std::move(*m);
            else
                ctx.error("expected a dict, got " + std::string(value.type_name()));
            return;
        }
        if (value == Value::bang()) {
            ctx.emit(0, Value::dict(m_));
            return;
        }
        if (auto m = map_of(value)) {
            m_ = std::move(*m);
            ctx.clear_error();
            ctx.emit(0, Value::dict(m_));
            return;
        }
        const auto xs = items_of(value);
        const Symbol *verb = xs.empty() ? nullptr : xs[0].get_if<Symbol>();
        const std::string_view v = verb ? verb->view() : std::string_view{};
        if (v == "clear" && xs.size() == 1) {
            m_.clear();
        } else if (v == "set" && xs.size() >= 3) {
            m_.insert_or_assign(key_of(xs[1]), Value::rest_of(std::span(xs).subspan(2)));
        } else if (v == "remove" && xs.size() == 2) {
            m_.erase(key_of(xs[1]));
        } else if (v == "get" && xs.size() == 2) {
            const auto it = m_.find(key_of(xs[1]));
            ctx.clear_error();
            if (it == m_.end())
                ctx.emit(2, xs[1]);
            else
                ctx.emit(1, it->second);
            return;
        } else {
            ctx.error("expected a dict, bang, `set key value`, `remove key`, `get key` or "
                      "`clear`, got " +
                      quoted(value));
            return;
        }
        ctx.clear_error();
        ctx.emit(0, Value::dict(m_));
    }

private:
    Map m_;
};

} // namespace

void register_dicts(Registry &r)
{
    using Created = std::expected<Instance, std::string>;
    const auto doc = [](std::string_view n, std::string_view d, std::string_view a) {
        return NodeDoc(n, "dict", d).with_args(a);
    };
    const PortType any = PortType::Any;
    const Value nokey = Value::symbol("key");

    r.add(doc("dict",
              "Keeps a dict. A dict replaces it and goes out; bang sends it; `set key value`, "
              "`remove key`, `clear` change it and send it; `get key` sends the value out the "
              "middle, or the key out the right when there is none. Right: replace quietly. "
              "Arguments: `key value…`.",
              "[key value…]"),
          [any](std::span<const Value> a, const Attrs &) -> Created {
              auto m = map_from(Value::list(std::vector<Value>(a.begin(), a.end())));
              if (!m)
                  return std::unexpected(m.error());
              return Instance::make<Dict>(
                  Ports()
                      .hot("in", any, "dict, bang, set key value, remove key, get key, clear")
                      .cold("dict", any, "replaces the dict without sending it")
                      .outlet("dict", PortType::Dict, "the dict")
                      .outlet("value", any, "answer to `get key`")
                      .outlet("missing", any, "the key asked for that is not there"),
                  std::move(*m));
          });
    r.add(doc("dict.get",
              "The value at a key; a key that is not there goes out the right. A list of keys "
              "goes down nested dicts.",
              "<key>"),
          [any, nokey](std::span<const Value> a, const Attrs &) -> Created {
              return dict_node(a, {{"key", nokey}}, {{"value", any}, {"missing", any}},
                               [](Ctx &ctx, Map m, std::span<const Value> p) -> Result {
                                   const auto path = items_of(p[0]);
                                   Value at = Value::dict(std::move(m));
                                   for (const Value &k : path) {
                                       const auto here = map_of(at);
                                       const auto it =
                                           here ? here->find(key_of(k)) : Map::const_iterator{};
                                       if (!here || it == here->end()) {
                                           ctx.emit(1, p[0]);
                                           return {};
                                       }
                                       at = it->second;
                                   }
                                   ctx.emit(0, std::move(at));
                                   return {};
                               });
          });
    r.add(doc("dict.set", "The dict with a key set to a value.", "<key> [value]"),
          [nokey](std::span<const Value> a, const Attrs &) -> Created {
              return dict_node(a, {{"key", nokey}, {"value", Value::from(std::int64_t{0})}},
                               {{"dict", PortType::Dict}},
                               [](Ctx &ctx, Map m, std::span<const Value> p) -> Result {
                                   m.insert_or_assign(key_of(p[0]), p[1]);
                                   ctx.emit(0, Value::dict(std::move(m)));
                                   return {};
                               });
          });
    r.add(doc("dict.remove", "The dict without a key (or a list of keys).", "<key>"),
          [nokey](std::span<const Value> a, const Attrs &) -> Created {
              return dict_node(a, {{"key", nokey}}, {{"dict", PortType::Dict}},
                               [](Ctx &ctx, Map m, std::span<const Value> p) -> Result {
                                   for (const Value &k : items_of(p[0]))
                                       m.erase(key_of(k));
                                   ctx.emit(0, Value::dict(std::move(m)));
                                   return {};
                               });
          });
    r.add(doc("dict.has", "Whether the dict has a key.", "<key>"),
          [nokey](std::span<const Value> a, const Attrs &) -> Created {
              return dict_node(a, {{"key", nokey}}, {{"has", PortType::Bool}},
                               [](Ctx &ctx, Map m, std::span<const Value> p) -> Result {
                                   ctx.emit(0, Value::from(m.contains(key_of(p[0]))));
                                   return {};
                               });
          });
    r.add(doc("dict.keys", "The keys, in order, as a list of symbols.", ""),
          [any](std::span<const Value> a, const Attrs &) -> Created {
              return dict_node(a, {}, {{"keys", any}},
                               [](Ctx &ctx, Map m, std::span<const Value>) -> Result {
                                   std::vector<Value> out;
                                   for (const auto &[k, v] : m)
                                       out.push_back(Value::from(k));
                                   ctx.emit(0, Value::list(std::move(out)));
                                   return {};
                               });
          });
    r.add(doc("dict.values", "The values, in the order of their keys, as a list.", ""),
          [any](std::span<const Value> a, const Attrs &) -> Created {
              return dict_node(a, {}, {{"values", any}},
                               [](Ctx &ctx, Map m, std::span<const Value>) -> Result {
                                   std::vector<Value> out;
                                   for (auto &[k, v] : m)
                                       out.push_back(std::move(v));
                                   ctx.emit(0, Value::list(std::move(out)));
                                   return {};
                               });
          });
    r.add(doc("dict.len", "Number of keys.", ""),
          [](std::span<const Value> a, const Attrs &) -> Created {
              return dict_node(a, {}, {{"len", PortType::Int}},
                               [](Ctx &ctx, Map m, std::span<const Value>) -> Result {
                                   ctx.emit(0, Value::from(static_cast<std::int64_t>(m.size())));
                                   return {};
                               });
          });
    r.add(doc("dict.merge", "The dict with the keys of another (right) put over it.", ""),
          [any](std::span<const Value> a, const Attrs &) -> Created {
              return dict_node(a, {{"other", Value::list({})}}, {{"dict", PortType::Dict}},
                               [](Ctx &ctx, Map m, std::span<const Value> p) -> Result {
                                   const auto other = map_of(p[0]);
                                   if (!other)
                                       return std::unexpected("right: expected a dict, got " +
                                                              std::string(p[0].type_name()));
                                   for (const auto &[k, v] : *other)
                                       m.insert_or_assign(k, v);
                                   ctx.emit(0, Value::dict(std::move(m)));
                                   return {};
                               });
          });
    r.add(doc("dict.pairs", "The entries as a list of `[key value]` lists.", ""),
          [any](std::span<const Value> a, const Attrs &) -> Created {
              return dict_node(a, {}, {{"pairs", any}},
                               [](Ctx &ctx, Map m, std::span<const Value>) -> Result {
                                   std::vector<Value> out;
                                   for (auto &[k, v] : m)
                                       out.push_back(Value::list({Value::from(k), std::move(v)}));
                                   ctx.emit(0, Value::list(std::move(out)));
                                   return {};
                               });
          });
    r.add(NodeDoc("dict.from", "dict",
                  "A dict from a list of `[key value]` pairs or `key value key value…`; with "
                  "a list of keys on the right, from the list of values on the left."),
          [any](std::span<const Value>, const Attrs &) -> Created {
              class From final : public Node
              {
              public:
                  void on_input(Ctx &ctx, std::size_t inlet, Value value) override
                  {
                      if (inlet == 1) {
                          keys_ = items_of(value);
                          return;
                      }
                      std::expected<Map, std::string> m = Map{};
                      if (!keys_.empty()) {
                          const auto vs = items_of(value);
                          if (vs.size() != keys_.size()) {
                              ctx.error(std::to_string(keys_.size()) + " keys, " +
                                        std::to_string(vs.size()) + " values");
                              return;
                          }
                          for (std::size_t i = 0; i < vs.size(); ++i)
                              m->insert_or_assign(key_of(keys_[i]), vs[i]);
                      } else {
                          m = map_from(value);
                      }
                      if (!m) {
                          ctx.error(m.error());
                          return;
                      }
                      ctx.clear_error();
                      ctx.emit(0, Value::dict(std::move(*m)));
                  }

              private:
                  std::vector<Value> keys_;
              };
              return Instance::make<From>(
                  Ports()
                      .hot("in", any, "pairs, key value…, or the values for the keys on the right")
                      .cold("keys", any, "a list of keys")
                      .outlet("dict", PortType::Dict, "the dict"));
          });
}

} // namespace hy::nodes_std
