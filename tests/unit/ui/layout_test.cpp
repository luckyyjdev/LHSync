// Layout: card, button and toggle rectangles, the tab bar and text baselines of Status
// (aligned), Status (finding), Settings and Modules.
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "app/pages/samples.h"
#include "ui/theme.h"
#include "ui_test_util.h"

using namespace uitest;
using lhsync::pages::PageApp;
using lhsync::pages::PageModel;

namespace {

const Color kWhite = Rgb(0xFFFFFF), kSecondary = Rgb(0xCCCCCC), kTertiary = Rgb(0x9A9A9A);

void CheckHeader(const RecordingCanvas &rc, int tab) {
  CHECK(FindTextAt(rc, "LHSync", 56, 72));
  CHECK(FindTextAt(rc, "LHSync", 56, 72)->type == Type::Title);
  const DrawOp *v = FindTextAt(rc, "2.0.0", 1224, 72);
  REQUIRE(v);
  CHECK(v->align == Align::Right);
  CHECK(v->type == Type::Caption);
  CHECK(v->color == kTertiary);
  const char *labels[] = {"Status", "Details", "Settings", "Modules"};
  const float xs[] = {56, 150, 252, 366};
  for (int i = 0; i < 4; i++) {
    const DrawOp *t = FindTextAt(rc, labels[i], xs[i], 122);
    REQUIRE_MESSAGE(t, labels[i]);
    CHECK(t->color == (i == tab ? kWhite : kSecondary));
  }
}

// Tab bar: 24 x 4 at y 132, radius 2, centred under the open tab's text.
void CheckTabBar(const RecordingCanvas &rc, float mock_x) {
  const DrawOp *bar = nullptr;
  for (auto &op : rc.ops())
    if (op.kind == DrawOp::FillRect && Near(op.rect.y, 132) && Near(op.rect.w, 24) && Near(op.rect.h, 4)) bar = &op;
  REQUIRE(bar);
  CHECK(bar->color == Rgb(0x60CDFF));
  CHECK(bar->radius == 2);
  CHECK(std::fabs(bar->rect.x - mock_x) <= 1.0f);
}

// Button rectangle as drawn (stroke-centred).
void CheckButtonRight(const RecordingCanvas &rc, const std::string &text, float right, float top, float mock_w) {
  const DrawOp *found = nullptr;
  for (auto &op : rc.ops())
    if (op.kind == DrawOp::StrokeRect && Near(op.rect.Right(), right - 0.5f) && Near(op.rect.y, top + 0.5f) &&
        Near(op.rect.h, 43))
      found = &op;
  REQUIRE_MESSAGE(found, text);
  float w = found->rect.w + 1;
  CHECK(Near(w, std::max(100.0f, std::round(Measure(text, Type::Body) + 32))));
  CHECK(std::fabs(w - mock_w) <= 9.0f);
  const DrawOp *t = FindTextAt(rc, text, found->rect.x - 0.5f + w / 2, top + 29);
  REQUIRE_MESSAGE(t, text);
  CHECK(t->align == Align::Center);
}

}  // namespace

