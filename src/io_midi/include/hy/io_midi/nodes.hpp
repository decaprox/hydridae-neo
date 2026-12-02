// MIDI nodes (07 §4): `midiin`, `midiout`, `midiparse`, `midi.ports` (RtMidi: ALSA on Linux).
#pragma once

#include <expected>
#include <string>
#include <vector>

#include "hy/engine/node.hpp"

namespace hy::io_midi {

void register_nodes(Registry &registry);

/// Names of the system's MIDI ports.
std::expected<std::vector<std::string>, std::string> input_ports();
std::expected<std::vector<std::string>, std::string> output_ports();

} // namespace hy::io_midi
