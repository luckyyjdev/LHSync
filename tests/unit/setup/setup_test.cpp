// Headset setup runner against tools/fake_adb: the rows of the Modules tab for each case of the adb flow, and the
// modules of a modules folder.
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include "app/pages/page_app.h"
#include "app/setup/payload.h"
#include "app/setup/setup_runner.h"
#include "platform/clock.h"
#include "platform/net.h"
#include "core/rig/registry.h"
#include "platform/process.h"
#include "third_party/doctest/doctest.h"
#include "ui/recording_canvas.h"

using namespace lhsync;
using namespace lhsync::setup;
using pages::Command;
using pages::SetupModel;
using pages::StepState;
namespace fs = std::filesystem;

namespace {

void SetEnv(const char *name, const std::string &value) {
#ifdef _WIN32
  _putenv_s(name, value.c_str());
#else
  setenv(name, value.c_str(), 1);
#endif
}

std::string ReadAll(const std::string &path) {
  std::ifstream f(fs::u8path(path), std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

bool WaitUntil(const std::function<bool()> &cond, double timeout_s = 20) {
  double end = platform::MonotonicSeconds() + timeout_s;
  while (platform::MonotonicSeconds() < end) {
    if (cond()) return true;
    platform::SleepMs(10);
  }
  return cond();
}

// A port on 127.0.0.1 where nothing listens.
uint16_t FreePort() {
  platform::TcpListener l;
  REQUIRE(l.Listen(platform::kIpv4Loopback, 0));
  uint16_t p = l.port();
  l.Close();
  return p;
}

// A temp folder with headset-parts/<files>, an absent modules folder, the fake adb's script and log.
struct Env {
  std::string root, parts, modules, log;

  explicit Env(const char *script) {
    static std::atomic<int> n{0};
    fs::path p = fs::temp_directory_path() /
                 ("lhsync-setup-" + std::to_string((long long)platform::CurrentPid()) + "-" + std::to_string(n++));
    std::error_code ec;
    fs::remove_all(p, ec);
    fs::create_directories(p / "headset-parts");
    root = p.u8string();
    parts = (p / "headset-parts").u8string();
    modules = (p / "modules").u8string();
    for (const char *f : {"LHSync-quest.zip", "LHSync-frame.tar.gz", "LHSync-pico.apk"})
      std::ofstream(p / "headset-parts" / f) << "part";
    log = (p / "adb.log").u8string();
    SetEnv("FAKE_ADB_LOG", log);
    SetEnv("FAKE_ADB_SCRIPT", (fs::current_path() / "tests" / "fixtures" / "setup" / script).u8string());
  }
  ~Env() {
    std::error_code ec;
    fs::remove_all(fs::u8path(root), ec);
  }
  std::vector<std::string> Log() const {
    std::vector<std::string> out;
    std::istringstream in(ReadAll(log));
    std::string l;
    while (std::getline(in, l))
      if (!l.empty()) out.push_back(l);
    return out;
  }
  int Count(const std::string &needle) const {
    int c = 0;
    for (auto &l : Log())
      if (l.find(needle) != std::string::npos) c++;
    return c;
  }
  // Writes modules/<folder>/headset.json and, with a file name, that file.
  void AddModule(const std::string &folder, const std::string &manifest, const std::string &file = "") const {
    fs::path d = fs::u8path(modules) / fs::u8path(folder);
    fs::create_directories(d);
    std::ofstream(d / "headset.json", std::ios::binary) << manifest;
    if (!file.empty()) std::ofstream(d / fs::u8path(file), std::ios::binary) << "part";
  }
  // Index of the first log line holding needle; -1 when none.
  int Index(const std::string &needle) const {
    std::vector<std::string> l = Log();
    for (size_t i = 0; i < l.size(); i++)
      if (l[i].find(needle) != std::string::npos) return (int)i;
    return -1;
  }
};

// Answers discovery queries on 127.0.0.1 with the given reply.
struct Responder {
  platform::UdpSocket sock;
  std::atomic<bool> stop{false};
  std::atomic<int> lost{0};  // queries left without a reply
  std::mutex mu;
  std::string reply;
  std::thread t;
  explicit Responder(const std::string &text) : reply(text) {
    REQUIRE(sock.Open(platform::kIpv4Loopback, 0, false));
    t = std::thread([this] {
      char buf[256];
      while (!stop) {
        uint32_t from = 0;
        uint16_t port = 0;
        int n = sock.RecvFrom(buf, sizeof buf, 0.05, &from, &port);
        if (n <= 0 || std::string(buf, (size_t)n) != "QLHS?") continue;
        if (lost > 0) {
          lost--;
          continue;
        }
        std::lock_guard<std::mutex> lock(mu);
        sock.SendTo(from, port, reply);
      }
    });
  }
  // What it answers from now on.
  void Set(const std::string &text) {
    std::lock_guard<std::mutex> lock(mu);
    reply = text;
  }
  ~Responder() {
    stop = true;
    t.join();
  }
  uint16_t port() const { return sock.port(); }
};

// An adb server stand-in that answers host:version with the given version.
struct FakeServer {
  platform::TcpListener l;
  std::atomic<bool> stop{false};
  std::thread t;
  explicit FakeServer(int version) {
    REQUIRE(l.Listen(platform::kIpv4Loopback, 0));
    t = std::thread([this, version] {
      while (!stop) {
        platform::TcpStream s;
        if (!l.Accept(s, 0.05)) continue;
        char buf[64];
        std::string req;
        while (req.size() < 16) {
          int n = s.Read(buf, sizeof buf, 1.0);
          if (n <= 0) break;
          req.append(buf, (size_t)n);
        }
        if (req == "000Chost:version") {
          char reply[16];
          std::snprintf(reply, sizeof reply, "OKAY0004%04x", version);
          s.WriteAll(reply, 12, 1.0);
        }
      }
    });
  }
  ~FakeServer() {
    stop = true;
    t.join();
  }
  uint16_t port() const { return l.port(); }
};

SetupRunner::Options Opts(const Env &env, uint16_t adb_port, uint16_t discovery_port) {
  SetupRunner::Options o;
  o.adb_exe = FAKE_ADB_PATH;
  size_t n = 0;
  const HeadsetManifest *list = HeadsetManifests(&n);
  o.builtin = BuiltinModules(list, n, "2.0.0");
  for (Module &m : o.builtin) m.dir = env.parts;
  o.modules_dir = env.modules;
  o.adb_server_port = adb_port;
  o.discovery_port = discovery_port;
  o.poll_s = 0.05;
  o.start_wait_s = 0.05;
  o.probe_s = 5;
  o.ssh_before_s = 0.3;
  o.ssh_probe_s = 5;
  o.command_timeout_s = 10;
  o.install_timeout_s = 10;
  o.probe_targets = [] { return std::vector<uint32_t>{platform::kIpv4Loopback}; };
  return o;
}

// The texts the Modules tab shows for a setup model (the dialog included).
std::vector<std::string> SetupTexts(const SetupModel &s) {
  pages::PageModel m;
  m.app_version = "2.0.0";
  m.setup = s;
  pages::PageApp app;
  app.ShowTab(pages::kTabModules);
  app.ui.devices_open = true;
  ui::RecordingCanvas rc([](const std::string &t, ui::Type) { return 10.0f * (float)t.size(); });
  app.Draw(rc, m, 0.0);
  std::vector<std::string> out;
  for (auto &op : rc.ops())
    if (op.kind == ui::DrawOp::Text) out.push_back(op.text);
  return out;
}

bool Shows(const SetupModel &s, const std::string &text) {
  for (auto &t : SetupTexts(s))
    if (t == text) return true;
  return false;
}

// Waits for n more finished rounds of the runner.
void Rounds(SetupRunner &r, uint64_t n) {
  uint64_t start = r.rounds();
  REQUIRE(WaitUntil([&] { return r.rounds() >= start + n; }));
}

const char *kReply = "QLHS 1 1WMHH000000001 47280 Quest_Pro capturing part=2.0.0";

}  // namespace

TEST_CASE("no adb") {
  Env env("no_device.adbscript");
  SetupRunner::Options o = Opts(env, FreePort(), FreePort());
  o.adb_exe.clear();
  SetupRunner r(o);
  r.Start();
  r.SetActive(true);
  Rounds(r, 3);
  SetupModel s = r.Snapshot();
  CHECK_FALSE(s.adb_found);
  CHECK(Shows(s, "adb was not found. Install android-tools, then restart LHSync."));
  CHECK(env.Log().empty());
  r.Stop();
  CHECK(env.Log().empty());
#ifdef _WIN32
  CHECK(FindAdb(env.root) == "");
#else
  // FindAdb searches PATH here: a folder without adb, whatever this PC has installed.
  const char *path = std::getenv("PATH");
  std::string saved = path ? path : "";
  setenv("PATH", env.root.c_str(), 1);
  std::string found = FindAdb(env.root);
  setenv("PATH", saved.c_str(), 1);
  CHECK(found == "");
#endif
}

TEST_CASE("no device") {
  Env env("no_device.adbscript");
  SetupRunner r(Opts(env, FreePort(), FreePort()));
  r.Start();
  r.SetActive(true);
  Rounds(r, 3);
  SetupModel s = r.Snapshot();
  CHECK(s.adb_found);
  CHECK(s.devices.empty());
  CHECK(Shows(s, "Connect the headset over USB or network adb"));
  CHECK(env.Count("devices -l") >= 2);  // the device poll repeats
}

TEST_CASE("no device: adb connect to a device that announces adb over TCP") {
  Env env("announced.adbscript");
  SetupRunner r(Opts(env, FreePort(), FreePort()));
  r.Start();
  r.SetActive(true);
  Rounds(r, 3);
  CHECK(env.Count("mdns services") >= 2);
  CHECK(env.Count("connect 192.168.1.20:5555") >= 2);
  CHECK(env.Count("connect 192.168.1.21") == 0);  // wireless debugging: adb connects paired devices itself
  r.Stop();
}

TEST_CASE("steps run only while the Modules tab is shown") {
  Env env("no_device.adbscript");
  SetupRunner r(Opts(env, FreePort(), FreePort()));
  r.Start();
  Rounds(r, 3);
  CHECK(env.Count("devices -l") == 0);
  r.SetActive(true);
  REQUIRE(WaitUntil([&] { return env.Count("devices -l") >= 1; }));
  r.SetActive(false);
  Rounds(r, 2);
  int n = env.Count("devices -l");
  Rounds(r, 3);
  CHECK(env.Count("devices -l") == n);
}

TEST_CASE("unauthorized device") {
  Env env("unauthorized.adbscript");
  SetupRunner r(Opts(env, FreePort(), FreePort()));
  r.Start();
  r.SetActive(true);
  REQUIRE(WaitUntil([&] { return r.Snapshot().devices.size() == 1; }));
  SetupModel s = r.Snapshot();
  CHECK_FALSE(s.devices[0].authorized);
  CHECK(Shows(s, "Allow USB debugging in the headset"));
  CHECK_FALSE(Shows(s, "Connect the headset over USB or network adb"));
  CHECK(env.Count("getprop") == 0);
  CHECK(env.Count("su -c") == 0);
}

TEST_CASE("codename that no module holds") {
  Env env("unknown_codename.adbscript");
  SetupRunner r(Opts(env, FreePort(), FreePort()));
  r.Start();
  r.SetActive(true);
  REQUIRE(WaitUntil([&] { return r.Snapshot().devices.size() == 1 && !r.Snapshot().devices[0].codename.empty(); }));
  SetupModel s = r.Snapshot();
  CHECK(s.devices[0].codename == "testdevice");
  CHECK(s.devices[0].model == "");
  CHECK(Shows(s, "testdevice"));
  CHECK(Shows(s, "No module for this headset"));
  CHECK(env.Count("su -c") == 0);
}

TEST_CASE("two devices and the choice") {
  Env env("two_devices.adbscript");
  SetupRunner r(Opts(env, FreePort(), FreePort()));
  r.Start();
  r.SetActive(true);
  REQUIRE(WaitUntil([&] { return r.Snapshot().root == StepState::Done; }));
  SetupModel s = r.Snapshot();
  REQUIRE(s.devices.size() == 2);
  CHECK(s.devices[0].model == "Quest Pro");
  CHECK(s.devices[1].model == "Quest 3");
  CHECK(Shows(s, "Quest Pro over USB"));
  CHECK(Shows(s, "Quest 3 over USB"));
  Command c;
  c.kind = Command::SetupChooseDevice;
  c.id = "1WMHH000000002";
  r.OnCommand(c);
  REQUIRE(WaitUntil([&] { return r.Snapshot().root == StepState::Failed; }));
  s = r.Snapshot();
  CHECK(s.chosen_serial == "1WMHH000000002");
  CHECK(Shows(s, "Allow root access for Shell in Magisk"));
  CHECK(env.Count("-s 1WMHH000000002 shell su -c id") >= 1);
}

TEST_CASE("root refused") {
  Env env("root_refused.adbscript");
  SetupRunner r(Opts(env, FreePort(), FreePort()));
  r.Start();
  r.SetActive(true);
  REQUIRE(WaitUntil([&] { return r.Snapshot().root == StepState::Failed; }));
  SetupModel s = r.Snapshot();
  CHECK(Shows(s, "Allow root access for Shell in Magisk"));
  // Install waits for root.
  Command c;
  c.kind = Command::SetupInstall;
  c.arg = "install";
  r.OnCommand(c);
  Rounds(r, 3);
  CHECK(env.Count("push") == 0);
}

TEST_CASE("Magisk install ends with Answers at the address") {
  Env env("magisk_install.adbscript");
  Responder resp(kReply);
  SetupRunner r(Opts(env, FreePort(), resp.port()));
  r.Start();
  r.SetActive(true);
  REQUIRE(WaitUntil([&] { return r.Snapshot().root == StepState::Done; }));
  REQUIRE(WaitUntil([&] { return r.Snapshot().part_installed == "1.28"; }));  // the replaced module
  CHECK(Shows(r.Snapshot(), "Quest Pro, 1.28 installed"));
  CHECK(Shows(r.Snapshot(), "Update"));
  Command c;
  c.kind = Command::SetupInstall;
  c.arg = "update";
  r.OnCommand(c);
  REQUIRE(WaitUntil([&] { return r.Snapshot().network == SetupModel::Network::Answers; }));
  SetupModel s = r.Snapshot();
  CHECK(s.install == StepState::NotYet);
  CHECK(s.network_address == "127.0.0.1");
  CHECK(Shows(s, "Quest Pro, " + s.part_installed + " installed"));
  int push = env.Index("push"), inst = env.Index("magisk --install-module"), rm = env.Index("rm -f"),
      start = env.Index("setsid sh /data/adb/modules_update/lhsync/service.sh"), pid = env.Index("pidof lhsyncd");
  CHECK(push >= 0);
  CHECK(inst > push);
  CHECK(rm > inst);
  CHECK(start > rm);
  CHECK(pid > start);
  std::vector<std::string> log = env.Log();
  CHECK(log[(size_t)push].find("/sdcard/Download/LHSync-part.zip") != std::string::npos);
  CHECK(log[(size_t)push].find("LHSync-quest.zip") != std::string::npos);
}

TEST_CASE("headset part answers with another version") {
  Env env("magisk_install.adbscript");
  Responder resp("QLHS 1 1WMHH000000001 47280 Quest_Pro capturing part=1.28");
  SetupRunner::Options o = Opts(env, FreePort(), resp.port());
  o.probe_s = 1.0;
  SetupRunner r(o);
  r.Start();
  r.SetActive(true);
  REQUIRE(WaitUntil([&] { return r.Snapshot().root == StepState::Done; }));
  Command c;
  c.kind = Command::SetupInstall;
  c.arg = "install";
  r.OnCommand(c);
  REQUIRE(WaitUntil([&] { return r.Snapshot().network == SetupModel::Network::Silent; }));
  CHECK(Shows(r.Snapshot(), r.Snapshot().part_installed + " installed. It does not answer on the network."));
}

TEST_CASE("failed install shows the manager's last output line") {
  Env env("magisk_install_fails.adbscript");
  SetupRunner r(Opts(env, FreePort(), FreePort()));
  r.Start();
  r.SetActive(true);
  REQUIRE(WaitUntil([&] { return r.Snapshot().root == StepState::Done; }));
  Command c;
  c.kind = Command::SetupInstall;
  c.arg = "install";
  r.OnCommand(c);
  REQUIRE(WaitUntil([&] { return r.Snapshot().install == StepState::Failed; }));
  SetupModel s = r.Snapshot();
  CHECK(s.install_output == "! Installation failed");
  CHECK(Shows(s, "! Installation failed"));
  CHECK(env.Count("rm -f /sdcard/Download/LHSync-part.zip") == 1);
  CHECK(env.Count("setsid") == 0);
}

TEST_CASE("missing headset part file") {
  Env env("magisk_install.adbscript");
  fs::remove(fs::u8path(env.parts) / "LHSync-quest.zip");
  SetupRunner r(Opts(env, FreePort(), FreePort()));
  r.Start();
  r.SetActive(true);
  REQUIRE(WaitUntil([&] { return r.Snapshot().root == StepState::Done; }));
  Command c;
  c.kind = Command::SetupInstall;
  c.arg = "install";
  r.OnCommand(c);
  REQUIRE(WaitUntil([&] { return r.Snapshot().install == StepState::Failed; }));
  CHECK(r.Snapshot().install_output == "LHSync-quest.zip is not in the module's folder");
  CHECK(env.Count("push") == 0);
}

TEST_CASE("adb server of another version: restart only after yes") {
  Env env("no_device.adbscript");
  FakeServer server(40);  // the fake client reports 41
  SetupRunner r(Opts(env, server.port(), FreePort()));
  r.Start();
  r.SetActive(true);
  REQUIRE(WaitUntil([&] { return r.Snapshot().adb_question; }));
  SetupModel s = r.Snapshot();
  CHECK(s.adb_server_version == 40);
  CHECK(s.adb_client_version == 41);
  CHECK(Shows(s, "Restart adb"));
  std::string all;
  for (auto &t : SetupTexts(s)) all += t + " ";
  CHECK(all.find("An adb server of version 40 runs.") != std::string::npos);
  CHECK(all.find("version 41.") != std::string::npos);
  CHECK(Shows(s, "Restart"));
  CHECK(Shows(s, "Cancel"));
  Rounds(r, 3);
  CHECK(env.Count("kill-server") == 0);
  CHECK(env.Count("devices") == 0);
  Command yes;
  yes.kind = Command::SetupAdbRestart;
  yes.on = true;
  r.OnCommand(yes);
  REQUIRE(WaitUntil([&] { return env.Count("devices -l") >= 1; }));
  CHECK(env.Index("kill-server") >= 0);
  CHECK(env.Index("start-server") > env.Index("kill-server"));
  CHECK(env.Index("devices -l") > env.Index("start-server"));
  CHECK_FALSE(r.Snapshot().adb_question);
  CHECK(r.started_server());
  r.Stop();
  CHECK(env.Count("kill-server") == 2);  // the restart and the end
}

TEST_CASE("adb server of another version: no restart after no") {
  Env env("no_device.adbscript");
  FakeServer server(40);
  SetupRunner r(Opts(env, server.port(), FreePort()));
  r.Start();
  r.SetActive(true);
  REQUIRE(WaitUntil([&] { return r.Snapshot().adb_question; }));
  Command no;
  no.kind = Command::SetupAdbRestart;
  no.on = false;
  r.OnCommand(no);
  REQUIRE(WaitUntil([&] { return r.Snapshot().adb_declined; }));
  Rounds(r, 3);
  SetupModel s = r.Snapshot();
  CHECK_FALSE(s.adb_question);
  CHECK(Shows(s, "adb server 40 runs; this app uses adb 41. Open this tab again to restart it."));
  CHECK(env.Count("devices") == 0);
  CHECK(env.Count("kill-server") == 0);
  // The tab shown again asks again.
  r.SetActive(false);
  r.SetActive(true);
  REQUIRE(WaitUntil([&] { return r.Snapshot().adb_question; }));
  CHECK_FALSE(r.Snapshot().adb_declined);
  r.Stop();
  CHECK(env.Count("kill-server") == 0);
}

TEST_CASE("kill-server at exit for a server this app started") {
  Env env("no_device.adbscript");
  SetupRunner r(Opts(env, FreePort(), FreePort()));  // no server answers
  r.Start();
  r.SetActive(true);
  REQUIRE(WaitUntil([&] { return env.Count("devices -l") >= 1; }));
  CHECK(r.started_server());
  CHECK(env.Count("kill-server") == 0);
  r.Stop();
  CHECK(env.Count("kill-server") == 1);
}

TEST_CASE("no kill-server at exit for a server of the same version") {
  Env env("no_device.adbscript");
  FakeServer server(41);
  SetupRunner r(Opts(env, server.port(), FreePort()));
  r.Start();
  r.SetActive(true);
  REQUIRE(WaitUntil([&] { return env.Count("devices -l") >= 1; }));
  CHECK_FALSE(r.started_server());
  CHECK_FALSE(r.Snapshot().adb_question);
  r.Stop();
  CHECK(env.Count("kill-server") == 0);
}

TEST_CASE("ssh install: validation, console start, check") {
  Env env("no_device.adbscript");
  Responder resp("QLHS 1 LHF-00000001 47280 Steam_Frame idle part=1.9.0");
  SetupRunner::Options o = Opts(env, FreePort(), resp.port());
  std::vector<std::string> calls;
  std::mutex mu;
  o.start_console = [&](const std::string &dir, const std::string &file, const std::string &script,
                        const std::string &target, const SshRelayKey &key, std::string *) {
    std::lock_guard<std::mutex> lock(mu);
    calls.push_back(dir + "|" + file + "|" + script + "|" + target + (key.file.empty() ? "" : "|" + key.file));
    resp.Set("QLHS 1 LHF-00000001 47280 Steam_Frame idle part=2.0.0");  // the install the console runs
    return true;
  };
  SetupRunner r(o);
  r.Start();
  Command c;
  c.kind = Command::SetupSshInstall;
  c.id = "frame";
  c.arg = "deck@192.168.1.20 -oProxyCommand=x";
  r.OnCommand(c);
  REQUIRE(WaitUntil([&] { return r.Snapshot().ssh_state == StepState::Failed; }));
  CHECK(r.Snapshot().ssh_text == "Type the address as user@address.");
  {
    std::lock_guard<std::mutex> lock(mu);
    CHECK(calls.empty());
  }
  c.arg = "deck@192.168.1.20";
  r.OnCommand(c);
  REQUIRE(WaitUntil([&] { return r.Snapshot().ssh_state == StepState::Done; }));
  SetupModel s = r.Snapshot();
  CHECK(s.ssh_id == "frame");
  CHECK(s.ssh_text == "Answers at 127.0.0.1");
  CHECK(Shows(s, "Answers at 127.0.0.1"));
  CHECK(Shows(s, "Steam Frame"));
  std::lock_guard<std::mutex> lock(mu);
  REQUIRE(calls.size() == 1);
  CHECK(calls[0] == env.parts + "|LHSync-frame.tar.gz|LHSync-frame/install.sh|deck@192.168.1.20");
  CHECK(env.Log().empty());  // no adb command
}

TEST_CASE("ssh install: a headset that runs this version already is no proof of the install") {
  Env env("no_device.adbscript");
  Responder resp("QLHS 1 LHF-00000001 47280 Steam_Frame idle part=2.0.0");
  SetupRunner::Options o = Opts(env, FreePort(), resp.port());
  std::atomic<int> consoles{0};
  o.start_console = [&](const std::string &, const std::string &, const std::string &, const std::string &,
                        const SshRelayKey &, std::string *) {
    consoles++;
    return true;
  };
  SetupRunner r(o);
  r.Start();
  Command c;
  c.kind = Command::SetupSshInstall;
  c.id = "frame";
  c.arg = "deck@192.168.1.20";
  r.OnCommand(c);
  REQUIRE(WaitUntil([&] { return r.Snapshot().ssh_state == StepState::Done; }));
  CHECK(consoles == 1);
  SetupModel s = r.Snapshot();
  CHECK(s.ssh_text == "2.0.0 ran already. See the terminal.");
  CHECK(Shows(s, "2.0.0 ran already. See the terminal."));
}

TEST_CASE("ssh install: one lost query does not hide the version that runs already") {
  Env env("no_device.adbscript");
  Responder resp("QLHS 1 LHF-00000001 47280 Steam_Frame idle part=2.0.0");
  resp.lost = 1;
  SetupRunner::Options o = Opts(env, FreePort(), resp.port());
  o.ssh_before_s = 1.0;
  o.start_console = [](const std::string &, const std::string &, const std::string &, const std::string &,
                       const SshRelayKey &, std::string *) { return true; };
  SetupRunner r(o);
  r.Start();
  Command c;
  c.kind = Command::SetupSshInstall;
  c.id = "frame";
  c.arg = "deck@192.168.1.20";
  r.OnCommand(c);
  REQUIRE(WaitUntil([&] { return r.Snapshot().ssh_state == StepState::Done; }));
  CHECK(r.Snapshot().ssh_text == "2.0.0 ran already. See the terminal.");
}

TEST_CASE("ssh install: a relay key file goes to a module whose manifest names the option") {
  Env env("no_device.adbscript");
  Responder resp("QLHS 1 LHF-00000001 47280 Steam_Frame idle part=2.0.0");
  SetupRunner::Options o = Opts(env, FreePort(), resp.port());
  const char *no_option = R"({"id": "plain", "version": "1.0.0",
    "models": [{"name": "Plain One", "hmd_names": ["plain"]}],
    "install": {"method": "ssh_script", "file": "plain.tar.gz", "script": "plain/install.sh"}})";
  env.AddModule("plain", no_option, "plain.tar.gz");
  std::vector<std::string> calls;
  std::mutex mu;
  o.start_console = [&](const std::string &, const std::string &file, const std::string &, const std::string &,
                        const SshRelayKey &key, std::string *) {
    std::lock_guard<std::mutex> lock(mu);
    calls.push_back(file + "|" + key.option + "|" + key.file);
    return true;
  };
  SetupRunner r(o);
  r.Start();
  const std::string key = env.root + "/relay.key";
  auto run = [&](const char *id, const std::string &value) {
    size_t before;
    {
      std::lock_guard<std::mutex> lock(mu);
      before = calls.size();
    }
    Command c;
    c.kind = Command::SetupSshInstall;
    c.id = id;
    c.arg = "deck@192.168.1.20";
    c.value = value;
    r.OnCommand(c);
    REQUIRE(WaitUntil([&] {
      std::lock_guard<std::mutex> lock(mu);
      return calls.size() == before + 1;
    }));
    std::lock_guard<std::mutex> lock(mu);
    return calls.back();
  };
  CHECK(run("frame", key) == "LHSync-frame.tar.gz|--relay-key-file|" + key);
  CHECK(run("frame", "") == "LHSync-frame.tar.gz||");
  CHECK(run("frame", env.root + "/relay\".key") == "LHSync-frame.tar.gz||");  // not a path for a command line
  CHECK(run("frame", env.root + "/$(id).key") == "LHSync-frame.tar.gz||");
  CHECK(run("plain", key) == "plain.tar.gz||");  // the manifest names no option
}

