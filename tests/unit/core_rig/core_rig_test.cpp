// The rig registry over every headset module: each headsets/<id>/tests/payload*.json (core_rig_payloads.inc, written by
// the build) parses with the parser of directory <id>; lens models; refusals; lhsync_rig defaults.
#include <cmath>
#include <cstring>
#include <string>

#include "tests/unit/core_rig/rig_checks.h"

using namespace lhsync;
using namespace lhsync::rig_checks;

namespace {

struct Payload {
  const char *id;
  const char *path;
};

const Payload kPayloads[] = {
#include "core_rig_payloads.inc"
};

}  // namespace

TEST_CASE("every headset payload parses with its module's parser") {
  REQUIRE(sizeof kPayloads / sizeof kPayloads[0] > 0);
  for (const Payload &p : kPayloads) {
    CAPTURE(p.path);
    std::string text, err, id;
    REQUIRE(ReadFile(p.path, text));
    CameraRig rig;
    RigTraits traits;
    REQUIRE_MESSAGE(ParseRig(text, rig, traits, &err, &id), err);
    CHECK(id == p.id);
    CHECK(rig.Count() >= 1);
    CheckLhsyncRoundTrip(rig, traits);
  }
}

TEST_CASE("every rig parser has a payload") {
  size_t n = 0;
  const RigParser *const *parsers = RigParsers(&n);
  REQUIRE(n > 0);
  for (size_t i = 0; i < n; i++) {
    CAPTURE(parsers[i]->id);
    bool found = false;
    for (const Payload &p : kPayloads) found = found || std::strcmp(p.id, parsers[i]->id) == 0;
    CHECK(found);
  }
}

TEST_CASE("project and unproject per lens model") {
  Lens f62;
  f62.model = LensModel::Fisheye62;
  f62.fx = f62.fy = 272.5;
  f62.cx = 321.4;
  f62.cy = 238.9;
  double k62[6] = {0.31, -0.12, 0.025, -0.002, 0.0001, 0.0};
  for (int i = 0; i < 6; i++) f62.k[i] = k62[i];
  f62.p[0] = 0.0004;
  f62.p[1] = -0.0003;
  CheckRoundTrip(f62);

  Lens kb4;
  kb4.model = LensModel::Kb4;
  kb4.fx = 241.3;
  kb4.fy = 241.1;
  kb4.cx = 319.2;
  kb4.cy = 241.7;
  kb4.k[0] = 0.021;
  kb4.k[1] = -0.004;
  kb4.k[2] = 0.0011;
  kb4.k[3] = -0.0002;
  CheckRoundTrip(kb4);

  Lens pxy = f62;
  pxy.model = LensModel::PinholeXY;
  pxy.fx = 301.2;
  pxy.fy = 299.8;
  CheckRoundTrip(pxy);

  Lens pin;
  pin.model = LensModel::RectifiedPinhole;
  pin.fx = 452.5;
  pin.fy = 452.5;
  pin.cx = 319.5;
  pin.cy = 239.5;
  CheckRoundTrip(pin);
  // Rectilinear projection: px = cx + fx * (x / z) without atan compression.
  double u, v;
  pin.Distort(0.5, -0.25, u, v);
  CHECK(u == doctest::Approx(0.5));
  CHECK(v == doctest::Approx(-0.25));
}

TEST_CASE("ray, pose and image bounds") {
  CameraRig rig;
  RigTraits traits;
  for (const Payload &p : kPayloads) {
    CAPTURE(p.path);
    std::string text;
    REQUIRE(ReadFile(p.path, text));
    REQUIRE(ParseRig(text, rig, traits, nullptr));
    int cam = 0;
    while (cam < kMaxCam && !rig.Used(cam)) cam++;
    REQUIRE(cam < kMaxCam);
    const RigCamera &c = rig.cams[cam];
    V3 o, d;
    REQUIRE(rig.Ray(cam, c.lens.cx, c.lens.cy, o, d));
    M3 R;
    V3 t;
    REQUIRE(rig.Pose(cam, R, t));
    CHECK(o.x == t.x);
    CHECK(norm(d - R.col(2)) < 1e-9);  // the principal point looks along the optical axis
    // InImage takes camera-frame directions (+z along the optical axis).
    V3 axis{0, 0, 1}, side{1, 0, 0};
    CHECK(rig.InImage(cam, axis, 8));
    CHECK(!rig.InImage(cam, axis * -1.0, 8));
    CHECK(!rig.InImage(cam, side * 5.0 + axis, 8));
    CHECK(!rig.Ray(16, 100, 100, o, d));
  }
}

TEST_CASE("registry refusals") {
  CameraRig rig;
  RigTraits traits;
  std::string err;
  CHECK(!ParseRig("not json", rig, traits, &err));
  CHECK(!err.empty());
  CHECK(!ParseRig("{\"kind\": \"unknown\"}", rig, traits, &err));
  CHECK(!ParseRig("{\"kind\": \"lhsync_rig\", \"version\": 2, \"cameras\": []}", rig, traits, &err));
  const char *bad_lens =
      "{\"kind\": \"lhsync_rig\", \"version\": 1, \"cameras\": [{\"id\": 0, \"size\": [640, 480], "
      "\"lens\": {\"model\": \"equidistant\", \"f\": [1, 1], \"c\": [0, 0], \"k\": [], \"p\": []}, "
      "\"head_from_camera\": [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0]}]}";
  CHECK(!ParseRig(bad_lens, rig, traits, &err));
  const char *few_k =
      "{\"kind\": \"lhsync_rig\", \"version\": 1, \"cameras\": [{\"id\": 0, \"size\": [640, 480], "
      "\"lens\": {\"model\": \"kb4\", \"f\": [240, 240], \"c\": [320, 240], \"k\": [0.1, 0.2]}, "
      "\"head_from_camera\": [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0]}]}";
  CHECK(!ParseRig(few_k, rig, traits, &err));
  CHECK(err.find("lens.k") != std::string::npos);
}

TEST_CASE("lhsync_rig defaults") {
  const char *text =
      "{\"kind\": \"lhsync_rig\", \"version\": 1, \"cameras\": [{\"id\": 3, \"size\": [640, 480], "
      "\"lens\": {\"model\": \"kb4\", \"f\": [240, 241], \"c\": [320, 240], \"k\": [0.1, 0.01, 0.001, 0.0001]}, "
      "\"head_from_camera\": [1, 0, 0, 0.01, 0, 1, 0, 0.02, 0, 0, 1, 0.03]}]}";
  CameraRig rig;
  RigTraits traits;
  std::string err;
  REQUIRE_MESSAGE(ParseRig(text, rig, traits, &err), err);
  CHECK(rig.Count() == 1);
  CHECK(rig.Used(3));
  CHECK(rig.cams[3].ir_scale == 1.0);
  CHECK(rig.cams[3].t.z == 0.03);
  CHECK(!traits.exact_time);
  CHECK(!traits.dim_dots);
  CHECK(traits.grid_periods_s.empty());
  CHECK(traits.blob_px_max == 400);
}
