// Modules tab: rows for this computer (Linux), one row per headset module, the folders of the modules folder that are
// no module, and the row of the modules folder.
#include "app/pages/page_util.h"

namespace lhsync {
namespace pages {

using namespace ui;
using namespace ui::theme;

namespace {

// What a module row shows on its right side.
struct RowState {
  StepState icon = StepState::NotYet;  // NotYet: the headset icon; Running: progress; Failed: caution
  std::string text;
  std::string button, action;
  bool accent = true;
  bool enabled = true;
};

// true when adb reaches the device over TCP: its serial is "<address>:<port>" or an mDNS service name.
bool OverNetwork(const AdbDevice &d) {
  return d.serial.find(':') != std::string::npos || d.serial.find("._tcp") != std::string::npos;
}

// "{model} over USB" or "{model} over the network"; without a model "Headset over ...".
std::string DeviceName(const AdbDevice &d) {
  bool net = OverNetwork(d);
  if (d.model.empty()) return Str(net ? "modules.device.found_network" : "modules.device.found");
  return StrFill(net ? "modules.device.network" : "modules.device.usb", {{"model", d.model}});
}

const AdbDevice *ChosenDevice(const SetupModel &s) {
  for (auto &d : s.devices)
    if (d.serial == s.chosen_serial) return &d;
  return s.devices.empty() ? nullptr : &s.devices.front();
}

// The module of the modules list that serves the device; nullptr when none does.
const Module *ModuleOfDevice(const SetupModel &s, const AdbDevice &d) {
  if (d.codename.empty()) return nullptr;
  for (const Module &m : s.modules) {
    if (m.method != "adb_root_module" && m.method != "adb_apk") continue;
    for (const ModuleModel &mm : m.models)
      for (const std::string &c : mm.codenames)
        if (!c.empty() && StartsWith(d.codename, c)) return &m;
  }
  return nullptr;
}

// Card row of a module: icon, title, the note line when the module has one, the state text and its button.
void ModuleRow(PageContext &c, float y, const Module &m, const RowState &st) {
  const float right = kContentRight - kRowRightPad;
  Rect box = RowBox(c, y);
  CardRow &r = c.scene.Add<CardRow>(Scene::Content, box, m.Title());
  r.description = m.note;
  if (st.icon == StepState::Running || st.icon == StepState::Failed) {
    r.reserve_icon = true;
    c.scene.Add<StateIcon>(Scene::Content, st.icon == StepState::Running ? StateIcon::Progress : StateIcon::Caution,
                           box.x + kIconCx, box.y + box.h / 2, false);
  } else {
    r.has_icon = true;
    r.icon = Icon::Headset;
  }
  r.value = st.text;
  r.value_right = right;
  if (!st.button.empty()) {
    Rect b = ButtonBoxInRow(right, box.y, ButtonWidth(c.measure, st.button));
    c.scene.Add<Button>(Scene::Content, b, st.button, st.accent ? Button::Accent : Button::OnCard, st.action,
                        st.enabled);
    r.value_right = b.x - kRowControlGap;
  }
}

// State of an adb_root_module module. dev: the connected headset the steps use; mine: it belongs to this module.
RowState AdbState(const SetupModel &s, const Module &m, const AdbDevice *dev, bool mine) {
  RowState st;
  if (!s.adb_found) {
    st.icon = StepState::Failed;
    st.text = Str("modules.adb_missing");
    return st;
  }
  if (s.adb_declined) {
    st.icon = StepState::Failed;
    st.text = StrFill("modules.adb_other_server",
                      {{"a", Fmt("%d", s.adb_server_version)}, {"b", Fmt("%d", s.adb_client_version)}});
    return st;
  }
  if (dev && !dev->authorized) {
    st.text = Str("modules.usb_debugging");
    return st;
  }
  if (!dev || !mine) {
    st.text = Str("modules.connect");
    return st;
  }
  if (s.root == StepState::Failed) {
    st.icon = StepState::Failed;
    st.text = Str("modules.root");
    return st;
  }
  if (s.root != StepState::Done) {
    st.text = DeviceName(*dev);
    return st;
  }
  auto with_button = [&]() {
    if (s.part_installed.empty()) {
      st.button = Str("button.install");
      st.action = "cmd:setup_install:install";
    } else if (s.part_installed == m.version) {
      st.button = Str("button.reinstall");
      st.action = "cmd:setup_install:reinstall";
      st.accent = false;
    } else {
      st.button = Str("button.update");
      st.action = "cmd:setup_install:update";
    }
  };
  if (s.install == StepState::Running) {
    st.icon = StepState::Running;
    st.text = Str("modules.installing");
    return st;
  }
  if (s.install == StepState::Failed) {
    st.icon = StepState::Failed;
    st.text = s.install_output;
    with_button();
    st.accent = true;
    return st;
  }
  if (s.network == SetupModel::Network::Checking) {
    st.icon = StepState::Running;
    st.text = Str("modules.starting");
    return st;
  }
  std::string installed = s.part_installed.empty()
                              ? StrFill("modules.not_installed", {{"model", dev->model}})
                              : StrFill("modules.installed", {{"model", dev->model}, {"v", s.part_installed}});
  if (s.network == SetupModel::Network::Silent || s.network == SetupModel::Network::Stopped) {
    st.icon = StepState::Failed;
    st.text = StrFill(s.network == SetupModel::Network::Silent
                          ? "modules.silent"
                          : "modules.stopped",
                      {{"v", s.part_installed}});
    with_button();
    return st;
  }
  st.text = installed;
  with_button();
  return st;
}

}  // namespace

float BuildModulesPage(PageContext &c) {
  const SetupModel &s = c.m.setup;
  const float right = kContentRight - kRowRightPad;
  float y = kContentTop;
  bool first_block = true;
  auto block_start = [&]() {
    if (!first_block) y += kBlockGap - kRowGap;
    first_block = false;
  };

  if (c.m.linux_rows) {
    block_start();
    Rect box = RowBox(c, y);
    CardRow &r = c.scene.Add<CardRow>(Scene::Content, box, Str("modules.pc_driver"));
    if (s.pc_driver_installed) {
      std::string t = Str("button.uninstall");
      Rect b = ButtonBoxInRow(right, box.y, ButtonWidth(c.measure, t));
      c.scene.Add<Button>(Scene::Content, b, t, Button::OnCard, "cmd:setup_pc_uninstall");
      if (!s.pc_update.empty()) {
        std::string u = Str("button.update");
        b = ButtonBoxInRow(b.x - kControlGap, box.y, ButtonWidth(c.measure, u));
        c.scene.Add<Button>(Scene::Content, b, u, Button::Accent, "cmd:setup_pc_install");
        r.description = StrFill("modules.pc_update", {{"v", s.pc_update}});
      }
      r.value = Str("value.installed");
      r.value_right = b.x - kRowControlGap;
    } else {
      std::string t = Str("button.install");
      c.scene.Add<Button>(Scene::Content, ButtonBoxInRow(right, box.y, ButtonWidth(c.measure, t)), t, Button::Accent,
                          "cmd:setup_pc_install");
    }
    y += kRowHeight + kRowGap;
    box = RowBox(c, y);
    CardRow &monado = c.scene.Add<CardRow>(Scene::Content, box, Str("modules.pc_monado"));
    if (s.monado_pending) monado.description = Str("modules.pc_monado.pending");
    else if (s.monado_enabled && !s.pc_driver_installed && !s.pc_update.empty())
      monado.description = StrFill("modules.pc_monado.update", {{"v", s.pc_update}});
    c.scene.Add<ToggleSwitch>(Scene::Content, c.measure, right, box.y + box.h / 2, s.monado_enabled, Str("toggle.on"),
                              Str("toggle.off"), s.monado_enabled ? "cmd:setup_monado:0" : "cmd:setup_monado:1");
    y += kRowHeight + kRowGap;
    if (!s.pc_error.empty()) {
      box = RowBox(c, y);
      CardRow &e = c.scene.Add<CardRow>(Scene::Content, box, s.pc_error);
      e.reserve_icon = true;
      c.scene.Add<StateIcon>(Scene::Content, StateIcon::Caution, box.x + kIconCx, box.y + box.h / 2, false);
      y += kRowHeight + kRowGap;
    }
  }

  // The modules.
  const AdbDevice *dev = ChosenDevice(s);
  const Module *dev_module = dev ? ModuleOfDevice(s, *dev) : nullptr;
  const StatusModel &st = c.m.status;
  bool any = st.part_updatable;
  for (const Module &m : s.modules) any = any || m.Installable();
  if (any || !s.faults.empty() || s.devices.size() > 1) block_start();

  if (s.devices.size() > 1) {  // several headsets connected: the one the rows are about
    Expander &e = c.scene.Add<Expander>(Scene::Content, RowBox(c, y), Str("modules.device"), (int)s.devices.size(),
                                        c.ui.devices_open);
    e.action = "expand:devices";
    e.value = dev ? DeviceName(*dev) : std::string();
    if (e.open)
      for (size_t i = 0; i < s.devices.size(); i++) {
        const AdbDevice &d = s.devices[i];
        c.scene.Add<RadioRow>(Scene::Content, Rect{e.box.x, e.RowTop((int)i), e.box.w, kExpanderRowHeight},
                              DeviceName(d), "", &d == dev, "cmd:setup_choose_device:" + d.serial);
      }
    y += e.TotalHeight() + kRowGap;
  }

  // LHSync's own modules first, then the added ones; each group by title.
  std::vector<const Module *> order;
  for (const Module &m : s.modules) order.push_back(&m);
  std::stable_sort(order.begin(), order.end(), [](const Module *a, const Module *b) {
    if (a->builtin != b->builtin) return a->builtin;
    return a->Title() < b->Title();
  });
  for (const Module *mp : order) {
    const Module &m = *mp;
    if (m.method == "adb_root_module" || m.method == "adb_apk") {
      ModuleRow(c, y, m, AdbState(s, m, dev, &m == dev_module));
    } else if (m.method == "ssh_script") {
      Rect box = RowBox(c, y);
      CardRow &r = c.scene.Add<CardRow>(Scene::Content, box, m.Title());
      r.description = m.note;
      r.has_icon = true;
      r.icon = Icon::Headset;
      std::string id = "ssh." + m.id;
      auto it = c.ui.text.find(id);
      std::string text = it == c.ui.text.end() ? std::string() : it->second;
      std::string t = Str("button.install_ssh");
      Rect b = ButtonBoxInRow(right, box.y, ButtonWidth(c.measure, t));
      Rect tb{b.x - kControlGap - kTextBoxWidth, b.y, kTextBoxWidth, kButtonHeight};
      TextBox &box_w = c.scene.Add<TextBox>(Scene::Content, tb, id, text, Str("modules.ssh.placeholder"),
                                            c.ui.focus == id ? c.ui.caret : text.size(), "focus:" + id);
      box_w.has_focus = c.ui.focus == id;
      c.scene.Add<Button>(Scene::Content, b, t, Button::OnCard, "cmd:setup_ssh_install:" + m.id);
      if (s.ssh_id == m.id) {
        r.value = s.ssh_state == StepState::Running ? std::string(Str("modules.ssh.checking")) : s.ssh_text;
        r.value_right = tb.x - kRowControlGap;
      }
    } else {
      continue;
    }
    y += kRowHeight + kRowGap;
  }

  // The headset part of the link, when it updates itself: its last update line, its version, and Update.
  if (st.part_updatable) {
    Rect box = RowBox(c, y);
    CardRow &r = c.scene.Add<CardRow>(Scene::Content, box,
                                      StrFill("modules.part.title", {{"model", OrNone(st.headset_model)}}));
    r.has_icon = true;
    r.icon = Icon::Headset;
    bool old = std::find(st.warnings.begin(), st.warnings.end(), std::string("part_old")) != st.warnings.end();
    std::string t = Str("button.update");
    Rect b = ButtonBoxInRow(right, box.y, ButtonWidth(c.measure, t));
    c.scene.Add<Button>(Scene::Content, b, t, old ? Button::Accent : Button::OnCard, "cmd:update_headset");
    r.value = StrFill("modules.part.running", {{"v", OrNone(st.part_version)}});
    r.value_right = b.x - kRowControlGap;
    r.description = st.part_update;
    r.description_right = r.value_right - c.measure.MeasureText(r.value, Type::Body) - kRowControlGap;
    y += kRowHeight + kRowGap;
  }

  // A connected headset no module serves.
  if (s.adb_found && !s.adb_declined && dev && dev->authorized && !dev->codename.empty() && !dev_module) {
    Rect box = RowBox(c, y);
    CardRow &r = c.scene.Add<CardRow>(Scene::Content, box, dev->codename);
    r.reserve_icon = true;
    c.scene.Add<StateIcon>(Scene::Content, StateIcon::Caution, box.x + kIconCx, box.y + box.h / 2, false);
    r.value = Str("modules.no_module");
    r.value_right = right;
    y += kRowHeight + kRowGap;
  }

  // Folders of the modules folder that are no module.
  for (const ModuleFault &f : s.faults) {
    Rect box = RowBox(c, y);
    CardRow &r = c.scene.Add<CardRow>(Scene::Content, box, f.folder);
    r.reserve_icon = true;
    c.scene.Add<StateIcon>(Scene::Content, StateIcon::Caution, box.x + kIconCx, box.y + box.h / 2, false);
    r.value = f.reason;
    r.value_right = right;
    y += kRowHeight + kRowGap;
  }

  // The modules folder.
  block_start();
  {
    Rect box = RowBox(c, y);
    c.scene.Add<CardRow>(Scene::Content, box, Str("modules.folder"));
    std::string t = Str("button.open_modules_folder");
    c.scene.Add<Button>(Scene::Content, ButtonBoxInRow(right, box.y, ButtonWidth(c.measure, t)), t, Button::OnCard,
                        "cmd:open_modules_folder");
    y += kRowHeight + kRowGap;
  }
  return y - kRowGap;
}

}  // namespace pages
}  // namespace lhsync
