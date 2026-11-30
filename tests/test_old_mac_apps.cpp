// Earlier copies of a game's Mac app (rekit/old_mac_apps.h), with the Trash, the running check and the signature
// check standing in: nothing here reaches the system's Trash or a real Applications folder.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#if defined(__APPLE__)
#include <libproc.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

#include "check.h"
#include "rekit/manifest.h"
#include "rekit/old_mac_apps.h"
#include "rekit/test_build.h"

namespace fs = std::filesystem;

namespace {

void put(const fs::path& p, const std::string& text) {
  fs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary) << text;
}

fs::path fresh(const char* name) {
  const fs::path r = fs::path(REKIT_TEST_TMP) / "old-mac-apps" / name;
  std::error_code ec;
  fs::remove_all(r, ec);
  fs::create_directories(r);
  return r;
}

// An app as a release ships it: Info.plist, the program, its resources and their record.
fs::path app(const fs::path& in, const std::string& name, const std::string& id, const std::string& version, bool record = true) {
  const fs::path a = in / (name + ".app"), c = a / "Contents";
  put(c / "Info.plist", "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\n  <key>CFBundleIdentifier</key>"
                        "<string>" + id + "</string>\n  <key>CFBundleShortVersionString</key>\n  <string>" + version + "</string>\n</dict></plist>\n");
  put(c / "MacOS" / "mw3", "program " + version);
  put(c / "Resources" / "README.txt", "readme " + version);
  put(c / "Resources" / "data" / "rules.json", "{}");
  std::string err;
  if (record) EXPECT(rekit::write_manifest((c / "Resources").string(), {}, nullptr, &err));
  return a;
}

}  // namespace

TEST(old_mac_apps_versions_and_plists) {
  bool ok = false;
  EXPECT(rekit::compare_versions("v1.7.0", "v1.8.4", &ok) == -1 && ok);
  EXPECT(rekit::compare_versions("1.8.4", "v1.8.4", &ok) == 0 && ok);
  EXPECT(rekit::compare_versions("v1.8", "1.8.0", &ok) == 0 && ok);
  EXPECT(rekit::compare_versions("v1.10.0", "v1.9.9", &ok) == 1 && ok);
  rekit::compare_versions("v1.8.4-beta", "v1.8.4", &ok);
  EXPECT(!ok);
  rekit::compare_versions("", "1", &ok);
  EXPECT(!ok);
  std::string id, v;
  EXPECT(rekit::read_info_plist("<key>CFBundleIdentifier</key><string>com.x</string><key>CFBundleShortVersionString</key>\n <string>v2</string>", &id, &v) &&
         id == "com.x" && v == "v2");
  EXPECT(!rekit::read_info_plist("<key>CFBundleIdentifier</key><string>com.x</string>", &id, &v));
}

// Only an earlier, unchanged, not running copy of this game's own app goes to the Trash; everything else stays, said.
TEST(old_mac_apps_trash_only_earlier_unchanged_copies) {
  const fs::path apps = fresh("rule") / "Applications", home_apps = apps.parent_path() / "home" / "Applications";
  const std::string id = "com.owenmorgan.mw3rebuild";
  const fs::path older = app(apps, "MechWarrior 3", id, "v1.7.0"), same = app(home_apps, "MechWarrior 3", id, "v1.8.4"),
                 newer = app(apps, "MechWarrior 3 new", id, "v1.9.0"), other = app(apps, "Pirate's Moon", "com.owenmorgan.mw3pm", "v1.0.0"),
                 changed = app(apps, "MechWarrior 3 changed", id, "v1.6.0"), bare = app(apps, "MechWarrior 3 bare", id, "v1.5.0", false),
                 unsigned_ = app(apps, "MechWarrior 3 unsigned", id, "v1.6.1"), busy = app(apps, "MechWarrior 3 busy", id, "v1.6.2"),
                 odd = app(apps, "MechWarrior 3 beta", id, "beta"), stuck = app(apps, "MechWarrior 3 stuck", id, "v1.6.3"),
                 own = app(apps, "MechWarrior 3 own", id, "v1.8.4");
  put(changed / "Contents" / "Resources" / "README.txt", "edited");
  std::error_code ec;
  fs::create_directory_symlink(older, apps / "Linked.app", ec);
  std::vector<std::string> trashed;
  rekit::OldMacAppsGame g;
  g.bundle_id = id, g.version = "v1.8.4", g.own_app = (own / "Contents" / "MacOS").string();  // any path inside: the .app
  g.folders = {apps.string(), home_apps.string(), apps.string()};  // a folder named twice is looked at once
  g.trash = [&](const std::string& a, std::string* error) {
    if (fs::path(a) == stuck) return *error = "the volume is read-only", false;
    trashed.push_back(a);
    return true;
  };
  g.running = [&](const std::string& a) { return fs::path(a) == busy; };
  g.signature = [&](const std::string& a, std::string* why) { return fs::path(a) == unsigned_ ? (*why = "no signature", false) : true; };
  const std::vector<rekit::OldMacApp> r = rekit::trash_old_mac_apps(g);
  for (const rekit::OldMacApp& x : r) std::printf("  %s\n", rekit::old_mac_app_log(x).c_str());
  auto find = [&](const fs::path& a) {
    for (const rekit::OldMacApp& x : r)
      if (fs::path(x.app) == a) return &x;
    return static_cast<const rekit::OldMacApp*>(nullptr);
  };
  EXPECT(r.size() == 10);  // ours, each once; the other game's and the link not listed
  EXPECT(find(older) && find(older)->trashed && find(same) && find(same)->trashed);
  EXPECT(trashed == (std::vector<std::string>{older.string(), same.string()}) || trashed == (std::vector<std::string>{same.string(), older.string()}));
  EXPECT(find(newer) && !find(newer)->trashed && find(newer)->why.find("newer") == 0);
  EXPECT(!find(other) && !find(apps / "Linked.app"));
  EXPECT(find(changed) && find(changed)->why.find("README.txt") != std::string::npos);
  EXPECT(find(bare) && find(bare)->why == "no record of its files inside it");
  EXPECT(find(unsigned_) && find(unsigned_)->why == "no signature");
  EXPECT(find(busy) && find(busy)->why == "it is running");
  EXPECT(find(odd) && find(odd)->why.find("can't be compared") != std::string::npos && find(odd)->version == "beta");
  EXPECT(find(stuck) && !find(stuck)->trashed && find(stuck)->why.find("read-only") != std::string::npos);
  EXPECT(find(own) && find(own)->why == "this program's own app");
  // The stand-in Trash moved nothing: every app is still where it was.
  for (const fs::path& a : {older, same, newer, other, changed, bare, unsigned_, busy, odd, stuck, own}) EXPECT(fs::exists(a / "Contents" / "Info.plist"));
  EXPECT(fs::is_symlink(apps / "Linked.app"));
  const std::string note = rekit::old_mac_apps_note(r, "MechWarrior 3");
  std::printf("  %s\n", note.c_str());
  EXPECT(note.find("Earlier copies of MechWarrior 3 were moved to the Trash:") == 0 && note.find(older.string()) != std::string::npos);
  EXPECT(rekit::old_mac_apps_note({}, "MechWarrior 3").empty());
  // No bundle id or version of its own: nothing looked at.
  g.version.clear();
  trashed.clear();
  EXPECT(rekit::trash_old_mac_apps(g).empty() && trashed.empty());
}

