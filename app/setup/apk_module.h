// Android APK headset part install over adb: version check, install, permissions, background access, start.
#pragma once
#include <string>

#include "app/setup/adb.h"
#include "app/setup/root_module.h"

namespace lhsync {
namespace setup {

// Parses versionName from `dumpsys package <pkg>` output; empty when absent.
std::string PackageVersion(const std::string &dumpsys_output);

// Installed versionName of `package`, or empty when not installed.
std::string InstalledApkVersion(const Adb &adb, const std::string &serial, const std::string &package);

// Installs `file` with `adb install -r -g` and grants camera / background execution access.
InstallResult InstallApk(const Adb &adb, const std::string &serial, const std::string &file,
                         const std::string &package, double timeout_s);

// Starts the APK's foreground service (`package/service`, default `.SyncService`).
bool StartApkService(const Adb &adb, const std::string &serial, const std::string &package,
                     const std::string &service);

// true when either `package` or `package:capture` is running.
bool ApkRunning(const Adb &adb, const std::string &serial, const std::string &package);

}  // namespace setup
}  // namespace lhsync
