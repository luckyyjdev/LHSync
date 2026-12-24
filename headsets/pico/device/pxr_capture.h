// PICO Space Pro (B3110/swan) stereo RGB capture via libpxrcapturendk.so + AImageReader.
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

namespace pico_lhsync {

struct CalibrationData {
  bool valid = false;
  std::string lhsync_rig_json;  // "kind": "lhsync_rig" JSON payload for C line
  std::array<double, 4> native_intrinsics{};  // [cx, cy, fx, fy] as returned by PICO
  std::array<double, 16> left_extrinsics{};   // CaptureBodyFromLeftCamera
  std::array<double, 16> right_extrinsics{};  // CaptureBodyFromRightCamera
  std::array<double, 16> head_from_left{};    // OpenVR HMD <- Left Camera
  std::array<double, 16> head_from_right{};   // OpenVR HMD <- Right Camera
  std::string error;
};

struct CaptureStats {
  std::atomic<bool> capturing{false};
  std::atomic<uint64_t> frames{0};       // individual camera frames emitted (2 per stereo pair)
  std::atomic<uint64_t> pairs{0};        // complete stereo pairs processed
  std::atomic<uint64_t> spots{0};        // cumulative spots emitted
  std::atomic<uint64_t> dropped{0};      // dropped or mismatched frames
  std::atomic<int> fps10{0};             // stereo pairs/s * 10
  std::atomic<int64_t> last_pair_ns{0};  // CLOCK_MONOTONIC ns of last pair
};

// Loads libpxrcapturendk.so, queries camera intrinsics & extrinsics, and builds the lhsync_rig calibration JSON.
bool QueryPicoCalibration(const std::string &files_dir, CalibrationData &out);

// Runs the stereo capture loop until `stop_flag` becomes true or a fatal error occurs.
// Emits LHSync protocol lines ("F ...", "T ...", "I ...", "E ...") via `emit_line`.
void RunPicoCapture(const std::atomic<bool> &stop_flag, CaptureStats &stats,
                    const std::function<void(const char *, size_t)> &emit_line,
                    const std::function<void(const std::string &)> &on_error);

}  // namespace pico_lhsync