TEST_CASE("status, aligned: rectangles and baselines of the mock") {
  PageModel m = Fixture("status_aligned.json");
  PageApp app;
  RecordingCanvas rc = Rec();
  Render(rc, app, m);
  CheckHeader(rc, 0);
  CheckTabBar(rc, 72);

  // State block.
  const DrawOp *disc = FindCircle(rc, DrawOp::FillCircle, 84, 192, 26);
  REQUIRE(disc);
  CHECK(disc->color == Rgb(0x6CCB5F));
  REQUIRE(FindTextAt(rc, "Aligned", 132, 186));
  CHECK(FindTextAt(rc, "Aligned", 132, 186)->type == Type::StateTitle);
  REQUIRE(FindTextAt(rc, "Median error 0.14°", 132, 216));
  CHECK(FindTextAt(rc, "Median error 0.14°", 132, 216)->color == kSecondary);
  const DrawOp *realign = FindRect(rc, DrawOp::StrokeRect, Rect{992.5f, 170.5f, 112, 43}, 6);
  REQUIRE(realign);
  CHECK(realign->color == Rgb(0x3A3A3A));
  CHECK(FindRect(rc, DrawOp::FillRect, Rect{992.5f, 170.5f, 112, 43}, 6)->color == Rgb(0x2D2D2D));
  CHECK(FindRect(rc, DrawOp::StrokeRect, Rect{1116.5f, 170.5f, 107, 43}, 6));
  CHECK(FindTextAt(rc, "Realign", 1048.5f, 199));
  CHECK(FindTextAt(rc, "Pause", 1170, 199));

  // Cards.
  CHECK(HasCard(rc, 256));
  CHECK(HasCard(rc, 334));
  CHECK(HasCard(rc, 412, 168));
  CHECK(HasCard(rc, 586));
  CHECK(HasCard(rc, 664));

  // Row icons (stroke-centred rectangles of the mock).
  CHECK(FindRect(rc, DrawOp::StrokeRect, Rect{83, 284, 26, 15}, 4.5f));
  CHECK(FindRect(rc, DrawOp::StrokeRect, Rect{83, 362, 26, 17}, 3.5f));
  CHECK(FindRect(rc, DrawOp::StrokeRect, Rect{85, 437, 22, 22}, 5));
  CHECK(FindCircle(rc, DrawOp::StrokeCircle, 96, 622, 9.5f));

  // Row texts.
  CHECK(FindTextAt(rc, "Headset", 132, 299));
  const DrawOp *hv = FindTextAt(rc, "Quest Pro, 192.168.1.50", 1200, 299);
  REQUIRE(hv);
  CHECK(hv->align == Align::Right);
  CHECK(hv->color == kSecondary);
  CHECK(FindTextAt(rc, "Cameras", 132, 377));
  CHECK(FindTextAt(rc, "75 frames/s", 1200, 377));
  CHECK(FindTextAt(rc, "Base stations", 132, 455));
  CHECK(FindTextAt(rc, "2 of 2 seen", 1164, 455));
  CHECK(FindTextAt(rc, "LHB-1A2B3C4D", 132, 515));
  CHECK(FindTextAt(rc, "2.0, channel 1", 400, 515));
  CHECK(FindTextAt(rc, "Seen now", 640, 515));
  CHECK(FindTextAt(rc, "432 sightings", 860, 515));
  CHECK(FindTextAt(rc, "3.3 m", 1200, 515));
  CHECK(FindTextAt(rc, "LHB-5E6F7A8B", 132, 563));
  CHECK(FindTextAt(rc, "2.0, channel 2", 400, 563));
  CHECK(FindTextAt(rc, "Seen 6 s ago", 640, 563));
  CHECK(FindTextAt(rc, "337 sightings", 860, 563));
  CHECK(FindTextAt(rc, "2.5 m", 1200, 563));
  CHECK(FindTextAt(rc, "Alignment", 132, 629));
  CHECK(FindTextAt(rc, "Aligned for 13 min", 1200, 629));
  CHECK(FindTextAt(rc, "Report", 132, 695));
  const DrawOp *desc = FindTextAt(rc, "The last 10 minutes, the log and the settings, as a zip file", 132, 717);
  REQUIRE(desc);
  CHECK(desc->type == Type::Caption);

  // Expander content: separators at 484.5 and 532.5 from x 57 to 1223; chevron from (1185, 452).
  int separators = 0;
  for (auto &op : rc.ops())
    if (op.kind == DrawOp::Line && Near(op.x, 57) && Near(op.x1, 1223) && (Near(op.y, 484.5f) || Near(op.y, 532.5f)))
      separators++;
  CHECK(separators == 2);
  bool chevron = false;
  for (auto &op : rc.ops())
    if (op.kind == DrawOp::StrokePath && !op.path.segs.empty() && Near(op.path.segs[0].x, 1185) &&
        Near(op.path.segs[0].y, 452))
      chevron = true;
  CHECK(chevron);
  bool content = false;
  for (auto &op : rc.ops())
    if (op.kind == DrawOp::FillPath && op.color == Rgb(0x272727) && Near(op.path.segs[0].x, 57) &&
        Near(op.path.segs[0].y, 484))
      content = true;
  CHECK(content);

  // Save report: mock 1066..1200, width 134.
  CheckButtonRight(rc, "Save report", 1200, 678, 134);
}

