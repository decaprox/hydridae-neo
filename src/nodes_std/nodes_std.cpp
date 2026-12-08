#include "hy/nodes_std/nodes_std.hpp"

namespace hy::nodes_std {

void register_all(Registry &r)
{
    register_io(r);
    register_time(r);
    register_math(r);
    register_expr(r);
    register_flow(r);
    register_control(r);
    register_bus(r);
    register_structure(r);
    register_store(r);
    register_dsp(r);
    register_array(r);
    register_gen(r);
    register_lists(r);
    register_dicts(r);
    register_csv(r);
    register_bin(r);
    register_ui(r);
}

Registry make_registry()
{
    Registry r;
    register_all(r);
    return r;
}

} // namespace hy::nodes_std
