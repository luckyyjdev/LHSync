# PICO Space Pro headset part: LHSync-pico.apk (Android arm64-v8a, no root required).
cmake_minimum_required(VERSION 3.20)
project(lhsync_device_pico C CXX)
include("${CMAKE_CURRENT_SOURCE_DIR}/../../common/device.cmake")

add_library(lhsync_pico SHARED
  "${LHSYNC_COMMON_DIR}/link_lines.c"
  "${LHSYNC_COMMON_DIR}/peers.c"
  "${LHSYNC_COMMON_DIR}/relay_lines.c"
  "${CMAKE_CURRENT_SOURCE_DIR}/spots.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/pxr_capture.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/pico_daemon.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/jni_bridge.cpp")

target_include_directories(lhsync_pico PRIVATE
  "${LHSYNC_COMMON_DIR}"
  "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(lhsync_pico PRIVATE "LHSYNC_PART_VERSION=\"${LHSYNC_VERSION}\"")
target_link_libraries(lhsync_pico PRIVATE log mediandk android dl)
target_link_options(lhsync_pico PRIVATE -s)

set(ANDROID_DIR "${CMAKE_CURRENT_SOURCE_DIR}/android")
file(GLOB_RECURSE JAVA_SOURCES CONFIGURE_DEPENDS "${ANDROID_DIR}/java/*.java")
file(GLOB_RECURSE RES_FILES CONFIGURE_DEPENDS "${ANDROID_DIR}/res/*")

set(OUT_APK "${CMAKE_BINARY_DIR}/LHSync-pico.apk")
add_custom_command(
  OUTPUT "${OUT_APK}"
  COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/pack_apk.py"
          --version "${LHSYNC_VERSION}"
          --android-dir "${ANDROID_DIR}"
          --native-lib "$<TARGET_FILE:lhsync_pico>"
          --work-dir "${CMAKE_BINARY_DIR}/apk_work"
          --out "${OUT_APK}"
  DEPENDS lhsync_pico
          "${CMAKE_CURRENT_SOURCE_DIR}/pack_apk.py"
          "${ANDROID_DIR}/AndroidManifest.xml.in"
          ${JAVA_SOURCES}
          ${RES_FILES}
          "${LHSYNC_ROOT}/VERSION"
  VERBATIM)
add_custom_target(package ALL DEPENDS "${OUT_APK}")
