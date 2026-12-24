#include "app/setup/setup_runner.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <system_error>
#include <utility>

#include "app/pages/strings.h"
#include "app/setup/apk_module.h"
#include "app/setup/probe.h"
#include "app/setup/ssh.h"
#include "core/util/strings.h"

namespace lhsync {
namespace setup {

using pages::Command;
using pages::SetupModel;
using pages::StepState;

namespace {

bool FileIn(const std::string &dir, const std::string &name, std::string *full) {
  if (dir.empty() || name.empty()) return false;
  std::error_code ec;
  std::filesystem::path p = std::filesystem::u8path(dir) / std::filesystem::u8path(name);
  if (full) *full = p.u8string();
  return std::filesystem::is_regular_file(p, ec);
}

}  // namespace

SetupRunner::SetupRunner(Options options) : opt_(std::move(options)) {
  model_.adb_found = !opt_.adb_exe.empty();
  for (Module &m : opt_.builtin) m.builtin = true;
  LoadModules();
}

SetupRunner::~SetupRunner() { Stop(); }

void SetupRunner::Start() {
  if (thread_.joinable()) return;
  {
    std::lock_guard<std::mutex> lock(mu_);
    stop_ = false;
  }
  thread_ = std::thread([this] { Run(); });
}

void SetupRunner::Stop() {
  {
    std::lock_guard<std::mutex> lock(mu_);
    stop_ = true;
  }
  cv_.notify_all();
  if (thread_.joinable()) thread_.join();
  bool kill = false;
  {
    std::lock_guard<std::mutex> lock(mu_);
    kill = started_server_;
    started_server_ = false;
  }
  if (kill && !opt_.adb_exe.empty()) {
    Adb adb({opt_.adb_exe, opt_.adb_server_port, 10, opt_.run});
    adb.Run({"kill-server"}, 10);
  }
}

void SetupRunner::SetActive(bool shown) {
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (shown == active_) return;
    active_ = shown;
    if (shown && model_.adb_declined) {
      model_.adb_declined = false;
      server_checked_ = false;
      Changed();
    }
    woken_ = true;
  }
  cv_.notify_all();
}

void SetupRunner::OnCommand(const Command &c) {
  {
    std::lock_guard<std::mutex> lock(mu_);
    switch (c.kind) {
      case Command::SetupChooseDevice:
        model_.chosen_serial = c.id;
        Changed();
        break;
      case Command::SetupAdbRestart:
        answer_ = c.on ? 1 : 0;
        model_.adb_question = false;
        Changed();
        break;
      case Command::SetupInstall:
      case Command::SetupSshInstall:
        commands_.push_back(c);
        break;
#ifdef __linux__
      case Command::SetupPcInstall:
      case Command::SetupPcUninstall:
      case Command::SetupMonado:
        if (!opt_.pc_rows) return;
        commands_.push_back(c);
        break;
#endif
      default:
        return;
    }
    woken_ = true;
  }
  cv_.notify_all();
}

bool SetupRunner::Poll(SetupModel &m) {
  std::lock_guard<std::mutex> lock(mu_);
  if (polled_rev_ == rev_) return false;
  polled_rev_ = rev_;
  m = model_;
  return true;
}

SetupModel SetupRunner::Snapshot() const {
  std::lock_guard<std::mutex> lock(mu_);
  return model_;
}

uint64_t SetupRunner::rounds() const {
  std::lock_guard<std::mutex> lock(mu_);
  return rounds_;
}

bool SetupRunner::started_server() const {
  std::lock_guard<std::mutex> lock(mu_);
  return started_server_;
}

bool SetupRunner::pc_rows_shown() const {
  std::lock_guard<std::mutex> lock(mu_);
  return pc_shown_;
}

std::string SetupRunner::pc_error() const {
  std::lock_guard<std::mutex> lock(mu_);
  return pc_error_;
}

void SetupRunner::PcRound(const Command *cmd) {
#ifdef __linux__
  if (!opt_.pc_rows) return;
  PcInstall pc(opt_.pc);
  bool ran = false, ok = true;
  std::string error;
  if (cmd && cmd->kind == Command::SetupPcInstall) {
    ran = true;
    ok = pc.InstallDriver(&error);
  } else if (cmd && cmd->kind == Command::SetupPcUninstall) {
    ran = true;
    ok = pc.UninstallDriver(&error);
  } else if (cmd && cmd->kind == Command::SetupMonado) {
    ran = true;
    ok = pc.SetMonado(cmd->on, &error);
  }
  if (ran && !ok)
    std::fprintf(stderr, "setup.pc_failed command=%s error=%s\n", pages::ActionOf(*cmd).c_str(), error.c_str());
  PcFacts f = pc.Read();
  std::lock_guard<std::mutex> lock(mu_);
  if (ran) pc_error_ = ok ? std::string() : error;
  bool shown = f.steamvr || f.monado_runtime || f.monado_enabled;
  if (shown != pc_shown_ || f.driver_installed != model_.pc_driver_installed ||
      f.monado_enabled != model_.monado_enabled || f.monado_pending != model_.monado_pending ||
      f.update != model_.pc_update || pc_error_ != model_.pc_error) {
    pc_shown_ = shown;
    model_.pc_driver_installed = f.driver_installed;
    model_.monado_enabled = f.monado_enabled;
    model_.monado_pending = f.monado_pending;
    model_.pc_update = f.update;
    model_.pc_error = pc_error_;
    Changed();
  }
#else
  (void)cmd;
#endif
}

void SetupRunner::Changed() { rev_++; }

void SetupRunner::LoadModules() {
  std::vector<Module> all = opt_.builtin;
  std::vector<ModuleFault> faults;
  LoadModuleFolder(opt_.modules_dir, all, faults);
  auto same = [&]() {
    if (all.size() != modules_.size()) return false;
    for (size_t i = 0; i < all.size(); i++) {
      const Module &a = all[i], &b = modules_[i];
      if (a.id != b.id || a.version != b.version || a.dir != b.dir || a.method != b.method || a.file != b.file ||
          a.Title() != b.Title() || a.note != b.note || a.module_id != b.module_id || a.package != b.package ||
          a.service != b.service || a.script != b.script || a.relay_key != b.relay_key)
        return false;
    }
    return true;
  };
  bool modules_same = same();
  std::lock_guard<std::mutex> lock(mu_);
  bool faults_same = faults.size() == model_.faults.size();
  for (size_t i = 0; faults_same && i < faults.size(); i++)
    faults_same = faults[i].folder == model_.faults[i].folder && faults[i].reason == model_.faults[i].reason;
  if (modules_same && faults_same && model_.modules.size() == all.size()) return;
  modules_ = all;
  codenames_.clear();
  model_.modules = std::move(all);
  model_.faults = std::move(faults);
  Changed();
}

bool SetupRunner::WaitFor(double seconds) {
  std::unique_lock<std::mutex> lock(mu_);
  cv_.wait_for(lock, std::chrono::duration<double>(seconds), [this] { return stop_; });
  return !stop_;
}

std::vector<uint32_t> SetupRunner::Targets() const {
  return opt_.probe_targets ? opt_.probe_targets() : BroadcastTargets();
}

const Module *SetupRunner::ModuleFor(const std::string &codename, std::string *model) const {
  for (const Module &m : modules_) {
    if (m.method != "adb_root_module" && m.method != "adb_apk") continue;
    for (const ModuleModel &mm : m.models)
      for (const std::string &c : mm.codenames)
        if (!c.empty() && StartsWith(codename, c)) {
          if (model) *model = mm.name;
          return &m;
        }
  }
  return nullptr;
}

void SetupRunner::Run() {
  Adb adb({opt_.adb_exe, opt_.adb_server_port, opt_.command_timeout_s, opt_.run});
  bool first = true;
  for (;;) {
    Command cmd;
    bool have_cmd = false;
    bool active = false;
    {
      std::unique_lock<std::mutex> lock(mu_);
      if (!first && commands_.empty())
        cv_.wait_for(lock, std::chrono::duration<double>(opt_.poll_s), [this] { return stop_ || woken_; });
      first = false;
      woken_ = false;
      if (stop_) return;
      active = active_;
      if (!commands_.empty()) {
        cmd = commands_.front();
        commands_.pop_front();
        have_cmd = true;
      }
    }

    if (active || have_cmd) LoadModules();
    bool pc_cmd = have_cmd && (cmd.kind == Command::SetupPcInstall || cmd.kind == Command::SetupPcUninstall ||
                               cmd.kind == Command::SetupMonado);
    PcRound(pc_cmd ? &cmd : nullptr);
    if (pc_cmd) {
      // Done in PcRound.
    } else if (have_cmd && cmd.kind == Command::SetupSshInstall) {
      SshInstall(cmd.id, cmd.arg, cmd.value);
    } else if ((active || have_cmd) && !opt_.adb_exe.empty()) {
      bool checked;
      {
        std::lock_guard<std::mutex> lock(mu_);
        checked = server_checked_;
      }
      if (!checked) CheckServer(adb);
      bool ready;
      {
        // A refusal holds every adb command until the tab is shown again.
        std::lock_guard<std::mutex> lock(mu_);
        ready = server_checked_ && !model_.adb_declined;
      }
      if (ready) {
        PollSteps(adb);
        if (have_cmd && cmd.kind == Command::SetupInstall) Install(adb);
      }
    }
    std::lock_guard<std::mutex> lock(mu_);
    rounds_++;
  }
}

void SetupRunner::CheckServer(const Adb &adb) {
  int answer;
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (model_.adb_declined) return;
    answer = answer_;
    answer_ = -1;
  }
  if (answer == 1) {
    adb.Run({"kill-server"}, 10);
    adb.Run({"start-server"}, opt_.command_timeout_s);
    std::lock_guard<std::mutex> lock(mu_);
    started_server_ = true;
    server_checked_ = true;
    model_.adb_question = false;
    Changed();
    return;
  }
  if (answer == 0) {
    std::lock_guard<std::mutex> lock(mu_);
    model_.adb_question = false;
    model_.adb_declined = true;
    Changed();
    return;
  }
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (model_.adb_question) return;  // waiting for the answer
  }
  int server = adb.QueryServerVersion(1.0);
  if (server == 0) {
    // The next adb command starts the server.
    std::lock_guard<std::mutex> lock(mu_);
    started_server_ = true;
    server_checked_ = true;
    return;
  }
  int client = adb.ClientVersion();
  std::lock_guard<std::mutex> lock(mu_);
  if (client == 0 || client == server) {
    server_checked_ = true;
    return;
  }
  model_.adb_server_version = server;
  model_.adb_client_version = client;
  model_.adb_question = true;
  Changed();
}

