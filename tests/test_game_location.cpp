// The family folder (DESIGN.md, Where a game lives): battletech-root.txt, the root a game defaults to, which runs may
// record it, where a game's folder L is per kind, the loose Mac app's move, and the release names from the catalog.
#include <cstdlib>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#if !defined(_WIN32)
#include <unistd.h>
#endif

#include "check.h"
#include "rekit/family_folder.h"
#include "rekit/family_root.h"
#include "rekit/game_folder.h"
#include "rekit/game_location.h"
#include "rekit/manifest.h"
#include "rekit/test_build.h"
#include "rekit/update.h"

namespace fs = std::filesystem;

namespace {

void put(const fs::path& p, const std::string& text) {
  fs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary) << text;
}
std::string read(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

// The process environment (std::getenv, which the kit's core reads), put back after.
struct ProcessEnv {
  std::vector<std::pair<std::string, std::string>> was;
  std::vector<std::string> unset;
  static void raw(const std::string& n, const char* v) {
#if defined(_WIN32)
    _putenv_s(n.c_str(), v ? v : "");
#else
    if (v) setenv(n.c_str(), v, 1);
    else unsetenv(n.c_str());
#endif
  }
  void set(const char* name, const std::string& value) {
    if (const char* v = std::getenv(name)) was.push_back({name, v});
    else unset.push_back(name);
    raw(name, value.c_str());
  }
  void clear(const char* name) {
    if (const char* v = std::getenv(name)) was.push_back({name, v}), raw(name, nullptr);
  }
  ~ProcessEnv() {
    for (const auto& [n, v] : was) raw(n, v.c_str());
    for (const std::string& n : unset) raw(n, nullptr);
  }
};

// A home of the test's own: the family's settings and default roots all under `home`.
void own_home(ProcessEnv& env, const fs::path& home) {
  env.set("HOME", home.string());
  env.set("XDG_DATA_HOME", (home / "share").string());
  env.set("APPDATA", (home / "Roaming").string());
  env.set("LOCALAPPDATA", (home / "Local").string());
  env.set("ProgramFiles", (home / "Program Files").string());
  env.set("REKIT_APPLICATIONS", (home / "Applications-shared").string());
  env.set("RE_KIT_TEST", "1");  // the move checks' stand-ins (REKIT_MOVE_*) count only in checks
  fs::create_directories(home / "Applications-shared");
}

fs::path fresh(const char* name) {
  const fs::path d = fs::path(REKIT_TEST_TMP) / name;
  std::error_code ec;
  fs::remove_all(d, ec);
  fs::create_directories(d);
  return d;
}

}  // namespace

TEST(family_root_record_reads_and_writes) {
  rekit::FamilyRoot r;
  EXPECT(rekit::parse_family_root("root=D:\\Games\r\nscope=user\nby=mw3\nat=2026-11-28\nfuture=x\n", &r));
  EXPECT(r.root == "D:\\Games" && r.scope == "user" && r.by == "mw3" && r.at == "2026-11-28");
  EXPECT(rekit::parse_family_root("root=C:\\a=b\n", &r) && r.root == "C:\\a=b");  // split at the first '='
  EXPECT(!rekit::parse_family_root("scope=all\nby=launcher\n", &r));                // no root: not a record
  const fs::path home = fresh("family-root-rw");
  ProcessEnv env;
  own_home(env, home);
  EXPECT(!rekit::read_family_root(&r));
  std::string error;
  EXPECT(rekit::write_family_root({(home / "Pirate's Moon root").string(), "user", "pm", ""}, &error));
  EXPECT(rekit::read_family_root(&r) && r.root == (home / "Pirate's Moon root").string() && r.by == "pm" && r.at.size() == 10);
  EXPECT(fs::path(rekit::family_root_record_path()).filename() == rekit::kFamilyRootRecord);
  EXPECT(!fs::exists(rekit::family_root_record_path() + ".part"));
}

