// Other games a game needs (DESIGN.md, Other games a game needs): where their files go, the atomic install one writer
// wins, the users record, the scope, and a Mac app moving into a folder made this way.
#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <process.h>
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "check.h"
#include "rekit/family_root.h"
#include "rekit/files.h"
#include "rekit/game_folder.h"
#include "rekit/game_location.h"
#include "rekit/manifest.h"
#include "rekit/needs.h"
#include "rekit/shared_original.h"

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

bool same(const fs::path& a, const fs::path& b) {
  std::error_code ec;
  return fs::equivalent(a, b, ec) && !ec;
}

// A folder's identity (its volume and inode, or file ID): the same folder, not one of that name made again.
std::string folder_id(const fs::path& p) {
#if defined(_WIN32)
  HANDLE h = CreateFileW(p.wstring().c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                         FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  if (h == INVALID_HANDLE_VALUE) return "";
  BY_HANDLE_FILE_INFORMATION i{};
  const bool ok = GetFileInformationByHandle(h, &i) != 0;
  CloseHandle(h);
  return ok ? std::to_string(i.dwVolumeSerialNumber) + ":" + std::to_string(i.nFileIndexHigh) + ":" + std::to_string(i.nFileIndexLow) : "";
#else
  struct stat st;
  return ::stat(p.c_str(), &st) == 0 ? std::to_string(st.st_dev) + ":" + std::to_string(st.st_ino) : "";
#endif
}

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
  ~ProcessEnv() {
    for (const auto& [n, v] : was) raw(n, v.c_str());
    for (const std::string& n : unset) raw(n, nullptr);
  }
};

struct Home {
  ProcessEnv env;
  fs::path home;
  explicit Home(const char* name) {
    home = fs::path(REKIT_TEST_TMP) / name;
    std::error_code ec;
    fs::remove_all(home, ec);
    fs::create_directories(home / "Applications");
    env.set("HOME", home.string());
    env.set("XDG_DATA_HOME", (home / "share").string());
    env.set("APPDATA", (home / "Roaming").string());
    env.set("LOCALAPPDATA", (home / "Local").string());
    env.set("ProgramFiles", (home / "Program Files").string());
    env.set("REKIT_APPLICATIONS", (home / "Applications").string());
    env.set("RE_KIT_TEST", "1");
  }
};

// The stand-in installer: a game's files into `out` (which must not exist yet).
int fills = 0;
bool fill_ok(const std::string& out, std::string*) {
  ++fills;
  if (fs::exists(out)) return false;
  put(fs::path(out) / "zbd" / "reader.zbd", "the files");
  return true;
}

const std::string kSha(64, 'e');

rekit::NeedInstall go(const std::function<bool(const std::string&, std::string*)>& fill = fill_ok, bool all_users = false) {
  return rekit::install_need("MechWarrior 3", "mw3", "MechWarrior 3", all_users, "mw1", kSha, "MW3.zip", fill);
}

}  // namespace

TEST(needs_install_into_that_games_family_folder) {
  Home h("needs_place");
  fills = 0;
  const rekit::NeedInstall r = go();
  const fs::path l = fs::path(rekit::default_family_root(false)) / "MechWarrior 3";
  EXPECT(r.ok && fills == 1 && same(r.install, l / "install") && read(l / "install" / "zbd" / "reader.zbd") == "the files");
  EXPECT(read(l / rekit::kGameFolderMark).find("game=mw3\n") != std::string::npos && !fs::exists(l / "install.part"));
  EXPECT(rekit::check_files(r.install, {}, nullptr).ok() && rekit::read_source_record(r.install) == kSha);
  EXPECT(rekit::need_users(r.install) == std::vector<std::string>({"mw1"}));
  // That game's own two places: its family folder's install/ first.
  const std::vector<std::string> p = rekit::need_places("MechWarrior 3", "MechWarrior 3", false);
  EXPECT(p.size() == 2 && same(p[0], l / "install") &&
         p[1] == (fs::path(rekit::family_settings_root()) / "MechWarrior 3" / "install").string());
  // Filled already: busy, nothing written, never twice.
  const rekit::NeedInstall again = go();
  EXPECT(!again.ok && again.busy && fills == 1);
}

