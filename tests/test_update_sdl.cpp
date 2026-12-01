// The update engine's SDL half (rekit/sdl/update.h) against file:/// stand-ins for the catalog, the homes and the
// release files, signed with test keys: the check, the download (signed sums only), the install's backup, note and swap
// (a folder and an AppImage; no restart), the finished update's count and the start-up check's rules.
#include <SDL3/SDL.h>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <io.h>
#define UPD_DUP _dup
#define UPD_DUP2 _dup2
#define UPD_CLOSE _close
#define UPD_FILENO _fileno
#else
#include <unistd.h>
#define UPD_DUP dup
#define UPD_DUP2 dup2
#define UPD_CLOSE close
#define UPD_FILENO fileno
#endif

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include "check.h"
#include "rekit/manifest.h"
#include "rekit/sdl/update.h"
#include "rekit/sdl/update_serve.h"
#include "rekit/status.h"
#include "update_world.h"
#if REKIT_HAVE_LIBARCHIVE
#include "archive_maker.h"
#endif

namespace fs = std::filesystem;
using rekit::UpdateCheck;
using rekit::sdl::UpdateSource;
using update_world::Env;
using update_world::World;
using update_world::put;
using update_world::read;


TEST(update_sdl_check_and_download) {
  Env env;
  env.set("RE_KIT_TEST", nullptr);
  World w("check", "Demo-{tag}.AppImage", "the new program");
  std::string counts;
  UpdateCheck c = rekit::sdl::check_update(w.src, &counts, nullptr);
  EXPECT(c.kind == UpdateCheck::kNewer && c.tag == "v1.4.0" && c.sources.size() == 2 && counts == "https://counts.example/count");
  EXPECT(c.notes.size() == 1 && c.notes[0].second == "New things.");
  std::string error;
  const std::string dir = rekit::sdl::update_dir(w.src.temp, "demo", &error);
  std::string file;
  bool github = true, cancelled = false;
  EXPECT(rekit::sdl::download_update(w.src, c, dir, nullptr, &file, &github, &error, &cancelled));
  EXPECT(read(file) == "the new program" && !github && fs::path(file).filename() == "Demo-v1.4.0.AppImage");
  // A catalog signed by another key: no check at all.
  UpdateSource other = w.src;
  other.keys = {test_keys::public_key(2)};
  c = rekit::sdl::check_update(other, &counts, nullptr);
  EXPECT(c.kind == UpdateCheck::kFailed && c.words.find("signature does not check") != std::string::npos && counts.empty());
  // A test run asks nothing over the network (file:/// stand-ins are not the network).
  env.set("RE_KIT_TEST", "1");
  UpdateSource net = w.src;
  net.catalogs = {"https://catalog.example/games.json"};
  EXPECT(rekit::sdl::check_update(net, &counts, nullptr).words.find("no network in a test run") != std::string::npos);
}

// The mirror's sums signed by a stranger, then the GitHub file swapped for another: each source judged on its own.
TEST(update_sdl_download_needs_signed_sums) {
  Env env;
  env.set("RE_KIT_TEST", nullptr);
  World w("signed", "Demo-{tag}.AppImage", "the new program", 2, 1);
  std::string counts, error, file;
  const UpdateCheck c = rekit::sdl::check_update(w.src, &counts, nullptr);
  const std::string dir = rekit::sdl::update_dir(w.src.temp, "demo", &error);
  bool github = false, cancelled = false;
  EXPECT(rekit::sdl::download_update(w.src, c, dir, nullptr, &file, &github, &error, &cancelled) && github);
  put(w.root / "github" / "v1.4.0" / "Demo-v1.4.0.AppImage", "a different pgm");  // same size, wrong sum
  EXPECT(!rekit::sdl::download_update(w.src, c, dir, nullptr, &file, &github, &error, &cancelled));
  EXPECT(error.find("om: its checksums' signature does not check") != std::string::npos &&
         error.find("gh: it does not match its checksum") != std::string::npos);
  EXPECT(!fs::exists(fs::path(dir) / "Demo-v1.4.0.AppImage"));
}

#if !defined(_WIN32)
// An AppImage swapped in place with its execute bit, the player's files backed up first, the note left for the next
// start; that start sends the count once (the address curl was given), and not for a version the update did not reach.
TEST(update_sdl_install_appimage_and_count) {
  Env env;
  env.set("RE_KIT_TEST", nullptr);
  World w("appimage", "Demo-{tag}.AppImage", "the new program");
  const fs::path user = w.root / "user", app = w.root / "apps" / "Demo.AppImage";
  put(app, "the old program"), put(user / "saves" / "one.sav", "progress");
  w.src.target = app.string(), w.src.keep = {(user / "saves").string()};
  std::string counts, error, file;
  bool github = false, cancelled = false;
  const UpdateCheck c = rekit::sdl::check_update(w.src, &counts, nullptr);
  const std::string dir = rekit::sdl::update_dir(w.src.temp, "demo", &error);
  EXPECT(rekit::sdl::download_update(w.src, c, dir, nullptr, &file, &github, &error, &cancelled));
  const rekit::sdl::UpdateInstall r = rekit::sdl::install_update(w.src, rekit::InstallKind::kAppImage, user.string(), file, github, c.tag, counts);
  EXPECT(r.quit && read(app) == "the new program" && (fs::status(app).permissions() & fs::perms::owner_exec) != fs::perms::none);
  EXPECT(!r.backup.empty() && read(fs::path(r.backup) / "saves" / "one.sav") == "progress" && !fs::exists(file));
  EXPECT(fs::exists(user / rekit::kUpdateNoteName));
  const fs::path args = w.root / "curl-args.txt";
  env.set("REKIT_CURL_ARGS_TO", args.string().c_str());
  UpdateSource before = w.src;  // the old program starting again: the update did not take, nothing is counted
  std::string fin;
  EXPECT(rekit::sdl::report_finished_update(before, user.string(), nullptr, &fin) == "1.4.0" && fin.empty());
  EXPECT(!fs::exists(args) && !fs::exists(user / rekit::kUpdateNoteName));
  rekit::write_update_note(user.string(), {"1.2.0", "1.4.0", counts, false});
  UpdateSource after = w.src;
  after.recipe.tag = "v1.4.0";
  EXPECT(rekit::sdl::report_finished_update(after, user.string(), nullptr, &fin).empty() && fin == "1.2.0 to 1.4.0 (mirror)");
  EXPECT(read(args).find("https://counts.example/count?kind=update&game=demo&from=1.2.0&to=1.4.0&launcher=game&via=game&src=mirror\n") != std::string::npos);
  rekit::sdl::report_finished_update(after, user.string());  // once
  EXPECT(read(args).find("kind=update") == read(args).rfind("kind=update"));
  // Nothing changes for a development build or an unknown install.
  EXPECT(!rekit::sdl::install_update(w.src, rekit::InstallKind::kDevelopment, user.string(), file, false, c.tag, counts).quit);
}

