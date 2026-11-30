// Old installs no uninstaller points to (rekit/old_install.h; docs/plan-old-installs.md section 7's table): each
// fixture a folder built from a list, cleared or left by the rule. The registry is stood in for.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "check.h"
#include "rekit/hash.h"
#include "rekit/old_install.h"

namespace fs = std::filesystem;

namespace {

void put(const fs::path& p, const std::string& text) {
  fs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary) << text;
}

fs::path root(const char* name) {
  const fs::path r = fs::path(REKIT_TEST_TMP) / "old-install" / name;
  std::error_code ec;
  fs::remove_all(r, ec);
  fs::create_directories(r);
  return r;
}

// An old Setup's folder: the game's files (`files`, each "path" with its text the path itself), their record, the mark
// (game=<key>) and Inno's uninstaller files, as each is asked for.
struct Old {
  fs::path dir;
  std::vector<std::string> files = {"mw1r.exe", "SDL3.dll", "data/ui/hub.json", "data/rules/units.json", "licenses/MIT.txt"};
  bool record = true, mark = true, uninstaller = true;
  std::string key = "mw1r";
  std::vector<std::string> extra_lines;  // more record lines, as written
  void make() const {
    fs::create_directories(dir);
    std::string text;
    for (const std::string& f : files) {
      put(dir / f, f);
      text += rekit::sha256_hex(reinterpret_cast<const uint8_t*>(f.data()), f.size()) + "  " + f + "\n";
    }
    for (const std::string& l : extra_lines) text += l + "\n";
    if (record) put(dir / "rebuild-files.sha256", text);
    if (mark) put(dir / "rebuild-game-folder.txt", "# A game's folder\ngame=" + key + "\n");
    if (uninstaller) put(dir / "unins000.exe", "inno"), put(dir / "unins000.dat", "inno");
  }
};

rekit::OldInstallGame game_for(const std::vector<fs::path>& folders, std::vector<fs::path> registered = {}) {
  rekit::OldInstallGame g;
  g.key = "mw1r";
  for (const fs::path& f : folders) g.folders.push_back(f.string());
  g.registered = [registered] { return registered; };
  return g;
}

std::string sum_of(const std::string& s) { return rekit::sha256_hex(reinterpret_cast<const uint8_t*>(s.data()), s.size()); }

bool has(const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); }

std::vector<rekit::OldInstall> run(const rekit::OldInstallGame& g, const fs::path& own) {
  std::vector<rekit::OldInstall> r = rekit::clear_old_installs(g, own.string());
  for (const rekit::OldInstall& o : r) std::printf("  %s\n", rekit::old_install_log(o, "MechWarrior 1 Rebuild").c_str());
  return r;
}

}  // namespace

// Rows 1-3: every sum matching, the folder goes (log only); a changed file, a save, a cfg and a mods folder stay, said;
// the rest of ours goes, and the record, the uninstaller and the mark with it.
TEST(old_install_cleared_by_the_sums) {
  const fs::path base = root("sums"), own = base / "new";
  fs::create_directories(own);
  Old clean{base / "clean"};
  clean.make();
  Old used{base / "used"};
  used.make();
  put(used.dir / "data/ui/hub.json", "the player's own edit");
  put(used.dir / "GAME1.SAV", "a save"), put(used.dir / "MechWarrior.cfg", "cfg"), put(used.dir / "mods/big/x.dat", "mod");
  const std::vector<rekit::OldInstall> r = run(game_for({clean.dir, used.dir}), own);
  EXPECT(r.size() == 2);
  if (r.size() != 2) return;
  EXPECT(r[0].removed && !fs::exists(clean.dir) && !rekit::old_install_said(r[0]));
  EXPECT(rekit::old_install_words(r[0], "MW1") == "The earlier MW1 folder " + clean.dir.string() + " was removed.");
  EXPECT(!r[1].removed && rekit::old_install_said(r[1]));
  EXPECT(r[1].kept == std::vector<std::string>({"GAME1.SAV", "MechWarrior.cfg", "data/ui/hub.json", "mods/"}));
  for (const char* gone : {"mw1r.exe", "SDL3.dll", "data/rules", "licenses", "rebuild-files.sha256", "rebuild-game-folder.txt",
                           "unins000.exe", "unins000.dat"})
    EXPECT(!fs::exists(used.dir / gone));
  EXPECT(fs::exists(used.dir / "mods/big/x.dat") && fs::exists(used.dir / "GAME1.SAV"));
  EXPECT(rekit::old_install_words(r[1], "MW1") == "The earlier MW1 folder " + used.dir.string() +
                                                       " was cleared; these files in it are yours and stayed: GAME1.SAV, "
                                                       "MechWarrior.cfg, data/ui/hub.json, mods/.");
  // Once cleared it is no candidate any more (no uninstaller): nothing said at the next start.
  EXPECT(run(game_for({clean.dir, used.dir}), own).empty());
}

