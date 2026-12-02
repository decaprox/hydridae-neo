// A library that claims plugin ABI version 1: the loader must refuse it (ADR-0014).
#include <cstdint>

extern "C" __attribute__((visibility("default"))) std::uint32_t hy_plugin_abi_version(void)
{
    return 1;
}
