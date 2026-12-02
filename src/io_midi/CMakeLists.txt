# hy::io_midi: MIDI messages (pure functions) and `midiin` / `midiout` / `midiparse` /
# `midi.ports` on RtMidi (07 §4).
if(NOT HY_ENABLE_MIDI)
  return()
endif()
find_package(PkgConfig REQUIRED)
pkg_check_modules(HY_RTMIDI REQUIRED IMPORTED_TARGET rtmidi)
hy_add_module(io_midi SOURCES midi.cpp nodes.cpp DEPS engine EXTERNAL PkgConfig::HY_RTMIDI)
hy_add_test(io_midi SOURCES tests/smoke_test.cpp LABELS devices)
hy_add_test(io_midi NAME messages SOURCES tests/midi_test.cpp LABELS devices)
hy_add_test(io_midi NAME through SOURCES tests/through_test.cpp DEPS hy::nodes_std
            LABELS devices concurrency)