TEST(family_root_default_and_fallbacks) {
  const fs::path home = fresh("family-root-pick");
  ProcessEnv env;
  own_home(env, home);
  std::string why;
  const std::string d = rekit::default_family_root(false);
  EXPECT(!d.empty() && fs::path(d).filename() == "BattleTech");
#if defined(_WIN32)
  EXPECT(d == (home / "Local" / "Programs" / "BattleTech").string());
  EXPECT(rekit::default_family_root(true) == (home / "Program Files" / "BattleTech").string());
#elif defined(__APPLE__)
  EXPECT(d == (home / "Applications-shared" / "BattleTech").string());
#else
  EXPECT(d == (home / "BattleTech").string());
#endif
  EXPECT(rekit::family_root(false, &why) == d && why.empty());  // no record
  std::string error;
  const fs::path picked = home / "Games";
  EXPECT(rekit::write_family_root({picked.string(), "user", "launcher", ""}, &error));
  EXPECT(rekit::family_root(false, &why) == picked.string() && why.empty());  // gone, but it can be made again
  EXPECT(rekit::family_root(true, &why) != picked.string() && why.find("one user's") != std::string::npos);
#if !defined(_WIN32)
  fs::create_directories(picked);
  std::error_code ec;
  fs::permissions(picked, fs::perms::owner_read | fs::perms::owner_exec, ec);
  const std::string got = rekit::family_root(false, &why);
  fs::permissions(picked, fs::perms::owner_all, ec);
  EXPECT(got == d && why.find("can't be made or written") != std::string::npos);
#endif
}

TEST(family_root_only_placements_record) {
  const fs::path home = fresh("family-root-runs");
  ProcessEnv env;
  own_home(env, home);
  EXPECT(rekit::may_record_run((home / "anywhere" / "BattleTech" / "MechWarrior 3").string(), false));
  EXPECT(!rekit::may_record_run((home / "Downloads" / "Mech3-v1.8.3-win64").string(), false));  // never Downloads
  EXPECT(rekit::may_record_run((fs::path(rekit::default_family_root(false)) / "MechWarrior 3").string(), false));
  std::string error;
  EXPECT(rekit::write_family_root({(home / "D-Games").string(), "user", "launcher", ""}, &error));
  EXPECT(rekit::may_record_run((home / "D-Games" / "Pirate's Moon").string(), false));
}

TEST(game_location_by_kind) {
  using K = rekit::InstallKind;
  const fs::path home = fresh("game-location");
  ProcessEnv env;
  own_home(env, home);
  const std::string root = rekit::default_family_root(false);
  // A marked folder is L whatever the kind; a Setup's folder is L.
  std::string error;
  const fs::path marked = home / "Mine";
  EXPECT(rekit::claim_game_folder(marked.string(), "pm", &error));
  rekit::GameLocation l = rekit::game_location(marked.string(), "pm", "Pirate's Moon", K::kFolder);
  EXPECT(l.folder == marked.string() && !l.move_mac_app);
  EXPECT(rekit::game_location((home / "Setup").string(), "pm", "Pirate's Moon", K::kWindowsSetupUser).folder == (home / "Setup").string());
  // A zip's folder: only when it holds only its package's files, never by its name (the original's own folder is
  // often named exactly that); flat among others: the user folder.
  const fs::path named = home / "Pirate's Moon";
  put(named / "mw3pm", "p"), put(named / "PIRATE.EXE", "the original's");
  l = rekit::game_location(named.string(), "pm", "Pirate's Moon", K::kFolder);
  EXPECT(l.folder.empty() && l.why.find("record") == std::string::npos);
  EXPECT(rekit::write_manifest(named.string(), {}, nullptr, &error));  // the original's files are in no record of ours
  put(named / "PIRATE2.EXE", "the original's");
  EXPECT(rekit::game_location(named.string(), "pm", "Pirate's Moon", K::kFolder).folder.empty());
  const fs::path pkg = home / "mw3pm-v1.4.3-win64";
  put(pkg / "mw3pm", "p"), put(pkg / "lib" / "a.dll", "a");
  EXPECT(rekit::write_manifest(pkg.string(), {}, nullptr, &error));
  put(pkg / "install" / "x.zbd", "x");
  EXPECT(rekit::game_location(pkg.string(), "pm", "Pirate's Moon", K::kFolder).folder == pkg.string());
  put(pkg / "taxes.pdf", "the player's");
  l = rekit::game_location(pkg.string(), "pm", "Pirate's Moon", K::kFolder);
  EXPECT(l.folder.empty() && l.why.find("holds other files") != std::string::npos);
  // An AppImage anywhere: <root>/<name>.
  EXPECT(rekit::game_location((home / "Downloads" / "Mech3.AppImage").string(), "mw3", "MechWarrior 3", K::kAppImage).folder ==
         (fs::path(root) / "MechWarrior 3").string());
  // A Mac app loose in Applications: moved into <root>/<name>; anywhere else, where it is.
  l = rekit::game_location((home / "Applications-shared" / "MechWarrior 3.app").string(), "mw3", "MechWarrior 3", K::kMacApp);
  EXPECT(l.move_mac_app && l.folder == (fs::path(root) / "MechWarrior 3").string());
  // Anywhere else: its folder when that holds only the app and what stays (the dmg's folder); given from inside the
  // app too. Loose among a player's files (Downloads): the user folder, by name or not.
  const fs::path own = home / "Games" / "MechWarrior 3";
  put(own / "MechWarrior 3.app" / "Contents" / "MacOS" / "mw3", "m"), put(own / "install" / "a.zbd", "a"), put(own / ".DS_Store", "");
  l = rekit::game_location((own / "MechWarrior 3.app" / "Contents" / "MacOS" / "mw3").string(), "mw3", "MechWarrior 3", K::kMacApp);
  EXPECT(!l.move_mac_app && l.folder == own.string());
  const fs::path downloads = home / "Downloads";
  put(downloads / "MechWarrior 3.app" / "Contents" / "MacOS" / "mw3", "m"), put(downloads / "taxes.pdf", "the player's");
  l = rekit::game_location((downloads / "MechWarrior 3.app").string(), "mw3", "MechWarrior 3", K::kMacApp);
  EXPECT(!l.move_mac_app && l.folder.empty() && l.why.find("holds other files") != std::string::npos);
  put(own / "notes.txt", "the player's");  // the same-name folder with a stranger's file: the user folder too
  EXPECT(rekit::game_location((own / "MechWarrior 3.app").string(), "mw3", "MechWarrior 3", K::kMacApp).folder.empty());
  // A build in its tree: the user folder.
  EXPECT(rekit::game_location(home.string(), "mw3", "MechWarrior 3", K::kDevelopment).folder.empty());
  // The Applications stand-in only in a test build (rekit_test_build): as a shipped program, with no hook, no variable
  // redirects where an app moves; a check (RE_KIT_TEST) there gets the folder no one can write. Only looked at here.
  EXPECT(rekit::is_applications_folder((home / "Applications-shared").string()));
  const auto hook = rekit::test_build::applications_stand_in;
  rekit::test_build::applications_stand_in = nullptr;
  EXPECT(!rekit::is_applications_folder((home / "Applications-shared").string()));
  EXPECT(std::string(rekit::applications_folder()) == rekit::kNoApplications);
  env.clear("RE_KIT_TEST");
  EXPECT(std::string(rekit::applications_folder()) == "/Applications");
  rekit::test_build::applications_stand_in = hook;
  EXPECT(rekit::is_applications_folder((home / "Applications-shared").string()));
}

