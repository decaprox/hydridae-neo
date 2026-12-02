#include "hy/sys/dynlib.hpp"

#include <dlfcn.h>
#include <link.h>

#include <utility>

namespace hy::sys {

std::expected<DynLib, std::string> DynLib::open(const std::filesystem::path &path)
{
    dlerror(); // clear
    void *h = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!h) {
        const char *e = dlerror();
        return std::unexpected(e ? std::string(e) : "cannot open " + path.string());
    }
    return DynLib(h);
}

DynLib::DynLib(DynLib &&o) noexcept
    : handle_(std::exchange(o.handle_, nullptr))
{}

DynLib &DynLib::operator=(DynLib &&o) noexcept
{
    if (this != &o) {
        if (handle_)
            dlclose(handle_);
        handle_ = std::exchange(o.handle_, nullptr);
    }
    return *this;
}

DynLib::~DynLib()
{
    if (handle_)
        dlclose(handle_);
}

void *DynLib::symbol(const char *name) const noexcept
{
    return handle_ ? dlsym(handle_, name) : nullptr;
}

bool DynLib::is_mapped(const std::filesystem::path &path)
{
    struct Search
    {
        std::string name;
        bool found = false;
    } search{path.string(), false};
    dl_iterate_phdr(
        [](dl_phdr_info *info, std::size_t, void *data) {
            auto *s = static_cast<Search *>(data);
            if (info->dlpi_name && s->name == info->dlpi_name)
                s->found = true;
            return s->found ? 1 : 0;
        },
        &search);
    return search.found;
}

} // namespace hy::sys
