// A game's own folder and its mark (rekit/game_folder.h): the same files and lines as mw3-re writes.
#include <filesystem>
#include <fstream>
#include <iterator>
#include <cstdlib>
#include <string>

#include "check.h"
#include "rekit/game_folder.h"
#include "rekit/manifest.h"

namespace fs = std::filesystem;

namespace {
std::string folder(const std::string& name) { return (fs::path(REKIT_TEST_TMP) / "game-folder" / name).string(); }
std::string read(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}
void put(const fs::path& p, const std::string& bytes) {
  fs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary) << bytes;
}
size_t count(const fs::path& d) {
  std::error_code ec;
  return static_cast<size_t>(std::distance(fs::directory_iterator(d, ec), fs::directory_iterator()));
}
}  // namespace

TEST(game_folder_names_match_mw3_re) {
  EXPECT(std::string(rekit::kGameFolderMark) == "rebuild-game-folder.txt");
  EXPECT(std::string(rekit::kGamesFolderMark) == "rebuild-games.txt");
}

TEST(game_folder_in_a_pick) {
  const std::string missing = folder("missing"), empty = folder("empty"), full = folder("full"), mine = folder("mine"),
                    other = folder("other");
  fs::create_directories(empty);
  put(fs::path(full) / "notes.txt", "someone's");
  put(fs::path(mine) / rekit::kGameFolderMark, "# x\ngame=demo\n");
  put(fs::path(other) / rekit::kGameFolderMark, "# x\ngame=other\n");
  EXPECT(rekit::game_folder_in(missing, "demo", "Demo Game") == missing);
  EXPECT(rekit::game_folder_in(empty, "demo", "Demo Game") == empty);
  EXPECT(rekit::game_folder_in(mine, "demo", "Demo Game") == mine);
  EXPECT(rekit::game_folder_in(full, "demo", "Demo Game") == (fs::path(full) / "Demo Game").string());
  // Another game's folder, or a key that only starts the same: a folder of this game's own inside it.
  EXPECT(rekit::game_folder_in(other, "demo", "Demo Game") == (fs::path(other) / "Demo Game").string());
  put(fs::path(folder("prefix")) / rekit::kGameFolderMark, "game=demo2\n");
  EXPECT(rekit::game_folder_in(folder("prefix"), "demo", "Demo Game") == (fs::path(folder("prefix")) / "Demo Game").string());
}

TEST(game_folder_claim_writes_both_marks) {
  const fs::path d = folder("claimed/Demo Game");
  std::string error;
  EXPECT(rekit::claim_game_folder(d.string(), "demo", &error) && error.empty());
  const std::string mark = read(d / rekit::kGameFolderMark);
  EXPECT(mark.find("\ngame=demo\n") != std::string::npos && mark.rfind("# ", 0) == 0);
  EXPECT(fs::is_regular_file(d / rekit::kGamesFolderMark) && count(d) == 2);
  EXPECT(rekit::claim_game_folder(d.string(), "demo", &error));  // again: already this game's
  // A folder mw3-re made is read the same: its mark line is the same.
  const fs::path m = folder("from-mw3-re");
  put(m / rekit::kGameFolderMark, "# A game's folder, made by the MechWarrior 3 Rebuild launcher or the game's setup.\ngame=mw3\n");
  EXPECT(rekit::claim_game_folder(m.string(), "mw3", &error) && rekit::game_folder_in(m.string(), "mw3", "x") == m.string());
}

// Break tests: nothing is written into a folder that is not the game's.
TEST(game_folder_claim_refuses_what_is_not_ours) {
  std::string error;
  const fs::path full = folder("refuse/full");
  put(full / "photo.jpg", "x");
  EXPECT(!rekit::claim_game_folder(full.string(), "demo", &error) && error.find("not this game's") != std::string::npos);
  EXPECT(count(full) == 1 && !fs::exists(full / rekit::kGameFolderMark));
  const fs::path other = folder("refuse/other");
  put(other / rekit::kGameFolderMark, "game=other\n");
  error.clear();
  EXPECT(!rekit::claim_game_folder(other.string(), "demo", &error) && error.find("another game's") != std::string::npos);
  EXPECT(read(other / rekit::kGameFolderMark) == "game=other\n" && count(other) == 1);
  const fs::path file = folder("refuse/a-file");
  put(file, "x");
  error.clear();
  EXPECT(!rekit::claim_game_folder(file.string(), "demo", &error) && !error.empty() && fs::is_regular_file(file));
  error.clear();
  EXPECT(!rekit::claim_game_folder("", "demo", &error) && !error.empty());
}

TEST(game_folder_media_beside_a_marked_install) {
  const fs::path game = folder("media/Demo Game"), user = folder("media-user");
  std::string error;
  EXPECT(rekit::claim_game_folder(game.string(), "demo", &error));
  EXPECT(rekit::media_dir((game / "install").string(), user.string()) == game.string());
  EXPECT(rekit::media_dir((user / "install").string(), user.string()) == user.string());
  EXPECT(rekit::media_dir("", user.string()) == user.string());
}

