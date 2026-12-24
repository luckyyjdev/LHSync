#include "pxr_capture.h"

#include <android/log.h>
#include <android/native_window.h>
#include <dlfcn.h>
#include <media/NdkImage.h>
#include <media/NdkImageReader.h>
#include <media/NdkMediaFormat.h>
#include <sys/system_properties.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <thread>
#include <vector>

#include "spots.h"

namespace pico_lhsync {

namespace {

constexpr const char *kTag = "LHSync-Pico";
constexpr int kWidth = 640;
constexpr int kHeight = 480;
constexpr double kFovDeg = 70.4;
constexpr int kRenderModeInterlace = 3;  // Left then right frame, timestamp delta = 1 ns

struct PxrApi {
  void *lib = nullptr;
  void *(*GetInstance)() = nullptr;
  int (*Configure)(void *, AMediaFormat *) = nullptr;
  int (*OpenCameraAsync)(void *) = nullptr;
  int (*CloseCamera)(void *) = nullptr;
  int (*StartPreview)(void *, int, ANativeWindow *, int, int) = nullptr;
  int (*StopPreview)(void *) = nullptr;
  int (*Release)(void *) = nullptr;
  int (*GetCameraIntrinsics)(void *, int, int, double, double, double *, int *) = nullptr;
  int (*GetCameraExtrinsics)(void *, double *, int *, double *, int *) = nullptr;

