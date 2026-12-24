#include "spots.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace pico_lhsync {

namespace {

constexpr int kMaxBlobsOut = 48;
constexpr int kMaxBlobPx = 400;

}  // namespace

SpotDetector::SpotDetector(int w, int h)
    : w_(w),
      h_(h),
      gray_((size_t)w * (size_t)h),
      ema_((size_t)w * (size_t)h, 0),
      weight_((size_t)w * (size_t)h, 0),
      rise_((size_t)w * (size_t)h, 0),
      score_((size_t)w * (size_t)h, 0.0),
      visited_((size_t)w * (size_t)h, 0),
      queue_((size_t)w * (size_t)h),
      isum_((size_t)(w + 1) * (size_t)(h + 1), 0),
      isq_((size_t)(w + 1) * (size_t)(h + 1), 0) {}

void SpotDetector::Reset() { has_prev_ = false; }

int SpotDetector::Detect(const uint8_t *pixels, int row_stride, int pixel_stride, std::vector<SpotBlob> &out) {
  out.clear();
  if (!pixels || w_ <= 0 || h_ <= 0 || row_stride < w_ * pixel_stride) return 0;

  const int n = w_ * h_;
  uint64_t total = 0;

  // 1. Convert RGBA/RGB -> max(R, G, B) so 850nm IR leakage in any Bayer channel keeps full peak signal.
  for (int y = 0; y < h_; y++) {
    const uint8_t *src = pixels + (size_t)y * (size_t)row_stride;
    uint8_t *dst = gray_.data() + (size_t)y * (size_t)w_;
    if (pixel_stride == 1) {
      for (int x = 0; x < w_; x++) {
        uint8_t v = src[x];
        dst[x] = v;
        total += v;
      }
    } else {
      for (int x = 0; x < w_; x++) {
        const uint8_t *p = src + (size_t)x * (size_t)pixel_stride;
        uint8_t v = p[0];
        if (p[1] > v) v = p[1];
        if (p[2] > v) v = p[2];
        dst[x] = v;
        total += v;
      }
    }
  }

  const int mean10 = (int)((total * 10ull) / (uint64_t)n);
  int global_thr = (mean10 > 162) ? std::min(249, (mean10 * 4) / 10) : 64;

  // 2. Build integral images of gray and gray^2 for O(1) 9x9-minus-3x3 ring statistics.
  const int iw = w_ + 1;
  std::fill(isum_.begin(), isum_.begin() + iw, 0u);
  std::fill(isq_.begin(), isq_.begin() + iw, 0ull);
  for (int y = 0; y < h_; y++) {
    const uint8_t *row = gray_.data() + (size_t)y * (size_t)w_;
    const uint32_t *prev_sum = isum_.data() + (size_t)y * (size_t)iw;
    uint32_t *cur_sum = isum_.data() + (size_t)(y + 1) * (size_t)iw;
    const uint64_t *prev_sq = isq_.data() + (size_t)y * (size_t)iw;
    uint64_t *cur_sq = isq_.data() + (size_t)(y + 1) * (size_t)iw;
    cur_sum[0] = 0;
    cur_sq[0] = 0;
    uint32_t rs = 0;
    uint64_t rsq = 0;
    for (int x = 0; x < w_; x++) {
      uint32_t v = row[x];
      rs += v;
      rsq += (uint64_t)(v * v);
      cur_sum[x + 1] = prev_sum[x + 1] + rs;
      cur_sq[x + 1] = prev_sq[x + 1] + rsq;
    }
  }

  // 3. Per-pixel global + temporal local-annulus outlier scoring.
  for (int y = 0; y < h_; y++) {
    const int oy0 = std::max(0, y - 4), oy1 = std::min(h_, y + 5);
    const int iy0 = std::max(0, y - 1), iy1 = std::min(h_, y + 2);
    const int oh = oy1 - oy0;
    const int ih = iy1 - iy0;
    const int oy0w = oy0 * iw, oy1w = oy1 * iw;
    const int iy0w = iy0 * iw, iy1w = iy1 * iw;
    const uint8_t *rgb_row = pixels + (size_t)y * (size_t)row_stride;
    const int row_off = y * w_;

    for (int x = 0; x < w_; x++) {
      const int idx = row_off + x;
      const int val = gray_[idx];
      const int val8 = val << 3;
      const int diff_ema = has_prev_ ? (val8 - (int)ema_[idx]) : 0;
      const int pos_rise = diff_ema > 0 ? diff_ema : 0;
      rise_[idx] = (uint16_t)pos_rise;

      uint16_t wt = (val >= global_thr) ? (uint16_t)(val - global_thr + 1) : 0;
      double sc = (double)wt;

      if (has_prev_ && val >= 18 && diff_ema >= 24) {
        const int ox0 = std::max(0, x - 4), ox1 = std::min(w_, x + 5);
        const int ix0 = std::max(0, x - 1), ix1 = std::min(w_, x + 2);
        const int ring_n = (ox1 - ox0) * oh - (ix1 - ix0) * ih;
        if (ring_n > 0) {
          const uint32_t out_s = isum_[oy1w + ox1] - isum_[oy1w + ox0] - isum_[oy0w + ox1] + isum_[oy0w + ox0];
          const uint32_t in_s = isum_[iy1w + ix1] - isum_[iy1w + ix0] - isum_[iy0w + ix1] + isum_[iy0w + ix0];
          const uint64_t out_q = isq_[oy1w + ox1] - isq_[oy1w + ox0] - isq_[oy0w + ox1] + isq_[oy0w + ox0];
          const uint64_t in_q = isq_[iy1w + ix1] - isq_[iy1w + ix0] - isq_[iy0w + ix1] + isq_[iy0w + ix0];
          const double inv_n = 1.0 / (double)ring_n;
          const double rmean = (double)(out_s - in_s) * inv_n;
          const double rvar = std::max(4.0, (double)(out_q - in_q) * inv_n - rmean * rmean);
          const double d = (double)val - rmean;
          const double d2 = d * d;

          const bool pass_std = (d >= 10.0) && (d2 >= 9.0 * rvar);
          const bool pass_bright_scene = (mean10 >= 500) && (d >= 7.0) && (diff_ema >= 28) && (d2 >= 12.0 * rvar);
          if (pass_std || pass_bright_scene) {
            int local_wt = std::max(1, (int)d);
            if (local_wt > (int)wt) wt = (uint16_t)local_wt;
            double z2 = d2 / rvar;
            double rboost = 1.0 + std::min(4.0, (double)diff_ema / 64.0);
            double local_sc = z2 * rboost;
            // 850nm IR laser spots on RGB sensors often exhibit purple/magenta tint (R + B > 2*G).
            if (pixel_stride >= 3) {
              const uint8_t *p = rgb_row + (size_t)x * (size_t)pixel_stride;
              if ((int)p[0] + (int)p[2] > 2 * (int)p[1] + 8) local_sc *= 1.25;
            }
            if (local_sc > sc) sc = local_sc;
          }
        }
      }

      weight_[idx] = wt;
      score_[idx] = sc;

      // Update temporal EMA: ema += (val*8 - ema) / 8
      if (has_prev_) {
        int delta = val8 - (int)ema_[idx];
        ema_[idx] = (uint16_t)((int)ema_[idx] + (delta / 8));
      } else {
        ema_[idx] = (uint16_t)val8;
      }
    }
  }
  const bool prev_valid = has_prev_;
  has_prev_ = true;

  // 4. 8-connected components on weight_ > 0.
  std::memset(visited_.data(), 0, (size_t)n);
  std::vector<SpotBlob> all;
  all.reserve(64);

  for (int start = 0; start < n; start++) {
    if (visited_[start] || weight_[start] == 0) continue;
    visited_[start] = 1;
    int head = 0, tail = 0;
    queue_[tail++] = start;

    double sx = 0.0, sy = 0.0, max_sc = 0.0;
    uint64_t sw = 0;
    int peak = 0, max_rise = 0;

    while (head < tail) {
      int cur = queue_[head++];
      int cy = cur / w_;
      int cx = cur - cy * w_;
      int wv = weight_[cur];
      int gv = gray_[cur];
      int rv = rise_[cur];
      double sv = score_[cur];

      sx += ((double)cx + 0.5) * (double)wv;
      sy += ((double)cy + 0.5) * (double)wv;
      sw += (uint64_t)wv;
      if (gv > peak) peak = gv;
      if (rv > max_rise) max_rise = rv;
      if (sv > max_sc) max_sc = sv;

      for (int dy = -1; dy <= 1; dy++) {
        int ny = cy + dy;
        if (ny < 0 || ny >= h_) continue;
        int nrow = ny * w_;
        for (int dx = -1; dx <= 1; dx++) {
          if (dx == 0 && dy == 0) continue;
          int nx = cx + dx;
          if (nx < 0 || nx >= w_) continue;
          int ni = nrow + nx;
          if (!visited_[ni] && weight_[ni] > 0) {
            visited_[ni] = 1;
            queue_[tail++] = ni;
          }
        }
      }
    }

    if (tail > kMaxBlobPx || sw == 0) continue;
    SpotBlob b;
    b.x = sx / (double)sw;
    b.y = sy / (double)sw;
    b.npx = tail;
    b.peak = peak;
    b.score = max_sc;
    b.temporal = prev_valid && (max_rise > 23);
    all.push_back(b);
  }

  // 5. Prioritize compact temporal spots, then compact bright spots, then remaining blobs; cap at kMaxBlobsOut.
  if (all.size() > (size_t)kMaxBlobsOut) {
    auto rank = [](const SpotBlob &b) -> int {
      if (b.npx < 25 && b.temporal) return 0;
      if (b.npx < 25) return 1;
      return 2;
    };
    std::sort(all.begin(), all.end(), [&](const SpotBlob &a, const SpotBlob &b) {
      int ra = rank(a), rb = rank(b);
      if (ra != rb) return ra < rb;
      return a.score > b.score;
    });
    all.resize((size_t)kMaxBlobsOut);
  }

  out = std::move(all);
  return mean10;
}

size_t EncodeFrameLine(char *buf, size_t cap, int cam, uint64_t seq, int64_t t_us, int mean10,
                       const std::vector<SpotBlob> &blobs) {
  int n = std::snprintf(buf, cap, "F %d %llu %lld %d %zu", cam, (unsigned long long)seq, (long long)t_us, mean10,
                        blobs.size());
  if (n <= 0 || (size_t)n >= cap) return 0;
  size_t off = (size_t)n;
  for (const SpotBlob &b : blobs) {
    int x10 = (int)(b.x * 10.0 + 0.5);
    int y10 = (int)(b.y * 10.0 + 0.5);
    int k = std::snprintf(buf + off, cap - off, " %d %d %d %d", x10, y10, b.npx, b.peak);
    if (k <= 0 || off + (size_t)k >= cap) return 0;
    off += (size_t)k;
  }
  if (off + 1 >= cap) return 0;
  buf[off++] = '\n';
  return off;
}

}  // namespace pico_lhsync