TEST_CASE("status, finding: rectangles and baselines of the mock") {
  PageModel m = Fixture("status_finding.json");
  PageApp app;
  RecordingCanvas rc = Rec();
  Render(rc, app, m);
  CheckHeader(rc, 0);

  bool ring = false;
  for (auto &op : rc.ops())
    if (op.kind == DrawOp::StrokeArc && Near(op.x, 84) && Near(op.y, 192) && Near(op.radius, 22) && Near(op.x1, -90) &&
        Near(op.y1, 30) && Near(op.width, 5) && op.color == Rgb(0x60CDFF))
      ring = true;
  CHECK(ring);
  CHECK(FindTextAt(rc, "Finding the base stations", 132, 186));
  CHECK(FindTextAt(rc, "Look at each base station. 41 spots/s from the cameras.", 132, 216));
  CHECK(FindRect(rc, DrawOp::StrokeRect, Rect{992.5f, 170.5f, 112, 43}, 6)->color == Rgb(0x3A3A3A));
  // Pause is disabled: fill #262626, stroke #2C2C2C, text #7A7A7A.
  CHECK(FindRect(rc, DrawOp::FillRect, Rect{1116.5f, 170.5f, 107, 43}, 6)->color == Rgb(0x262626));
  CHECK(FindRect(rc, DrawOp::StrokeRect, Rect{1116.5f, 170.5f, 107, 43}, 6)->color == Rgb(0x2C2C2C));
  CHECK(FindTextAt(rc, "Pause", 1170, 199)->color == Rgb(0x7A7A7A));

  CHECK(HasCard(rc, 256));
  CHECK(HasCard(rc, 334));
  CHECK(HasCard(rc, 412, 168));
  CHECK(HasCard(rc, 586));
  CHECK(HasCard(rc, 664));
  CHECK(FindTextAt(rc, "2 listed", 1164, 455));
  const DrawOp *ns = FindTextAt(rc, "Not seen yet", 640, 515);
  REQUIRE(ns);
  CHECK(ns->color == kTertiary);
  CHECK(FindTextAt(rc, "Not seen yet", 640, 563));
  CHECK(rc.FindText("0 sightings") == nullptr);
  CHECK(FindTextAt(rc, "Searching for 42 s", 1200, 629));
}

