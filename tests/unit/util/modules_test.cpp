#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

#include "core/util/modules.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync;
namespace fs = std::filesystem;

namespace {

struct TempDir {
  fs::path path;
  TempDir() {
    std::random_device rd;
    path = fs::temp_directory_path() / ("lhsync-modules-" + std::to_string(rd()) + std::to_string(rd()));
    fs::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
  void Add(const char *folder, const std::string &manifest, const char *file = nullptr) const {
    fs::create_directories(path / folder);
    if (!manifest.empty()) std::ofstream(path / folder / "headset.json", std::ios::binary) << manifest;
    if (file) std::ofstream(path / folder / file, std::ios::binary) << "x";
  }
};

const char kRootModule[] =
    R"({"id": "example", "name": "Example", "version": "0.3.1", "author": "someone", "note": "Needs root.",
        "models": [{"name": "Example One", "codenames": ["exone"], "hmd_names": ["Example-One", "ex1"]},
                   {"name": "Example Two", "codenames": ["extwo", "ex2"], "hmd_names": ["exampletwo"]}],
        "install": {"method": "adb_root_module", "file": "part.zip", "module_id": "example_part",
                    "replaces": ["old.part"]}})";

Module Parsed(const std::string &json) {
  Module m;
  std::string error;
  REQUIRE_MESSAGE(ParseModule(json, m, &error), error);
  return m;
}

// kRootModule with one text replaced.
std::string With(const std::string &from, const std::string &to) {
  std::string s = kRootModule;
  size_t p = s.find(from);
  REQUIRE(p != std::string::npos);
  return s.replace(p, from.size(), to);
}

}  // namespace

TEST_CASE("modules: fields of a manifest") {
  Module m = Parsed(kRootModule);
  CHECK(m.id == "example");
  CHECK(m.name == "Example");
  CHECK(m.Title() == "Example");
  CHECK(m.version == "0.3.1");
  CHECK(m.author == "someone");
  CHECK(m.note == "Needs root.");
  REQUIRE(m.models.size() == 2);
  CHECK(m.models[1].name == "Example Two");
  CHECK(m.models[1].codenames == std::vector<std::string>{"extwo", "ex2"});
  CHECK(m.models[0].hmd_names == std::vector<std::string>{"Example-One", "ex1"});
  CHECK(m.method == "adb_root_module");
  CHECK(m.file == "part.zip");
  CHECK(m.module_id == "example_part");
  CHECK(m.replaces == std::vector<std::string>{"old.part"});
  CHECK(m.Installable());
  CHECK_FALSE(m.builtin);

  // Without a name the title joins the model names; without models it is the id.
  Module n = Parsed(With("\"name\": \"Example\", ", ""));
  CHECK(n.Title() == "Example One, Example Two");
  CHECK(Parsed(R"({"id": "bare"})").Title() == "bare");
  CHECK_FALSE(Parsed(R"({"id": "x"})").Installable());

  Module bad;
  std::string error;
  CHECK_FALSE(ParseModule("{\n \"id\": \"a\",\n oops\n}", bad, &error));
  CHECK(error == "headset.json does not parse at line 3");
  CHECK_FALSE(ParseModule("[1, 2]", bad, &error));
  CHECK(error == "headset.json holds no object");
}

TEST_CASE("modules: the built-in list takes the given version") {
  const HeadsetManifest list[] = {{"one", R"({"id": "one", "models": [{"name": "One"}]})"},
                                  {"two", R"({"id": "two", "version": "7", "models": [{"name": "Two"}]})"},
                                  {"bad", "not json"},
                                  {nullptr, nullptr}};
  std::vector<Module> all = BuiltinModules(list, 3, "2.0.0");
  REQUIRE(all.size() == 2);
  CHECK(all[0].builtin);
  CHECK(all[0].version == "2.0.0");
  CHECK(all[1].version == "7");
}

