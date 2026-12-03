# hy::cv: frames, camera (gst-launch-1.0), cv.*, image.* and the video widget (07 §6, ADR-0013).
if(NOT HY_ENABLE_CV)
  return()
endif()
find_package(PkgConfig REQUIRED)
pkg_check_modules(HY_CV_CODECS REQUIRED IMPORTED_TARGET libturbojpeg libpng)
# Only the OpenCV modules we use: highgui and videoio would drag in a GUI toolkit and codecs.
find_package(OpenCV 4.6 REQUIRED COMPONENTS core imgproc video objdetect)
hy_add_module(cv SOURCES frame.cpp ops.cpp image_op.cpp codec.cpp nodes.cpp ops_table.cpp
              DEPS engine EXTERNAL PkgConfig::HY_CV_CODECS opencv_core opencv_imgproc opencv_video
                                   opencv_objdetect)
target_include_directories(hy_cv SYSTEM PUBLIC ${OpenCV_INCLUDE_DIRS})
hy_add_test(cv SOURCES tests/smoke_test.cpp LABELS devices)
hy_add_test(cv NAME base SOURCES tests/base_test.cpp DEPS hy::nodes_std LABELS devices)
hy_add_test(cv NAME table SOURCES tests/table_test.cpp DEPS hy::nodes_std LABELS devices)
