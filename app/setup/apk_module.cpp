#include "app/setup/apk_module.h"

#include "core/util/strings.h"

namespace lhsync {
namespace setup {

std::string PackageVersion(const std::string &dumpsys_output) {
  for (const std::string &l : Split(dumpsys_output, '\n')) {
    std::string t = Trim(l);
    if (!StartsWith(t, "versionName=")) continue;
    std::string v = Trim(t.substr(12));
    if (!v.empty() && (v[0] == 'v' || v[0] == 'V')) v = v.substr(1);
    return v;
  }
  return std::string();
}

std::string InstalledApkVersion(const Adb &adb, const std::string &serial, const std::string &package) {
  if (package.empty()) return std::string();
  platform::RunResult r = adb.Shell(serial, "dumpsys package " + package);
  if (r.exit_code != 0) return std::string();
  return PackageVersion(r.output);
}

InstallResult InstallApk(const Adb &adb, const std::string &serial, const std::string &file,
                         const std::string &package, double timeout_s) {
  InstallResult res;
  platform::RunResult inst = adb.Run({"-s", serial, "install", "-r", "-g", file}, timeout_s);
  if (!inst.started || inst.exit_code != 0) {
    res.output = inst.started ? LastLine(inst.output) : inst.error;
    res.exit_code = inst.exit_code;
    return res;
  }
  // Best-effort permissions and background execution exemptions (non-fatal if a firmware lacks one).
  if (!package.empty()) {
    adb.Shell(serial, "pm grant " + package + " android.permission.CAMERA");
    adb.Shell(serial, "dumpsys deviceidle whitelist +" + package);
    adb.Shell(serial, "appops set " + package + " RUN_IN_BACKGROUND allow");
    adb.Shell(serial, "appops set " + package + " RUN_ANY_IN_BACKGROUND allow");
  }
  res.ok = true;
  return res;
}

bool StartApkService(const Adb &adb, const std::string &serial, const std::string &package,
                     const std::string &service) {
  if (package.empty()) return false;
  std::string comp = package + "/" + (service.empty() ? std::string(".SyncService") : service);
  platform::RunResult r = adb.Shell(serial, "am start-foreground-service -n " + comp, 30);
  if (r.started && !r.timed_out && r.exit_code == 0) return true;
  r = adb.Shell(serial, "am startservice -n " + comp, 30);
  return r.started && !r.timed_out && r.exit_code == 0;
}

bool ApkRunning(const Adb &adb, const std::string &serial, const std::string &package) {
  if (package.empty()) return false;
  platform::RunResult r = adb.Shell(serial, "pidof " + package + ":capture " + package);
  return r.exit_code == 0 && !Trim(r.output).empty();
}

}  // namespace setup
}  // namespace lhsync