// Where it looks by default: the Applications folders, a test build's stand-in in place of /Applications.
TEST(old_mac_apps_default_folders) {
  const std::vector<std::string> f = rekit::old_mac_app_folders();
  EXPECT(!f.empty() && f[0] == rekit::applications_folder() && f[0] != "/Applications");
#if defined(__APPLE__)
  // The system's checks, only reading: a made-up app is not running and has no signature.
  const fs::path a = app(fresh("system"), "Made Up", "com.example.made-up", "v1.0.0");
  rekit::OldMacAppsGame g;
  g.bundle_id = "com.example.made-up", g.version = "v2.0.0", g.folders = {a.parent_path().string()};
  g.trash = [](const std::string&, std::string* error) { return *error = "a check never uses the Trash", false; };
  const std::vector<rekit::OldMacApp> r = rekit::trash_old_mac_apps(g);
  EXPECT(r.size() == 1 && !r[0].trashed && r[0].why.find("signature") != std::string::npos);
  std::printf("  %s\n", r.empty() ? "" : rekit::old_mac_app_log(r[0]).c_str());
  // A program running from inside it (a copy of this test program, asleep: a copied system program is refused at
  // launch): kept while it runs, to the (stand-in) Trash once it ended. Never waited on without a limit.
  std::error_code ec;
  char self[PROC_PIDPATHINFO_MAXSIZE];
  EXPECT(proc_pidpath(getpid(), self, sizeof self) > 0);
  const fs::path runner = a / "Contents" / "MacOS" / "runner";
  fs::copy_file(self, runner, fs::copy_options::overwrite_existing, ec);
  EXPECT(!ec);
  std::vector<std::string> env_list = {"REKIT_TEST_SLEEP_SECONDS=20"};
  for (char** e = environ; *e; ++e)
    if (std::strncmp(*e, "REKIT_TEST_SLEEP_SECONDS=", 25) != 0) env_list.push_back(*e);
  std::vector<char*> envp;
  for (std::string& e : env_list) envp.push_back(e.data());
  envp.push_back(nullptr);
  const char* argv[] = {runner.c_str(), nullptr};
  pid_t pid = 0;
  EXPECT(posix_spawn(&pid, runner.c_str(), nullptr, nullptr, const_cast<char* const*>(argv), envp.data()) == 0 && pid > 0);
  auto ended_by = [&](int ms) {  // whether it has ended (reaped) within `ms`
    for (int t = 0; t < ms; t += 50) {
      if (waitpid(pid, nullptr, WNOHANG) == pid) return true;
      usleep(50 * 1000);
    }
    return false;
  };
  EXPECT(!ended_by(300));
  std::vector<std::string> trashed;
  g.signature = [](const std::string&, std::string*) { return true; };
  g.trash = [&](const std::string& p, std::string*) { return trashed.push_back(p), true; };
  const std::vector<rekit::OldMacApp> busy = rekit::trash_old_mac_apps(g);
  EXPECT(busy.size() == 1 && busy[0].why == "it is running" && trashed.empty());
  if (pid > 0) kill(pid, SIGKILL);  // ours, by its pid
  EXPECT(ended_by(5000));
  // (The record covers Contents/Resources; a program added in MacOS is the signature's to catch, stood in here.)
  const std::vector<rekit::OldMacApp> ended = rekit::trash_old_mac_apps(g);
  EXPECT(ended.size() == 1 && ended[0].trashed && trashed == std::vector<std::string>{a.string()});
#endif
}