TEST_CASE("settings: rectangles and baselines of the mock") {
  PageModel m = Fixture("status_aligned.json");
  PageApp app;
  app.ui.tab = lhsync::pages::kTabSettings;
  RecordingCanvas rc = Rec();
  Render(rc, app, m);
  CheckHeader(rc, 2);
  CheckTabBar(rc, 277);

  const char *labels[] = {"LHSync", "Level with tracker accelerometers", "Hide devices until aligned",
                          "Record every session", "Open this window when SteamVR starts", "Check for new versions"};
  for (int i = 0; i < 6; i++) {
    float top = 156 + 78.0f * (float)i;
    CHECK(HasCard(rc, top));
    CHECK_MESSAGE(FindTextAt(rc, labels[i], 80, top + 43), labels[i]);
    bool on = i != 3;
    const DrawOp *label = FindTextAt(rc, on ? "On" : "Off", 1132, top + 43);
    REQUIRE(label);
    CHECK(label->align == Align::Right);
    CHECK(label->color == kWhite);
    if (on) {
      const DrawOp *track = FindRect(rc, DrawOp::FillRect, Rect{1146, top + 22, 54, 28}, 14);
      REQUIRE(track);
      CHECK(track->color == Rgb(0x60CDFF));
      const DrawOp *knob = FindCircle(rc, DrawOp::FillCircle, 1186, top + 36, 8.5f);
      REQUIRE(knob);
      CHECK(knob->color == Rgb(0x000000));
    } else {
      const DrawOp *track = FindRect(rc, DrawOp::StrokeRect, Rect{1146.75f, top + 22.75f, 52.5f, 26.5f}, 13.25f);
      REQUIRE(track);
      CHECK(track->width == 1.5f);
      CHECK(track->color == Rgb(0x9E9E9E));
      const DrawOp *knob = FindCircle(rc, DrawOp::FillCircle, 1160, top + 36, 7.5f);
      REQUIRE(knob);
      CHECK(knob->color == Rgb(0xCFCFCF));
    }
  }
  CHECK(HasCard(rc, 624));
  CHECK(FindTextAt(rc, "Headset", 80, 667));
  CHECK(FindTextAt(rc, "Automatic", 1164, 667));
  bool chevron = false;
  for (auto &op : rc.ops())
    if (op.kind == DrawOp::StrokePath && Near(op.path.segs[0].x, 1185) && Near(op.path.segs[0].y, 657)) chevron = true;
  CHECK(chevron);
  CHECK(HasCard(rc, 702));
  CHECK(FindTextAt(rc, "Room", 80, 745));
  // Reset room: mock 1070..1200, width 130.
  CheckButtonRight(rc, "Reset room", 1200, 716, 130);
}

TEST_CASE("modules: with several headsets the choice names how adb reaches each") {
  PageModel m;
  for (auto &s : lhsync::pages::PreviewSamples("2.0.0"))
    if (s.name == "modules_not_installed") m = s.model;
  REQUIRE(m.setup.devices.size() == 1);
  lhsync::pages::AdbDevice second = m.setup.devices[0];
  second.serial = "192.168.1.50:5555";
  m.setup.devices.push_back(second);
  PageApp app;
  app.ui.tab = lhsync::pages::kTabModules;
  app.ui.devices_open = true;
  RecordingCanvas rc = Rec();
  Render(rc, app, m);
  CHECK(rc.FindText("Quest Pro over USB") != nullptr);
  CHECK(rc.FindText("Quest Pro over the network") != nullptr);
}

