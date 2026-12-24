// Rig parser of the PICO Space Pro ("kind": "pico_swan" compatibility format).
// The built-in LHSync PICO APK sends the headset-neutral "lhsync_rig" format directly; this parser also accepts
// "pico_swan" payloads so legacy / external PICO Space Pro camera bridges interoperate with LHSync.
#include <cmath>
#include <string>
#include <vector>

#include "core/rig/registry.h"
#include "core/rig/rig.h"
#include "core/util/json.h"

namespace {

using lhsync::CameraRig;
using lhsync::JVal;
using lhsync::LensModel;
using lhsync::RigCamera;
using lhsync::RigTraits;

bool Finite(const std::vector<double> &v) {
  for (double x : v)
    if (!std::isfinite(x)) return false;
  return true;
}

bool Accepts(const JVal &payload) {
  const JVal *kind = payload.get("kind");
  return kind && kind->t == JVal::Str && kind->s == "pico_swan";
}

bool Parse(const JVal &root, CameraRig &rig, RigTraits &traits, std::string *error) {
  if (!Accepts(root)) {
    if (error) *error = "kind is not pico_swan";
    return false;
  }
  const JVal *cams = root.get("PicoSwanCameraCalibration");
  if (!cams || cams->t != JVal::Arr || cams->a.empty()) {
    if (error) *error = "PicoSwanCameraCalibration list missing";
    return false;
  }
  rig = CameraRig();
  int n = 0;
  for (const JVal &c : cams->a) {
    const JVal *id = c.get("Id"), *size = c.get("ImageSize"), *dfc = c.get("DeviceFromCamera");
    const JVal *proj = c.get("Projection");
    if (!id || id->t != JVal::Num || !size || !dfc || !proj) continue;
    int i = (int)id->n;
    if ((double)i != id->n || i < 0 || i >= lhsync::kMaxCam) continue;
    const JVal *model = proj->get("Model");
    if (!model || model->t != JVal::Str || model->s != "RectifiedPinhole") continue;
    std::vector<double> sz = size->nums(), T = dfc->nums();
    std::vector<double> pc = proj->get("Coefficients") ? proj->get("Coefficients")->nums() : std::vector<double>();
    if (sz.size() != 2 || T.size() != 16 || pc.size() != 4 || !Finite(sz) || !Finite(T) || !Finite(pc)) continue;
    if (!(sz[0] >= 1) || !(sz[1] >= 1) || !(pc[0] > 0) || !(pc[1] > 0)) continue;

    // EngineCore subtracts 0.5 from half-centre blob coordinates (x10 / 10.0 - 0.5), so Lens::cx/cy use 0-indexed
    // pixel centres. Convert half_centres principal point back to 0-indexed centres.
    const JVal *conv = c.get("PixelConvention");
    double shift = (conv && conv->t == JVal::Str && conv->s == "half_centres") ? 0.5 : 0.0;

    RigCamera cam;
    cam.w = (int)sz[0];
    cam.h = (int)sz[1];
    cam.lens.model = LensModel::RectifiedPinhole;
    cam.lens.fx = pc[0];
    cam.lens.fy = pc[1];
    cam.lens.cx = pc[2] - shift;
    cam.lens.cy = pc[3] - shift;
    for (int r = 0; r < 3; r++)
      for (int q = 0; q < 3; q++) cam.R.m[r][q] = T[r * 4 + q];
    cam.t = {T[3], T[7], T[11]};
    cam.valid = true;
    rig.cams[i] = cam;
    n++;
  }
  if (!n) {
    if (error) *error = "no valid RectifiedPinhole camera in PicoSwanCameraCalibration";
    return false;
  }
  rig.model = "PICO Space Pro";
  rig.codename = "swan";
  if (const JVal *dev = root.get("Device")) {
    if (const JVal *dt = dev->get("DeviceType"); dt && dt->t == JVal::Str && !dt->s.empty()) rig.model = dt->s;
    if (const JVal *cn = dev->get("Codename"); cn && cn->t == JVal::Str && !cn->s.empty()) rig.codename = cn->s;
  }
  traits = RigTraits();
  traits.exact_time = true;
  traits.dim_dots = true;
  traits.blob_px_max = 400;
  return true;
}

}  // namespace

extern const lhsync::RigParser kRig_pico = {"pico", Accepts, Parse};
