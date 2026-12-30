# hy::protocol: message types, postcard codec, Snapshot diff/apply (04-protocol-server §2-3, §6).
hy_add_module(protocol SOURCES codec.cpp snapshot.cpp DEPS core)
hy_add_test(protocol SOURCES tests/smoke_test.cpp LABELS core proto)
hy_add_test(protocol NAME codec SOURCES tests/codec_test.cpp LABELS core proto)
if(BUILD_TESTING)
  target_compile_definitions(hy_protocol_codec PRIVATE
    HY_VECTORS_DIR="${CMAKE_SOURCE_DIR}/tests/vectors")
endif()