  bool Load(std::string &err) {
    if (lib && GetInstance && Configure && OpenCameraAsync && CloseCamera && StartPreview && StopPreview && Release &&
        GetCameraIntrinsics && GetCameraExtrinsics)
      return true;
    lib = dlopen("libpxrcapturendk.so", RTLD_NOW);
    if (!lib) {
      const char *e = dlerror();
      err = std::string("dlopen libpxrcapturendk.so failed: ") + (e ? e : "unknown");
      return false;
    }
    auto sym = [&](const char *name, auto &fn) -> bool {
      fn = reinterpret_cast<std::decay_t<decltype(fn)>>(dlsym(lib, name));
      if (!fn) {
        err = std::string("dlsym ") + name + " failed";
        return false;
      }
      return true;
    };
    return sym("PXRCaptureGetInstance", GetInstance) && sym("PXRCaptureConfigure", Configure) &&
           sym("PXRCaptureOpenCameraAsync", OpenCameraAsync) && sym("PXRCaptureCloseCamera", CloseCamera) &&
           sym("PXRCaptureStartPreview", StartPreview) && sym("PXRCaptureStopPreview", StopPreview) &&
           sym("PXRCaptureRelease", Release) && sym("PXRCaptureGetCameraIntrinsics", GetCameraIntrinsics) &&
           sym("PXRCaptureGetCameraExtrinsics", GetCameraExtrinsics);
  }
};

PxrApi &Api() {
  static PxrApi api;
  return api;
}

int64_t MonoNs() {
  struct timespec t{};
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (int64_t)t.tv_sec * 1000000000ll + t.tv_nsec;
}

int64_t BootNs() {
  struct timespec t{};
  clock_gettime(CLOCK_BOOTTIME, &t);
  return (int64_t)t.tv_sec * 1000000000ll + t.tv_nsec;
}

// Converts an AImage timestamp (which may be on CLOCK_MONOTONIC or CLOCK_BOOTTIME) into CLOCK_MONOTONIC ns.
int64_t MapFrameTimeToMonoNs(int64_t img_ts, int64_t mono_now) {
  int64_t boot_now = BootNs();
  int64_t d_mono = mono_now - img_ts;
  int64_t d_boot = boot_now - img_ts;
  // Prefer whichever clock places img_ts within [-50 ms, +2 s] of now (closer to now).
  constexpr int64_t kFutureTol = 50000000ll;   // 50 ms
  constexpr int64_t kPastTol = 2000000000ll;   // 2 s
  bool mono_ok = (d_mono >= -kFutureTol && d_mono <= kPastTol);
  bool boot_ok = (d_boot >= -kFutureTol && d_boot <= kPastTol);
  int64_t mapped = img_ts;
  if (boot_ok && (!mono_ok || std::llabs(d_boot) < std::llabs(d_mono))) {
    mapped = img_ts + (mono_now - boot_now);
  }
  if (mapped > mono_now + kFutureTol || mapped < mono_now - kPastTol) return 0;
  return mapped;
}

bool IsRigid4x4(const std::array<double, 16> &m) {
  for (double v : m)
    if (!std::isfinite(v)) return false;
  if (std::fabs(m[12]) > 1e-4 || std::fabs(m[13]) > 1e-4 || std::fabs(m[14]) > 1e-4 ||
      std::fabs(m[15] - 1.0) > 1e-4)
    return false;
  // Check orthonormality of upper-left 3x3 and det > 0.
  for (int r = 0; r < 3; r++) {
    for (int c = 0; c < 3; c++) {
      double dot = m[r * 4 + 0] * m[c * 4 + 0] + m[r * 4 + 1] * m[c * 4 + 1] + m[r * 4 + 2] * m[c * 4 + 2];
      double want = (r == c) ? 1.0 : 0.0;
      if (std::fabs(dot - want) > 1e-2) return false;
    }
  }
  double det = m[0] * (m[5] * m[10] - m[6] * m[9]) - m[1] * (m[4] * m[10] - m[6] * m[8]) +
               m[2] * (m[4] * m[9] - m[5] * m[8]);
  return det > 0.9 && det < 1.1;
}

std::array<double, 16> Mul4x4(const std::array<double, 16> &a, const std::array<double, 16> &b) {
  std::array<double, 16> c{};
  for (int r = 0; r < 4; r++)
    for (int col = 0; col < 4; col++) {
      double s = 0;
      for (int k = 0; k < 4; k++) s += a[r * 4 + k] * b[k * 4 + col];
      c[r * 4 + col] = s;
    }
  return c;
}

std::string Prop(const char *key) {
  char buf[PROP_VALUE_MAX] = {};
  __system_property_get(key, buf);
  return std::string(buf);
}

// Optional user override of head_from_capture_body from <filesDir>/swan_stereo_pose.json
// Expected format: { "head_from_capture_body": [16 numbers] }
bool LoadPoseOverride(const std::string &files_dir, std::array<double, 16> &out) {
  if (files_dir.empty()) return false;
  std::ifstream f(files_dir + "/swan_stereo_pose.json");
  if (!f) return false;
  std::ostringstream ss;
  ss << f.rdbuf();
  std::string text = ss.str();
  size_t pos = text.find("\"head_from_capture_body\"");
  if (pos == std::string::npos) return false;
  size_t lb = text.find('[', pos);
  size_t rb = text.find(']', lb == std::string::npos ? pos : lb);
  if (lb == std::string::npos || rb == std::string::npos) return false;
  std::string arr = text.substr(lb + 1, rb - lb - 1);
  for (char &ch : arr)
    if (ch == ',') ch = ' ';
  std::istringstream in(arr);
  std::array<double, 16> m{};
  for (int i = 0; i < 16; i++)
    if (!(in >> m[i])) return false;
  if (!IsRigid4x4(m)) return false;
  out = m;
  return true;
}

bool ExtractRgbaPlane(AImage *img, const uint8_t *&data, int &row_stride, int &pixel_stride) {
  int32_t w = 0, h = 0;
  if (AImage_getWidth(img, &w) != AMEDIA_OK || w != kWidth) return false;
  if (AImage_getHeight(img, &h) != AMEDIA_OK || h != kHeight) return false;
  uint8_t *ptr = nullptr;
  int len = 0;
  if (AImage_getPlaneData(img, 0, &ptr, &len) != AMEDIA_OK || !ptr || len <= 0) return false;
  if (AImage_getPlaneRowStride(img, 0, &row_stride) != AMEDIA_OK || row_stride < kWidth * 4) return false;
  if (AImage_getPlanePixelStride(img, 0, &pixel_stride) != AMEDIA_OK || pixel_stride < 3) return false;
  if (len < (kHeight - 1) * row_stride + kWidth * pixel_stride) return false;
  data = ptr;
  return true;
}

bool ImagesByteIdentical(const uint8_t *a, int sa, const uint8_t *b, int sb) {
  const size_t row_bytes = (size_t)kWidth * 4;
  for (int y = 0; y < kHeight; y++) {
    if (std::memcmp(a + (size_t)y * (size_t)sa, b + (size_t)y * (size_t)sb, row_bytes) != 0) return false;
  }
  return true;
}

struct ImageDeleter {
  void operator()(AImage *img) const {
    if (img) AImage_delete(img);
  }
};
using ImagePtr = std::unique_ptr<AImage, ImageDeleter>;

struct StereoPair {
  ImagePtr left;
  ImagePtr right;
  int64_t ts_ns = 0;
};

// Pairs consecutive frames whose hardware timestamps differ by exactly 1 ns (left = t, right = t + 1).
class StereoPairer {
 public:
  bool Push(ImagePtr img, int64_t ts, StereoPair &out) {
    if (!img || ts <= 0 || ts <= last_pair_right_ts_) return false;
    if (pending_) {
      int64_t dt = ts - pending_ts_;
      if (dt == 1) {
        out.left = std::move(pending_);
        out.right = std::move(img);
        out.ts_ns = pending_ts_;
        last_pair_right_ts_ = ts;
        pending_ts_ = 0;
        return true;
      }
      if (ts <= pending_ts_) return false;
    }
    pending_ = std::move(img);
    pending_ts_ = ts;
    return false;
  }