const char *kAddedModule =
    "{\"id\": \"example\", \"version\": \"0.3.1\", \"note\": \"Needs root.\","
    " \"models\": [{\"name\": \"Example One\", \"codenames\": [\"testdevice\"], \"hmd_names\": [\"exampleone\"]}],"
    " \"install\": {\"method\": \"adb_root_module\", \"file\": \"example-part.zip\", \"module_id\": \"example_part\"}}";

TEST_CASE("a module of the modules folder serves its headset and installs its own file") {
  Env env("unknown_codename.adbscript");
  Responder resp("QLHS 1 EX-00000001 47280 Example_One idle part=0.3.1");
  SetupRunner r(Opts(env, FreePort(), resp.port()));
  r.Start();
  r.SetActive(true);
  REQUIRE(WaitUntil([&] { return r.Snapshot().devices.size() == 1 && !r.Snapshot().devices[0].codename.empty(); }));
  CHECK(Shows(r.Snapshot(), "No module for this headset"));
  size_t builtin = r.Snapshot().modules.size();

  // The folder appears while the tab is shown.
  env.AddModule("example", kAddedModule, "example-part.zip");
  REQUIRE(WaitUntil([&] { return r.Snapshot().modules.size() == builtin + 1; }));
  REQUIRE(WaitUntil([&] { return r.Snapshot().devices.size() == 1 && r.Snapshot().devices[0].model == "Example One"; }));
  SetupModel s = r.Snapshot();
  const Module &m = s.modules.back();
  CHECK(m.id == "example");
  CHECK_FALSE(m.builtin);
  CHECK(m.version == "0.3.1");
  CHECK(fs::path(fs::u8path(m.dir)) == fs::path(fs::u8path(env.modules)) / "example");
  CHECK(Shows(s, "Example One"));
  CHECK(Shows(s, "Needs root."));
  CHECK_FALSE(Shows(s, "No module for this headset"));
  // The headset of the added module leaves the other module's row at its hint.
  CHECK(Shows(s, "Connect the headset over USB or network adb"));
}