TEST(game_location_moves_a_loose_mac_app) {
  const fs::path home = fresh("mac-move");
  ProcessEnv env;
  own_home(env, home);
  const fs::path apps = home / "Applications-shared", app = apps / "Pirate's Moon.app";
  put(app / "Contents" / "MacOS" / "mw3pm", "p");
  const fs::path root = apps / "BattleTech", folder = root / "Pirate's Moon";
  put(root / "MechWarrior 3" / "rebuild-game-folder.txt", "game=mw3\n");  // another game's folder: fine, the root is shared
  std::string moved, error;
  EXPECT(rekit::move_mac_app_into(app.string(), folder.string(), "pm", &moved, &error));
  EXPECT(moved == (folder / "Pirate's Moon.app").string() && read(folder / "Pirate's Moon.app" / "Contents" / "MacOS" / "mw3pm") == "p");
  EXPECT(!fs::exists(app) && read(folder / rekit::kGameFolderMark).find("game=pm\n") != std::string::npos);
  rekit::FamilyRoot r;
  EXPECT(rekit::read_family_root(&r) && r.root == root.string() && r.by == "pm");
  EXPECT(fs::exists(root / "MechWarrior 3" / "rebuild-game-folder.txt"));
  // A folder by the game's name holding someone's files: refused, the app where it was.
  const fs::path app2 = apps / "MechWarrior 3.app", theirs = home / "Elsewhere" / "MechWarrior 3";
  put(app2 / "Contents" / "MacOS" / "mw3", "m"), put(theirs / "notes.txt", "mine");
  EXPECT(!rekit::move_mac_app_into(app2.string(), theirs.string(), "mw3", &moved, &error) && !error.empty());
  EXPECT(read(app2 / "Contents" / "MacOS" / "mw3") == "m" && !fs::exists(theirs / "MechWarrior 3.app"));
}