 private:
  ImagePtr pending_;
  int64_t pending_ts_ = 0;
  int64_t last_pair_right_ts_ = 0;
};

}  // namespace

bool QueryPicoCalibration(const std::string &files_dir, CalibrationData &out) {
  out = CalibrationData{};
  PxrApi &api = Api();
  if (!api.Load(out.error)) return false;

  void *client = api.GetInstance();
  if (!client) {
    out.error = "PXRCaptureGetInstance returned null";
    return false;
  }

  double intr[128] = {};
  int intr_n = 128;
  int r_intr = api.GetCameraIntrinsics(client, kWidth, kHeight, kFovDeg, kFovDeg, intr, &intr_n);

  std::array<double, 16> left_ext{}, right_ext{};
  int nl = 16, nr = 16;
  int r_ext = api.GetCameraExtrinsics(client, left_ext.data(), &nl, right_ext.data(), &nr);

  api.Release(client);

  if (r_intr != 0 || intr_n != 4) {
    char buf[128];
    std::snprintf(buf, sizeof buf, "PXRCaptureGetCameraIntrinsics failed (rc=%d n=%d)", r_intr, intr_n);
    out.error = buf;
    return false;
  }
  if (r_ext != 0 || nl != 16 || nr != 16) {
    char buf[128];
    std::snprintf(buf, sizeof buf, "PXRCaptureGetCameraExtrinsics failed (rc=%d nl=%d nr=%d)", r_ext, nl, nr);
    out.error = buf;
    return false;
  }

  // PICO returns [cx, cy, fx, fy] in 0-indexed pixel centres.
  const double cx = intr[0], cy = intr[1], fx = intr[2], fy = intr[3];
  if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(fx) || !std::isfinite(fy) || cx < 0.0 ||
      cx >= (double)kWidth || cy < 0.0 || cy >= (double)kHeight || fx <= 0.0 || fy <= 0.0) {
    out.error = "PXRCaptureGetCameraIntrinsics returned invalid values";
    return false;
  }
  if (!IsRigid4x4(left_ext) || !IsRigid4x4(right_ext)) {
    out.error = "PXRCaptureGetCameraExtrinsics returned non-rigid matrix";
    return false;
  }

  // Default PICO Space Pro (B3110/swan) head_from_capture_body transform to OpenVR HMD frame.
  std::array<double, 16> head_from_body = {
      0.0, -1.0, 0.0, (left_ext[7] + right_ext[7]) * 0.5,
      1.0,  0.0, 0.0,  0.03246,
      0.0,  0.0, 1.0, -0.04129,
      0.0,  0.0, 0.0,  1.0,
  };
  LoadPoseOverride(files_dir, head_from_body);

  out.native_intrinsics = {cx, cy, fx, fy};
  out.left_extrinsics = left_ext;
  out.right_extrinsics = right_ext;
  out.head_from_left = Mul4x4(head_from_body, left_ext);
  out.head_from_right = Mul4x4(head_from_body, right_ext);

  __android_log_print(ANDROID_LOG_INFO, kTag,
                      "Calibration: fx=%.4f fy=%.4f cx=%.4f cy=%.4f L_t=(%.5f,%.5f,%.5f) R_t=(%.5f,%.5f,%.5f)", fx, fy,
                      cx, cy, out.head_from_left[3], out.head_from_left[7], out.head_from_left[11],
                      out.head_from_right[3], out.head_from_right[7], out.head_from_right[11]);

  std::string codename = Prop("ro.product.device");
  if (codename.empty()) codename = "swan";

  // Build standard lhsync_rig JSON (LensModel::RectifiedPinhole -> "pinhole").
  // Note: LHSync EngineCore passes (x10 / 10.0 - 0.5) into CameraRig::Ray, matching 0-indexed pixel centres [cx, cy].
  std::ostringstream js;
  js.precision(12);
  auto write_cam = [&](int id, const std::array<double, 16> &hfc) {
    js << "{\"id\":" << id << ",\"size\":[" << kWidth << "," << kHeight << "],\"use\":true,"
       << "\"lens\":{\"model\":\"pinhole\",\"f\":[" << fx << "," << fy << "],\"c\":[" << cx << "," << cy
       << "],\"k\":[]},\"head_from_camera\":[";
    for (int i = 0; i < 12; i++) {
      if (i) js << ',';
      js << hfc[i];
    }
    js << "]}";
  };

