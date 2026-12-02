// Ports as JSON across the plugin boundary (ADR-0014: `ports_json` of `create`, as in v1):
// {"inlets":[{"name":"in","ty":"any","hot":true,"description":""}…],"outlets":[…]}.
#pragma once

#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "hy/core/json.hpp"
#include "hy/core/ports.hpp"

namespace hy::plugin {

inline std::string ports_to_json(const Ports &ports)
{
    std::string out = "{";
    const auto list = [&out](std::string_view key, const std::vector<PortSpec> &specs) {
        out += '"';
        out += key;
        out += "\":[";
        for (std::size_t i = 0; i < specs.size(); ++i) {
            const PortSpec &p = specs[i];
            out += i ? ",{\"name\":" : "{\"name\":";
            write_json_string(out, p.name);
            out += ",\"ty\":\"";
            out += port_type_name(p.ty);
            out += p.hot ? "\",\"hot\":true,\"description\":" : "\",\"hot\":false,\"description\":";
            write_json_string(out, p.description);
            out += '}';
        }
        out += ']';
    };
    list("inlets", ports.inlets);
    out += ',';
    list("outlets", ports.outlets);
    out += '}';
    return out;
}

namespace detail {

inline std::optional<std::string_view> text_of(const Value *v)
{
    if (!v)
        return std::nullopt;
    if (const Symbol *s = v->get_if<Symbol>())
        return s->view();
    if (const StringPtr *s = v->get_if<StringPtr>())
        return *s ? std::string_view(**s) : std::string_view{};
    return std::nullopt;
}

inline const Value *field(const Value &dict, std::string_view key)
{
    const DictPtr *d = dict.get_if<DictPtr>();
    if (!d || !*d)
        return nullptr;
    const auto it = (*d)->find(Symbol::intern(key));
    return it == (*d)->end() ? nullptr : &it->second;
}

inline std::expected<std::vector<PortSpec>, std::string> specs(const Value &root,
                                                               std::string_view key)
{
    std::vector<PortSpec> out;
    const Value *list = field(root, key);
    if (!list)
        return out; // missing: no ports
    const ListPtr *items = list->get_if<ListPtr>();
    if (!items)
        return std::unexpected(std::string("`") + std::string(key) + "` is not a list");
    for (const Value &item : **items) {
        PortSpec p;
        const auto name = text_of(field(item, "name"));
        if (!name)
            return std::unexpected(std::string("a port in `") + std::string(key) + "` has no name");
        p.name = std::string(*name);
        if (const auto ty = text_of(field(item, "ty"))) {
            const auto parsed = parse_port_type(*ty);
            if (!parsed)
                return std::unexpected("unknown port type `" + std::string(*ty) + "`");
            p.ty = *parsed;
        }
        if (const Value *hot = field(item, "hot"))
            p.hot = hot->is_truthy();
        if (const auto d = text_of(field(item, "description")))
            p.description = std::string(*d);
        out.push_back(std::move(p));
    }
    return out;
}

} // namespace detail

inline std::expected<Ports, std::string> ports_from_json(std::string_view text)
{
    auto root = value_from_json_text(text);
    if (!root)
        return std::unexpected("invalid JSON");
    if (!root->get_if<DictPtr>())
        return std::unexpected("not an object");
    auto inlets = detail::specs(*root, "inlets");
    if (!inlets)
        return std::unexpected(inlets.error());
    auto outlets = detail::specs(*root, "outlets");
    if (!outlets)
        return std::unexpected(outlets.error());
    Ports p;
    p.inlets = std::move(*inlets);
    p.outlets = std::move(*outlets);
    return p;
}

} // namespace hy::plugin