TEST_CASE("folders of the modules folder that are no module are listed with the reason") {
  Env env("no_device.adbscript");
  env.AddModule("draft", "{\"id\": \"draft\", \"models\": [{\"name\": \"Draft One\", \"codenames\": [\"d1\"]}],"
                         " \"install\": {\"method\": \"adb_root_module\", \"file\": \"a.zip\", \"module_id\": \"m\"}}",
                "a.zip");
  env.AddModule("quest", "{\"id\": \"quest\", \"version\": \"9\", \"models\": [{\"name\": \"Other\", \"codenames\": [\"o\"]}],"
                         " \"install\": {\"method\": \"adb_root_module\", \"file\": \"a.zip\", \"module_id\": \"m\"}}",
                "a.zip");
  env.AddModule("nofile", "{\"id\": \"nofile\", \"version\": \"1\", \"models\": [{\"name\": \"N\", \"codenames\": [\"n\"]}],"
                          " \"install\": {\"method\": \"adb_root_module\", \"file\": \"missing.zip\", \"module_id\": \"m\"}}");
  env.AddModule("broken", "{ not json");
  fs::create_directories(fs::u8path(env.modules) / "empty");
  SetupRunner r(Opts(env, FreePort(), FreePort()));
  SetupModel s = r.Snapshot();  // read at construction, before the tab is shown
  size_t added = 0;
  for (const Module &m : s.modules) added += !m.builtin;
  CHECK(added == 0);
  REQUIRE(s.faults.size() == 5);
  auto reason = [&](const std::string &folder) {
    for (const ModuleFault &f : s.faults)
      if (f.folder == folder) return f.reason;
    return std::string("(not listed)");
  };
  CHECK(reason("draft") == "headset.json has no version");
  CHECK(reason("quest") == "a module with the id quest exists");
  CHECK(reason("nofile") == "the folder has no file missing.zip");
  CHECK(reason("broken") == "headset.json does not parse at line 1");
  CHECK(reason("empty") == "the folder has no headset.json");
  CHECK(Shows(s, "draft"));
  CHECK(Shows(s, "headset.json has no version"));
  CHECK(Shows(s, "Modules folder"));
}