// That game's install\ there and empty (an all-users Setup's, with rights for every account; 2026-11-29): filled in
// place, the folder itself kept (its identity and mode), a stage a stopped try left cleared first.
TEST(needs_install_fills_an_existing_install_folder_in_place) {
  Home h("needs_in_place");
  const fs::path l = fs::path(rekit::default_family_root(false)) / "MechWarrior 3", to = l / "install";
  std::string why;
  EXPECT(rekit::claim_game_folder(l.string(), "mw3", &why));
  fs::create_directories(to);
  fs::permissions(to, fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec);
  put(to / rekit::kFillStage / "half.dat", "a stopped try's");  // no mark: the copy there (none) is whole
  const std::string id = folder_id(to);
  fills = 0;
  const rekit::NeedInstall r = go();
  EXPECT(r.ok && fills == 1 && same(r.install, to) && read(to / "zbd" / "reader.zbd") == "the files");
  EXPECT(!id.empty() && folder_id(to) == id);
#if !defined(_WIN32)  // its mode (Windows has only the read-only bit here; its ACL is the PC check)
  EXPECT((fs::status(to).permissions() & fs::perms::all) == (fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec));
#endif
  EXPECT(!fs::exists(to / rekit::kFillStage) && !fs::exists(to / rekit::kFillOld) && !fs::exists(to / rekit::kFillMark));
  EXPECT(!fs::exists(to / "half.dat") && !fs::exists(l / "install.part") && !fs::exists(l / "install.new"));
  EXPECT(rekit::check_files(r.install, {}, nullptr).ok() && rekit::read_source_record(r.install) == kSha);
  EXPECT(rekit::need_users(r.install) == std::vector<std::string>({"mw1"}));
}

TEST(needs_users_record) {
  Home h("needs_users");
  const fs::path d = h.home / "install";
  fs::create_directories(d);
  std::string why;
  EXPECT(rekit::add_need_user(d.string(), "mw1", &why) && rekit::add_need_user(d.string(), "mw1", &why) &&
         rekit::add_need_user(d.string(), "mw1r", &why));
  EXPECT(rekit::need_users(d.string()) == std::vector<std::string>({"mw1", "mw1r"}));
}

TEST(needs_fall_back_to_the_user_folder) {
  Home h("needs_fallback");
  const fs::path l = fs::path(rekit::default_family_root(false)) / "MechWarrior 3";
  put(l / "notes.txt", "someone's");  // a folder by that name of someone else's: never written
  const rekit::NeedInstall r = go();
  const fs::path user = fs::path(rekit::family_settings_root()) / "MechWarrior 3" / "install";
  EXPECT(r.ok && same(r.install, user) && !fs::exists(l / "install") && read(l / "notes.txt") == "someone's");
}