namespace {
// HOME (and USERPROFILE) set for one test, put back after.
struct Home {
  std::string old_home, old_profile;
  bool had_home = false, had_profile = false;
  static void set(const char* name, const char* value) {
#if defined(_WIN32)
    _putenv_s(name, value ? value : "");
#else
    if (value) setenv(name, value, 1);
    else unsetenv(name);
#endif
  }
  explicit Home(const std::string& to) {
    if (const char* h = std::getenv("HOME")) had_home = true, old_home = h;
    if (const char* p = std::getenv("USERPROFILE")) had_profile = true, old_profile = p;
    set("HOME", to.c_str()), set("USERPROFILE", to.c_str());
  }
  ~Home() {
    set("HOME", had_home ? old_home.c_str() : nullptr);
    set("USERPROFILE", had_profile ? old_profile.c_str() : nullptr);
  }
};
}  // namespace

// A package's own folder, the game's by what it holds, given the mark: with its record, only the files it names and
// what stays; without one, only what stays. The mark's words are claim_game_folder's.
TEST(game_folder_mark_a_package_folder) {
  std::string error;
  const fs::path pkg = folder("mark/Demo Game");
  put(pkg / "demo.exe", "program"), put(pkg / "data" / "a.json", "{}");
  std::string why;
  EXPECT(rekit::write_manifest(pkg.string(), {}, nullptr, &why));
  put(pkg / "install" / "GAME.DAT", "the original's");
  EXPECT(rekit::mark_game_folder(pkg.string(), "demo", {"install"}, &error) && error.empty());
  EXPECT(read(pkg / rekit::kGameFolderMark).find("\ngame=demo\n") != std::string::npos);
  EXPECT(!fs::exists(pkg / (std::string(rekit::kGameFolderMark) + ".new")));
  EXPECT(rekit::mark_game_folder(pkg.string(), "demo", {"install"}, &error));  // again: already this game's
  const fs::path appimage = folder("mark/BattleTech/Demo Game");  // no record: install/ only
  put(appimage / "install" / "GAME.DAT", "x");
  EXPECT(rekit::mark_game_folder(appimage.string(), "demo", {"install"}, &error));
  const fs::path claimed = folder("mark/claimed");
  EXPECT(rekit::claim_game_folder(claimed.string(), "demo", &error));
  const std::string words = read(claimed / rekit::kGameFolderMark);
  EXPECT(read(pkg / rekit::kGameFolderMark) == words);
}

// The dmg's folder (no record of its own): the running program's app and install/. Only that app, by path: the same
// folder holding another app is refused, and an app that isn't the running program's is never the package.
TEST(game_folder_mark_the_running_apps_folder) {
  std::string error;
  const fs::path dmg = folder("mark-dmg/Demo Game");
  const fs::path program = dmg / "Demo Game.app" / "Contents" / "MacOS" / "demo";
  put(program, "program"), put(dmg / "Demo Game.app" / "Contents" / "Info.plist", "x"), put(dmg / "install" / "GAME.DAT", "x");
  EXPECT(rekit::own_package_entry(dmg.string(), program.string()) == "Demo Game.app");
  EXPECT(rekit::mark_game_folder(dmg.string(), "demo", {"install"}, &error, program.string()) && error.empty());
  EXPECT(read(dmg / rekit::kGameFolderMark).find("\ngame=demo\n") != std::string::npos);

  const fs::path two = folder("mark-dmg/two/Demo Game");  // the same, beside another app
  const fs::path program2 = two / "Demo Game.app" / "Contents" / "MacOS" / "demo";
  put(program2, "program"), put(two / "install" / "GAME.DAT", "x"), put(two / "Other.app" / "Contents" / "MacOS" / "other", "x");
  error.clear();
  EXPECT(!rekit::mark_game_folder(two.string(), "demo", {"install"}, &error, program2.string()) &&
         error.find("Other.app") != std::string::npos && !fs::exists(two / rekit::kGameFolderMark));

  const fs::path elsewhere = folder("mark-dmg/elsewhere");  // an app here, but the program runs from another place
  put(elsewhere / "Demo Game.app" / "Contents" / "MacOS" / "demo", "x"), put(elsewhere / "install" / "GAME.DAT", "x");
  EXPECT(rekit::own_package_entry(elsewhere.string(), program.string()).empty());
  error.clear();
  EXPECT(!rekit::mark_game_folder(elsewhere.string(), "demo", {"install"}, &error, program.string()) &&
         error.find("Demo Game.app") != std::string::npos);

  // An AppImage's file beside install/, and a program directly in its folder, are the package's own as well.
  const fs::path ai = folder("mark-dmg/BattleTech/Demo Game");
  put(ai / "Demo-x86_64.AppImage", "x"), put(ai / "install" / "GAME.DAT", "x");
  EXPECT(rekit::own_package_entry(ai.string(), "/tmp/.mount_x/usr/bin/demo", (ai / "Demo-x86_64.AppImage").string()) == "Demo-x86_64.AppImage");
  EXPECT(rekit::own_package_entry(ai.string(), (ai / "demo").string()) == "demo");
  EXPECT(rekit::own_package_entry(ai.string(), (ai / "sub" / "demo").string()).empty());
  // An APPIMAGE inherited from a launcher's AppImage, naming a file in the folder, while this program runs from
  // elsewhere: not the package, so that file is a stranger and nothing is marked.
  const fs::path inherited = folder("mark-dmg/inherited");
  put(inherited / "BattleTech-Launcher-x86_64.AppImage", "x"), put(inherited / "install" / "GAME.DAT", "x");
  const char* had_ai = std::getenv("APPIMAGE");
  const std::string old_ai = had_ai ? had_ai : "";
  Home::set("APPIMAGE", (inherited / "BattleTech-Launcher-x86_64.AppImage").string().c_str());
  error.clear();
  EXPECT(!rekit::mark_game_folder(inherited.string(), "demo", {"install"}, &error) &&
         error.find("BattleTech-Launcher-x86_64.AppImage") != std::string::npos && !fs::exists(inherited / rekit::kGameFolderMark));
  Home::set("APPIMAGE", had_ai ? old_ai.c_str() : nullptr);
  // The program's path spelling the app in another case: the same app on a disk that ignores case.
  const fs::path lowered = dmg / "demo game.app" / "Contents" / "MacOS" / "demo";
  if (fs::exists(lowered)) {
    fs::remove(dmg / rekit::kGameFolderMark);
    error.clear();
    EXPECT(rekit::mark_game_folder(dmg.string(), "demo", {"install"}, &error, lowered.string()) && error.empty());
  }
  bool unreadable = true;
  EXPECT(rekit::first_stranger(ai.string(), "Demo-x86_64.AppImage", {"install"}, &unreadable).empty() && !unreadable);
  EXPECT(rekit::first_stranger(ai.string(), "", {"install"}, &unreadable) == "Demo-x86_64.AppImage");
}

