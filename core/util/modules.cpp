#include "core/util/modules.h"

#include <algorithm>
#include <filesystem>
#include <system_error>

#include "core/util/files.h"
#include "core/util/json.h"
#include "core/util/strings.h"

namespace lhsync {

namespace {

namespace fs = std::filesystem;

fs::path U8(const std::string &p) {
#if defined(__cpp_char8_t)
  return fs::path(std::u8string(p.begin(), p.end()));
#else
  return fs::u8path(p);
#endif
}

std::string FromPath(const fs::path &p) {
#if defined(__cpp_char8_t)
  std::u8string s = p.u8string();
  return std::string(s.begin(), s.end());
#else
  return p.u8string();
#endif
}

std::string Str(const JVal *v) { return v && v->t == JVal::Str ? v->s : std::string(); }

void Strings(const JVal *v, std::vector<std::string> &out) {
  if (!v || v->t != JVal::Arr) return;
  for (const JVal &e : v->a)
    if (e.t == JVal::Str) out.push_back(e.s);
}

bool IsLowerId(const std::string &s) {
  if (s.empty() || !(s[0] >= 'a' && s[0] <= 'z')) return false;
  for (char c : s)
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
  return true;
}

// Root module id: a letter, then letters, digits, '.', '_' and '-'.
bool IsRootModuleId(const std::string &s) {
  if (s.empty() || !isalpha((unsigned char)s[0])) return false;
  for (char c : s)
    if (!(isalnum((unsigned char)c) || c == '.' || c == '_' || c == '-')) return false;
  return true;
}

// Android package name: dot-separated identifiers (at least two segments).
bool IsPackageName(const std::string &s) {
  std::vector<std::string> parts = Split(s, '.');
  if (parts.size() < 2) return false;
  for (const std::string &p : parts) {
    if (p.empty() || !(isalpha((unsigned char)p[0]) || p[0] == '_')) return false;
    for (char c : p)
      if (!(isalnum((unsigned char)c) || c == '_')) return false;
  }
  return true;
}

// Android component service name: optional leading '.', then dot-separated identifiers.
bool IsServiceName(const std::string &s) {
  if (s.empty()) return false;
  std::string body = s[0] == '.' ? s.substr(1) : s;
  std::vector<std::string> parts = Split(body, '.');
  if (parts.empty()) return false;
  for (const std::string &p : parts) {
    if (p.empty() || !(isalpha((unsigned char)p[0]) || p[0] == '_')) return false;
    for (char c : p)
      if (!(isalnum((unsigned char)c) || c == '_')) return false;
  }
  return true;
}

// A file name of letters, digits, '.', '_' and '-' that starts with a letter or a digit.
bool IsFileName(const std::string &s) {
  if (s.empty() || !isalnum((unsigned char)s[0])) return false;
  for (char c : s)
    if (!(isalnum((unsigned char)c) || c == '.' || c == '_' || c == '-')) return false;
  return true;
}

bool IsScriptPath(const std::string &s) {
  if (s.empty() || s[0] == '/' || s[0] == '-') return false;
  for (char c : s)
    if (!(isalnum((unsigned char)c) || c == '.' || c == '_' || c == '-' || c == '/')) return false;
  for (const std::string &part : Split(s, '/'))
    if (part.empty() || part == "..") return false;
  return true;
}

// "--" and lower-case letters, digits and '-'.
bool IsOption(const std::string &s) {
  if (s.size() < 3 || s[0] != '-' || s[1] != '-') return false;
  for (size_t i = 2; i < s.size(); i++)
    if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '-')) return false;
  return true;
}

constexpr size_t kNoteBytes = 120;

}  // namespace

std::string Module::Title() const {
  if (!name.empty()) return name;
  std::string s;
  for (const ModuleModel &m : models) {
    if (m.name.empty()) continue;
    if (!s.empty()) s += ", ";
    s += m.name;
  }
  return s.empty() ? id : s;
}

bool ParseModule(const std::string &json, Module &out, std::string *error) {
  JVal v;
  int line = 0;
  if (!JParse(json, v, &line)) {
    if (error) *error = Fmt("headset.json does not parse at line %d", line);
    return false;
  }
  if (v.t != JVal::Obj) {
    if (error) *error = "headset.json holds no object";
    return false;
  }
  Module m;
  m.id = Str(v.get("id"));
  m.name = Str(v.get("name"));
  m.version = Str(v.get("version"));
  m.author = Str(v.get("author"));
  m.note = Str(v.get("note"));
  if (const JVal *models = v.get("models"); models && models->t == JVal::Arr)
    for (const JVal &e : models->a) {
      if (e.t != JVal::Obj) continue;
      ModuleModel mm;
      mm.name = Str(e.get("name"));
      Strings(e.get("codenames"), mm.codenames);
      Strings(e.get("hmd_names"), mm.hmd_names);
      m.models.push_back(mm);
    }
  if (const JVal *inst = v.get("install"); inst && inst->t == JVal::Obj) {
    m.method = Str(inst->get("method"));
    m.file = Str(inst->get("file"));
    m.module_id = Str(inst->get("module_id"));
    m.package = Str(inst->get("package"));
    m.service = Str(inst->get("service"));
    m.script = Str(inst->get("script"));
    m.relay_key = Str(inst->get("relay_key"));
    Strings(inst->get("replaces"), m.replaces);
  }
  out = m;
  return true;
}