TEST(needs_one_writer_wins) {
  Home h("needs_writers");
  const fs::path l = fs::path(rekit::default_family_root(false)) / "MechWarrior 3", part = l / "install.part";
  // A failed install into a folder it made: the folder is gone again.
  EXPECT(!go([](const std::string&, std::string* w) { return *w = "no", false; }).ok && !fs::exists(l));
  std::string why;
  EXPECT(rekit::claim_game_folder(l.string(), "mw3", &why));
  fills = 0;
  // Another setup's .part (no kit mark): busy, nothing touched.
  put(part / "half.dat", "theirs");
  rekit::NeedInstall r = go();
  EXPECT(!r.ok && r.busy && fills == 0 && read(part / "half.dat") == "theirs");
  fs::remove_all(part);
  // A live kit writer (this process's id): busy.
  put(part / rekit::kNeedPartMark, "pid=" + std::to_string(
#if defined(_WIN32)
                                             static_cast<long>(_getpid())
#else
                                             static_cast<long>(getpid())
#endif
                                                 ) + "\n");
  r = go();
  EXPECT(!r.ok && r.busy && fills == 0 && fs::exists(part));
  fs::remove_all(part);
  // A day-old mark whose pid is alive (reused since): stale, cleared, and installed.
  put(part / rekit::kNeedPartMark, "pid=" + std::to_string(
#if defined(_WIN32)
                                             static_cast<long>(_getpid())
#else
                                             static_cast<long>(getpid())
#endif
                                                 ) + "\nat=1000\n");
  r = go();
  EXPECT(r.ok && fills == 1 && !fs::exists(part));
  fs::remove_all(l / "install");
  fills = 0;
  // A killed try's (its process gone): cleared, and installed.
  put(part / rekit::kNeedPartMark, "pid=2147483000\n");
  put(part / "install" / "half.dat", "killed");
  r = go();
  EXPECT(r.ok && fills == 1 && !fs::exists(part) && !fs::exists(l / "install" / "half.dat"));
  fs::remove_all(l / "install");
  // Another writer finishing first, while this one fills: this one's work is dropped, theirs kept.
  r = go([&](const std::string& out, std::string* w) {
    put(l / "install" / "zbd" / "reader.zbd", "the other writer's");
    return fill_ok(out, w);
  });
  EXPECT(!r.ok && r.busy && read(l / "install" / "zbd" / "reader.zbd") == "the other writer's" && !fs::exists(part));
  fs::remove_all(l / "install");
  // The installer failing: nothing left but the claimed folder.
  r = go([](const std::string&, std::string* w) { return *w = "the disc is damaged", false; });
  EXPECT(!r.ok && !r.busy && r.why == "the disc is damaged" && !fs::exists(l / "install") && !fs::exists(part));
  r = go([](const std::string&, std::string* w) { return *w = "cancelled", false; });
  EXPECT(!r.ok && r.cancelled && !fs::exists(part));
}

namespace {
long this_pid_for_test() {
#if defined(_WIN32)
  return static_cast<long>(_getpid());
#else
  return static_cast<long>(getpid());
#endif
}
}  // namespace

// A second setup while the first is still putting its copy together inside install\ (its claim live, its stage there
// with no mark yet): busy, the first one's stage untouched. The stage is looked at only under the claim.
TEST(needs_second_setup_leaves_a_live_fill_alone) {
  Home h("needs_live_stage");
  const fs::path l = fs::path(rekit::default_family_root(false)) / "MechWarrior 3", to = l / "install", part = l / "install.part";
  std::string why;
  EXPECT(rekit::claim_game_folder(l.string(), "mw3", &why));
  fs::create_directories(to);
  put(part / rekit::kNeedPartMark, "pid=" + std::to_string(this_pid_for_test()) + "\nat=" + std::to_string(std::time(nullptr)) + "\n");
  put(to / rekit::kFillStage / "zbd" / "reader.zbd", "the first setup's");
  fills = 0;
  const rekit::NeedInstall r = go();
  EXPECT(!r.ok && r.busy && fills == 0 && fs::exists(part));
  EXPECT(read(to / rekit::kFillStage / "zbd" / "reader.zbd") == "the first setup's");
}

// A put in place that stopped part way (its claim's process gone, its mark at phase=up): the next try clears the dead
// claim, takes its own, and only then finishes the stopped one; the copy is whole, so busy, and nothing is left behind.
TEST(needs_stopped_fill_finished_under_the_claim) {
  Home h("needs_stopped_fill");
  const fs::path l = fs::path(rekit::default_family_root(false)) / "MechWarrior 3", to = l / "install", part = l / "install.part";
  std::string why;
  EXPECT(rekit::claim_game_folder(l.string(), "mw3", &why));
  fs::create_directories(to / rekit::kFillOld);
  put(part / rekit::kNeedPartMark, "pid=2147483000\n");
  put(to / rekit::kFillMark, "phase=up\n");
  put(to / rekit::kFillStage / "zbd" / "reader.zbd", "the stopped try's");
  fills = 0;
  const rekit::NeedInstall r = go();
  EXPECT(!r.ok && r.busy && fills == 0 && read(to / "zbd" / "reader.zbd") == "the stopped try's");
  EXPECT(!fs::exists(to / rekit::kFillStage) && !fs::exists(to / rekit::kFillOld) && !fs::exists(to / rekit::kFillMark));
  EXPECT(!fs::exists(part));
}