  js << "{\"kind\":\"lhsync_rig\",\"version\":1,"
     << "\"headset\":{\"model\":\"PICO Space Pro\",\"codename\":\"" << codename << "\"},"
     << "\"frames\":{\"time\":\"exposure\"},"
     << "\"dots\":\"dim\",\"blob_px_max\":400,\"cameras\":[";
  write_cam(0, out.head_from_left);
  js << ',';
  write_cam(1, out.head_from_right);
  js << "]}\n";

  out.lhsync_rig_json = js.str();
  out.valid = true;
  return true;
}

void RunPicoCapture(const std::atomic<bool> &stop_flag, CaptureStats &stats,
                    const std::function<void(const char *, size_t)> &emit_line,
                    const std::function<void(const std::string &)> &on_error) {
  auto fail = [&](const std::string &msg) {
    __android_log_print(ANDROID_LOG_ERROR, kTag, "%s", msg.c_str());
    if (on_error) on_error(msg);
    std::string line = "E pico_capture " + msg + "\n";
    emit_line(line.data(), line.size());
  };

  std::string err;
  PxrApi &api = Api();
  if (!api.Load(err)) {
    fail(err);
    return;
  }

  void *client = api.GetInstance();
  if (!client) {
    fail("PXRCaptureGetInstance returned null");
    return;
  }

  bool opened = false;
  bool previewing = false;
  AImageReader *reader = nullptr;

  auto cleanup = [&]() {
    stats.capturing.store(false);
    stats.fps10.store(0);
    if (previewing) {
      __android_log_print(ANDROID_LOG_INFO, kTag, "Stopping PXR preview");
      api.StopPreview(client);
      previewing = false;
    }
    if (opened) {
      api.CloseCamera(client);
      opened = false;
    }
    if (reader) {
      AImageReader_delete(reader);
      reader = nullptr;
    }
    if (client) {
      api.Release(client);
      client = nullptr;
    }
  };

  if (api.OpenCameraAsync(client) != 0) {
    fail("PXRCaptureOpenCameraAsync failed (check CAMERA permission)");
    cleanup();
    return;
  }
  opened = true;

  // Give the asynchronous camera service time to open, checking stop_flag frequently.
  // Retry PXRCaptureConfigure for up to 3.5 seconds so we start as soon as the camera is ready.
  AMediaFormat *fmt = AMediaFormat_new();
  if (!fmt) {
    fail("AMediaFormat_new failed");
    cleanup();
    return;
  }
  AMediaFormat_setInt32(fmt, "frame-width", kWidth);
  AMediaFormat_setInt32(fmt, "frame-height", kHeight);
  AMediaFormat_setFloat(fmt, "spatial-video-h-fov", (float)kFovDeg);
  AMediaFormat_setFloat(fmt, "spatial-video-v-fov", (float)kFovDeg);
  AMediaFormat_setInt32(fmt, "enable-eis", 0);
  AMediaFormat_setInt32(fmt, "output-camera-raw-data", 0);

  int cfg_rc = -1;
  const int64_t wait_end = MonoNs() + 3500000000ll;
  // Wait an initial 250 ms before first configure attempt so async open settles cleanly.
  for (int i = 0; i < 25 && !stop_flag.load(); i++) usleep(10000);
  while (!stop_flag.load()) {
    cfg_rc = api.Configure(client, fmt);
    if (cfg_rc == 0) break;
    if (MonoNs() >= wait_end) break;
    usleep(100000);
  }
  AMediaFormat_delete(fmt);

  if (stop_flag.load()) {
    cleanup();
    return;
  }
  if (cfg_rc != 0) {
    fail("PXRCaptureConfigure failed");
    cleanup();
    return;
  }

  if (AImageReader_new(kWidth, kHeight, AIMAGE_FORMAT_RGBA_8888, 6, &reader) != AMEDIA_OK || !reader) {
    fail("AImageReader_new failed");
    cleanup();
    return;
  }
  ANativeWindow *win = nullptr;
  if (AImageReader_getWindow(reader, &win) != AMEDIA_OK || !win) {
    fail("AImageReader_getWindow failed");
    cleanup();
    return;
  }

  if (api.StartPreview(client, kRenderModeInterlace, win, kWidth, kHeight) != 0) {
    fail("PXRCaptureStartPreview(Interlace=3) failed");
    cleanup();
    return;
  }
  previewing = true;
  stats.capturing.store(true);
  __android_log_print(ANDROID_LOG_INFO, kTag, "Stereo preview started (640x480 RGBA, Interlace=3)");
  {
    const char *info = "I lhsyncd: pico stereo preview started (640x480, Interlace 3)\n";
    emit_line(info, std::strlen(info));
  }

  SpotDetector det_left(kWidth, kHeight);
  SpotDetector det_right(kWidth, kHeight);
  std::vector<SpotBlob> blobs_l, blobs_r;
  StereoPairer pairer;

  uint64_t seq = 0;
  uint64_t polls = 0;
  uint64_t scan_us_acc = 0;
  uint64_t last_stat_seq = 0;
  int64_t last_pair_mono = MonoNs();
  int64_t last_stat_mono = last_pair_mono;
  int64_t last_emitted_ts = 0;
  bool seen_identical = false;
  char line_buf[8192];

  while (!stop_flag.load()) {
    int64_t now = MonoNs();
    if (now - last_pair_mono > 8000000000ll) {
      if (seen_identical)
        fail("paired images are byte-identical; stereo input not confirmed");
      else
        fail("no complete stereo RGB pair in 8 seconds (Interlace 3, 1 ns); wake headset");
      break;
    }

    AImage *raw_img = nullptr;
    media_status_t st = AImageReader_acquireNextImage(reader, &raw_img);
    polls++;
    if (st != AMEDIA_OK || !raw_img) {
      usleep(1000);
      continue;
    }
    ImagePtr img(raw_img);

    int64_t ts = 0;
    if (AImage_getTimestamp(img.get(), &ts) != AMEDIA_OK || ts <= 0) {
      stats.dropped.fetch_add(1);
      continue;
    }

    StereoPair pair;
    if (!pairer.Push(std::move(img), ts, pair)) continue;

    int64_t mono_now = MonoNs();
    int64_t frame_ns = MapFrameTimeToMonoNs(pair.ts_ns, mono_now);
    if (frame_ns <= 0 || frame_ns <= last_emitted_ts || mono_now - frame_ns > 250000000ll) {
      stats.dropped.fetch_add(1);
      continue;
    }

    const uint8_t *pl = nullptr, *pr = nullptr;
    int sl = 0, sr = 0, psl = 0, psr = 0;
    if (!ExtractRgbaPlane(pair.left.get(), pl, sl, psl) || !ExtractRgbaPlane(pair.right.get(), pr, sr, psr)) {
      stats.dropped.fetch_add(1);
      continue;
    }

    if (ImagesByteIdentical(pl, sl, pr, sr)) {
      seen_identical = true;
      stats.dropped.fetch_add(1);
      continue;
    }
    seen_identical = false;

    int64_t t0 = MonoNs();
    int mean_l = 0, mean_r = 0;
    // Detect left & right eyes concurrently to keep latency minimal.
    std::thread tr([&]() { mean_r = det_right.Detect(pr, sr, psr, blobs_r); });
    mean_l = det_left.Detect(pl, sl, psl, blobs_l);
    tr.join();
    int64_t t1 = MonoNs();
    scan_us_acc += (uint64_t)((t1 - t0) / 1000);

    seq++;
    last_emitted_ts = frame_ns;
    last_pair_mono = mono_now;
    int64_t t_us = frame_ns / 1000;

    size_t n0 = EncodeFrameLine(line_buf, sizeof line_buf, 0, seq, t_us, mean_l, blobs_l);
    size_t n1 = n0 ? EncodeFrameLine(line_buf + n0, sizeof line_buf - n0, 1, seq, t_us, mean_r, blobs_r) : 0;
    if (n0 && n1) {
      emit_line(line_buf, n0 + n1);
      stats.pairs.fetch_add(1);
      stats.frames.fetch_add(2);
      stats.spots.fetch_add((uint64_t)(blobs_l.size() + blobs_r.size()));
      stats.last_pair_ns.store(mono_now);
    } else {
      stats.dropped.fetch_add(1);
    }

    if (mono_now - last_stat_mono >= 1000000000ll) {
      double dt = (double)(mono_now - last_stat_mono) / 1e9;
      double fps = (double)(seq - last_stat_seq) / dt;
      stats.fps10.store((int)(fps * 10.0 + 0.5));
      int k = std::snprintf(line_buf, sizeof line_buf, "T %lld scans %llu scan_us %llu torn 0 polls %llu lag_us 0\n",
                            (long long)(mono_now / 1000), (unsigned long long)seq, (unsigned long long)scan_us_acc,
                            (unsigned long long)polls);
      if (k > 0) emit_line(line_buf, (size_t)k);
      last_stat_seq = seq;
      last_stat_mono = mono_now;
    }
  }

  cleanup();
}

}  // namespace pico_lhsync