// keep_now: what is backed up is asked at backup time, so a save made after the start (MW1's loose *.GAM files) is in.
TEST(update_sdl_keep_now_backs_up_saves_made_after_the_start) {
  Env env;
  env.set("RE_KIT_TEST", nullptr);
  World w("keepnow", "Demo-{tag}.AppImage", "the new program");
  const fs::path user = w.root / "user", app = w.root / "apps" / "Demo.AppImage";
  put(app, "the old program"), put(user / "ONE.GAM", "first");
  w.src.target = app.string(), w.src.keep = {(user / "ONE.GAM").string()};
  int asked = 0;
  w.src.keep_now = [&] {
    ++asked;
    std::vector<std::string> now;
    for (const auto& e : fs::directory_iterator(user))
      if (e.path().extension() == ".GAM") now.push_back(e.path().string());
    return now;
  };
  std::string counts, error, file;
  bool github = false, cancelled = false;
  const UpdateCheck c = rekit::sdl::check_update(w.src, &counts, nullptr);
  const std::string dir = rekit::sdl::update_dir(w.src.temp, "demo", &error);
  EXPECT(rekit::sdl::download_update(w.src, c, dir, nullptr, &file, &github, &error, &cancelled));
  put(user / "TWO.GAM", "made after the start");
  const rekit::sdl::UpdateInstall r = rekit::sdl::install_update(w.src, rekit::InstallKind::kAppImage, user.string(), file, github, c.tag, counts);
  std::printf("  asked %d; backup %s\n", asked, r.backup.c_str());
  EXPECT(r.quit && asked == 1 && read(fs::path(r.backup) / "ONE.GAM") == "first" &&
         read(fs::path(r.backup) / "TWO.GAM") == "made after the start");
}

#if REKIT_HAVE_LIBARCHIVE
TEST(update_sdl_install_folder) {
  Env env;
  env.set("RE_KIT_TEST", nullptr);
  World w("folder", "Demo-{tag}-linux.zip",
          write_archive("zip", {{"Demo-v1.4.0/demo", "new"}, {"Demo-v1.4.0/data/b.txt", "b"}}));
  const fs::path user = w.root / "user", game = w.root / "games" / "Demo";
  put(game / "demo", "old"), put(game / "data" / "a.txt", "a");
  std::string werr;
  EXPECT(rekit::write_manifest(game.string(), {}, nullptr, &werr));
  w.src.target = game.string(), w.src.marker = "demo";
  std::string counts, error, file;
  bool github = false, cancelled = false;
  const UpdateCheck c = rekit::sdl::check_update(w.src, &counts, nullptr);
  const std::string dir = rekit::sdl::update_dir(w.src.temp, "demo", &error);
  EXPECT(rekit::sdl::download_update(w.src, c, dir, nullptr, &file, &github, &error, &cancelled));
  // A stranger's folder where the old copy goes aside: nothing is changed, and no note is left.
  put(w.root / "games" / "Demo.old" / "photo.jpg", "the player's");
  rekit::sdl::UpdateInstall r = rekit::sdl::install_update(w.src, rekit::InstallKind::kFolder, user.string(), file, github, c.tag, counts);
  EXPECT(!r.quit && r.words.find("is not this game's") != std::string::npos && read(game / "demo") == "old");
  EXPECT(!fs::exists(user / rekit::kUpdateNoteName));
  fs::remove_all(w.root / "games" / "Demo.old");
  // A stranger's file in the folder (a package unpacked flat into Downloads): refused, every file left where it was.
  put(game / "taxes.pdf", "the player's");
  r = rekit::sdl::install_update(w.src, rekit::InstallKind::kFolder, user.string(), file, github, c.tag, counts);
  EXPECT(!r.quit && r.words.find("taxes.pdf") != std::string::npos && read(game / "taxes.pdf") == "the player's");
  EXPECT(read(game / "demo") == "old" && read(game / "data" / "a.txt") == "a" && !fs::exists(w.root / "games" / "Demo.old"));
  EXPECT(!fs::exists(user / rekit::kUpdateNoteName));
  fs::remove(game / "taxes.pdf");
  r = rekit::sdl::install_update(w.src, rekit::InstallKind::kFolder, user.string(), file, github, c.tag, counts);
  EXPECT(r.quit && read(game / "demo") == "new" && read(game / "data" / "b.txt") == "b" && !fs::exists(game / "data" / "a.txt"));
  EXPECT(r.backup.empty() && !fs::exists(fs::path(dir) / "unpacked"));
}

