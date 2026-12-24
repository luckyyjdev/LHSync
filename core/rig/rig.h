// Camera rig of a headset: each tracking camera's lens and pose in headset space; pixel to ray and back.
#pragma once
#include <string>

#include "core/math/mat.h"
#include "core/math/vec.h"
#include "core/rig/registry.h"

namespace lhsync {

constexpr int kMaxCam = 16;  // camera ids 0..15

// Lens models. Fisheye62, Kb4 and PinholeXY map a camera-frame direction through the angle polynomial
// theta_d = theta (1 + k0 theta^2 + k1 theta^4 + ... + k5 theta^12) and the tangential terms p0, p1.
// RectifiedPinhole is an undistorted rectilinear pinhole model (u = x / z, v = y / z).
enum class LensModel { Fisheye62, Kb4, PinholeXY, RectifiedPinhole };

// "fisheye62", "kb4", "pinhole_xy", "pinhole".
const char *LensModelName(LensModel m);
// false for an unknown name.
bool LensModelFromName(const std::string &name, LensModel &m);
// Radial terms the model holds: 6, 4 or 0. Tangential terms: 2 or 0.
int LensRadialTerms(LensModel m);
int LensTangentialTerms(LensModel m);

struct Lens {
  LensModel model = LensModel::Fisheye62;
  double fx = 0, fy = 0;  // px
  double cx = 0, cy = 0;  // px, principal point
  double k[6] = {};       // radial terms; kb4 uses k[0..3]
  double p[2] = {};       // tangential terms; 0 for kb4
  // Normalised pinhole point (a, b) = (x / z, y / z) to the normalised distorted point (u, v).
  void Distort(double a, double b, double &u, double &v) const;
  // Pixel to unit direction in the camera frame (+z forward): 30 Newton steps on Distort from the undistorted guess.
  bool Unproject(double px, double py, V3 &d) const;
  // Camera-frame direction to pixel. false when d.z <= 0.
  bool Project(V3 d, double &px, double &py) const;
};

struct RigCamera {
  bool valid = false;     // calibrated
  bool use = true;        // its spots count as sightings
  int w = 0, h = 0;       // px, image size
  double ir_scale = 1.0;  // the laser image lies ir_scale times as far from the principal point as the lens predicts
  Lens lens;
  M3 R;  // headset <- camera rotation
  V3 t;  // m, camera origin in headset space
};

struct CameraRig {
  RigCamera cams[kMaxCam];
  std::string model;     // headset model name, "" when unknown
  std::string codename;  // device codename, "" when unknown

  // Pixel (x, y) of camera cam to ray origin o (m) and unit direction d, headset space.
  bool Ray(int cam, double x, double y, V3 &o, V3 &d) const;
  // Camera pose: headset <- camera rotation R and origin t.
  bool Pose(int cam, M3 &R, V3 &t) const;
  // Camera-frame direction dc (dc.z > 0.05) lands at least margin px inside the image.
  bool InImage(int cam, V3 dc, double margin) const;
  // Calibrated and used for sightings.
  bool Used(int cam) const { return cam >= 0 && cam < kMaxCam && cams[cam].valid && cams[cam].use; }
  // Ids of the calibrated cameras with use false, "0, 1"; "" for none.
  std::string Unused() const;
  // Number of calibrated cameras.
  int Count() const;
};

// Calibration payload to rig and traits: the lhsync_rig parser when it accepts the payload, else the first parser of
// RigParsers() that accepts it.
bool ParseRig(const std::string &payload, CameraRig &rig, RigTraits &traits, std::string *error,
              std::string *parser_id = nullptr);
// The parser ParseRig uses for a parsed payload; nullptr when none accepts it.
const RigParser *FindRigParser(const JVal &payload);

// The lhsync_rig parser (core/rig/parse_lhsync.cpp).
extern const RigParser kRigLhsync;
// rig and traits as an lhsync_rig document, one line. ParseRig of the text gives the same rig and traits.
std::string WriteLhsyncRig(const CameraRig &rig, const RigTraits &traits);

}  // namespace lhsync