TEST_CASE("modules: rectangles and baselines") {
  PageModel m;
  for (auto &s : lhsync::pages::PreviewSamples("2.0.0"))
    if (s.name == "modules_not_installed") m = s.model;
  PageApp app;
  app.ui.tab = lhsync::pages::kTabModules;
  RecordingCanvas rc = Rec();
  Render(rc, app, m);
  CheckHeader(rc, 3);

  // One row per module with an install method the app runs, LHSync's own by title: PICO Space Pro at 156,
  // Quest at 234, Steam Frame (ssh_script) at 312.
  CHECK(HasCard(rc, 156));
  CHECK(FindTextAt(rc, "PICO Space Pro", 132, 199));
  CHECK(FindRect(rc, DrawOp::StrokeRect, Rect{83, 184, 26, 15}, 4.5f));

  CHECK(HasCard(rc, 234));
  CHECK(FindTextAt(rc, "Quest Pro, Quest 3, Quest 3S, Quest 2", 132, 277));
  CHECK(FindRect(rc, DrawOp::StrokeRect, Rect{83, 262, 26, 15}, 4.5f));
  const DrawOp *install = FindRect(rc, DrawOp::FillRect, Rect{1100, 248, 100, 44}, 6);
  REQUIRE(install);
  CHECK(install->color == Rgb(0x60CDFF));
  const DrawOp *it = FindTextAt(rc, "Install", 1150, 277);
  REQUIRE(it);
  CHECK(it->color == Rgb(0x000000));
  CHECK(FindTextAt(rc, "Quest Pro, not installed", 1084, 277));
  for (const char *gone : {"USB debugging", "Root access", "Headset part", "Network", "Find on GitHub"})
    CHECK_MESSAGE(rc.FindText(gone) == nullptr, gone);

  CHECK(HasCard(rc, 312));
  CHECK(FindTextAt(rc, "Steam Frame", 132, 355));
  CHECK(FindRect(rc, DrawOp::StrokeRect, Rect{83, 340, 26, 15}, 4.5f));
  // Install over SSH: width 178; the text box (width 321) sits 11 left of it.
  CheckButtonRight(rc, "Install over SSH", 1200, 326, 178);
  float bw = std::round(Measure("Install over SSH", Type::Body) + 32);
  float tx = 1200 - bw - 11 - 321;
  const DrawOp *box = FindRect(rc, DrawOp::StrokeRect, Rect{tx + 0.5f, 326.5f, 320, 43}, 6);
  REQUIRE(box);
  CHECK(box->color == Rgb(0x454545));
  CHECK(FindRect(rc, DrawOp::FillRect, Rect{tx + 0.5f, 326.5f, 320, 43}, 6)->color == Rgb(0x373737));
  bool line = false;
  for (auto &op : rc.ops())
    if (op.kind == DrawOp::Line && Near(op.y, 369.5f) && Near(op.x, tx + 5) && Near(op.x1, tx + 321 - 5) &&
        op.color == kTertiary)
      line = true;
  CHECK(line);
  const DrawOp *ph = FindTextAt(rc, "user@address", tx + 16, 355);
  REQUIRE(ph);
  CHECK(ph->color == kTertiary);

  // Block gap of 30: the row of the modules folder at 414, its title without an icon column.
  CHECK(HasCard(rc, 414));
  CHECK(FindTextAt(rc, "Modules folder", 80, 457));
  const DrawOp *open = FindTextAt(rc, "Open", 0, 457);
  CHECK(open == nullptr);  // the button text is centred in the button, right of the title
  CHECK(rc.FindText("Open") != nullptr);
}

