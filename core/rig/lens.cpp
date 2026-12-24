#include <algorithm>
#include <cmath>
#include <string>

#include "core/rig/rig.h"

namespace lhsync {

namespace {

struct ModelInfo {
  LensModel model;
  const char *name;
  int radial, tangential;
};

const ModelInfo kModels[] = {
    {LensModel::Fisheye62, "fisheye62", 6, 2},
    {LensModel::Kb4, "kb4", 4, 0},
    {LensModel::PinholeXY, "pinhole_xy", 6, 2},
    {LensModel::RectifiedPinhole, "pinhole", 0, 0},
};

const ModelInfo &Info(LensModel m) {
  for (const ModelInfo &i : kModels)
    if (i.model == m) return i;
  return kModels[0];
}

// The angle polynomial with 6 radial and 2 tangential terms. Terms a model lacks are 0 and leave the result unchanged.
void DistortAngle6(const Lens &l, double a, double b, double &u, double &v) {
  const double *k = l.k, *p = l.p;
  double r = std::hypot(a, b), th = std::atan(r), th2 = th * th;
  double thd = th * (1 + th2 * (k[0] + th2 * (k[1] + th2 * (k[2] + th2 * (k[3] + th2 * (k[4] + th2 * k[5]))))));
  double s = r > 1e-12 ? thd / r : 1.0;
  double uu = a * s, vv = b * s, r2 = uu * uu + vv * vv, d = 2 * (uu * p[0] + vv * p[1]);
  u = uu + d * uu + r2 * p[0];
  v = vv + d * vv + r2 * p[1];
}

}  // namespace

const char *LensModelName(LensModel m) { return Info(m).name; }

bool LensModelFromName(const std::string &name, LensModel &m) {
  for (const ModelInfo &i : kModels)
    if (name == i.name) {
      m = i.model;
      return true;
    }
  return false;
}

int LensRadialTerms(LensModel m) { return Info(m).radial; }
int LensTangentialTerms(LensModel m) { return Info(m).tangential; }

// fisheye62, kb4 and pinhole_xy share DistortAngle6; pinhole is rectilinear (u = a, v = b).
void Lens::Distort(double a, double b, double &u, double &v) const {
  if (model == LensModel::RectifiedPinhole) {
    u = a;
    v = b;
    return;
  }
  DistortAngle6(*this, a, b, u, v);
}

bool Lens::Unproject(double px, double py, V3 &d) const {
  double tu = (px - cx) / fx, tv = (py - cy) / fy;
  if (model == LensModel::RectifiedPinhole) {
    double n = std::sqrt(tu * tu + tv * tv + 1);
    if (!std::isfinite(n) || n <= 0) return false;
    d = {tu / n, tv / n, 1 / n};
    return true;
  }
  double rd = std::hypot(tu, tv), th = std::min(std::max(rd, 0.0), 1.5);
  double s = rd > 1e-12 ? std::tan(th) / rd : 1.0, a = tu * s, b = tv * s;
  const double h = 1e-6;
  for (int i = 0; i < 30; i++) {
    double u, v, ua, va, ub, vb;
    Distort(a, b, u, v);
    Distort(a + h, b, ua, va);
    Distort(a, b + h, ub, vb);
    double eu = u - tu, ev = v - tv;
    double J11 = (ua - u) / h, J21 = (va - v) / h, J12 = (ub - u) / h, J22 = (vb - v) / h;
    double det = J11 * J22 - J12 * J21;
    a -= (J22 * eu - J12 * ev) / det;
    b -= (-J21 * eu + J11 * ev) / det;
  }
  double n = std::sqrt(a * a + b * b + 1);
  if (!std::isfinite(n) || n <= 0) return false;
  d = {a / n, b / n, 1 / n};
  return true;
}

bool Lens::Project(V3 d, double &px, double &py) const {
  if (!(d.z > 0)) return false;
  double u, v;
  Distort(d.x / d.z, d.y / d.z, u, v);
  px = cx + fx * u;
  py = cy + fy * v;
  return true;
}

bool CameraRig::Ray(int cam, double x, double y, V3 &o, V3 &d) const {
  if (cam < 0 || cam >= kMaxCam || !cams[cam].valid) return false;
  const RigCamera &c = cams[cam];
  const Lens &l = c.lens;
  double k = c.ir_scale;
  V3 dc;
  if (!l.Unproject(l.cx + (x - l.cx) * k, l.cy + (y - l.cy) * k, dc)) return false;
  d = c.R * dc;
  double n = norm(d);
  if (!std::isfinite(n) || n <= 0) return false;
  d = d * (1 / n);
  o = c.t;
  return true;
}

bool CameraRig::Pose(int cam, M3 &R, V3 &t) const {
  if (cam < 0 || cam >= kMaxCam || !cams[cam].valid) return false;
  R = cams[cam].R;
  t = cams[cam].t;
  return true;
}

bool CameraRig::InImage(int cam, V3 dc, double margin) const {
  if (cam < 0 || cam >= kMaxCam || !cams[cam].valid || !(dc.z > 0.05)) return false;
  const RigCamera &c = cams[cam];
  const Lens &l = c.lens;
  double u, v;
  l.Distort(dc.x / dc.z, dc.y / dc.z, u, v);
  double x = l.cx + l.fx * u / c.ir_scale, y = l.cy + l.fy * v / c.ir_scale;
  return x >= margin && y >= margin && x <= c.w - margin && y <= c.h - margin;
}

std::string CameraRig::Unused() const {
  std::string s;
  for (int i = 0; i < kMaxCam; i++)
    if (cams[i].valid && !cams[i].use) s += (s.empty() ? "" : ", ") + std::to_string(i);
  return s;
}

int CameraRig::Count() const {
  int n = 0;
  for (const RigCamera &c : cams) n += c.valid;
  return n;
}

}  // namespace lhsync