// A whole in-game update of a folder copy and portable.txt (2026-11-30): the copy keeps what it had. A -portable zip
// (marked) into a copy without the file leaves it without; into a portable copy, the copy's own text stays; the usual
// zip (unmarked) into a portable copy keeps it portable, its user-data with it. The file the record never lists
// doesn't stop the update.
TEST(update_sdl_folder_keeps_the_portable_mark) {
  Env env;
  env.set("RE_KIT_TEST", nullptr);
  struct Case { const char* name; bool copy_marked, zip_marked; };
  for (const Case& c : {Case{"marked-into-unmarked", false, true}, Case{"marked-into-marked", true, true},
                        Case{"usual-into-marked", true, false}}) {
    Files zip = {{"Demo-v1.4.0/demo", "new"}};
    if (c.zip_marked) zip["Demo-v1.4.0/portable.txt"] = "the zip's";
    World w(std::string("portable-") + c.name, "Demo-{tag}-linux.zip", write_archive("zip", zip));
    const fs::path user = w.root / "user", game = w.root / "games" / "Demo";
    put(game / "demo", "old");
    std::string werr;
    EXPECT(rekit::write_manifest(game.string(), {}, nullptr, &werr));  // the record, made before the mark (as packaged)
    std::string save;  // every byte value, so a save comes through byte for byte
    for (int i = 0; i < 512; ++i) save.push_back(static_cast<char>(i & 0xff));
    if (c.copy_marked) put(game / "portable.txt", "mine"), put(game / "user-data" / "pilots" / "pilot.sav", save);
    w.src.target = game.string(), w.src.marker = "demo";
    EXPECT(rekit::sdl::update_blocked(w.src, rekit::InstallKind::kFolder).empty());
    std::string counts, error, file;
    bool github = false, cancelled = false;
    const UpdateCheck u = rekit::sdl::check_update(w.src, &counts, nullptr);
    const std::string dir = rekit::sdl::update_dir(w.src.temp, "demo", &error);
    EXPECT(rekit::sdl::download_update(w.src, u, dir, nullptr, &file, &github, &error, &cancelled));
    const rekit::sdl::UpdateInstall r = rekit::sdl::install_update(w.src, rekit::InstallKind::kFolder, user.string(), file, github, u.tag, counts);
    const bool marked = fs::exists(game / "portable.txt");
    std::printf("  %s: %s; portable.txt %s\n", c.name, r.words.c_str(), marked ? read(game / "portable.txt").c_str() : "none");
    EXPECT(r.quit && read(game / "demo") == "new" && marked == c.copy_marked);
    if (c.copy_marked) EXPECT(read(game / "portable.txt") == "mine" && read(game / "user-data" / "pilots" / "pilot.sav") == save);
  }
}
#endif
#endif

// A Mac update's disk image, read as the folder it mounts as: the flat layout (every release so far, the old-name
// copies) and <Game>/<Game>.app, with what sits beside them (the Applications link, Read me.txt, dot names); refused:
// no app, an app that is a link, two apps, two folders, a folder with no app or two.
TEST(update_sdl_disk_image_app) {
  const fs::path root = fs::path(REKIT_TEST_TMP) / "update-sdl" / "disk-image";
  fs::remove_all(root);
  std::error_code ec;
  // Links need a right Windows may not give: those cases only where a link can be made.
  fs::create_directories(root / "probe" / "to");
  fs::create_directory_symlink(root / "probe" / "to", root / "probe" / "link", ec);
  const bool links = !ec;
  const auto image = [&](const std::string& name) {
    const fs::path m = root / name;
    put(m / "Read me.txt", "read me"), put(m / ".DS_Store", "x"), put(m / ".fseventsd" / "a.app" / "x", "x");
    if (links) fs::create_directory_symlink(root / "probe" / "to", m / "Applications", ec);
    return m;
  };
  const auto app = [](const fs::path& at) { put(at / "Contents" / "Info.plist", "plist"); return at; };
  std::string why;

  const fs::path flat = image("flat");
  const fs::path flat_app = app(flat / "Demo.app");
  EXPECT(rekit::sdl::disk_image_app(flat.string(), &why) == flat_app.string());

  const fs::path folder = image("folder");
  const fs::path inner = app(folder / "Demo" / "Demo.app");
  put(folder / "Demo" / "rebuild-game-folder.txt", "game=demo");
  put(folder / "Demo" / ".background" / "b.png", "b");
  EXPECT(rekit::sdl::disk_image_app(folder.string(), &why) == inner.string());

  // The root app wins over a folder beside it (a flat image with a stray folder).
  const fs::path both = image("both");
  const fs::path both_app = app(both / "Demo.app");
  app(both / "Demo" / "Demo.app");
  EXPECT(rekit::sdl::disk_image_app(both.string(), &why) == both_app.string());

  const auto refused = [&](const fs::path& m, const std::string& said) {
    why.clear();
    const std::string got = rekit::sdl::disk_image_app(m.string(), &why);
    EXPECT(got.empty());
    EXPECT(why.find(said) != std::string::npos);
    if (!got.empty() || why.find(said) == std::string::npos) std::printf("  %s: got \"%s\", why \"%s\"\n", m.filename().string().c_str(), got.c_str(), why.c_str());
  };
  refused(image("empty"), "holds no app");
  const fs::path two = image("two-apps");
  app(two / "Demo.app"), app(two / "Other.app");
  refused(two, "holds 2 apps");
  const fs::path folders = image("two-folders");
  app(folders / "Demo" / "Demo.app"), app(folders / "Other" / "Other.app");
  refused(folders, "2 folders");
  const fs::path none = image("folder-no-app");
  put(none / "Demo" / "Read me.txt", "x");
  refused(none, "Demo holds 0 apps");
  const fs::path in_two = image("folder-two-apps");
  app(in_two / "Demo" / "Demo.app"), app(in_two / "Demo" / "Other.app");
  refused(in_two, "Demo holds 2 apps");
  refused(root / "not-there", "can't be read");
  if (links) {
    const fs::path elsewhere = app(root / "elsewhere" / "Demo.app");
    const fs::path linked = image("app-link");
    fs::create_directory_symlink(elsewhere, linked / "Demo.app", ec);
    refused(linked, "is a link");
    const fs::path inner_link = image("folder-app-link");
    fs::create_directories(inner_link / "Demo");
    fs::create_directory_symlink(elsewhere, inner_link / "Demo" / "Demo.app", ec);
    refused(inner_link, "is a link");
    // A folder that is a link is not the game's folder: not followed, not counted.
    const fs::path folder_link = image("folder-link");
    fs::create_directory_symlink(elsewhere.parent_path(), folder_link / "Demo", ec);
    refused(folder_link, "Demo is a link, not a folder");
  }
  fs::remove_all(root, ec);
}