TEST(release_names_from_the_catalog) {
  using K = rekit::InstallKind;
  EXPECT(rekit::release_file_name("Mech3-PM-v{version}-win64.zip", "pm-v1.4.3") == "Mech3-PM-v1.4.3-win64.zip");
  EXPECT(rekit::release_file_name("Mech3-{tag}-mac.dmg", "v1.8.3") == "Mech3-v1.8.3-mac.dmg");
  const std::string cat =
      "{\"games\": [{\"key\": \"pm\", \"assets\": {\"windows\": \"Mech3-PM-v{version}-win64.zip\", "
      "\"windows_setup\": \"Mech3-PM-Setup-v{version}.exe\", \"mac\": \"Mech3-PM-v{version}-mac.dmg\", "
      "\"linux\": \"Mech3-PM-v{version}-x86_64.AppImage\"}}, "
      "{\"key\": \"both\", \"files\": {\"mac\": \"Mech1-v{version}-mac.dmg\"}, \"assets\": {\"mac\": \"MW1-Rebuild-{tag}-mac.dmg\", "
      "\"linux\": \"MW1-Rebuild-{tag}-x86_64.AppImage\"}}, "
      "{\"key\": \"bad\", \"assets\": {\"mac\": \"../x-{tag}.dmg\", \"linux\": \"plain.AppImage\", \"windows\": \"a b-{tag}.zip\"}}]}";
  EXPECT(rekit::catalog_file_pattern(cat, "pm", K::kWindowsSetupUser) == "Mech3-PM-Setup-v{version}.exe");
  EXPECT(rekit::catalog_file_pattern(cat, "pm", K::kMacApp) == "Mech3-PM-v{version}-mac.dmg");
  EXPECT(rekit::catalog_file_pattern(cat, "pm", K::kAppImage) == "Mech3-PM-v{version}-x86_64.AppImage");
#if defined(_WIN32)
  EXPECT(rekit::catalog_file_pattern(cat, "pm", K::kFolder) == "Mech3-PM-v{version}-win64.zip");
#else
  EXPECT(rekit::catalog_file_pattern(cat, "pm", K::kFolder) == "Mech3-PM-v{version}-x86_64.AppImage");
#endif
  EXPECT(rekit::catalog_file_pattern(cat, "both", K::kMacApp) == "Mech1-v{version}-mac.dmg");  // "files" first
  EXPECT(rekit::catalog_file_pattern(cat, "both", K::kAppImage) == "MW1-Rebuild-{tag}-x86_64.AppImage");  // then "assets"
  EXPECT(rekit::catalog_file_pattern(cat, "bad", K::kMacApp).empty());     // a path
  EXPECT(rekit::catalog_file_pattern(cat, "bad", K::kAppImage).empty());   // no {tag} or {version}
  EXPECT(rekit::catalog_file_pattern(cat, "mw3", K::kMacApp).empty());     // no entry: the built-in name
  EXPECT(rekit::catalog_file_pattern(cat, "pm", K::kUnknown).empty());
  EXPECT(rekit::catalog_file_pattern("not json", "pm", K::kMacApp).empty());
}

TEST(setup_script_moves_with_dir) {
  const std::string s = rekit::windows_setup_script("C:\\T\\Setup.exe", false, 7, "C:\\Fam\\BattleTech\\MechWarrior 3\\mw3.exe",
                                                    "C:\\Fam\\BattleTech\\MechWarrior 3");
  EXPECT(s.find("/CURRENTUSER \"/DIR=C:\\Fam\\BattleTech\\MechWarrior 3\"") != std::string::npos);
  EXPECT(rekit::windows_setup_script("C:\\T\\Setup.exe", true, 7, "C:\\a\\mw3.exe").find("/DIR") == std::string::npos);
  EXPECT(rekit::windows_setup_script("C:\\T\\Setup.exe", false, 7, "", "C:\\100%\\x").empty());
}

