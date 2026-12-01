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

} // namespace hy