TEST_CASE("modules: an added module with a note, a folder that is no module, states of the row") {
  PageModel m;
  for (auto &s : lhsync::pages::PreviewSamples("2.0.0"))
    if (s.name == "modules_added_module") m = s.model;
  PageApp app;
  app.ui.tab = lhsync::pages::kTabModules;
  RecordingCanvas rc = Rec();
  Render(rc, app, m);
  // LHSync's three rows, then the added module at 390 with its note line, then the folder that is no module.
  CHECK(FindTextAt(rc, "Example One", 132, 390 + 31));
  CHECK(rc.FindText("Needs root. Tested on firmware 5.13.") != nullptr);
  CHECK(rc.FindText("Example One, 0.3.0 installed") != nullptr);
  CHECK(rc.FindText("Update") != nullptr);
  CHECK(FindTextAt(rc, "draft", 132, 468 + 43));
  CHECK(FindTextAt(rc, "headset.json has no version", 1200, 468 + 43));
  const DrawOp *disc = FindCircle(rc, DrawOp::FillCircle, 96, 468 + 36, 12);
  REQUIRE(disc);
  CHECK(disc->color == Rgb(0xFCE100));
  // The headset of the added module is connected: LHSync's built-in adb rows show their hint.
  CHECK(FindTextAt(rc, "Connect the headset over USB or network adb", 1200, 199));
  CHECK(FindTextAt(rc, "Connect the headset over USB or network adb", 1200, 277));
  CHECK(HasCard(rc, 468 + 72 + 30));

  struct Case {
    const char *sample, *text, *button;
  };
  const Case cases[] = {
      {"modules_no_headset", "Connect the headset over USB or network adb", nullptr},
      {"modules_usb_debugging_refused", "Allow USB debugging in the headset", nullptr},
      {"modules_root_refused", "Allow root access for Shell in Magisk", nullptr},
      {"modules_installing", "Installing", nullptr},
      {"modules_installed", "Quest Pro, 2.0.0 installed", "Reinstall"},
      {"modules_update", "Quest Pro, 1.28 installed", "Update"},
      {"modules_failed", "! Installation failed: the module zip is not readable", "Install"},
      {"modules_silent", "2.0.0 installed. It does not answer on the network.", "Reinstall"},
      {"modules_unknown_device", "No module for this headset", nullptr},
      {"modules_self_update", "1.28 running", "Update"},
  };
  for (const Case &k : cases) {
    PageModel pm;
    bool found = false;
    for (auto &s : lhsync::pages::PreviewSamples("2.0.0"))
      if (s.name == k.sample) pm = s.model, found = true;
    REQUIRE_MESSAGE(found, k.sample);
    PageApp a;
    a.ui.tab = lhsync::pages::kTabModules;
    RecordingCanvas r2 = Rec();
    Render(r2, a, pm);
    CHECK_MESSAGE(r2.FindText(k.text) != nullptr, k.sample);
    for (const char *b : {"Install", "Update", "Reinstall"})
      CHECK_MESSAGE((r2.FindText(b) != nullptr) == (k.button && std::string(k.button) == b), k.sample << " " << b);
  }

  // The part's update line: the description of its row, cut 16 before the version.
  PageModel pm;
  for (auto &s : lhsync::pages::PreviewSamples("2.0.0"))
    if (s.name == "modules_self_update") pm = s.model;
  PageApp a;
  a.ui.tab = lhsync::pages::kTabModules;
  RecordingCanvas r3 = Rec();
  Render(r3, a, pm);
  const DrawOp *v = r3.FindText("1.28 running");
  const DrawOp *d = r3.FindText(pm.status.part_update);
  REQUIRE(v);
  REQUIRE(d);
  CHECK(d->type == Type::Caption);
  CHECK(d->x + r3.MeasureText(d->text, d->type) > v->x);  // the sample's line is longer than the row
  REQUIRE(d > &r3.ops().front());
  const DrawOp &clip = *(d - 1);
  CHECK(clip.kind == DrawOp::PushClip);
  CHECK(clip.rect.Right() == doctest::Approx(v->x - r3.MeasureText(v->text, v->type) - 16));
  CHECK((d + 1)->kind == DrawOp::PopClip);
}

TEST_CASE("modules: the rows for this computer say what the setting waits for and why a command failed") {
  PageModel m;
  m.app_version = "2.0.0";
  m.linux_rows = true;
  PageApp app;
  app.ui.tab = lhsync::pages::kTabModules;
  RecordingCanvas rc = Rec();
  Render(rc, app, m);
  CHECK(rc.FindText("Run with WiVRn and Monado") != nullptr);
  CHECK(rc.FindText("Log out and in to finish.") == nullptr);
  m.setup.monado_enabled = m.setup.monado_pending = true;
  Render(rc, app, m);
  CHECK(rc.FindText("Log out and in to finish.") != nullptr);
  m.setup.monado_pending = false;
  m.setup.pc_update = "2.1.0";
  Render(rc, app, m);
  CHECK(rc.FindText("Switch off and on to update to 2.1.0.") != nullptr);
  m.setup.pc_driver_installed = true;
  Render(rc, app, m);
  CHECK(rc.FindText("Switch off and on to update to 2.1.0.") == nullptr);
  CHECK(rc.FindText("2.1.0 is ready to install.") != nullptr);
  CHECK(rc.FindText("Update") != nullptr);
  CHECK(rc.FindText("Uninstall") != nullptr);
  CHECK(TextsOnEachOther(rc) == "");
  m.setup.pc_error = "vrpathreg not found: openvrpaths.vrpath names no runtime";
  Render(rc, app, m);
  CHECK(rc.FindText("vrpathreg not found: openvrpaths.vrpath names no runtime") != nullptr);
}