// The start-up check: once a day, never when the player unticked it, the launcher started the game or in a test run.
TEST(update_sdl_start_check_rules) {
  Env env;
  env.set("RE_KIT_TEST", nullptr), env.set("RE_LAUNCHER", nullptr);
  World w("start", "Demo-{tag}.AppImage", "the new program");
  const fs::path user = w.root / "user";
  int64_t now = 1764000000;
  w.src.now_s = [&now]() { return now; };
  const auto run = [&](UpdateCheck* c) {
    rekit::sdl::StartUpdateCheck s(w.src, user.string());
    std::string counts;
    for (int i = 0; i < 400 && s.running(); ++i) SDL_Delay(25);
    return s.take(c, &counts) && !s.take(c, &counts);
  };
  UpdateCheck c;
  EXPECT(run(&c) && c.kind == UpdateCheck::kNewer && rekit::read_update_prefs(user.string()).last_check == now);
  now += 3600;  // within the day: not asked
  EXPECT(run(&c) && c.kind == UpdateCheck::kFailed && c.words.empty());
  now += 86400;
  env.set("RE_LAUNCHER", "2.2.0");
  EXPECT(run(&c) && c.words.empty());
  env.set("RE_LAUNCHER", nullptr), env.set("RE_KIT_TEST", "1");
  EXPECT(run(&c) && c.words.empty());
  env.set("RE_KIT_TEST", nullptr);
  rekit::write_update_prefs(user.string(), {false, 0});  // DON'T ASK AGAIN
  EXPECT(run(&c) && c.words.empty());
  rekit::write_update_prefs(user.string(), {true, 0});
  EXPECT(run(&c) && c.kind == UpdateCheck::kNewer);
}

#if !defined(_WIN32)
// A folder this user can't change (a Mac app in an admin's Applications): the release page, before any download.
TEST(update_sdl_blocked_when_the_folder_is_read_only) {
  World w("readonly", "Demo-{tag}.AppImage", "the new program");
  const fs::path apps = w.root / "apps", app = apps / "Demo.AppImage";
  put(app, "the old program");
  w.src.target = app.string();
  EXPECT(rekit::sdl::update_blocked(w.src, rekit::InstallKind::kAppImage).empty());
  fs::permissions(apps, fs::perms::owner_read | fs::perms::owner_exec);
  const std::string why = rekit::sdl::update_blocked(w.src, rekit::InstallKind::kAppImage);
  const rekit::sdl::UpdateInstall r =
      rekit::sdl::install_update(w.src, rekit::InstallKind::kAppImage, (w.root / "user").string(), (w.root / "x").string(), false, "v1.4.0", "");
  fs::permissions(apps, fs::perms::owner_all);
  EXPECT(why.find("can't be changed by this user") != std::string::npos && !r.quit && r.words == why);
  EXPECT(read(app) == "the old program" && !fs::exists(w.root / "user"));
  EXPECT(rekit::sdl::update_blocked(w.src, rekit::InstallKind::kDevelopment).find("release page") != std::string::npos);
}
#endif

// Only a folder that is the game's is replaced whole (2026-11-28): one holding a file its record doesn't name, or with
// no record, is refused before anything is downloaded. Ahead of both swaps (the Windows script and the rename here).
TEST(update_sdl_blocked_on_a_folder_not_the_games) {
  World w("notours", "Demo-{tag}.zip", "the new program");
  const fs::path game = w.root / "Downloads";
  put(game / "demo", "the program"), put(game / "data" / "a.txt", "a");
  w.src.target = game.string(), w.src.marker = "demo";
  std::string why = rekit::sdl::update_blocked(w.src, rekit::InstallKind::kFolder);
  EXPECT(why.find("no record") != std::string::npos);
  std::string error;
  EXPECT(rekit::write_manifest(game.string(), {}, nullptr, &error));
  EXPECT(rekit::sdl::update_blocked(w.src, rekit::InstallKind::kFolder).empty());
  put(game / "install" / "mw3.zbd", "the original's"), put(game / "rekit-update-failed.txt", "why");  // stays; the kit's
  put(game / "rebuild-game-folder.txt", "game=demo\n");
  EXPECT(rekit::sdl::update_blocked(w.src, rekit::InstallKind::kFolder).empty());
  put(game / "holiday" / "photo.jpg", "the player's");
  why = rekit::sdl::update_blocked(w.src, rekit::InstallKind::kFolder);
  EXPECT(why.find("holiday/photo.jpg") != std::string::npos && why.find("release page") != std::string::npos);
  EXPECT(read(game / "holiday" / "photo.jpg") == "the player's" && read(game / "demo") == "the program");
#if !defined(_WIN32)
  fs::remove_all(game / "holiday");
  put(game / "locked" / "inside.txt", "?");
  std::error_code ec;
  fs::permissions(game / "locked", fs::perms::none, ec);
  why = rekit::sdl::update_blocked(w.src, rekit::InstallKind::kFolder);
  fs::permissions(game / "locked", fs::perms::owner_all, ec);
  EXPECT(why.find("could be checked") != std::string::npos);
#endif
}

