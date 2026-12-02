#include "hy/core/symbol.hpp"

#include <mutex>
#include <shared_mutex>
#include <unordered_set>

namespace hy {
namespace {

struct StrHash
{
    using is_transparent = void;
    std::size_t operator()(std::string_view s) const noexcept
    {
        return std::hash<std::string_view>{}(s);
    }
};
struct StrEq
{
    using is_transparent = void;
    bool operator()(std::string_view a, std::string_view b) const noexcept { return a == b; }
};

class Interner
{
public:
    const std::string *intern(std::string_view s)
    {
        {
            std::shared_lock lock(mutex_);
            if (auto it = set_.find(s); it != set_.end())
                return &*it;
        }
        std::unique_lock lock(mutex_);
        // Node storage: element addresses are stable across rehashing.
        return &*set_.emplace(s).first;
    }

private:
    std::shared_mutex mutex_;
    std::unordered_set<std::string, StrHash, StrEq> set_;
};

Interner &interner()
{
#ifdef HY_CORE_IN_PLUGIN
    // The plugin's own copy of the core (ADR-0014): destroyed when the plugin is unloaded, so
    // that a reload does not leave the old table behind.
    static Interner instance;
    return instance;
#else
    // Never destroyed: symbols may be used from static destructors.
    static Interner *const instance = new Interner;
    return *instance;
#endif
}

const std::string *empty_entry()
{
    static const std::string *const e = interner().intern("");
    return e;
}

} // namespace

Symbol::Symbol() noexcept
    : p_(empty_entry())
{}

Symbol Symbol::intern(std::string_view s)
{
    return Symbol(interner().intern(s));
}

} // namespace hy