TEST_CASE("modules: a long reason is readable: on its own line, its end shown, clear of the title and the controls") {
  const std::string reason = "remote couldn't create file: No space left on device";
  const std::string push = "adb: error: failed to copy 'C:\\Users\\someone\\AppData\\Local\\Programs\\LHSync\\headset-parts\\"
                           "LHSync-quest.zip' to '/data/local/tmp/lhsync-module.zip': " + reason;
  PageModel failed, ssh;
  for (auto &s : lhsync::pages::PreviewSamples("2.0.0")) {
    if (s.name == "modules_failed") failed = s.model;
    if (s.name == "modules_no_headset") ssh = s.model;
  }
  failed.setup.install_output = push;
  ssh.setup.ssh_id = "frame";
  ssh.setup.ssh_state = lhsync::pages::StepState::Failed;
  ssh.setup.ssh_text = "ssh: connect to host 192.168.1.20 port 22: Connection refused, and more words than the row has room for";
  for (PageModel *m : {&failed, &ssh}) {
    PageApp app;
    app.ui.tab = lhsync::pages::kTabModules;
    RecordingCanvas rc = Rec();
    Render(rc, app, *m);
    CHECK(TextsOnEachOther(rc) == "");
    for (auto &op : rc.ops())
      if (op.kind == DrawOp::Text && op.align == Align::Right)
        CHECK_MESSAGE(op.x - rc.MeasureText(op.text, op.type) >= 56, op.text);
    if (m == &failed) {
      const DrawOp *r = rc.FindText(reason);
      REQUIRE(r);
      CHECK(r->type == Type::Caption);
    }
  }
}

TEST_CASE("status: the report row says where the last report went") {
  PageModel m = Fixture("status_aligned.json");
  PageApp app;
  RecordingCanvas rc = Rec();
  Render(rc, app, m);
  CHECK(rc.FindText("The last 10 minutes, the log and the settings, as a zip file") != nullptr);
  REQUIRE(m.ApplyMessage(R"({"type":"event","t":1,"code":"report.saved","text":"report.saved","fields":{"path":
      "%LOCALAPPDATA%\\LHSync\\reports\\LHSync-report-20261221-184700.zip","entries":"6"}})"));
  Render(rc, app, m);
  CHECK(rc.FindText("Saved LHSync-report-20261221-184700.zip. It is in reports in the data folder.") != nullptr);
  REQUIRE(m.ApplyMessage(R"({"type":"event","t":2,"code":"report.failed","text":"report.failed","fields":{"path":
      "$XDG_DATA_HOME/LHSync/reports/LHSync-report-20261221-184701.zip"}})"));
  Render(rc, app, m);
  CHECK(rc.FindText("The report file cannot be written") != nullptr);
}

TEST_CASE("every preview sample renders without a missing string") {
  RecordingCanvas rc = Rec();
  std::vector<std::string> names;
  for (auto &s : lhsync::pages::PreviewSamples("2.0.0")) {
    PageApp app;
    app.ui = s.ui;
    Render(rc, app, s.model);
    CHECK_MESSAGE(NoCodesShown(rc), s.name);
    CHECK_MESSAGE(TextsOnEachOther(rc) == "", s.name);
    CHECK_MESSAGE(rc.ops().size() > 20, s.name);
    CHECK(std::find(names.begin(), names.end(), s.name) == names.end());
    names.push_back(s.name);
  }
  // 15 states x 3 tabs, 8 message bars and one with several, dialog, headset open, monado, events, stations closed, 3
  // states of the controller relay row, the 2 reasons without a service and the one under Monado, the report row after
  // a save, 17 states of the Modules tab.
  CHECK(names.size() == 45 + 9 + 5 + 3 + 3 + 1 + 17);
}