std::vector<Module> BuiltinModules(const HeadsetManifest *list, size_t count, const std::string &version) {
  std::vector<Module> out;
  for (size_t i = 0; list && i < count; i++) {
    Module m;
    if (!list[i].json || !ParseModule(list[i].json, m, nullptr)) continue;
    m.builtin = true;
    if (m.version.empty()) m.version = version;
    out.push_back(m);
  }
  return out;
}

std::string ModuleFaultOf(const Module &m, const std::string &folder, const std::vector<std::string> &taken) {
  if (m.id.empty()) return "headset.json has no id";
  if (m.id != folder) return "id \"" + m.id + "\" differs from the folder name";
  if (!IsLowerId(m.id)) return "id is not a lower-case identifier ([a-z][a-z0-9_]*)";
  if (std::find(taken.begin(), taken.end(), m.id) != taken.end()) return "a module with the id " + m.id + " exists";
  if (m.version.empty()) return "headset.json has no version";
  if (m.models.empty()) return "headset.json has no models";
  for (const ModuleModel &mm : m.models)
    if (mm.name.empty()) return "a model has no name";
  if (m.note.size() > kNoteBytes) return Fmt("note has over %d bytes", (int)kNoteBytes);
  if (m.note.find_first_of("\r\n") != std::string::npos) return "note holds a line break";
  if (m.method != "adb_root_module" && m.method != "adb_apk" && m.method != "ssh_script")
    return m.method.empty() ? std::string("headset.json has no install.method")
                            : "install.method \"" + m.method + "\" is not adb_root_module, adb_apk or ssh_script";
  if (!IsFileName(m.file)) return "install.file is not a file name";
  if (m.method == "adb_root_module") {
    if (!IsRootModuleId(m.module_id)) return "install.module_id is not a root module id";
    for (const std::string &r : m.replaces)
      if (!IsRootModuleId(r)) return "install.replaces holds a text that is not a root module id";
    for (const ModuleModel &mm : m.models)
      if (mm.codenames.empty()) return "the model " + mm.name + " has no codename";
  } else if (m.method == "adb_apk") {
    if (!IsPackageName(m.package)) return "install.package is not an Android package name";
    if (!m.service.empty() && !IsServiceName(m.service)) return "install.service is not an Android service name";
    for (const ModuleModel &mm : m.models)
      if (mm.codenames.empty()) return "the model " + mm.name + " has no codename";
  } else if (!IsScriptPath(m.script)) {
    return "install.script is not a relative path";
  } else if (!m.relay_key.empty() && !IsOption(m.relay_key)) {
    return "install.relay_key is not an option name";
  }
  return std::string();
}

void LoadModuleFolder(const std::string &folder, std::vector<Module> &modules, std::vector<ModuleFault> &faults) {
  std::error_code ec;
  fs::path root = U8(folder);
  if (folder.empty() || !fs::is_directory(root, ec)) return;
  std::vector<std::string> names;
  for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code e2;
    if (!it->is_directory(e2)) continue;
    std::string name = FromPath(it->path().filename());
    if (name.empty() || name[0] == '.') continue;
    names.push_back(name);
  }
  std::sort(names.begin(), names.end());
  for (const std::string &name : names) {
    fs::path dir = root / U8(name);
    std::string dir_text = FromPath(dir), text, reason;
    Module m;
    if (!ReadFile(FromPath(dir / "headset.json"), text)) {
      faults.push_back({name, "the folder has no headset.json"});
      continue;
    }
    if (!ParseModule(text, m, &reason)) {
      faults.push_back({name, reason});
      continue;
    }
    std::vector<std::string> taken;
    for (const Module &x : modules) taken.push_back(x.id);
    reason = ModuleFaultOf(m, name, taken);
    if (reason.empty() && !fs::is_regular_file(dir / U8(m.file), ec)) reason = "the folder has no file " + m.file;
    if (!reason.empty()) {
      faults.push_back({name, reason});
      continue;
    }
    m.builtin = false;
    m.dir = dir_text;
    modules.push_back(m);
  }
}

const Module *ModuleForHeadset(const std::vector<Module> &modules, const std::string &device,
                               const std::string &model_name, std::string *model) {
  if (!device.empty())
    for (const Module &m : modules)
      for (const ModuleModel &mm : m.models)
        for (const std::string &c : mm.codenames)
          if (!c.empty() && StartsWith(device, c)) {
            if (model) *model = mm.name;
            return &m;
          }
  if (!model_name.empty())
    for (const Module &m : modules)
      for (const ModuleModel &mm : m.models)
        if (mm.name == model_name) {
          if (model) *model = mm.name;
          return &m;
        }
  return nullptr;
}

std::string ModelForHmd(const std::vector<Module> &modules, const std::string &hmd_text) {
  std::string text = AlnumLower(hmd_text);
  if (text.empty()) return std::string();
  std::string best;
  size_t best_len = 0;
  for (const Module &m : modules)
    for (const ModuleModel &mm : m.models)
      for (const std::string &n : mm.hmd_names) {
        std::string key = AlnumLower(n);
        if (key.empty() || key.size() <= best_len) continue;
        if (text.find(key) != std::string::npos) {
          best = mm.name;
          best_len = key.size();
        }
      }
  return best;
}

}  // namespace lhsync
