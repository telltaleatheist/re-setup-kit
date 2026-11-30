// Portable mode (rekit/portable.h, docs/plan-portable.md): on the Mac through the test build's
// REKIT_PORTABLE_ANY_SYSTEM; the process's mode put back after each test.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#if !defined(_WIN32)
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "check.h"
#include "rekit/family_root.h"
#include "rekit/old_install.h"
#include "rekit/portable.h"

namespace fs = std::filesystem;

namespace {

void put(const fs::path& p, const std::string& text) {
  fs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary) << text;
}

std::string text(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(f), {});
}

fs::path fresh(const char* name) {
  const fs::path r = fs::path(REKIT_TEST_TMP) / "portable" / name;
  std::error_code ec;
  fs::remove_all(r, ec);
  fs::create_directories(r);
  return r;
}

void set_env(const char* name, const char* value) {
#if defined(_WIN32)
  _putenv_s(name, value ? value : "");
#else
  value ? setenv(name, value, 1) : unsetenv(name);
#endif
}

// REKIT_PORTABLE_ANY_SYSTEM for the test, and the process's mode, both put back.
struct AnySystem {
  std::string old;
  bool had = false;
  rekit::Portable mode = rekit::portable();
  explicit AnySystem(const char* v) {
    if (const char* o = std::getenv("REKIT_PORTABLE_ANY_SYSTEM")) had = true, old = o;
    set_env("REKIT_PORTABLE_ANY_SYSTEM", v);
  }
  ~AnySystem() {
    set_env("REKIT_PORTABLE_ANY_SYSTEM", had ? old.c_str() : nullptr);
    rekit::use_portable(mode);
  }
};

}  // namespace

// portable.txt beside the program: user-data made and the copy portable; no mark, or (off Windows) the file not read:
// not portable; a folder that can't be written: marked, not on, said why.
TEST(portable_mode_from_the_mark) {
  const fs::path dir = fresh("mode");
  {
    const AnySystem any("1");
    EXPECT(!rekit::portable_mode(dir.string()).marked);
    put(dir / rekit::kPortableMark, "portable");
    const rekit::Portable p = rekit::portable_mode(dir.string());
    EXPECT(p.marked && p.on && p.data == (dir / "user-data").string() && fs::is_directory(dir / "user-data"));
  }
#if !defined(_WIN32)
  {
    const AnySystem none(nullptr);
    EXPECT(!rekit::portable_mode(dir.string()).marked);  // Mac and Linux ignore it
  }
  {
    const AnySystem any("1");
    const fs::path ro = fresh("read-only");
    put(ro / rekit::kPortableMark, "portable");
    chmod(ro.c_str(), 0555);
    const rekit::Portable p = rekit::portable_mode(ro.string());
    chmod(ro.c_str(), 0755);
    std::printf("  %s\n", p.why.c_str());
    EXPECT(p.marked && !p.on && p.why == "this folder can't be written" && !fs::exists(ro / "user-data"));
    const std::string note = rekit::portable_note(p, {}, "MechWarrior 3", "/the/usual/folder");
    std::printf("  %s\n", note.c_str());
    EXPECT(note == "portable.txt is here, but this folder can't be written: MechWarrior 3's files are kept in /the/usual/folder instead.");
  }
#endif
}

// In a portable copy the family's settings, its record and the fallback folder are user-data, and old installs and
// family_move do nothing.
TEST(portable_copy_keeps_the_family_lookups_inside) {
  const fs::path dir = fresh("inside");
  put(dir / rekit::kPortableMark, "portable");
  const AnySystem any("1");
  const std::string usual_settings = rekit::family_settings_root();
  const rekit::Portable p = rekit::portable_mode(dir.string());
  EXPECT(p.on);
  rekit::use_portable(p);
  EXPECT(rekit::family_settings_root() == p.data);
  EXPECT(rekit::family_root_record_path() == (fs::path(p.data) / "battletech-root.txt").string());
  std::string why;
  EXPECT(rekit::fallback_data_folder("MechWarrior 3", dir.string(), &why) == p.data);
  const fs::path old = fresh("inside-old") / "MechWarrior 3 Rebuild";
  put(old / "unins000.dat", "dat");
  rekit::OldInstallGame g;
  g.key = "mw3", g.folders = {old.string()};
  g.registered = [] { return std::vector<fs::path>{}; };
  EXPECT(rekit::clear_old_installs(g, dir.string()).empty() && fs::exists(old / "unins000.dat"));
  rekit::use_portable({});
  EXPECT(rekit::family_settings_root() == usual_settings);
}