// A folder copy at a drive's top (E:\ on Windows, / here): nothing can move a drive aside, so no update is tried.
TEST(update_sdl_blocked_at_a_drive_root) {
  World w("driveroot", "Demo-{tag}.zip", "the new program");
  w.src.target = fs::path(w.root).root_path().string();
  EXPECT(rekit::sdl::update_blocked(w.src, rekit::InstallKind::kFolder).find("top of its drive") != std::string::npos);
  w.src.target = (w.root / "Demo").string();
  EXPECT(rekit::sdl::update_blocked(w.src, rekit::InstallKind::kFolder).find("top of its drive") == std::string::npos);
}

// A Windows Setup copy's update (DESIGN.md, Existing installs): one in an old default folder moves into the family
// folder (the Setup's /DIR); one the player put anywhere else stays.
TEST(update_sdl_setup_moves_only_old_defaults) {
  const fs::path home = fs::path(REKIT_TEST_TMP) / "setup-move";
  std::error_code ec;
  fs::remove_all(home, ec);
  fs::create_directories(home / "Program Files" / "Pirate's Moon Rebuild");
  struct Saved {
    std::vector<std::pair<std::string, std::string>> was;
    void set(const char* n, const std::string& v) {
      was.push_back({n, std::getenv(n) ? std::getenv(n) : "\x01"});
#if defined(_WIN32)
      _putenv_s(n, v.c_str());
#else
      setenv(n, v.c_str(), 1);
#endif
    }
    ~Saved() {
      for (auto it = was.rbegin(); it != was.rend(); ++it) {
#if defined(_WIN32)
        _putenv_s(it->first.c_str(), it->second == "\x01" ? "" : it->second.c_str());
#else
        if (it->second == "\x01") unsetenv(it->first.c_str());
        else setenv(it->first.c_str(), it->second.c_str(), 1);
#endif
      }
    }
  } env;
  for (const char* v : {"ProgramW6432", "ProgramFiles", "ProgramFiles(x86)"}) env.set(v, (home / "Program Files").string());
  env.set("LOCALAPPDATA", (home / "Local").string()), env.set("APPDATA", (home / "Roaming").string());
  env.set("HOME", home.string()), env.set("XDG_DATA_HOME", (home / "share").string());
  env.set("REKIT_APPLICATIONS", (home / "Applications").string());
  fs::create_directories(home / "Applications");
  UpdateSource src;
  src.game_name = "Pirate's Moon", src.old_defaults = {"Pirate's Moon Rebuild"};
  const std::string to = rekit::sdl::setup_move_dir(src, (home / "Program Files" / "Pirate's Moon Rebuild").string(), false);
  EXPECT(!to.empty() && fs::path(to).filename() == "Pirate's Moon" && fs::path(to).parent_path().filename() == "BattleTech");
  EXPECT(rekit::sdl::setup_move_dir(src, (home / "D-Games" / "Pirate's Moon Rebuild").string(), false).empty());  // a pick
  src.old_defaults.clear();
  EXPECT(rekit::sdl::setup_move_dir(src, (home / "Program Files" / "Pirate's Moon Rebuild").string(), false).empty());
  fs::remove_all(home, ec);
}

namespace {
struct Asked {
  int exit = -1;
  std::vector<rekit::UpdateMessage> steps;
  rekit::UpdateMessage last;
  int other = 0;  // stdout lines that are not messages
};
// serve_update with stdout in a file, its lines read back.
Asked ask_update(const UpdateSource& src, rekit::InstallKind kind, const fs::path& user, const std::vector<std::string>& args) {
  Asked a;
  const fs::path out = fs::path(src.temp).parent_path() / "update-out.txt";
  fs::create_directories(out.parent_path());
  std::fflush(stdout);
  const int keep = UPD_DUP(UPD_FILENO(stdout));
  std::FILE* f = std::fopen(out.string().c_str(), "wb");
  UPD_DUP2(UPD_FILENO(f), UPD_FILENO(stdout));
  a.exit = rekit::sdl::serve_update(src, kind, user.string(), args);
  std::fflush(stdout);
  UPD_DUP2(keep, UPD_FILENO(stdout));
  UPD_CLOSE(keep), std::fclose(f);
  std::ifstream in(out);
  for (std::string line; std::getline(in, line);) {
    rekit::UpdateMessage m;
    if (!rekit::parse_update_message(line, &m)) ++a.other;
    else if (m.done) a.last = m;
    else a.steps.push_back(m);
  }
  return a;
}
bool has_step(const Asked& a, const std::string& name) {
  for (const rekit::UpdateMessage& m : a.steps)
    if (m.step == name) return true;
  return false;
}
}  // namespace

