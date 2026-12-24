// Local-contrast + temporal-EMA spot detector for PICO Space Pro normal-exposure RGB stereo frames.
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace pico_lhsync {

struct SpotBlob {
  double x = 0;  // half-centre x (pixel 0 centre = 0.5)
  double y = 0;  // half-centre y (pixel 0 centre = 0.5)
  int npx = 0;
  int peak = 0;
  double score = 0;
  bool temporal = false;
};

class SpotDetector {
 public:
  SpotDetector(int w, int h);

  // Detects Lighthouse IR laser spots in an RGBA_8888 (pixel_stride >= 3) or grayscale (pixel_stride == 1) buffer.
  // Returns frame mean brightness * 10 (mean10).
  int Detect(const uint8_t *pixels, int row_stride, int pixel_stride, std::vector<SpotBlob> &out);

  void Reset();

 private:
  int w_, h_;
  bool has_prev_ = false;
  std::vector<uint8_t> gray_;
  std::vector<uint16_t> ema_;     // temporal EMA in fixed-point (val << 3)
  std::vector<uint16_t> weight_;  // per-pixel blob weight (0 = background)
  std::vector<uint16_t> rise_;    // per-pixel temporal rise
  std::vector<double> score_;     // per-pixel peak score
  std::vector<uint8_t> visited_;
  std::vector<int> queue_;
  std::vector<uint32_t> isum_;    // (h+1) * (w+1) integral image of gray
  std::vector<uint64_t> isq_;     // (h+1) * (w+1) integral image of gray^2
};

// Encodes one camera's F line: "F <cam> <seq> <t_us> <mean10> <nblobs> [<x10> <y10> <npx> <peak>]...\n".
// Returns bytes written (0 on overflow).
size_t EncodeFrameLine(char *buf, size_t cap, int cam, uint64_t seq, int64_t t_us, int mean10,
                       const std::vector<SpotBlob> &blobs);

}  // namespace pico_lhsync