TEST_CASE("payload root lookup") {
  fs::path base = fs::temp_directory_path() / ("lhsync-payload-" + std::to_string((long long)platform::CurrentPid()));
  std::error_code ec;
  fs::remove_all(base, ec);
  fs::path exe_dir = base / "root" / "lhsync" / "bin" / "win64";
  fs::create_directories(exe_dir);
  CHECK(FindPayloadRoot(exe_dir.u8string()) == "");
  fs::create_directories(base / "root" / "headset-parts");
  CHECK(fs::path(fs::u8path(FindPayloadRoot(exe_dir.u8string()))) == base / "root");
  CHECK(fs::path(fs::u8path(PartsDir(FindPayloadRoot(exe_dir.u8string())))) == base / "root" / "headset-parts");
  // The executable's own folder is not searched; 4 levels up is the limit.
  fs::create_directories(exe_dir / "headset-parts");
  CHECK(fs::path(fs::u8path(FindPayloadRoot(exe_dir.u8string()))) == base / "root");
  fs::path deep = base / "a" / "b" / "c" / "d" / "e";
  fs::create_directories(deep);
  fs::create_directories(base / "headset-parts");
  CHECK(FindPayloadRoot(deep.u8string()) == "");  // base is 5 levels up
  CHECK(fs::path(fs::u8path(FindPayloadRoot((base / "a" / "b" / "c" / "d").u8string()))) == base);
#ifdef _WIN32
  CHECK(FindAdb((base / "root").u8string()) == "");
  fs::create_directories(base / "root" / "adb");
  std::ofstream(base / "root" / "adb" / "adb.exe") << "x";
  CHECK(fs::path(fs::u8path(FindAdb((base / "root").u8string()))) == base / "root" / "adb" / "adb.exe");
#endif
  fs::remove_all(base, ec);
}
