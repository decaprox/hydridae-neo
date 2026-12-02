// A shared library opened with dlopen (07 §2: the plugin loader).
#pragma once

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

namespace hy::sys {

/// Owns one dlopen handle; dlclose on destruction. Movable, not copyable.
class DynLib
{
public:
    /// dlopen(RTLD_NOW | RTLD_LOCAL); the error is dlerror()'s text.
    static std::expected<DynLib, std::string> open(const std::filesystem::path &path);

    DynLib(DynLib &&o) noexcept;
    DynLib &operator=(DynLib &&o) noexcept;
    DynLib(const DynLib &) = delete;
    DynLib &operator=(const DynLib &) = delete;
    ~DynLib();

    /// The address of an exported symbol, or null.
    void *symbol(const char *name) const noexcept;

    /// Whether a library with this exact file name is mapped in the process (dl_iterate_phdr).
    static bool is_mapped(const std::filesystem::path &path);

private:
    explicit DynLib(void *handle) noexcept
        : handle_(handle)
    {}
    void *handle_ = nullptr;
};

} // namespace hy::sys