void SetupRunner::ConnectAnnounced(const Adb &adb) {
  platform::RunResult r = adb.Run({"mdns", "services"}, 5.0);
  if (!r.started || r.exit_code != 0) return;
  for (const AdbMdnsService &s : ParseMdnsServices(r.output))
    if (s.type == "_adb._tcp") adb.Run({"connect", s.address}, 5.0);
}

void SetupRunner::PollSteps(const Adb &adb) {
  // Devices.
  platform::RunResult r = adb.Run({"devices", "-l"});
  if (!r.started) {
    std::lock_guard<std::mutex> lock(mu_);
    if (model_.adb_found) {
      model_.adb_found = false;
      Changed();
    }
    return;
  }
  std::vector<pages::AdbDevice> devices;
  for (const AdbDeviceLine &l : ParseDevices(r.output)) {
    if (l.state != "device" && l.state != "unauthorized") continue;
    pages::AdbDevice d;
    d.serial = l.serial;
    d.authorized = l.state == "device";
    devices.push_back(d);
  }
  if (devices.empty()) ConnectAnnounced(adb);
  // Codename and model.
  for (pages::AdbDevice &d : devices) {
    if (!d.authorized) continue;
    auto it = codenames_.find(d.serial);
    if (it == codenames_.end()) {
      platform::RunResult g = adb.Shell(d.serial, "getprop ro.product.device");
      if (g.exit_code != 0) continue;
      it = codenames_.emplace(d.serial, ParseGetprop(g.output)).first;
    }
    d.codename = it->second;
    ModuleFor(d.codename, &d.model);
  }
  std::string chosen;
  {
    std::lock_guard<std::mutex> lock(mu_);
    chosen = model_.chosen_serial;
  }
  const pages::AdbDevice *dev = nullptr;
  for (auto &d : devices)
    if (d.serial == chosen) dev = &d;
  if (!dev && !devices.empty()) dev = &devices.front();

  // Root (adb_root_module only) and installed version.
  StepState root = StepState::NotYet;
  std::string installed;
  if (dev && dev->authorized && !dev->model.empty()) {
    const Module *m = ModuleFor(dev->codename, nullptr);
    if (m && m->method == "adb_apk") {
      root = StepState::Done;
      installed = InstalledApkVersion(adb, dev->serial, m->package);
    } else if (m) {
      root = CheckRoot(adb, dev->serial) ? StepState::Done : StepState::Failed;
      if (root == StepState::Done) installed = InstalledVersion(adb, dev->serial, m->module_id, m->replaces);
    }
  }

  std::lock_guard<std::mutex> lock(mu_);
  bool same = model_.adb_found && model_.root == root && model_.part_installed == installed &&
              model_.devices.size() == devices.size();
  for (size_t i = 0; same && i < devices.size(); i++) {
    const pages::AdbDevice &a = model_.devices[i], &b = devices[i];
    same = a.serial == b.serial && a.model == b.model && a.codename == b.codename && a.authorized == b.authorized;
  }
  if (same) return;
  model_.adb_found = true;
  model_.devices = devices;
  model_.root = root;
  model_.part_installed = installed;
  Changed();
}