TEST_CASE("modules: rules of a module of the modules folder") {
  const std::vector<std::string> none;
  CHECK(ModuleFaultOf(Parsed(kRootModule), "example", none).empty());
  CHECK(ModuleFaultOf(Parsed(kRootModule), "other", none) == "id \"example\" differs from the folder name");
  CHECK(ModuleFaultOf(Parsed(kRootModule), "example", {"quest", "example"}) == "a module with the id example exists");
  CHECK(ModuleFaultOf(Parsed(R"({"version": "1"})"), "x", none) == "headset.json has no id");
  CHECK(ModuleFaultOf(Parsed(With("\"id\": \"example\"", "\"id\": \"Example\"")), "Example", none) ==
        "id is not a lower-case identifier ([a-z][a-z0-9_]*)");
  CHECK(ModuleFaultOf(Parsed(With("\"version\": \"0.3.1\", ", "")), "example", none) == "headset.json has no version");
  CHECK(ModuleFaultOf(Parsed(R"({"id": "example", "version": "1"})"), "example", none) ==
        "headset.json has no models");
  CHECK(ModuleFaultOf(Parsed(With("\"name\": \"Example Two\", ", "")), "example", none) == "a model has no name");
  CHECK(ModuleFaultOf(Parsed(With("Needs root.", std::string(121, 'n'))), "example", none) ==
        "note has over 120 bytes");
  CHECK(ModuleFaultOf(Parsed(With("Needs root.", "one\\ntwo")), "example", none) == "note holds a line break");
  CHECK(ModuleFaultOf(Parsed(With("adb_root_module", "external")), "example", none) ==
        "install.method \"external\" is not adb_root_module, adb_apk or ssh_script");
  CHECK(ModuleFaultOf(Parsed(With("\"method\": \"adb_root_module\", ", "")), "example", none) ==
        "headset.json has no install.method");
  CHECK(ModuleFaultOf(Parsed(With("part.zip", "../part.zip")), "example", none) == "install.file is not a file name");
  CHECK(ModuleFaultOf(Parsed(With("part.zip", "sub/part.zip")), "example", none) == "install.file is not a file name");
  CHECK(ModuleFaultOf(Parsed(With("example_part", "bad id; rm -rf /")), "example", none) ==
        "install.module_id is not a root module id");
  CHECK(ModuleFaultOf(Parsed(With("old.part", "x'y")), "example", none) ==
        "install.replaces holds a text that is not a root module id");
  CHECK(ModuleFaultOf(Parsed(With("[\"exone\"]", "[]")), "example", none) == "the model Example One has no codename");

  const char kSsh[] = R"({"id": "ex_ssh", "version": "1", "models": [{"name": "Ex", "hmd_names": ["ex"]}],
                          "install": {"method": "ssh_script", "file": "part.tar.gz", "script": "part/install.sh"}})";
  CHECK(ModuleFaultOf(Parsed(kSsh), "ex_ssh", none).empty());
  for (const char *script : {"/abs/install.sh", "a/../install.sh", "install.sh; reboot", ""}) {
    std::string s = kSsh;
    s.replace(s.find("part/install.sh"), 15, script);
    CHECK_MESSAGE(ModuleFaultOf(Parsed(s), "ex_ssh", none) == "install.script is not a relative path", script);
  }

  // install.relay_key: the option of the script that takes a relay key.
  CHECK(Parsed(kSsh).relay_key.empty());
  std::string with_key = kSsh;
  with_key.replace(with_key.find("\"script\""), 8, "\"relay_key\": \"--relay-key-file\", \"script\"");
  CHECK(Parsed(with_key).relay_key == "--relay-key-file");
  CHECK(ModuleFaultOf(Parsed(with_key), "ex_ssh", none).empty());
  for (const char *option : {"relay-key", "-k", "--", "--Relay", "--relay key", "--relay;reboot"}) {
    std::string s = with_key;
    s.replace(s.find("--relay-key-file"), 16, option);
    CHECK_MESSAGE(ModuleFaultOf(Parsed(s), "ex_ssh", none) == "install.relay_key is not an option name", option);
  }

  const char kApk[] = R"({"id": "ex_apk", "version": "1",
                          "models": [{"name": "Ex Apk", "codenames": ["exapk"]}],
                          "install": {"method": "adb_apk", "file": "part.apk",
                                      "package": "io.github.lhsync.ex", "service": ".SyncService"}})";
  Module apk = Parsed(kApk);
  CHECK(apk.Installable());
  CHECK(apk.package == "io.github.lhsync.ex");
  CHECK(apk.service == ".SyncService");
  CHECK(ModuleFaultOf(apk, "ex_apk", none).empty());
  for (const char *pkg : {"", "single", "io..bad", "io.bad;rm"}) {
    std::string s = kApk;
    s.replace(s.find("io.github.lhsync.ex"), 19, pkg);
    CHECK_MESSAGE(ModuleFaultOf(Parsed(s), "ex_apk", none) == "install.package is not an Android package name", pkg);
  }
  for (const char *svc : {"..Bad", ".Bad;rm", "bad/svc"}) {
    std::string s = kApk;
    s.replace(s.find(".SyncService"), 12, svc);
    CHECK_MESSAGE(ModuleFaultOf(Parsed(s), "ex_apk", none) == "install.service is not an Android service name", svc);
  }
}