// Break tests: nothing is marked that isn't plainly the game's.
TEST(game_folder_mark_refuses_what_is_not_ours) {
  std::string error;
  const fs::path stranger = folder("mark-refuse/stranger");
  put(stranger / "demo.exe", "program");
  std::string why;
  EXPECT(rekit::write_manifest(stranger.string(), {}, nullptr, &why));
  put(stranger / "letter.txt", "the player's");
  EXPECT(!rekit::mark_game_folder(stranger.string(), "demo", {"install"}, &error) && error.find("letter.txt") != std::string::npos);
  EXPECT(!fs::exists(stranger / rekit::kGameFolderMark));
  const fs::path loose = folder("mark-refuse/loose");  // no record, a stranger beside install/
  put(loose / "install" / "GAME.DAT", "x"), put(loose / "photo.jpg", "x");
  error.clear();
  EXPECT(!rekit::mark_game_folder(loose.string(), "demo", {"install"}, &error) && !fs::exists(loose / rekit::kGameFolderMark));
  const fs::path other = folder("mark-refuse/other");
  put(other / rekit::kGameFolderMark, "game=other\n");
  error.clear();
  EXPECT(!rekit::mark_game_folder(other.string(), "demo", {"install"}, &error) && error.find("another game's") != std::string::npos);
  EXPECT(read(other / rekit::kGameFolderMark) == "game=other\n");
  error.clear();
  EXPECT(!rekit::mark_game_folder(folder("mark-refuse/missing"), "demo", {"install"}, &error) && !error.empty());
  error.clear();
  EXPECT(!rekit::mark_game_folder(fs::path(folder("x")).root_path().string(), "demo", {"install"}, &error) && !error.empty());
  // A home folder and its Desktop, Documents and Downloads, even holding only what stays.
  const fs::path home = folder("mark-refuse/home");
  Home h(home.string());
  for (const fs::path& d : {home, home / "Desktop", home / "Documents", home / "Downloads"}) {
    put(d / "install" / "GAME.DAT", "x");
    error.clear();
    EXPECT(!rekit::mark_game_folder(d.string(), "demo", {"install", "Desktop", "Documents", "Downloads"}, &error) &&
           error.find("never made a game's folder") != std::string::npos && !fs::exists(d / rekit::kGameFolderMark));
  }
}

// A Setup's folder holds its uninstaller (unins000.exe, .dat), which the package's record doesn't name: the Setup
// writes the mark itself, so the mark is there and answers; without it, the folder is refused, the uninstaller named.
TEST(game_folder_mark_a_setups_folder) {
  std::string error, why;
  const fs::path app = folder("mark-setup/Demo Game");
  put(app / "demo.exe", "program");
  EXPECT(rekit::write_manifest(app.string(), {}, nullptr, &why));
  put(app / "unins000.exe", "uninstaller"), put(app / "unins000.dat", "its record");
  EXPECT(!rekit::mark_game_folder(app.string(), "demo", {"install"}, &error) && error.find("unins000.") != std::string::npos);
  EXPECT(!fs::exists(app / rekit::kGameFolderMark));
  put(app / rekit::kGameFolderMark, "# A game's folder, made by a rebuild's launcher or the game's setup: its program and its game files.\ngame=demo\n");
  error.clear();
  EXPECT(rekit::mark_game_folder(app.string(), "demo", {"install"}, &error) && error.empty());
}