// The user folder's install/ moved once into L/install (DESIGN.md, Existing installs, 2026-11-28): the game's own copy
// only, never onto files; a rename on one disk; across disks (REKIT_MOVE_COPY stands in) a checked copy, short of room
// nothing; a stopped move's .part cleared, anything else in the way left alone.
TEST(move_user_install_moves_once) {
  ProcessEnv env;
  env.set("RE_KIT_TEST", "1");
  const fs::path base = fs::path(REKIT_TEST_TMP) / "user_install_move";
  std::error_code ec;
  fs::remove_all(base, ec);
  auto owned = [](const std::string& d) { return fs::exists(fs::path(d) / "mw3-install.txt"); };
  auto fill = [](const fs::path& d) {
    put(d / "mw3-install.txt", "ours\n");
    put(d / "Mech3.exe", std::string(1000, 'x'));
    put(d / "zbd" / "c1" / "gamez.zbd", std::string(5000, 'z'));
  };
  auto whole = [](const fs::path& d) {
    return read(d / "Mech3.exe") == std::string(1000, 'x') && read(d / "zbd" / "c1" / "gamez.zbd") == std::string(5000, 'z');
  };
  // One disk: a rename.
  fs::path from = base / "a" / "user" / "install", to = base / "a" / "L" / "install";
  fill(from);
  rekit::InstallMove m = rekit::move_user_install(from.string(), to.string(), owned, "");
  EXPECT(m.moved && whole(to) && !fs::exists(from) && m.why.find("moved") != std::string::npos);
  // Again: nothing to move.
  m = rekit::move_user_install(from.string(), to.string(), owned, "");
  EXPECT(!m.moved && whole(to));
  // Into itself, or a folder inside it (2026-11-29): refused before anything is done, by any spelling of the path,
  // on the copy path too (REKIT_MOVE_COPY), and with a stopped move's mark already there; nothing moved or removed.
  from = base / "s" / "user" / "install";
  fill(from);
  env.set("REKIT_MOVE_COPY", "");  // put back after the test; "" is no copy
  for (const bool copy : {false, true}) {
    ProcessEnv::raw("REKIT_MOVE_COPY", copy ? "1" : "");
    for (const fs::path& into : {from, fs::path(from.string() + "/"), from / ".." / "install", from / "L" / "install", from / "zbd" / "x"}) {
      m = rekit::move_user_install(from.string(), into.string(), owned, "");
      std::printf("  into itself: %s\n", m.why.c_str());
      EXPECT(!m.moved && whole(from) && fs::exists(from / "mw3-install.txt"));
      EXPECT(m.why.find(into == from / "L" / "install" || into == from / "zbd" / "x" ? "can't move into itself" : "already in") !=
             std::string::npos);
    }
  }
  ProcessEnv::raw("REKIT_MOVE_COPY", "");
  EXPECT(!fs::exists(from / "L") && !fs::exists(from / "zbd" / "x") && !fs::exists(from.string() + "/L/install.part"));
#if defined(_WIN32) || defined(__APPLE__)
  {  // another case of the same folder, where folders have none: its real path is the same
    std::string upper = (from / "L" / "install").string();
    for (char& c : upper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    m = rekit::move_user_install(from.string(), upper, owned, "");
    EXPECT(!m.moved && whole(from) && m.why.find("can't move into itself") != std::string::npos);
  }
#endif
  put(from / "zbd" / "x" / rekit::kMovePartMark, "a stopped move's mark, inside the copy\n");
  m = rekit::move_user_install(from.string(), (from / "zbd" / "x").string(), owned, "");
  EXPECT(!m.moved && whole(from) && fs::exists(from / "zbd" / "x" / rekit::kMovePartMark));
  // A folder beside it whose name only starts with the same letters is no folder inside it: moved.
  fs::remove_all(from / "zbd" / "x", ec);
  m = rekit::move_user_install(from.string(), from.string() + "-moved", owned, "");
  EXPECT(m.moved && whole(fs::path(from.string() + "-moved")) && !fs::exists(from));
  // A player's own copy (no mark): read where it is.
  from = base / "b" / "user" / "install", to = base / "b" / "L" / "install";
  fill(from);
  fs::remove(from / "mw3-install.txt");
  m = rekit::move_user_install(from.string(), to.string(), owned, "");
  EXPECT(!m.moved && fs::exists(from / "Mech3.exe") && !fs::exists(to) && m.why.find("not the game's own") != std::string::npos);
  // L/install already holding files: never onto them.
  from = base / "c" / "user" / "install", to = base / "c" / "L" / "install";
  fill(from), put(to / "other.txt", "someone's");
  m = rekit::move_user_install(from.string(), to.string(), owned, "");
  EXPECT(!m.moved && whole(from) && read(to / "other.txt") == "someone's");
  // An empty L/install (an all-users Setup makes one, with its own rights): filled by copy, never renamed over, so the
  // folder keeps its rights (its permissions stand in here) and no mark is left.
  from = base / "d" / "user" / "install", to = base / "d" / "L" / "install";
  fill(from), fs::create_directories(to);
  const fs::perms setup_rights = fs::perms::owner_all | fs::perms::group_all;
  fs::permissions(to, setup_rights);
  fs::permissions(from, fs::perms::owner_all);
  m = rekit::move_user_install(from.string(), to.string(), owned, "");
  std::printf("  fill: %s\n", m.why.c_str());
  EXPECT(m.moved && whole(to) && !fs::exists(from) && m.why.find("its folder already there") != std::string::npos &&
         !fs::exists(to / rekit::kMoveFillMark) && !fs::exists(to / rekit::kMovePartMark) && !fs::exists(to.string() + ".part"));
#if !defined(_WIN32)
  EXPECT((fs::status(to).permissions() & fs::perms::all) == setup_rights);
#endif
  // A fill stopped part way: what it copied cleared, the fill made again.
  from = base / "d2" / "user" / "install", to = base / "d2" / "L" / "install";
  fill(from), put(to / rekit::kMoveFillMark, "x"), put(to / "zbd" / "c1" / "gamez.zbd", "half");
  m = rekit::move_user_install(from.string(), to.string(), owned, "");
  std::printf("  refill: %s\n", m.why.c_str());
  EXPECT(m.moved && whole(to) && !fs::exists(from) && !fs::exists(to / rekit::kMoveFillMark) &&
         m.why.find("stopped move") != std::string::npos);
  // A stopped fill with something else in the folder: only the fill's files cleared, the rest kept, nothing moved.
  from = base / "d3" / "user" / "install", to = base / "d3" / "L" / "install";
  fill(from), put(to / rekit::kMoveFillMark, "x"), put(to / "Mech3.exe", "half"), put(to / "other.txt", "someone's");
  m = rekit::move_user_install(from.string(), to.string(), owned, "");
  EXPECT(!m.moved && whole(from) && read(to / "other.txt") == "someone's" && !fs::exists(to / "Mech3.exe") &&
         m.why.find("besides a stopped move's") != std::string::npos);
  // A fill short of room: nothing copied, the folder left as it was (empty).
  env.set("REKIT_MOVE_FREE", "1000");
  from = base / "d4" / "user" / "install", to = base / "d4" / "L" / "install";
  fill(from), fs::create_directories(to);
  m = rekit::move_user_install(from.string(), to.string(), owned, "");
  EXPECT(!m.moved && whole(from) && fs::is_directory(to) && fs::is_empty(to) && m.why.find("not enough room") != std::string::npos);
  env.set("REKIT_MOVE_FREE", "");
  // A file that copies to the right size with other bytes (REKIT_MOVE_FLIP: the test flips one in the copy): caught,
  // nothing moved, both the fill and the .part copy.
  env.set("REKIT_MOVE_FLIP", "Mech3.exe");
  from = base / "d6" / "user" / "install", to = base / "d6" / "L" / "install";
  fill(from), fs::create_directories(to);
  m = rekit::move_user_install(from.string(), to.string(), owned, "");
  std::printf("  flipped: %s\n", m.why.c_str());
  EXPECT(!m.moved && whole(from) && fs::is_directory(to) && fs::is_empty(to) && m.why.find("did not copy the same") != std::string::npos);
  env.set("REKIT_MOVE_COPY", "1");
  from = base / "d7" / "user" / "install", to = base / "d7" / "L" / "install";
  fill(from);
  m = rekit::move_user_install(from.string(), to.string(), owned, "");
  EXPECT(!m.moved && whole(from) && !fs::exists(to) && !fs::exists(to.string() + ".part") && m.why.find("did not copy the same") != std::string::npos);
  env.set("REKIT_MOVE_COPY", ""), env.set("REKIT_MOVE_FLIP", "");
  // A fill stopped once whole (the part mark in `to`): finished by the next start.
  from = base / "d5" / "user" / "install", to = base / "d5" / "L" / "install";
  fill(from), fill(to), put(to / rekit::kMovePartMark, "x");
  m = rekit::move_user_install(from.string(), to.string(), owned, "");
  EXPECT(m.moved && whole(to) && !fs::exists(from) && !fs::exists(to / rekit::kMovePartMark));
  // Another disk: copied, checked, the old copy removed, no .part left.
  env.set("REKIT_MOVE_COPY", "1");
  from = base / "e" / "user" / "install", to = base / "e" / "L" / "install";
  fill(from);
  m = rekit::move_user_install(from.string(), to.string(), owned, "");
  std::printf("  copy: %s\n", m.why.c_str());
  EXPECT(m.moved && whole(to) && fs::exists(to / "mw3-install.txt") && !fs::exists(from) && !fs::exists(to.string() + ".part") &&
         !fs::exists(to / rekit::kMovePartMark));
  // Short of room: nothing moves, nothing left behind.
  env.set("REKIT_MOVE_FREE", "1000");
  from = base / "f" / "user" / "install", to = base / "f" / "L" / "install";
  fill(from);
  m = rekit::move_user_install(from.string(), to.string(), owned, "");
  std::printf("  room: %s\n", m.why.c_str());
  EXPECT(!m.moved && whole(from) && !fs::exists(to) && !fs::exists(to.string() + ".part") && m.why.find("not enough room") != std::string::npos);
  env.set("REKIT_MOVE_FREE", "");
  // A stopped move's .part (its mark): cleared, then the move.
  from = base / "g" / "user" / "install", to = base / "g" / "L" / "install";
  fill(from), put(fs::path(to.string() + ".part") / rekit::kMovePartMark, "x"), put(fs::path(to.string() + ".part") / "half.bin", "half");
  m = rekit::move_user_install(from.string(), to.string(), owned, "");
  EXPECT(m.moved && whole(to) && !fs::exists(to / "half.bin") && !fs::exists(to.string() + ".part"));
  // Something else named <to>.part: left alone, nothing moved.
  from = base / "h" / "user" / "install", to = base / "h" / "L" / "install";
  fill(from), put(fs::path(to.string() + ".part") / "mine.txt", "a player's");
  m = rekit::move_user_install(from.string(), to.string(), owned, "");
  EXPECT(!m.moved && whole(from) && read(fs::path(to.string() + ".part") / "mine.txt") == "a player's");
  // The copy in use (`remembered`): another one chosen since, nothing moved; `from` itself (any spelling), moved.
  env.set("REKIT_MOVE_COPY", "");
  from = base / "k" / "user" / "install", to = base / "k" / "L" / "install";
  fill(from);
  m = rekit::move_user_install(from.string(), to.string(), owned, (base / "k" / "MicroProse" / "MechWarrior 3").string());
  EXPECT(!m.moved && whole(from) && !fs::exists(to) && m.why.find("nothing moved") != std::string::npos);
  m = rekit::move_user_install(from.string(), to.string(), owned, from.string() + "/");
  EXPECT(m.moved && whole(to) && !fs::exists(from));
#if !defined(_WIN32)
  // A rename refused for no rights (not another disk): nothing moved, nothing copied.
  from = base / "l" / "user" / "install", to = base / "l" / "L" / "install";
  fill(from);
  fs::permissions(from.parent_path(), fs::perms::owner_write, fs::perm_options::remove);
  m = rekit::move_user_install(from.string(), to.string(), owned, "");
  fs::permissions(from.parent_path(), fs::perms::owner_write, fs::perm_options::add);
  std::printf("  refused: %s\n", m.why.c_str());
  EXPECT(!m.moved && whole(from) && !fs::exists(to) && !fs::exists(to.string() + ".part") && m.why.find("could not be moved") != std::string::npos);
#endif
  // A move stopped after its copy was put in place, before its mark went: finished, the old copy removed.
  from = base / "m" / "user" / "install", to = base / "m" / "L" / "install";
  fill(from), fill(to), put(to / rekit::kMovePartMark, "x");
  m = rekit::move_user_install(from.string(), to.string(), owned, "");
  EXPECT(m.moved && whole(to) && !fs::exists(to / rekit::kMovePartMark) && !fs::exists(from) && m.why.find("finished") != std::string::npos);
  // Read-only files and folders (a CD's copy) across disks: moved, the copy writable, the old one removed.
  env.set("REKIT_MOVE_COPY", "1");
  from = base / "n" / "user" / "install", to = base / "n" / "L" / "install";
  fill(from);
  fs::permissions(from / "Mech3.exe", fs::perms::owner_read | fs::perms::group_read | fs::perms::others_read);
  fs::permissions(from / "zbd" / "c1", fs::perms::owner_read | fs::perms::owner_exec);
  m = rekit::move_user_install(from.string(), to.string(), owned, "");
  std::printf("  read-only: %s\n", m.why.c_str());
  EXPECT(m.moved && whole(to) && !fs::exists(from) &&
         (fs::status(to / "Mech3.exe").permissions() & fs::perms::owner_write) != fs::perms::none);
  if (fs::exists(from / "zbd" / "c1")) fs::permissions(from / "zbd" / "c1", fs::perms::owner_all);  // the test's own cleanup
  // Links (a junction on Windows, a symlink here): never followed. A from that is itself a link is refused, the folder it
  // points at untouched; a link inside, met by a copy, is neither copied nor followed, and what it points at survives.
  const fs::path real = base / "i" / "real", outside = base / "i" / "outside";
  fill(real), put(outside / "keep.txt", "a player's");
  from = base / "i" / "user" / "install", to = base / "i" / "L" / "install";
  fs::create_directories(from.parent_path());
  fs::create_directory_symlink(real, from, ec);
  if (!ec) {
    m = rekit::move_user_install(from.string(), to.string(), owned, "");
    EXPECT(!m.moved && whole(real) && !fs::exists(to) && m.why.find("a link") != std::string::npos);
    from = base / "j" / "user" / "install", to = base / "j" / "L" / "install";
    fill(from);
    fs::create_directory_symlink(outside, from / "elsewhere", ec);
    m = rekit::move_user_install(from.string(), to.string(), owned, "");  // REKIT_MOVE_COPY is still set: the copy
    std::printf("  links: %s\n", m.why.c_str());
    EXPECT(m.moved && whole(to) && !fs::exists(to / "elsewhere") && !fs::exists(from) &&
           read(outside / "keep.txt") == "a player's" && m.why.find("1 links inside not copied") != std::string::npos);
  }
  fs::remove_all(base, ec);
}

// SDL_GetPrefPath names no folder when XDG_DATA_HOME is set but empty, or there is no HOME (2026-11-29): the user
// data base takes the platform's default instead (an empty XDG_DATA_HOME as unset, the account's home for an empty
// HOME), and a game's fallback folder is made there, else beside the program, else none, each folder tried said.
TEST(user_data_base_and_the_fallback_folder) {
  const fs::path d = fresh("user_data_base"), home = d / "home", prog = d / "prog";
  ProcessEnv env;
  own_home(env, home);
  fs::create_directories(prog);
#if defined(_WIN32)
  EXPECT(rekit::user_data_base() == (home / "Roaming").string());
  const fs::path base = home / "Roaming";
#elif defined(__APPLE__)
  const fs::path base = home / "Library" / "Application Support";
#else
  EXPECT(rekit::user_data_base() == (home / "share").string());
  env.set("XDG_DATA_HOME", "");
  const fs::path base = home / ".local" / "share";
#endif
  EXPECT(rekit::user_data_base() == base.string());
  EXPECT(rekit::family_settings_root() == (base / "BattleTech").string());
  std::string why;
  const fs::path want = base / "BattleTech" / "Test Game";
  EXPECT(rekit::fallback_data_folder("Test Game", prog.string(), &why) == want.string() && fs::is_directory(want));
  EXPECT(why.find("using " + want.string()) != std::string::npos);
#if !defined(_WIN32)
  if (geteuid() != 0) {  // root writes anywhere
    fs::permissions(want, fs::perms::owner_read | fs::perms::owner_exec);  // there, but not writable
    EXPECT(rekit::fallback_data_folder("Test Game", prog.string(), &why) == (prog / "user-data").string());
    EXPECT(why.find(want.string() + " cannot be made or written") != std::string::npos &&
           why.find("beside the program") != std::string::npos);
    fs::remove(prog / "user-data");
    fs::permissions(prog, fs::perms::owner_read | fs::perms::owner_exec);
    EXPECT(rekit::fallback_data_folder("Test Game", prog.string(), &why).empty());
    EXPECT(why.find(want.string()) != std::string::npos && why.find((prog / "user-data").string()) != std::string::npos);
    fs::permissions(prog, fs::perms::owner_all);
    fs::permissions(want, fs::perms::owner_all);
  }
  env.set("HOME", "");  // the account's home, only named here (nothing made there)
  const std::string named = rekit::user_data_base();
  EXPECT(!named.empty() && named.front() == '/');
#else
  env.set("APPDATA", "");  // the account's Roaming known folder, only named here (nothing made there)
  const std::string named = rekit::user_data_base();
  EXPECT(!named.empty() && named.find("Roaming") != std::string::npos);
#endif
}

// The harness's stand-in for /Applications (2026-11-29: the Mac default's write probe went into a real
// /Applications/BattleTech): a test program (rekit_test_build) puts REKIT_APPLICATIONS there with RE_KIT_TEST unset,
// the probe lands in it; with the variable unset, a folder no one can write. A shipped program has no hook.
TEST(test_build_puts_applications_in_the_stand_in) {
  EXPECT(rekit::test_build::applications_stand_in != nullptr);
  ProcessEnv env;
  const fs::path home = fresh("apps-stand-in"), apps = home / "Applications-shared";
  fs::create_directories(apps);
  env.set("HOME", home.string());
  env.set("REKIT_APPLICATIONS", apps.string());
  env.clear("RE_KIT_TEST");
  EXPECT(std::string(rekit::applications_folder()) == apps.string() && rekit::is_applications_folder(apps.string()));
  EXPECT(!rekit::is_applications_folder("/Applications"));
#if defined(__APPLE__)
  const std::string root = rekit::default_family_root(true);
  std::printf("  the Mac default: %s\n", root.c_str());
  EXPECT(root == (apps / rekit::kFamilyOrg).string());
#endif
  env.clear("REKIT_APPLICATIONS");
  EXPECT(std::string(rekit::applications_folder()) == rekit::kNoApplications);
#if defined(__APPLE__)
  EXPECT(rekit::default_family_root(true) == (home / "Applications" / rekit::kFamilyOrg).string());  // no one can write it
#endif
}