namespace {

bool HasText(const RecordingCanvas &rc, const std::string &s) {
  for (auto &op : rc.ops())
    if (op.kind == DrawOp::Text && op.text == s) return true;
  return false;
}

void SetRelay(PageModel &m, bool on, const char *part) {
  lhsync::JVal v;
  v.t = lhsync::JVal::Bool;
  v.b = on;
  auto &o = m.status.settings.o;
  o.erase(std::remove_if(o.begin(), o.end(), [](const auto &kv) { return kv.first == "controller_relay"; }), o.end());
  o.push_back({"controller_relay", v});
  m.status.relay_part = part;
}

}  // namespace

TEST_CASE("settings: the controller relay row shows with a part that takes controllers, and while the setting is on") {
  const std::string title = "Use lighthouse controllers in the headset's dashboard";
  const std::string no_key = "The headset part has no relay key. Use Install over SSH on the Modules tab.";
  const std::string refused =
      "The headset part holds another PC's relay key. Use Install over SSH on the Modules tab.";
  const std::string none = "The connected headset part takes no controllers.";
  PageModel m = Fixture("status_aligned.json");
  PageApp app;
  app.ui.tab = lhsync::pages::kTabSettings;
  RecordingCanvas rc = Rec();

  // A status without the relay object, and a part without the relay: no row.
  Render(rc, app, m);
  CHECK_FALSE(HasText(rc, title));
  CHECK(FindTextAt(rc, "Headset", 80, 667));
  SetRelay(m, false, "none");
  Render(rc, app, m);
  CHECK_FALSE(HasText(rc, title));
  CHECK(FindTextAt(rc, "Headset", 80, 667));

  // A part that takes controllers: the row after the toggles, off; Headset and Room one row lower.
  for (const char *part : {"no_key", "offered", "refused", "ready"}) {
    SetRelay(m, false, part);
    Render(rc, app, m);
    INFO(part);
    CHECK(HasCard(rc, 624));
    CHECK(FindTextAt(rc, title, 80, 667));
    CHECK(FindTextAt(rc, "Off", 1132, 667));
    CHECK(FindTextAt(rc, "Headset", 80, 745));
    CHECK(HasCard(rc, 780));
    CHECK_FALSE(HasText(rc, no_key));
    CHECK_FALSE(HasText(rc, refused));
  }

  // On: a line under the title while the part takes no lines of this PC.
  SetRelay(m, true, "ready");
  Render(rc, app, m);
  CHECK(HasText(rc, title));
  CHECK(FindTextAt(rc, "On", 1132, 667));
  for (const std::string &line : {no_key, refused, none}) CHECK_FALSE(HasText(rc, line));
  SetRelay(m, true, "offered");
  Render(rc, app, m);
  for (const std::string &line : {no_key, refused, none}) CHECK_FALSE(HasText(rc, line));
  SetRelay(m, true, "no_key");
  Render(rc, app, m);
  CHECK(HasText(rc, title));
  CHECK(HasText(rc, no_key));
  SetRelay(m, true, "refused");
  Render(rc, app, m);
  CHECK(HasText(rc, refused));
  SetRelay(m, true, "none");  // the row stays while the setting is on
  Render(rc, app, m);
  CHECK(HasText(rc, title));
  CHECK(HasText(rc, none));
  m.status.relay_error = "no IVRDriverInput_005 or IVRDriverInput_004 interface";
  SetRelay(m, true, "ready");
  Render(rc, app, m);
  CHECK(HasText(rc, m.status.relay_error));
  CHECK(NoCodesShown(rc));

  // Under the Monado host: no row.
  m.host = "monado";
  Render(rc, app, m);
  CHECK_FALSE(HasText(rc, title));
}
