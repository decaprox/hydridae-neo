# hy::io_midi: MIDI nodes (RtMidi).
# An empty target for now (card M0-02): the code comes with the module's own cards.
if(NOT HY_ENABLE_MIDI)
  return()
endif()
hy_add_module(io_midi)
hy_add_test(io_midi SOURCES tests/smoke_test.cpp LABELS devices)