// Rows 4-6: what the game's settle step and carry-over didn't take stays: an install/ (never deleted here), a save
// beside the program; more than five named as "and N more".
TEST(old_install_never_takes_install_or_saves) {
  const fs::path base = root("install"), own = base / "new";
  fs::create_directories(own);
  Old o{base / "old"};
  o.make();
  put(o.dir / "install/rebuild-game-folder.txt", "game=mw1r\n"), put(o.dir / "install/BTECH.EXE", "the original");
  for (const char* s : {"A.GAM", "B.GAM", "C.GAM", "D.GAM", "E.GAM"}) put(o.dir / s, "save");
  const std::vector<rekit::OldInstall> r = run(game_for({o.dir}), own);
  EXPECT(r.size() == 1 && !r[0].removed && has(r[0].kept, "install/") && r[0].kept.size() == 6);
  EXPECT(fs::exists(o.dir / "install/BTECH.EXE") && fs::exists(o.dir / "A.GAM") && !fs::exists(o.dir / "mw1r.exe"));
  if (!r.empty()) EXPECT(rekit::old_install_words(r[0], "MW1").find("stayed: A.GAM, B.GAM, C.GAM, D.GAM, E.GAM, and 1 more.") != std::string::npos);
  // The settle step took install/ first: the rest is cleared and the folder goes.
  Old settled{base / "settled"};
  settled.make();
  const std::vector<rekit::OldInstall> s = run(game_for({settled.dir}), own);
  EXPECT(s.size() == 1 && s[0].removed && !fs::exists(settled.dir));
}

// A record line in install/ (always the player's) or in a folder the game names as the player's (mods, saves) is
// skipped and said, its file never removed even when its sum matches; any case of the folder's name; a file at the
// top with such a name is the record's as any other. The same for a record-less release's known names.
TEST(old_install_never_follows_a_line_into_the_players_folders) {
  const fs::path base = root("players"), own = base / "new";
  Old o{base / "old"};
  o.files = {"mw1r.exe", "install/BTECH.EXE", "Install/MW.INI", "mods/pack/a.dat", "Saves/GAME1.SAV", "mods.txt"};
  o.make();
  rekit::OldInstallGame g = game_for({o.dir});
  g.players = {"mods", "saves"};
  const std::vector<rekit::OldInstall> r = run(g, own);
  EXPECT(r.size() == 1);
  if (r.size() != 1) return;
  for (const char* f : {"install/BTECH.EXE", "Install/MW.INI", "mods/pack/a.dat", "Saves/GAME1.SAV"}) EXPECT(fs::exists(o.dir / f));
  EXPECT(!fs::exists(o.dir / "mw1r.exe") && !fs::exists(o.dir / "mods.txt"));
  EXPECT(has(r[0].skipped, "install/BTECH.EXE: in install/, the player's") && has(r[0].skipped, "Install/MW.INI: in Install/, the player's") &&
         has(r[0].skipped, "mods/pack/a.dat: in mods/, the player's") && has(r[0].skipped, "Saves/GAME1.SAV: in Saves/, the player's"));
  EXPECT(has(r[0].kept, "install/") && has(r[0].kept, "mods/") && has(r[0].kept, "Saves/") && rekit::old_install_said(r[0]));
  // By name: the same.
  Old n{base / "names"};
  n.record = false, n.mark = false;
  n.files = {"mw1r.exe", "install/BTECH.EXE"};
  n.make();
  g.folders = {n.dir.string()};
  for (const char* f : {"mw1r.exe", "install/BTECH.EXE"}) g.known_files.push_back({sum_of(f), f});
  const std::vector<rekit::OldInstall> b = run(g, own);
  EXPECT(b.size() == 1 && fs::exists(n.dir / "install/BTECH.EXE") && !fs::exists(n.dir / "mw1r.exe"));
}

