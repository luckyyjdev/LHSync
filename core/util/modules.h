// Headset modules: the manifests (headset.json) built into LHSync and those of a modules folder.
#pragma once
#include <cstddef>
#include <string>
#include <vector>

#include "core/util/headset_manifest.h"

namespace lhsync {

struct ModuleModel {
  std::string name;                    // models[].name
  std::vector<std::string> codenames;  // models[].codenames: prefixes of the headset's ro.product.device
  std::vector<std::string> hmd_names;  // models[].hmd_names: substrings of the host's headset strings
};

struct Module {
  std::string id;
  std::string name;      // "name"; empty: Title() joins the model names
  std::string version;   // "version": version of the headset part the module installs; built-in: LHSync's version
  std::string author;    // "author"; empty when absent
  bool builtin = false;  // true: part of this LHSync build; false: from a modules folder
  std::string dir;       // folder of install.file; built-in: set by the app (the install's headset-parts folder)
  std::vector<ModuleModel> models;
  std::string note;      // "note": one line the Modules tab shows under the module's name; empty when absent
  std::string method;                 // install.method: adb_root_module, adb_apk, ssh_script
  std::string file;                   // install.file
  std::string module_id;              // install.module_id (adb_root_module): the root module's id on the headset
  std::vector<std::string> replaces;  // install.replaces (adb_root_module): root module ids this one replaces
  std::string package;                // install.package (adb_apk): Android package name on the headset
  std::string service;                // install.service (adb_apk): foreground service class, e.g. .SyncService
  std::string script;                 // install.script (ssh_script): path inside the unpacked file
  std::string relay_key;              // install.relay_key (ssh_script): the script's option for a relay key file

  // name; without one the model names joined by ", "; without models the id.
  std::string Title() const;
  // true for the methods the Modules tab runs: adb_root_module, adb_apk, ssh_script.
  bool Installable() const { return method == "adb_root_module" || method == "adb_apk" || method == "ssh_script"; }
};

// A sub-folder of a modules folder that is no module.
struct ModuleFault {
  std::string folder;  // the sub-folder's name
  std::string reason;  // one line
};

// Reads the fields of a manifest text. false: *error holds the reason; out is unchanged.
bool ParseModule(const std::string &json, Module &out, std::string *error);

// The modules built into LHSync, in directory-name order, each with `version`.
std::vector<Module> BuiltinModules(const HeadsetManifest *list, size_t count, const std::string &version);

// Reason a module of a modules folder is refused; empty when it passes.
std::string ModuleFaultOf(const Module &m, const std::string &folder, const std::vector<std::string> &taken);

// The modules of a modules folder, in folder-name order, appended to `modules` with builtin false and dir set; the
// sub-folders that are no module go to `faults`.
void LoadModuleFolder(const std::string &folder, std::vector<Module> &modules, std::vector<ModuleFault> &faults);

// The module and model whose codenames hold a prefix of `device` (the headset's ro.product.device); nullptr when none
// does.
const Module *ModuleForHeadset(const std::vector<Module> &modules, const std::string &device,
                               const std::string &model_name, std::string *model = nullptr);

// The model name whose hmd_names entry is the longest substring of `hmd_text` reduced to lower-case letters and digits;
// empty when none matches.
std::string ModelForHmd(const std::vector<Module> &modules, const std::string &hmd_text);

}  // namespace lhsync