// G3 (2026-11-28): `game --update --to <tag>`, the launcher asking a copy it did not install to update itself. The game
// trusts only the tag: its own check must find that tag, newest and newer than itself; then UPDATE NOW's steps without
// a restart, the note counted as the launcher's. A stale failure note from an earlier try is cleared first.
TEST(update_serve_installs_the_asked_tag_only) {
  Env env;
  env.set("RE_KIT_TEST", nullptr);
  World w("serve", "Demo-{tag}.AppImage", "the new program");
  const fs::path user = w.root / "user", app = w.root / "apps" / "Demo.AppImage";
  put(app, "the old program"), put(user / "saves" / "one.sav", "progress");
  w.src.target = app.string(), w.src.keep = {(user / "saves").string()};
  w.src.no_restart = false;  // --update itself stops the restart
  EXPECT(rekit::sdl::serves_update({"--update", "--to", "v1.4.0"}) && !rekit::sdl::serves_update({"--setup"}));
  EXPECT(rekit::sdl::served_update(w.src) == rekit::kServedUpdate && rekit::sdl::served_update(UpdateSource{}) == 0);
  // Refused: no tag, a tag that is not the newest, a development build. Nothing changes.
  Asked a = ask_update(w.src, rekit::InstallKind::kAppImage, user, {"--to"});
  EXPECT(a.exit == 2 && a.last.done && !a.last.ok && !a.last.why.empty() && a.other == 0);
  a = ask_update(w.src, rekit::InstallKind::kAppImage, user, {"--to", "v1.3.0"});
  EXPECT(a.exit == 2 && a.last.why.find("not the newest") != std::string::npos && read(app) == "the old program");
  a = ask_update(w.src, rekit::InstallKind::kDevelopment, user, {"--to", "v1.4.0"});
  EXPECT(a.exit == 2 && read(app) == "the old program");
  UpdateSource current = w.src;
  current.recipe.tag = "v1.4.0";
  a = ask_update(current, rekit::InstallKind::kAppImage, user, {"--to", "v1.4.0"});
  EXPECT(a.exit == 2 && a.last.why.find("up to date") != std::string::npos);
#if !defined(_WIN32)  // on Windows the install hands over to the kit's helper (update_setup_script_records_...)
  // A stale failure note, then the asked tag: installed, no restart, the version on the last line.
  const fs::path stale = w.root / "temp" / "rekit-update-demo" / rekit::kUpdateFailedName;
  put(stale, "setup 1 all\n");
  EXPECT(rekit::sdl::update_failed_words(w.src) != "");
  a = ask_update(w.src, rekit::InstallKind::kAppImage, user, {"--to", "v1.4.0"});
  EXPECT(a.exit == 0 && a.last.ok && a.last.version == "1.4.0" && a.last.pending.empty() && a.other == 0);
  EXPECT(has_step(a, "check") && has_step(a, "download") && has_step(a, "backup") && has_step(a, "install"));
  EXPECT(read(app) == "the new program" && !fs::exists(stale) && rekit::sdl::update_failed_words(w.src).empty());
  EXPECT(read(user / rekit::kUpdateNoteName).find("agent=launcher") != std::string::npos);
  EXPECT(read(user / rekit::kUpdateLogName).find("--update: 1.4.0") != std::string::npos);
  // Counted once by the next start, as the launcher's.
  const fs::path args = w.root / "curl-args.txt";
  env.set("REKIT_CURL_ARGS_TO", args.string().c_str());
  UpdateSource after = w.src;
  after.recipe.tag = "v1.4.0";
  rekit::sdl::report_finished_update(after, user.string());
  EXPECT(read(args).find("kind=update&game=demo&from=1.2.0&to=1.4.0&launcher=launcher&via=launcher&src=mirror") != std::string::npos);
#endif
}

// What a failure note says, in a player's words (the code stays in the log): the launcher shows these from --status.
TEST(update_failed_words_for_each_note) {
  using rekit::sdl::update_failed_words_for;
  EXPECT(update_failed_words_for("setup 1223 user").find("not allowed to run") != std::string::npos);
  EXPECT(update_failed_words_for("setup 1 all").find("not allowed to run") != std::string::npos);
  EXPECT(update_failed_words_for("setup 1 user") == "The update did not finish.");
  EXPECT(update_failed_words_for("setup 5 all") == "The update was canceled.");
  EXPECT(update_failed_words_for("setup -1073741510 user") == "The update did not finish.");
  EXPECT(update_failed_words_for("The update was not put in place: the old copy could not be moved aside or replaced.")
             .rfind("The update did not finish", 0) == 0);
  for (const std::string& s : {update_failed_words_for("setup 1223 all"), update_failed_words_for("setup 3 user")})
    EXPECT(s.find("1223") == std::string::npos && s.find(" 3") == std::string::npos);
  // Read only, and "" with none.
  World w("failed-words", "Demo-{tag}.AppImage", "x");
  EXPECT(rekit::sdl::update_failed_words(w.src).empty());
  const fs::path note = w.root / "temp" / "rekit-update-demo" / rekit::kUpdateFailedName;
  put(note, "setup 2 user\r\n");
  std::string detail;
  EXPECT(rekit::sdl::update_failed_words(w.src, &detail) == "The update was canceled." && detail == "setup 2 user" && fs::exists(note));
}