// Rows 7-9: untouched: a zip copy that has run (record and mark, no unins000.*), a registered InstallLocation, this
// install's folder (and one around it or inside it), another game's folder, a Setup's with nothing to go by.
TEST(old_install_leaves_what_isnt_an_old_setup) {
  const fs::path base = root("untouched"), own = base / "new";
  Old zip{base / "zip"};
  zip.uninstaller = false;
  zip.make();
  Old registered{base / "registered"};
  registered.make();
  Old self{own};
  self.make();
  Old around{base / "around"};
  around.make();
  const fs::path own_inside = around.dir / "nested";
  Old other{base / "other"};
  other.key = "chi";
  other.make();
  Old bare{base / "bare"};
  bare.record = false;
  bare.make();
  rekit::OldInstallGame g = game_for({zip.dir, registered.dir, own, other.dir, bare.dir}, {registered.dir / "."});
  EXPECT(run(g, own).empty());
  EXPECT(run(game_for({around.dir}), own_inside).empty());
  for (const Old* o : {&zip, &registered, &self, &around, &other, &bare})
    EXPECT(fs::exists(o->dir / "mw1r.exe") && fs::exists(o->dir / "rebuild-game-folder.txt"));
  // The same registered folder through the default reader's way of being given: a different spelling of one place.
  rekit::OldInstallGame g2 = game_for({registered.dir}, {fs::path(registered.dir.string() + "/")});
  EXPECT(run(g2, own).empty() && fs::exists(registered.dir / "mw1r.exe"));
}

// Rows 10-11: a link is never followed: one named by the record, one on the way to a record's file, the folder itself
// a link; a record line leaving the folder is skipped and said in the log.
TEST(old_install_follows_no_link_and_no_line_out) {
  const fs::path base = root("links"), own = base / "new";
  const fs::path outside = base / "outside";
  put(outside / "mw1r.exe", "mw1r.exe"), put(outside / "data/rules/units.json", "data/rules/units.json");
  Old o{base / "old"};
  o.files = {"mw1r.exe", "SDL3.dll"};
  o.extra_lines = {"0000000000000000000000000000000000000000000000000000000000000000  ../outside/mw1r.exe",
                   "0000000000000000000000000000000000000000000000000000000000000000  /abs/x",
                   "0000000000000000000000000000000000000000000000000000000000000000  C:/x",
                   "0000000000000000000000000000000000000000000000000000000000000000  ..\\outside\\mw1r.exe",
                   "not a line at all"};
  o.make();
  std::error_code ec;
  // mw1r.exe's sum is the record's, but the folder holds a link to the outside copy in its place.
  fs::remove(o.dir / "mw1r.exe");
  fs::create_symlink(outside / "mw1r.exe", o.dir / "mw1r.exe", ec);
  const bool links = !ec;
  if (!links) std::printf("  no links on this system (%s): the link cases are not run\n", ec.message().c_str());
  {
    std::string text;
    for (const std::string& f : {std::string("mw1r.exe"), std::string("SDL3.dll"), std::string("data/rules/units.json")})
      text += rekit::sha256_hex(reinterpret_cast<const uint8_t*>(f.data()), f.size()) + "  " + f + "\n";
    for (const std::string& l : o.extra_lines) text += l + "\n";
    put(o.dir / "rebuild-files.sha256", text);
  }
  if (links) fs::create_directory_symlink(outside / "data", o.dir / "data", ec);
  const std::vector<rekit::OldInstall> r = run(game_for({o.dir}), own);
  EXPECT(r.size() == 1);
  if (r.size() != 1) return;
  EXPECT(fs::exists(outside / "mw1r.exe") && fs::exists(outside / "data/rules/units.json"));
  EXPECT(has(r[0].skipped, "../outside/mw1r.exe: leaves the folder") && has(r[0].skipped, "/abs/x: leaves the folder") &&
         has(r[0].skipped, "C:/x: leaves the folder") && has(r[0].skipped, "..\\outside\\mw1r.exe: leaves the folder") &&
         has(r[0].skipped, "not a line at all: not a record line"));
  EXPECT(!fs::exists(o.dir / "SDL3.dll"));
  if (links) {
    EXPECT(has(r[0].skipped, "mw1r.exe: a link, not followed") && has(r[0].skipped, "data/rules/units.json: a link, not followed"));
    EXPECT(fs::is_symlink(fs::symlink_status(o.dir / "mw1r.exe")) && has(r[0].kept, "mw1r.exe") && has(r[0].kept, "data"));
    // The folder itself a link to an old Setup's folder: not looked at.
    Old real{base / "real"};
    real.make();
    fs::create_directory_symlink(real.dir, base / "alias", ec);
    EXPECT(!ec && run(game_for({base / "alias"}), own).empty() && fs::exists(real.dir / "mw1r.exe"));
  }
}

