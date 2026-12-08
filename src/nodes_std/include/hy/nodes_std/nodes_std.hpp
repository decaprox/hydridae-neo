// Standard nodes (05-nodes). One `register_*` function per family; each node type has one NodeDoc.
// Port names, types, descriptions and syntax come from docs/nodes.md and are normative.
#pragma once

#include "hy/engine/node.hpp"

namespace hy::nodes_std {

void register_io(Registry &r);      // print, bang, loadbang
void register_time(Registry &r);    // metro, delay
void register_math(Registry &r);    // + - * / % pow min max == != < > <= >= && ||
void register_expr(Registry &r);    // expr, formula
void register_flow(Registry &r);    // trigger, select, counter (route, gate, pack… come with M3)
void register_control(Registry &r); // iter, for, uzi, while, case
void register_dsp(
    Registry &r); // scale clip mean rms std median minmax ema pid line random deriv integ
void register_array(Registry &r); // array.*, waveform, collect, ring
void register_gen(Registry &r);   // gen.sin, gen.tri, gen.square, gen.phase, gen.waveform
void register_lists(Registry &r); // list.*, wave.*
void register_dicts(Registry &r); // dict, dict.*
void register_csv(Registry &r);   // csv
void register_bin(Registry &r);   // pack.bin, unpack.bin
void register_ui(Registry &r);  // button toggle number slider knob textedit menu radio display led
                                // gauge bar table logic chart plot xy histogram textlog
void register_bus(Registry &r); // send, receive, value
void register_structure(Registry &r); // inlet, outlet, p, clone
void register_store(Registry &r);     // float, int

/// Registers every standard node implemented so far, in this order (the order only matters for
/// overlapping names; there are none).
void register_all(Registry &r);

/// A registry with only the standard nodes.
Registry make_registry();

} // namespace hy::nodes_std