// The folder helper's waits on held files (kUpdateRetriesName, 2026-12-01): logged once by the next start, finished or
// not, then gone; a start with none logs nothing of them.
TEST(update_helper_waits_logged_once) {
  World w("helper-waits", "Demo-{tag}.AppImage", "x");
  std::string error;  // the kit's own folder, as the update that wrote the script made it
  const fs::path user = w.root / "user", waits = fs::path(rekit::sdl::update_dir(w.src.temp, "demo", &error)) / rekit::kUpdateRetriesName;
  UpdateSource after = w.src;
  after.recipe.tag = "v1.4.0";
  put(waits, "move Demo: try 1 failed\r\nmove Demo: try 2 failed\r\nmove Demo: try 3 failed\r\n");
  rekit::write_update_note(user.string(), {"1.2.0", "1.4.0", "", false});
  rekit::sdl::report_finished_update(after, user.string());
  const std::string log = read(user / rekit::kUpdateLogName);
  std::printf("  log: %s", log.c_str());
  EXPECT(log.find("the helper waited on held files, 3 tries failed: move Demo: try 1 failed ... move Demo: try 3 failed\n") !=
             std::string::npos && log.find("finished 1.2.0 to 1.4.0") != std::string::npos && !fs::exists(waits));
  rekit::write_update_note(user.string(), {"1.4.0", "1.5.0", "", false});  // not finished: still logged, once
  put(waits, "move Demo.new: try 1 failed\r\n");
  rekit::sdl::report_finished_update(after, user.string());
  rekit::sdl::report_finished_update(after, user.string());
  const std::string log2 = read(user / rekit::kUpdateLogName);
  EXPECT(log2.find("held files, 1 try failed: move Demo.new: try 1 failed\n") != std::string::npos &&
         log2.find("held files, 1 try") == log2.rfind("held files, 1 try") && !fs::exists(waits));
}