// Row 12: a folder this user can't write (all users, a standard user): nothing lost, said, tried again next start.
TEST(old_install_unwritable_is_said_and_retried) {
#if defined(_WIN32)
  std::printf("  Windows: the run as a standard user is the Setup twins' (normal-user run); not here\n");
#else
  if (geteuid() == 0) {
    std::printf("  root writes anywhere: not run\n");
    return;
  }
  const fs::path base = root("locked"), own = base / "new";
  Old o{base / "old"};
  o.make();
  chmod(o.dir.c_str(), 0555), chmod((o.dir / "data").c_str(), 0555), chmod((o.dir / "data/ui").c_str(), 0555);
  std::vector<rekit::OldInstall> r = run(game_for({o.dir}), own);
  EXPECT(r.size() == 1 && r[0].retry && rekit::old_install_said(r[0]) && !r[0].removed);
  EXPECT(fs::exists(o.dir / "rebuild-files.sha256") && fs::exists(o.dir / "unins000.dat") && fs::exists(o.dir / "mw1r.exe"));
  if (!r.empty())
    EXPECT(rekit::old_install_words(r[0], "MW1") == "The earlier MW1 folder " + o.dir.string() +
                                                        " can't be cleared without an administrator; it will be tried again at the next start.");
  chmod(o.dir.c_str(), 0755), chmod((o.dir / "data").c_str(), 0755), chmod((o.dir / "data/ui").c_str(), 0755);
  r = run(game_for({o.dir}), own);
  EXPECT(r.size() == 1 && r[0].removed && !fs::exists(o.dir));
#endif
}