void SetupRunner::Install(const Adb &adb) {
  pages::AdbDevice dev;
  {
    std::lock_guard<std::mutex> lock(mu_);
    const pages::AdbDevice *d = nullptr;
    for (auto &x : model_.devices)
      if (x.serial == model_.chosen_serial) d = &x;
    if (!d && !model_.devices.empty()) d = &model_.devices.front();
    if (!d || !d->authorized || d->model.empty() || model_.root != StepState::Done) return;
    dev = *d;
  }
  const Module *found = ModuleFor(dev.codename, nullptr);
  if (!found) return;
  const Module module = *found, *m = &module;
  auto set = [this](StepState install, const std::string &output) {
    std::lock_guard<std::mutex> lock(mu_);
    model_.install = install;
    model_.install_output = output;
    Changed();
  };

  // Install.
  {
    std::lock_guard<std::mutex> lock(mu_);
    model_.install = StepState::Running;
    model_.install_output.clear();
    model_.network = SetupModel::Network::Unknown;
    model_.network_address.clear();
    Changed();
  }
  std::string file;
  if (!FileIn(m->dir, m->file, &file)) {
    set(StepState::Failed, pages::StrFill("modules.no_file", {{"file", m->file}}));
    return;
  }
  InstallResult res = m->method == "adb_apk"
                          ? InstallApk(adb, dev.serial, file, m->package, opt_.install_timeout_s)
                          : InstallModule(adb, dev.serial, file, opt_.install_timeout_s);
  if (!res.ok) {
    std::string out = res.output.empty() ? pages::StrFill("modules.install_failed", {{"n", Fmt("%d", res.exit_code)}})
                                         : res.output;
    set(StepState::Failed, out);
    return;
  }
  std::string installed = m->method == "adb_apk" ? InstalledApkVersion(adb, dev.serial, m->package)
                                                 : InstalledVersion(adb, dev.serial, m->module_id, m->replaces);
  {
    std::lock_guard<std::mutex> lock(mu_);
    model_.install = StepState::NotYet;
    model_.part_installed = installed;
    Changed();
  }

  // Start.
  if (m->method == "adb_apk")
    StartApkService(adb, dev.serial, m->package, m->service);
  else
    StartModule(adb, dev.serial, m->module_id);
  {
    std::lock_guard<std::mutex> lock(mu_);
    model_.network = SetupModel::Network::Checking;
    Changed();
  }

  // Check.
  if (!WaitFor(opt_.start_wait_s)) return;
  bool running = m->method == "adb_apk" ? ApkRunning(adb, dev.serial, m->package) : DaemonRunning(adb, dev.serial);
  if (!running) {
    std::lock_guard<std::mutex> lock(mu_);
    model_.network = SetupModel::Network::Stopped;
    Changed();
    return;
  }
  ProbeResult p = Probe(Targets(), opt_.discovery_port, m->version, opt_.probe_s, [this] {
    std::lock_guard<std::mutex> lock(mu_);
    return stop_;
  });
  std::lock_guard<std::mutex> lock(mu_);
  model_.network = p.answered ? SetupModel::Network::Answers : SetupModel::Network::Silent;
  model_.network_address = p.address;
  Changed();
}