#if defined(_WIN32)
// The folder helper run for real (2026-12-01, release gate W6): a file of the copy held for a moment, as a scanner holds
// what an update just wrote, is waited out with each failed try noted; held past the limit, the update is undone whole
// (what stays back in the old copy, the new one left beside it) and the failure said. A handle without
// FILE_SHARE_DELETE keeps the folder it is in from moving.
TEST(update_folder_script_waits_out_a_held_file) {
  const fs::path dir = fs::path(REKIT_TEST_TMP) / "update-sdl" / "folder-script";
  const auto u8s = [](const fs::path& p) {
    const std::u8string t = p.u8string();
    return std::string(t.begin(), t.end());
  };
  for (const auto& [hold_ms, swaps] : {std::pair<int, bool>{3000, true}, {20000, false}}) {
    fs::remove_all(dir);
    const fs::path game = dir / "Demo", fresh = dir / "Demo.new", helper = dir / "temp";
    put(game / "demo.exe", "old"), put(game / "user-data" / "save.sav", "progress"), put(fresh / "demo.exe", "new");
    fs::create_directories(helper);
    const fs::path script = helper / rekit::kUpdateScriptName, note = helper / rekit::kUpdateFailedName,
                   waits = helper / rekit::kUpdateRetriesName;
    // pid 3: never a process's (Windows' ids are multiples of 4), so the script does not wait.
    std::ofstream(script, std::ios::binary) << rekit::windows_folder_script(u8s(fresh), u8s(game), 3, "", {"user-data"});
    HANDLE held = CreateFileW((game / "demo.exe").c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    EXPECT(held != INVALID_HANDLE_VALUE);
    std::thread let_go([held, ms = hold_ms] {
      std::this_thread::sleep_for(std::chrono::milliseconds(ms));
      CloseHandle(held);
    });
    const auto t0 = std::chrono::steady_clock::now();
    const std::string cmd_script = u8s(script);
    const char* argv[] = {"C:\\Windows\\System32\\cmd.exe", "/d", "/c", cmd_script.c_str(), nullptr};
    SDL_Process* p = SDL_CreateProcess(argv, false);
    int exit = -1;
    EXPECT(p && SDL_WaitProcess(p, true, &exit));
    if (p) SDL_DestroyProcess(p);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    let_go.join();
    const std::string tries = read(waits);
    size_t n = 0;
    for (size_t at = tries.find("move Demo: try "); at != std::string::npos; at = tries.find("move Demo: try ", at + 1)) ++n;
    std::printf("  held %d ms: the script took %.1f s, %zu failed tries noted, %s\n", hold_ms, secs, n,
                fs::exists(note) ? "the failure noted" : "no failure note");
    if (swaps)
      EXPECT(read(game / "demo.exe") == "new" && read(game / "user-data" / "save.sav") == "progress" && !fs::exists(fresh) &&
             !fs::exists(dir / "Demo.old") && !fs::exists(note) && n >= 1 && n < rekit::kHelperMoveTries);
    else
      EXPECT(read(game / "demo.exe") == "old" && read(game / "user-data" / "save.sav") == "progress" &&
             read(fresh / "demo.exe") == "new" && !fs::exists(fresh / "user-data") && !fs::exists(dir / "Demo.old") &&
             fs::exists(note) && n == static_cast<size_t>(rekit::kHelperMoveTries) && secs > 9 && secs < 16);
    EXPECT(!fs::exists(script));  // removed last, whatever happened
  }
  fs::remove_all(dir);
}

// The swap started as the game starts it (start_helper) while the game has a file open inside the copy (a portable copy's
// log in its user-data, opened as the C runtime opens it: inheritable), the game gone before the first move (12-01,
// release gate W6): the helper holds nothing of the game's, so the copy is swapped at the first try.
TEST(update_helper_holds_nothing_of_the_game) {
  const fs::path dir = fs::path(REKIT_TEST_TMP) / "update-sdl" / "helper-handles";
  fs::remove_all(dir);
  const auto u8s = [](const fs::path& p) {
    const std::u8string t = p.u8string();
    return std::string(t.begin(), t.end());
  };
  const fs::path game = dir / "Demo", fresh = dir / "Demo.new", helper = dir / "temp";
  put(game / "demo.exe", "old"), put(game / "user-data" / "save.sav", "progress"), put(game / "user-data" / "demo.log", "log"),
      put(fresh / "demo.exe", "new");
  fs::create_directories(helper);
  const fs::path script = helper / rekit::kUpdateScriptName, note = helper / rekit::kUpdateFailedName, waits = helper / rekit::kUpdateRetriesName;
  // The game: a process the script waits for (ping, about 2 s), so the log is closed here before the first move.
  STARTUPINFOW si{};
  si.cb = sizeof si;
  PROCESS_INFORMATION game_proc{};
  std::wstring ping = L"C:\\Windows\\System32\\PING.EXE -n 3 127.0.0.1";
  EXPECT(CreateProcessW(nullptr, ping.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &game_proc));
  std::ofstream(script, std::ios::binary) << rekit::windows_folder_script(u8s(fresh), u8s(game), game_proc.dwProcessId, "", {"user-data"});
  SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
  HANDLE log = CreateFileW((game / "user-data" / "demo.log").c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  EXPECT(log != INVALID_HANDLE_VALUE);
  const auto t0 = std::chrono::steady_clock::now();
  EXPECT(rekit::sdl::start_helper({"C:\\Windows\\System32\\cmd.exe", "/d", "/c", u8s(script)}, u8s(helper)));
  CloseHandle(log);  // the game ends: its own handle closed
  WaitForSingleObject(game_proc.hProcess, 10000);
  CloseHandle(game_proc.hThread), CloseHandle(game_proc.hProcess);
  while (fs::exists(script) && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(40))
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  std::printf("  helper: %.1f s, %s, tries noted: %s\n", secs, fs::exists(note) ? "the failure noted" : "no failure note",
              fs::exists(waits) ? read(waits).c_str() : "none\n");
  EXPECT(read(game / "demo.exe") == "new" && read(game / "user-data" / "save.sav") == "progress" && read(game / "user-data" / "demo.log") == "log");
  EXPECT(!fs::exists(fresh) && !fs::exists(dir / "Demo.old") && !fs::exists(note) && !fs::exists(waits) && !fs::exists(script));
  fs::remove_all(dir);
}

// The Setup script's failure path, run for real with a stand-in Setup (this program, copied, ending with the code
// asked for): a non-zero end (a declined permission prompt ends the Setup so) leaves "setup <code> <scope>" beside the
// script; a Setup that ends well leaves nothing.
TEST(update_setup_script_records_a_setup_that_did_not_finish) {
  const fs::path dir = fs::path(REKIT_TEST_TMP) / "update-sdl" / "setup-script";
  fs::remove_all(dir);
  fs::create_directories(dir);
  wchar_t self[MAX_PATH];
  GetModuleFileNameW(nullptr, self, MAX_PATH);
  for (const auto& [code, all, want] : {std::tuple<int, bool, std::string>{1, true, "setup 1 all"}, {1223, false, "setup 1223 user"}, {0, false, ""}}) {
    const fs::path setup = dir / "Demo-Setup.exe", script = dir / "rekit-update.cmd", note = dir / rekit::kUpdateFailedName;
    fs::remove(note);
    fs::copy_file(self, setup, fs::copy_options::overwrite_existing);
    for (const auto& e : fs::directory_iterator(fs::path(self).parent_path()))  // its DLLs beside it (SDL3.dll)
      if (e.path().extension() == ".dll") fs::copy_file(e.path(), dir / e.path().filename(), fs::copy_options::skip_existing);
    const std::u8string su = setup.u8string();
    // pid 3: never a process's (Windows' ids are multiples of 4), so the script does not wait.
    std::ofstream(script, std::ios::binary) << rekit::windows_setup_script(std::string(su.begin(), su.end()), all, 3, "");
    _putenv_s("REKIT_STAND_IN_SETUP_EXIT", std::to_string(code).c_str());
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "REKIT_STAND_IN_SETUP_EXIT", std::to_string(code).c_str(), true);
    const std::u8string sc = script.u8string();
    const std::string cmd_script(sc.begin(), sc.end());
    const char* argv[] = {"C:\\Windows\\System32\\cmd.exe", "/d", "/c", cmd_script.c_str(), nullptr};
    SDL_Process* p = SDL_CreateProcess(argv, false);
    int exit = -1;
    EXPECT(p && SDL_WaitProcess(p, true, &exit));
    if (p) SDL_DestroyProcess(p);
    _putenv_s("REKIT_STAND_IN_SETUP_EXIT", "");
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "REKIT_STAND_IN_SETUP_EXIT");
    std::string said = read(note);
    while (!said.empty() && (said.back() == '\n' || said.back() == '\r' || said.back() == ' ')) said.pop_back();
    std::printf("  setup ended %d: note \"%s\"\n", code, said.c_str());
    EXPECT(said == want && !fs::exists(setup));  // the script removes the Setup it ran
    EXPECT(!fs::exists(script));                 // and itself, last: the launcher waits for that (UpdateMessage::helper)
  }
}
#endif

// The player's files beside the program (user-data: a portable copy's, and the fallback folder's) stay with the copy
// by default: an update neither counts them as foreign nor removes them (2026-11-29). portable.txt ships in the zip.
TEST(update_sdl_user_data_stays_by_default) {
  const rekit::sdl::UpdateSource src;
  EXPECT(std::find(src.stay.begin(), src.stay.end(), "user-data") != src.stay.end());
  EXPECT(std::find(src.stay.begin(), src.stay.end(), "portable.txt") == src.stay.end());
  const fs::path dir = fs::path(REKIT_TEST_TMP) / "update-user-data";
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir / "user-data" / "saves");
  std::ofstream(dir / "game.exe") << "game";
  std::ofstream(dir / "portable.txt") << "portable";
  std::string err;
  EXPECT(rekit::write_manifest(dir.string(), {}, nullptr, &err));
  std::ofstream(dir / "user-data" / "saves" / "pilot.sav") << "the player's";
  bool no_manifest = false, unseen = false;
  EXPECT(rekit::foreign_files(dir.string(), src.stay, 10, &no_manifest, &unseen).empty() && !no_manifest && !unseen);
  fs::remove_all(dir, ec);
}