// A record that is there but can't be read (no rights here; on Windows held open with no sharing, as a scanner's lock):
// the folder left whole, the uninstaller and the mark too (an empty read once took them and kept the rest), said once
// on the screen and in the log each start; cleared once it reads, and forgotten.
TEST(old_install_unreadable_record_is_left_and_said) {
  const fs::path base = root("unreadable"), own = base / "new";
  Old o{base / "old"};
  o.make();
  const fs::path record = o.dir / "rebuild-files.sha256";
#if defined(_WIN32)
  HANDLE lock = CreateFileW(record.wstring().c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  EXPECT(lock != INVALID_HANDLE_VALUE);
#else
  if (geteuid() == 0) {
    std::printf("  root reads anything: not run\n");
    return;
  }
  chmod(record.c_str(), 0000);
#endif
  std::vector<rekit::OldInstall> r = run(game_for({o.dir}), own);
  EXPECT(r.size() == 1 && !r[0].removed && !r[0].retry && !r[0].by_name && r[0].kept.empty() && rekit::old_install_said(r[0]));
  if (r.size() == 1)
    EXPECT(rekit::old_install_words(r[0], "MW1") == "The earlier MW1 folder " + o.dir.string() +
                                                        " couldn't be cleared: its record, rebuild-files.sha256, can't be read; nothing in it was touched.");
  for (const std::string& f : o.files) EXPECT(fs::exists(o.dir / f));
  EXPECT(fs::exists(o.dir / "unins000.dat") && fs::exists(o.dir / "unins000.exe") && fs::exists(o.dir / "rebuild-game-folder.txt"));
  // Said once on the screen (kOldInstallsSaid), the log's line every start.
  const fs::path user = base / "user";
  EXPECT(rekit::old_install_note(user.string(), r, "MW1") == rekit::old_install_words(r[0], "MW1"));
  const std::vector<rekit::OldInstall> again = run(game_for({o.dir}), own);
  EXPECT(again.size() == 1 && !again[0].error.empty() && rekit::old_install_note(user.string(), again, "MW1").empty());
  if (again.size() == 1) EXPECT(rekit::old_install_log(again[0], "MW1").find("can't be read") != std::string::npos);
#if defined(_WIN32)
  if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
#else
  chmod(record.c_str(), 0644);
#endif
  EXPECT(fs::exists(record));
  r = run(game_for({o.dir}), own);
  EXPECT(r.size() == 1 && r[0].removed && !fs::exists(o.dir));
  EXPECT(rekit::old_install_note(user.string(), r, "MW1").empty() && !fs::exists(user / rekit::kOldInstallsSaid));
}

// Row 13: a release that wrote no record (mw1r 1.0.0-1.0.2): by name AND sum, from the game's known-files table (every
// sum a name shipped with, across those releases), beside its unins000.exe or unins000.dat. An edited file stays.
TEST(old_install_by_name_and_sum_without_a_record) {
  const fs::path base = root("names"), own = base / "new";
  Old o{base / "old"};
  o.record = false, o.mark = false;
  o.make();  // each file's text is its own name
  put(o.dir / "GAME1.SAV", "a save");
  put(o.dir / "data/ui/hub.json", "hub as 1.0.1 shipped it");  // another release's sum for the same name
  put(o.dir / "licenses/MIT.txt", "the player's own edit");
  std::string table = "# mw1r 1.0.0-1.0.2\n\n";
  for (const char* n : {"mw1r.exe", "SDL3.dll", "data/ui/hub.json", "data/rules/units.json", "licenses/MIT.txt", "README.txt"})
    table += sum_of(n) + "  " + n + "\r\n";
  table += sum_of("hub as 1.0.1 shipped it") + " *data/ui/hub.json\n";
  rekit::OldInstallGame g = game_for({o.dir});
  std::string why;
  EXPECT(rekit::parse_known_files(table, &g.known_files, &why) && g.known_files.size() == 7);
  const std::vector<rekit::OldInstall> r = run(g, own);
  EXPECT(r.size() == 1);
  if (r.size() != 1) return;
  EXPECT(r[0].by_name && r[0].kept == std::vector<std::string>({"GAME1.SAV", "licenses/MIT.txt"}));
  EXPECT(!fs::exists(o.dir / "mw1r.exe") && !fs::exists(o.dir / "data") && !fs::exists(o.dir / "unins000.exe"));
  EXPECT(rekit::old_install_log(r[0], "MW1").find("(by name and sum: no record)") != std::string::npos);
  // Only the .dat of Inno's files: still a Setup's, cleared the same way; with no table, untouched.
  Old dat{base / "dat"};
  dat.record = false, dat.mark = false;
  dat.make();
  fs::remove(dat.dir / "unins000.exe");
  EXPECT(run(game_for({dat.dir}), own).empty() && fs::exists(dat.dir / "mw1r.exe"));
  g.folders = {dat.dir.string()};
  const std::vector<rekit::OldInstall> d = run(g, own);
  EXPECT(d.size() == 1 && d[0].removed && !fs::exists(dat.dir));
  // A zip copy (no unins000.*): untouched however the table names its files.
  Old zip{base / "zip"};
  zip.record = false, zip.uninstaller = false;
  zip.make();
  g.folders = {zip.dir.string()};
  EXPECT(run(g, own).empty() && fs::exists(zip.dir / "mw1r.exe"));
}

// The table is strict, being shipped: a line not "<sha256>  <name>", or a name safe_relative would change, refuses it
// whole, saying the line.
TEST(old_install_known_files_table_is_strict) {
  const std::string ok = sum_of("a") + "  data/a.txt\n";
  std::vector<rekit::ManifestEntry> got;
  std::string why;
  EXPECT(rekit::parse_known_files("# only comments\n\n", &got, &why) && got.empty());
  EXPECT(rekit::parse_known_files(ok + "# c\n" + std::string(64, 'A') + "  b\n", &got, &why) && got.size() == 2 && got[1].sha256 == std::string(64, 'a'));
  for (const std::string& bad : {std::string("not a line\n"), sum_of("x") + " data/x\n", sum_of("x") + "  ../x\n", sum_of("x") + "  data\\x\n",
                                 sum_of("x") + "  /abs\n", sum_of("x") + "  C:/x\n", sum_of("x") + "  a//b\n", std::string(63, 'a') + "g  x\n"}) {
    got = {{"keep", "me"}};
    EXPECT(!rekit::parse_known_files(ok + bad, &got, &why) && got.empty() && why.rfind("line 2: ", 0) == 0);
  }
}

// The program record's folder is a candidate too (once, however often it's named); another game's record is not.
TEST(old_install_from_the_program_record) {
  const fs::path base = root("record"), own = base / "new", user = base / "user";
  Old o{base / "old"};
  o.make();
  put(user / "rebuild-program.txt", "# where\ngame=mw1r\nprogram=" + (o.dir / "mw1r.exe").string() + "\nversion=mw1r-v1.1.0\n");
  rekit::OldInstallGame g = game_for({o.dir});
  g.user_folder = user.string();
  const std::vector<rekit::OldInstall> r = run(g, own);
  EXPECT(r.size() == 1 && r[0].removed);
  Old again{base / "again"};
  again.make();
  put(user / "rebuild-program.txt", "game=chi\nprogram=" + (again.dir / "mw1r.exe").string() + "\n");
  g.folders.clear();
  EXPECT(run(g, own).empty() && fs::exists(again.dir / "mw1r.exe"));
  put(user / "rebuild-program.txt", "game=mw1r\nprogram=" + (again.dir / "mw1r.exe").string() + "\n");
  EXPECT(run(g, own).size() == 1 && !fs::exists(again.dir));
}

// The registry reader: nothing off Windows; on Windows an AppId no Setup used has no entry. REKIT_TEST_APPID and
// REKIT_TEST_APPID_AT (a Windows run's stand-in uninstall entry under HKCU, made and removed by the run): read back.
TEST(old_install_registry_reader) {
  const std::vector<fs::path> none = rekit::registered_install_locations({"{00000000-0000-0000-0000-000000000000}"});
  EXPECT(none.empty());
  const char* id = std::getenv("REKIT_TEST_APPID");
  const char* at = std::getenv("REKIT_TEST_APPID_AT");
  if (!id || !at) return;
  const std::vector<fs::path> found = rekit::registered_install_locations({id});
  std::printf("  %s: %zu entries\n", id, found.size());
  EXPECT(!found.empty() && std::all_of(found.begin(), found.end(), [&](const fs::path& p) { return p == fs::path(at); }));
  // And a candidate there is left alone through the real reader.
  Old o{fs::path(at)};
  o.make();
  rekit::OldInstallGame g;
  g.key = "mw1r", g.folders = {at}, g.app_ids = {id};
  EXPECT(run(g, fs::path(REKIT_TEST_TMP) / "new").empty() && fs::exists(o.dir / "mw1r.exe"));
  g.app_ids.clear();  // the same folder, its entry not the game's: cleared
  EXPECT(run(g, fs::path(REKIT_TEST_TMP) / "new").size() == 1 && !fs::exists(o.dir));
}

// Windows: a junction (a reparse point std::filesystem doesn't call a link) is never followed either: the folder
// itself one, or one inside it on the way to a record's file. Made with mklink /J, which needs no administrator.
TEST(old_install_follows_no_junction) {
#if !defined(_WIN32)
  std::printf("  junctions are Windows': not here\n");
#else
  const fs::path base = root("junctions"), own = base / "new";
  const fs::path outside = base / "outside";
  put(outside / "rules/units.json", "data/rules/units.json");
  auto junction = [](const fs::path& at, const fs::path& to) {
    const std::wstring cmd = L"cmd /c mklink /J \"" + at.wstring() + L"\" \"" + to.wstring() + L"\" >nul";
    return _wsystem(cmd.c_str()) == 0;
  };
  Old o{base / "old"};
  o.files = {"mw1r.exe", "data/rules/units.json"};
  o.make();
  fs::remove_all(o.dir / "data");
  EXPECT(junction(o.dir / "data", outside));
  Old real{base / "real"};
  real.make();
  EXPECT(junction(base / "alias", real.dir));
  EXPECT(run(game_for({base / "alias"}), own).empty() && fs::exists(real.dir / "mw1r.exe"));
  const std::vector<rekit::OldInstall> r = run(game_for({o.dir}), own);
  EXPECT(r.size() == 1 && fs::exists(outside / "rules/units.json") && !fs::exists(o.dir / "mw1r.exe"));
  if (r.size() == 1) EXPECT(has(r[0].skipped, "data/rules/units.json: a link, not followed") && has(r[0].kept, "data"));
  std::error_code ec;
  fs::remove(o.dir / "data", ec), fs::remove(base / "alias", ec);  // the junctions themselves, not what they point to
#endif
}

// The start note's words (old_install_note): each folder the screen speaks for, together; a clean removal never; a
// retry said once (kept in rekit-old-installs.txt), quiet at the next start, and forgotten once it isn't a retry.
TEST(old_install_note_says_a_retry_once) {
  const fs::path user = root("note") / "user";
  rekit::OldInstall gone, kept, locked;
  gone.dir = "C:/Old/A", gone.removed = true;
  kept.dir = "C:/Old/B", kept.kept = {"GAME1.SAV"};
  locked.dir = "C:/Old/C", locked.retry = true, locked.error = "mw1r.exe: Access is denied.";
  const fs::path file = user / rekit::kOldInstallsSaid;
  std::string n = rekit::old_install_note(user.string(), {gone, kept, locked}, "MW1");
  std::printf("  first: %s\n", n.c_str());
  EXPECT(n == rekit::old_install_words(kept, "MW1") + " " + rekit::old_install_words(locked, "MW1"));
  EXPECT(fs::exists(file));
  n = rekit::old_install_note(user.string(), {locked}, "MW1");  // the next start: the same retry, quiet
  EXPECT(n.empty() && fs::exists(file));
  rekit::OldInstall locked_too = locked;
  locked_too.dir = "C:/Old/D";
  n = rekit::old_install_note(user.string(), {locked, locked_too}, "MW1");  // a new retry: said; the old one quiet
  EXPECT(n == rekit::old_install_words(locked_too, "MW1"));
  n = rekit::old_install_note(user.string(), {locked_too}, "MW1");  // C cleared since (no result): forgotten
  EXPECT(n.empty() && fs::exists(file));
  n = rekit::old_install_note(user.string(), {locked}, "MW1");  // C a retry again: said again, as new
  EXPECT(n == rekit::old_install_words(locked, "MW1"));
  n = rekit::old_install_note(user.string(), {gone}, "MW1");  // no retry left: the file goes
  EXPECT(n.empty() && !fs::exists(file));
  // No user folder: nothing kept, a retry said each time.
  EXPECT(rekit::old_install_note("", {locked}, "MW1") == rekit::old_install_note("", {locked}, "MW1") &&
         !rekit::old_install_note("", {locked}, "MW1").empty());
  // Nothing at all: nothing said, no file made.
  EXPECT(rekit::old_install_note(user.string(), {}, "MW1").empty() && !fs::exists(file));
}
