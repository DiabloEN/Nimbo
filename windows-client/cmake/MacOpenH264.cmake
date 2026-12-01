set(codec "${PROJECT_SOURCE_DIR}/../.tools/openh264-2.6.0/codec")
if(NOT EXISTS "${codec}/api/wels/codec_api.h")
    message(FATAL_ERROR "Run scripts/fetch-macos-deps.py before building macOS media")
endif()
# Portable encoder primitives keep the exact OpenH264 bitstream implementation.
file(GLOB cpp "${codec}/common/src/*.cpp" "${codec}/encoder/core/src/*.cpp"
    "${codec}/encoder/plus/src/*.cpp" "${codec}/processing/src/*/*.cpp")
list(FILTER cpp EXCLUDE REGEX "/DllEntry\\.cpp$")
add_library(nimbo_h264 STATIC ${cpp})
set_target_properties(nimbo_h264 PROPERTIES AUTOMOC OFF)
target_include_directories(nimbo_h264 PUBLIC "${codec}/api" PRIVATE "${codec}/api/wels"
    "${codec}/common/inc" "${codec}/encoder/core/inc" "${codec}/encoder/plus/inc"
    "${codec}/processing/interface" "${codec}/processing/src/common" "${codec}/processing/src/downsample"
    "${codec}/processing/src/adaptivequantization" "${codec}/processing/src/scrolldetection" "${codec}/processing/src/vaacalc")
