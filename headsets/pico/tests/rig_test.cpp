#include <cmath>
#include <string>

#include "tests/unit/core_rig/rig_checks.h"

using namespace lhsync;
using namespace lhsync::rig_checks;

TEST_CASE("pico: stereo rectified pinhole rig and traits") {
  std::string text, err, id;
  REQUIRE(ReadFile(std::string(LHSYNC_SOURCE_DIR) + "/headsets/pico/tests/payload.json", text));
  CameraRig rig;
  RigTraits traits;
  REQUIRE_MESSAGE(ParseRig(text, rig, traits, &err, &id), err);
  CHECK(id == "pico");
  CHECK(rig.model == "PICO Space Pro");
  CHECK(rig.codename == "swan");
  CHECK(rig.Count() == 2);
  CHECK(rig.Used(0));
  CHECK(rig.Used(1));
  CHECK(traits.exact_time);
  CHECK(traits.dim_dots);
  CHECK(traits.blob_px_max == 400);

  CHECK(rig.cams[0].lens.model == LensModel::RectifiedPinhole);
  CHECK(rig.cams[0].lens.cx == doctest::Approx(319.5));
  CHECK(rig.cams[0].lens.cy == doctest::Approx(239.5));
  CHECK(rig.cams[0].t.x < 0);
  CHECK(rig.cams[1].t.x > 0);
  CheckRoundTrip(rig.cams[0].lens);
  CheckLhsyncRoundTrip(rig, traits);
}