TEST_CASE("modules: a modules folder") {
  TempDir d;
  std::vector<Module> modules;
  std::vector<ModuleFault> faults;
  // An absent folder gives nothing.
  LoadModuleFolder((d.path / "absent").u8string(), modules, faults);
  CHECK(modules.empty());
  CHECK(faults.empty());

  d.Add("example", kRootModule, "part.zip");
  d.Add("b_nofile", With("\"id\": \"example\"", "\"id\": \"b_nofile\""));
  d.Add("c_empty", "");
  d.Add("a_first", With("\"id\": \"example\"", "\"id\": \"a_first\""), "part.zip");
  d.Add(".hidden", "junk");
  std::ofstream(d.path / "note.txt") << "a file, not a folder";

  Module builtin;
  builtin.id = "quest";
  builtin.builtin = true;
  modules.push_back(builtin);
  LoadModuleFolder(d.path.u8string(), modules, faults);
  REQUIRE(modules.size() == 3);
  CHECK(modules[1].id == "a_first");  // folder-name order
  CHECK(modules[2].id == "example");
  CHECK_FALSE(modules[2].builtin);
  CHECK(fs::path(fs::u8path(modules[2].dir)) == d.path / "example");
  REQUIRE(faults.size() == 2);
  CHECK(faults[0].folder == "b_nofile");
  CHECK(faults[0].reason == "the folder has no file part.zip");
  CHECK(faults[1].folder == "c_empty");
  CHECK(faults[1].reason == "the folder has no headset.json");

  // A second module with an id in use is refused.
  d.Add("quest", With("\"id\": \"example\"", "\"id\": \"quest\""), "part.zip");
  std::vector<Module> again = {builtin};
  faults.clear();
  LoadModuleFolder(d.path.u8string(), again, faults);
  CHECK(again.size() == 3);
  bool refused = false;
  for (const ModuleFault &f : faults) refused = refused || (f.folder == "quest" && f.reason == "a module with the id quest exists");
  CHECK(refused);
}

TEST_CASE("modules: the module of a headset and the model of an HMD") {
  std::vector<Module> all = {Parsed(kRootModule)};
  Module other = Parsed(R"({"id": "other", "models": [{"name": "Other", "codenames": ["oth"], "hmd_names": ["one"]}]})");
  all.push_back(other);
  std::string model;
  const Module *m = ModuleForHeadset(all, "extwo_v3", "", &model);
  REQUIRE(m);
  CHECK(m->id == "example");
  CHECK(model == "Example Two");
  CHECK(ModuleForHeadset(all, "unknown", "") == nullptr);
  // Without a codename the model name decides.
  m = ModuleForHeadset(all, "", "Other", &model);
  REQUIRE(m);
  CHECK(m->id == "other");
  // A codename no module holds falls back to the model name.
  m = ModuleForHeadset(all, "unknown", "Example One", &model);
  REQUIRE(m);
  CHECK(model == "Example One");

  // The longest hmd_names entry that the reduced text holds.
  CHECK(ModelForHmd(all, "Vendor EXAMPLE one HMD") == "Example One");
  CHECK(ModelForHmd(all, "some one else") == "Other");
  CHECK(ModelForHmd(all, "example two") == "Example Two");
  CHECK(ModelForHmd(all, "nothing").empty());
  CHECK(ModelForHmd(all, "").empty());
}