void SetupRunner::SshInstall(const std::string &manifest_id, const std::string &target,
                             const std::string &key_file) {
  const Module *found = nullptr;
  for (const Module &x : modules_)
    if (x.id == manifest_id && x.method == "ssh_script") found = &x;
  if (!found) return;
  const Module module = *found, *m = &module;
  auto set = [this, &manifest_id](StepState st, const std::string &text) {
    std::lock_guard<std::mutex> lock(mu_);
    model_.ssh_id = manifest_id;
    model_.ssh_state = st;
    model_.ssh_text = text;
    Changed();
  };
  if (!ValidSshTarget(target)) {
    set(StepState::Failed, pages::Str("modules.ssh.invalid"));
    return;
  }
  if (!FileIn(m->dir, m->file, nullptr)) {
    set(StepState::Failed, pages::StrFill("modules.no_file", {{"file", m->file}}));
    return;
  }
  std::string error;
  SshRelayKey key;
  if (!m->relay_key.empty() && !key_file.empty()) key = SshRelayKey{key_file, m->relay_key};
  if (!ValidRelayKey(key)) key = SshRelayKey();
  set(StepState::Running, std::string());
  // A query ends at the first matching reply, at Stop, or when another command waits.
  auto cancel = [this] {
    std::lock_guard<std::mutex> lock(mu_);
    return stop_ || !commands_.empty();
  };
  // If the headset answers with this version before the install, an answer after it proves nothing.
  // (4 queries: one lost query or reply would show the install as checked)
  const bool ran_already =
      Probe(Targets(), opt_.discovery_port, m->version, opt_.ssh_before_s, cancel, opt_.ssh_before_s / 4).answered;
  bool ok = opt_.start_console ? opt_.start_console(m->dir, m->file, m->script, target, key, &error)
                               : StartSshConsole(m->dir, m->file, m->script, target, key, &error);
  if (!ok) {
    set(StepState::Failed, error);
    return;
  }
  if (ran_already) {
    set(StepState::Done, pages::StrFill("modules.ssh.ran_already", {{"v", m->version}}));
    return;
  }
  ProbeResult p = Probe(Targets(), opt_.discovery_port, m->version, opt_.ssh_probe_s, cancel);
  if (p.answered)
    set(StepState::Done, pages::StrFill("modules.ssh.answers", {{"address", p.address}}));
  else
    set(StepState::Failed, pages::Str("modules.ssh.no_answer"));
}

}  // namespace setup
}  // namespace lhsync
