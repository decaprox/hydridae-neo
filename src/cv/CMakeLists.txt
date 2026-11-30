# hy::cv: camera, cv.*, image.* and video nodes.
# An empty target for now (card M0-02): the code comes with the module's own cards.
if(NOT HY_ENABLE_CV)
  return()
endif()
hy_add_module(cv DEPS sys)
hy_add_test(cv SOURCES tests/smoke_test.cpp LABELS devices)