// The copy-in: saves and path-free settings, copied once, never over the copy's own, never moved; a settings file
// naming a folder stays out; a failed copy takes back what it copied and leaves no mark.
TEST(portable_copy_in_once) {
  const fs::path top = fresh("copy-in"), user = top / "user", data = top / "copy" / "user-data";
  fs::create_directories(data);
  put(user / "pilots" / "Alan.plt", "pilot");
  put(user / "GAME1.SAV", "one"), put(user / "game2.sav", "two");
  put(user / "mw3.cfg", "volume=5\n");
  put(user / "keys.cfg", "fire=space\n");
  put(user / "data-folder.txt", "D:\\Games\\MW3 data\n");
  put(user / "mods" / "big" / "x.txt", "mod");
  rekit::PortableCarry carry;
  carry.saves = {"pilots", "*.sav", "missing"};
  carry.settings = {"mw3.cfg", "keys.cfg", "data-folder.txt", "mods"};
  put(data / "keys.cfg", "fire=enter\n");  // the copy's own: never replaced
  const rekit::PortableCopyIn c = rekit::copy_in_once(user.string(), data.string(), carry);
  for (const std::string& l : c.left) std::printf("  left: %s\n", l.c_str());
  EXPECT(c.copied && c.error.empty() && !c.done_before);
  EXPECT(c.names == (std::vector<std::string>{"pilots", "GAME1.SAV", "game2.sav", "mw3.cfg"}));
  EXPECT(text(data / "pilots" / "Alan.plt") == "pilot" && text(data / "GAME1.SAV") == "one" && text(data / "mw3.cfg") == "volume=5\n");
  EXPECT(text(data / "keys.cfg") == "fire=enter\n" && !fs::exists(data / "data-folder.txt") && !fs::exists(data / "mods"));
  EXPECT(c.left.size() == 3);
  EXPECT(fs::exists(user / "pilots" / "Alan.plt") && fs::exists(user / "GAME1.SAV"));  // copied, never moved
  EXPECT(text(data / rekit::kPortableCopied).find(user.string()) != std::string::npos);
  rekit::Portable p;
  p.marked = p.on = true, p.data = data.string();
  const std::string note = rekit::portable_note(p, c, "MechWarrior 3", user.string());
  std::printf("  %s\n", note.c_str());
  EXPECT(note.find("copied here from " + user.string()) != std::string::npos && note.find((data / "mods").string()) != std::string::npos);
  // Once: the mark stops it, even with new saves in the user folder.
  put(user / "GAME3.SAV", "three");
  const rekit::PortableCopyIn again = rekit::copy_in_once(user.string(), data.string(), carry);
  EXPECT(again.done_before && !again.copied && !fs::exists(data / "GAME3.SAV"));
  EXPECT(rekit::portable_note(p, again, "MechWarrior 3", user.string()).empty());
  // A copy that has saves of its own: only the mark.
  const fs::path own = top / "own" / "user-data";
  put(own / "MINE.SAV", "mine");
  const rekit::PortableCopyIn mine = rekit::copy_in_once(user.string(), own.string(), carry);
  EXPECT(!mine.copied && !fs::exists(own / "pilots") && fs::exists(own / rekit::kPortableCopied));
#if !defined(_WIN32)
  // A save that can't be read: what came before it is taken back, no mark, tried again next start.
  const fs::path later = top / "later" / "user-data";
  fs::create_directories(later);
  chmod((user / "game2.sav").c_str(), 0);
  const rekit::PortableCopyIn failed = rekit::copy_in_once(user.string(), later.string(), carry);
  chmod((user / "game2.sav").c_str(), 0644);
  std::printf("  %s\n", failed.error.c_str());
  EXPECT(!failed.copied && failed.error.find("game2.sav") != std::string::npos && failed.names.empty());
  EXPECT(!fs::exists(later / "pilots") && !fs::exists(later / "GAME1.SAV") && !fs::exists(later / rekit::kPortableCopied));
  EXPECT(rekit::copy_in_once(user.string(), later.string(), carry).copied);
#endif
}
