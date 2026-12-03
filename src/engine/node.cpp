#include "hy/engine/node.hpp"

#include <algorithm>

namespace hy {

void Registry::register_factory(std::shared_ptr<const NodeFactory> factory)
{
    const NodeDoc &doc = factory->doc();
    by_name_.insert_or_assign(doc.name, factory);
    for (const std::string &alias : doc.aliases)
        by_name_.insert_or_assign(alias, factory);
}

void Registry::add(NodeDoc doc, CreateFn create)
{
    register_factory(std::make_shared<FnFactory>(std::move(doc), std::move(create)));
}

std::shared_ptr<const NodeFactory> Registry::get(std::string_view name) const
{
    const auto it = by_name_.find(name);
    return it == by_name_.end() ? nullptr : it->second;
}

void Registry::remove(std::string_view name)
{
    const auto it = by_name_.find(name);
    if (it == by_name_.end())
        return;
    const std::shared_ptr<const NodeFactory> f = it->second;
    std::erase_if(by_name_, [&f](const auto &kv) { return kv.second == f; });
}

std::vector<const NodeDoc *> Registry::docs() const
{
    std::vector<const NodeDoc *> v;
    for (const auto &[name, f] : by_name_)
        if (name == f->doc().name)
            v.push_back(&f->doc());
    return v; // std::map iterates in key order = by name
}

std::vector<std::string_view> Registry::names() const
{
    std::vector<std::string_view> v;
    v.reserve(by_name_.size());
    for (const auto &kv : by_name_)
        v.emplace_back(kv.first);
    return v;
}

void Registry::add_choices(std::string type, std::string param, ChoicesFn list)
{
    auto &v = choices_[std::move(type)];
    std::erase_if(v, [&](const auto &p) { return p.first == param; });
    v.emplace_back(std::move(param), std::move(list));
}

std::vector<ParamChoices> Registry::choices(std::string_view type) const
{
    std::vector<ParamChoices> out;
    const auto f = get(type);
    const auto it = choices_.find(f ? std::string_view(f->doc().name) : type);
    if (it == choices_.end())
        return out;
    for (const auto &[param, fn] : it->second) {
        ParamChoices pc{param, {}};
        try {
            pc.items = fn();
        } catch (...) { // a device library that throws lists nothing
        }
        out.push_back(std::move(pc));
    }
    return out;
}

} // namespace hy