// A standard user of an all-users install (2026-11-29, kept as the intended behavior): {app} and its parent not
// theirs, install\ writable by every account. The need goes to that user's own folder; nothing is written in {app}
// or its install\ (a later change must not send such users into the shared install\).
TEST(needs_unelevated_all_users_install_goes_to_the_user_folder) {
#if !defined(_WIN32)
  if (geteuid() == 0) return;  // root writes anywhere: the case can't be made
  Home h("needs_unelevated");
  const fs::path root = rekit::default_family_root(true), l = root / "MechWarrior 3", to = l / "install";
  std::string why;
  EXPECT(rekit::claim_game_folder(l.string(), "mw3", &why));
  fs::create_directories(to);
  const auto listing = [](const fs::path& d) {
    std::vector<std::string> n;
    for (const auto& e : fs::directory_iterator(d)) n.push_back(e.path().filename().string());
    std::sort(n.begin(), n.end());
    return n;
  };
  const std::vector<std::string> before = listing(l);
  fs::permissions(to, fs::perms::all);
  fs::permissions(l, fs::perms::owner_read | fs::perms::owner_exec | fs::perms::group_read | fs::perms::group_exec |
                         fs::perms::others_read | fs::perms::others_exec);
  fs::permissions(root, fs::status(l).permissions());
  fills = 0;
  const rekit::NeedInstall r = go(fill_ok, true);
  fs::permissions(root, fs::perms::owner_all);
  fs::permissions(l, fs::perms::owner_all);
  const fs::path user = fs::path(rekit::family_settings_root()) / "MechWarrior 3" / "install";
  EXPECT(r.ok && fills == 1 && same(r.install, user) && read(user / "zbd" / "reader.zbd") == "the files");
  EXPECT(fs::is_empty(to) && listing(l) == before);
#endif
}

TEST(needs_scope_per_user_never_all_users) {
  Home h("needs_scope");
  // An all-users root recorded (an all-users install's): a run for one user uses its own root.
  rekit::FamilyRoot rec;
  rec.root = (h.home / "Program Files" / "BattleTech").string(), rec.scope = "all", rec.by = "mw3";
  std::string why;
  EXPECT(rekit::write_family_root(rec, &why));
  EXPECT(rekit::need_root(false, &why) == rekit::default_family_root(false));
  EXPECT(rekit::need_root(true, &why) == rec.root);
  const rekit::NeedInstall r = go();
  EXPECT(r.ok && !fs::exists(fs::path(rec.root) / "MechWarrior 3"));
  // One user's root recorded: taken.
  rec.root = (h.home / "Games" / "BattleTech").string(), rec.scope = "user";
  EXPECT(rekit::write_family_root(rec, &why) && rekit::need_root(false, &why) == rec.root);
}

TEST(needs_folder_takes_its_mac_app) {
  Home h("needs_mac");
  const rekit::NeedInstall r = go();
  EXPECT(r.ok);
  const fs::path l = fs::path(r.install).parent_path(), app = h.home / "Applications" / "MechWarrior 3.app";
  put(app / "Contents" / "MacOS" / "mw3", "m");
  std::string moved, error;
  EXPECT(rekit::move_mac_app_into(app.string(), l.string(), "mw3", &moved, &error));
  EXPECT(read(l / "MechWarrior 3.app" / "Contents" / "MacOS" / "mw3") == "m" && read(l / "install" / "zbd" / "reader.zbd") == "the files");
}
