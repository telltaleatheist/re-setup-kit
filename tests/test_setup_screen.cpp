// The setup screen (rekit/sdl/setup_screen.h), hidden on SDL's dummy driver: no window is ever shown and no
// picker ever opens (picker_opener is a counter that must stay at 0). Each run ends at a fixed count of frames or
// at its walk's end. A fake game ("Demo Game") is found, offered, installed, refused.
#include <SDL3/SDL.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#if !defined(_WIN32)
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include "check.h"
#include "file_url.h"
#include "rekit/family_root.h"
#include "rekit/game_folder.h"
#include "rekit/shared_original.h"
#include "rekit/archive.h"
#include "rekit/game_folder.h"
#include "rekit/hash.h"
#include "rekit/manifest.h"
#include "rekit/needs.h"
#include "rekit/sdl/pickers.h"
#include "rekit/sdl/setup_screen.h"
#include "rekit/sdl/setup_original.h"
#include "rekit/settings.h"
#include "rekit/update.h"
#include "test_keys.h"

namespace fs = std::filesystem;
using rekit::sdl::Game;
using rekit::sdl::SetupOptions;
using rekit::sdl::SetupResult;
using rekit::sdl::Theme;

namespace {

void put(const fs::path& p, const std::string& bytes) {
  fs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary) << bytes;
}
std::string read(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}
// A path as the screen shows it: the system's separators.
std::string native(const fs::path& p) { return fs::path(p).make_preferred().string(); }
std::string tmp(const std::string& name) { return (fs::path(REKIT_TEST_TMP) / "setup-screen" / name).string(); }

// REKIT_SETUP_* set in SDL's environment (SDL_getenv reads SDL's copy) for one run, cleared after.
struct Env {
  std::vector<std::string> names;
  void set(const char* name, const std::string& value) {
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), name, value.c_str(), true);
    names.push_back(name);
  }
  ~Env() {
    for (const std::string& n : names) SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), n.c_str());
  }
};

// The process environment for one test (the kit's core reads it with std::getenv), put back after.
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

struct Run {
  std::vector<std::string> log;
  int installs = 0, pickers = 0;
  std::string out, media;
  bool has(const std::string& line) const {
    for (const std::string& l : log)
      if (l == line) return true;
    return false;
  }
  bool starts(const std::string& head) const {
    for (const std::string& l : log)
      if (l.rfind(head, 0) == 0) return true;
    return false;
  }
  void dump() const {
    for (const std::string& l : log) std::printf("    | %s\n", l.c_str());
  }
};

Game demo(Run& run, bool install_fails = false) {
  Game g;
  g.id = "demo", g.title = "Demo Game", g.folder_key = "demo", g.folder_name = "Demo Game", g.program = "DEMO.EXE";
  g.rules.clues.push_back({rekit::Clue::kInstall, "demo.dat", 1u << 20, [](const std::vector<uint8_t>& b) {
                             rekit::Identity id;
                             if (b.size() >= 4 && std::string(b.begin(), b.begin() + 4) == "DEMO") id.game = "demo", id.version = "2", id.rank = 5;
                             else id.why = "not the demo's";
                             return id;
                           }});
  g.rules.programs = {"demo.exe"};
  g.search = [] { return std::string(); };  // nothing found on this computer: the picker
  g.install = [&run, install_fails](const rekit::Found& f, const std::string& out, const std::string& media,
                                    const rekit::sdl::ProgressFn& progress) {
    ++run.installs, run.out = out, run.media = media;
    rekit::sdl::InstallResult r;
    progress({"Copying the game files", 0.5, "demo.dat"});
    if (install_fails) return r.summary = "Nothing was installed: the disk is full.", r;
    std::error_code ec;
    fs::create_directories(out, ec);
    fs::copy_file(fs::path(f.path) / "demo.dat", fs::path(out) / "demo.dat", fs::copy_options::overwrite_existing, ec);
    r.ok = !ec, r.install_dir = out, r.summary = "Demo Game is installed.";
    return r;
  };
  return g;
}

SetupOptions options(Run& run, const std::string& user) {
  SetupOptions o;
  o.user_folder = user;
  o.default_out = (fs::path(user) / "install").string();
  o.hidden = true;
  o.log = [&run](const std::string& l) { run.log.push_back(l); };
  return o;
}

// The install's record of its files (rebuild-files.sha256, written as --serve writes it): there, and every file in it
// checks clean.
bool recorded_clean(const std::string& install) {
  const rekit::FilesCheck c = rekit::check_files(install, {}, nullptr);
  std::printf("  the record of %s: %s, %d checked\n", install.c_str(), c.has_manifest ? "there" : "none", c.checked);
  return c.ok() && c.checked >= 1;
}

SetupResult go(Run& run, const Game& g, const Theme& t, const SetupOptions& o) {
  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");  // a window and the software renderer everywhere (offscreen needs GL on a Mac)
  auto keep_un = rekit::sdl::unattended();
  auto keep_open = rekit::sdl::picker_opener();
  rekit::sdl::unattended() = [] { return true; };
  rekit::sdl::picker_opener() = [&run](const rekit::sdl::PickerAsk&) { ++run.pickers; };
  const SetupResult r = rekit::sdl::run_setup(g, t, o);
  rekit::sdl::unattended() = keep_un;
  rekit::sdl::picker_opener() = keep_open;
  if (const char* v = SDL_getenv("REKIT_SETUP_TEST_LOG"); v && *v) run.dump();  // each run's log lines, when asked
  return r;
}

std::string a_copy(const std::string& name, const std::string& bytes = "DEMO v2") {
  const std::string d = tmp(name);
  put(fs::path(d) / "demo.dat", bytes);
  put(fs::path(d) / "DEMO.EXE", "MZ");
  return d;
}

}  // namespace

TEST(setup_screen_hidden_ends_at_its_frames) {
  Run run;
  Env env;
  env.set("REKIT_SETUP_FRAMES", "3");
  const SetupResult r = go(run, demo(run), Theme{}, options(run, tmp("u-frames")));
  EXPECT(r.exit == rekit::kSetupCancelled && run.pickers == 0 && run.installs == 0);
  EXPECT(run.has("screen files: PICK A FILE, PICK A FOLDER, SEARCH AGAIN, QUIT") && run.has("header DEMO GAME") && run.has("frames 3: ended"));
  // A fresh setup searches first; none found and no catalog: the setup window, saying so.
  EXPECT(run.has("start: no copy found on this computer") && run.has("window full") && !run.has("window small"));
  EXPECT(run.has("status No copy of Demo Game was found on this computer."));
  EXPECT(!fs::exists(tmp("u-frames")));  // nothing written by looking
}

TEST(setup_screen_theme_header_and_bad_art) {
  Run run;
  Env env;
  env.set("REKIT_SETUP_FRAMES", "2");
  Theme t;
  t.header = "DEMO RELOADED";
  t.badge = tmp("no-such-badge.png");
  put(tmp("not-a.png"), "not a png");
  t.plate = tmp("not-a.png"), t.plate_slice = 8;
  t.accent = {85, 255, 255, 255};  // one look in every game (2026-11-28): only the header and badge are the game's
  const SetupResult r = go(run, demo(run), t, options(run, tmp("u-theme")));
  EXPECT(r.exit == rekit::kSetupCancelled && run.has("header DEMO RELOADED"));
  EXPECT(run.has("theme: " + t.badge + " could not be read") && !run.has("theme: " + t.plate + " could not be read"));
  EXPECT(run.has("theme: the kit's look in every game; this game's art, colours not used"));
}

TEST(setup_screen_offers_a_find_and_installs) {
  Run run;
  Env env;
  env.set("REKIT_SETUP_GO", "1");
  env.set("REKIT_SETUP_FRAMES", "50");  // a cap: the walk ends ready before it
  SetupOptions o = options(run, tmp("u-install"));
  o.look_first = a_copy("demo-copy");
  const SetupResult r = go(run, demo(run), Theme{}, o);
  EXPECT(r.exit == rekit::kSetupReady && r.install_dir == o.default_out && run.installs == 1);
  EXPECT(read(fs::path(o.default_out) / "demo.dat") == "DEMO v2" && run.media == o.user_folder);
  EXPECT(run.has("work: LOOKING AT YOUR GAME") && run.has("screen confirm: demo-copy, INSTALL, CHANGE FOLDER, BACK"));
  EXPECT(run.has("game files into " + o.default_out) && run.has("work: INSTALLING DEMO GAME") && run.pickers == 0);
  EXPECT(recorded_clean(o.default_out));
}

// A fresh setup (no files in use) that ends ready notes the install for the next start's count (docs/counts.md);
// choosing again (files in use) and a setup that ends without files note nothing.
TEST(setup_screen_notes_a_fresh_setup) {
  std::error_code ec;
  {
    Env env;
    env.set("REKIT_SETUP_GO", "1");
    env.set("REKIT_SETUP_FRAMES", "50");
    Run run;
    SetupOptions o = options(run, tmp("u-count"));
    fs::remove_all(o.user_folder, ec);
    o.look_first = a_copy("demo-copy-count");
    EXPECT(go(run, demo(run), Theme{}, o).exit == rekit::kSetupReady && fs::exists(fs::path(o.user_folder) / rekit::kFirstSetupName, ec));
    Run again;
    SetupOptions a = options(again, tmp("u-count-again"));
    fs::remove_all(a.user_folder, ec);
    a.look_first = a_copy("demo-copy-count"), a.in_use = tmp("u-count-before");
    EXPECT(go(again, demo(again), Theme{}, a).exit == rekit::kSetupReady && !fs::exists(fs::path(a.user_folder) / rekit::kFirstSetupName, ec));
  }
  Env env;
  env.set("REKIT_SETUP_FRAMES", "2");
  Run none;
  SetupOptions n = options(none, tmp("u-count-none"));
  fs::remove_all(n.user_folder, ec);
  EXPECT(go(none, demo(none), Theme{}, n).exit == rekit::kSetupCancelled && !fs::exists(fs::path(n.user_folder) / rekit::kFirstSetupName, ec));
}

TEST(setup_screen_change_folder_makes_the_game_folder) {
  Run run;
  Env env;
  const std::string picked = tmp("drive");
  put(fs::path(picked) / "someone.txt", "theirs");
  env.set("REKIT_SETUP_FILES_TO", picked);
  env.set("REKIT_SETUP_GO", "1");
  env.set("REKIT_SETUP_FRAMES", "50");
  SetupOptions o = options(run, tmp("u-folder"));
  o.look_first = a_copy("demo-copy2");
  const SetupResult r = go(run, demo(run), Theme{}, o);
  const fs::path game = fs::path(picked) / "Demo Game";
  EXPECT(r.exit == rekit::kSetupReady && r.install_dir == native(game / "install"));
  EXPECT(read(game / rekit::kGameFolderMark).find("\ngame=demo\n") != std::string::npos && fs::exists(game / rekit::kGamesFolderMark));
  EXPECT(run.media == native(game) && read(fs::path(picked) / "someone.txt") == "theirs");
  EXPECT(run.has("Demo Game goes into " + native(game)) && !fs::exists(o.default_out));
}

// Break: the game folder made inside the pick already holds someone's files: refused, nothing copied.
TEST(setup_screen_refuses_a_folder_not_the_games) {
  Run run;
  Env env;
  const std::string picked = tmp("drive2");
  put(fs::path(picked) / "Demo Game" / "photo.jpg", "theirs");
  env.set("REKIT_SETUP_FILES_TO", picked);
  env.set("REKIT_SETUP_GO", "1");
  env.set("REKIT_SETUP_FRAMES", "3");
  SetupOptions o = options(run, tmp("u-refuse"));
  o.look_first = a_copy("demo-copy3");
  const SetupResult r = go(run, demo(run), Theme{}, o);
  const fs::path game = fs::path(picked) / "Demo Game";
  EXPECT(r.exit == rekit::kSetupCancelled && run.installs == 0);
  EXPECT(run.has("Nothing was copied: " + native(game) + " holds files that are not this game's: pick an empty folder."));
  EXPECT(!fs::exists(game / rekit::kGameFolderMark) && read(game / "photo.jpg") == "theirs");
}

// Break: a folder without the game is not offered.
TEST(setup_screen_not_the_game_is_not_offered) {
  Run run;
  Env env;
  env.set("REKIT_SETUP_GO", "1");
  env.set("REKIT_SETUP_FRAMES", "3");
  SetupOptions o = options(run, tmp("u-notgame"));
  o.look_first = a_copy("junk-copy", "JUNK");
  const SetupResult r = go(run, demo(run), Theme{}, o);
  EXPECT(r.exit == rekit::kSetupCancelled && run.installs == 0 && !fs::exists(o.default_out));
  EXPECT(run.has("No copy of Demo Game was found in junk-copy. demo.dat: not the demo's.") && !run.starts("screen confirm"));
}

// The game's recognise hook names what a pick without the game holds; an empty answer or a throw keeps the kit's
// sentence word for word (unset: setup_screen_not_the_game_is_not_offered above).
TEST(setup_screen_recognise_hook_names_the_pick) {
  const std::string kit_words = "No copy of Demo Game was found in junk-copy. demo.dat: not the demo's.";
  const std::string copy = a_copy("junk-copy", "JUNK");
  for (int answer = 0; answer < 3; ++answer) {
    Run run;
    Env env;
    env.set("REKIT_SETUP_GO", "1");
    env.set("REKIT_SETUP_FRAMES", "3");
    SetupOptions o = options(run, tmp("u-recognise" + std::to_string(answer)));
    o.look_first = copy;
    Game g = demo(run);
    std::string asked;
    g.recognise = [answer, &asked](const std::string& path) -> std::string {
      asked = path;
      if (answer == 1) return "";
      if (answer == 2) throw std::runtime_error("unreadable");
      return "The <b>other</b> version of Demo Game was found, but it can't be played yet.";
    };
    const SetupResult r = go(run, g, Theme{}, o);
    EXPECT(r.exit == rekit::kSetupCancelled && run.installs == 0 && !fs::exists(o.default_out));
    EXPECT(asked == copy);
    if (answer == 0) {
      EXPECT(run.has("The <b>other</b> version of Demo Game was found, but it can't be played yet.") && !run.has(kit_words));
    } else {
      EXPECT(run.has(kit_words));
    }
    EXPECT(!run.starts("screen confirm"));
  }
}

// The game's find hook: a copy the kit's walk can't read is offered and installed; its folder's file is asked about
// itself first; a throw, a refusal and another game's find are no find; without it a file is its folder.
namespace {
Game finder(Run& run, std::vector<std::string>& asked, int answer = 0) {
  Game g = demo(run);
  g.find = [&asked, answer](const std::string& path, rekit::Found* f) {
    asked.push_back(path);
    if (fs::path(path).extension() != ".adf" && !fs::exists(fs::path(path) / "demo.adf")) return false;
    f->kind = rekit::Found::kInstall, f->game = answer == 3 ? "other" : "demo", f->version = "disk";
    if (answer == 1) return false;
    if (answer == 2) throw std::runtime_error("unreadable");
    return true;
  };
  g.install = [&run](const rekit::Found& f, const std::string& out, const std::string&, const rekit::sdl::ProgressFn&) {
    ++run.installs, run.out = f.path;
    put(fs::path(out) / "demo.dat", "installed");  // something for the record
    rekit::sdl::InstallResult r;
    r.ok = true, r.install_dir = out, r.summary = "Demo Game is installed.";
    return r;
  };
  return g;
}
}  // namespace

TEST(setup_screen_find_hook_offers_a_picked_file) {
  const std::string folder = tmp("adf-copy"), adf = (fs::path(folder) / "demo.adf").string();
  put(adf, "a disk");
  for (int answer = 0; answer < 5; ++answer) {  // 4: no hook
    Run run;
    Env env;
    env.set("REKIT_SETUP_FIND", "1");
    env.set("REKIT_SETUP_PICKER", "path:" + adf);
    env.set("REKIT_SETUP_GO", "1");
    env.set("REKIT_SETUP_FRAMES", "40");
    std::vector<std::string> asked, named;
    Game g = finder(run, asked, answer);
    if (answer == 4) g.find = nullptr;
    g.recognise = [&named](const std::string& path) { return named.push_back(path), std::string(); };
    const SetupResult r = go(run, g, Theme{}, options(run, tmp("u-find" + std::to_string(answer))));
    if (answer == 0) {
      EXPECT(r.exit == rekit::kSetupReady && run.installs == 1 && run.out == adf);
      EXPECT(asked == std::vector<std::string>{adf} && named.empty());
      EXPECT(run.has("found plate: demo.adf (An installed copy of Demo Game, version disk.)"));
      continue;
    }
    EXPECT(r.exit == rekit::kSetupCancelled && run.installs == 0);
    if (answer < 4) {
      EXPECT((asked == std::vector<std::string>{adf, folder}) && (named == std::vector<std::string>{adf, folder}));
      EXPECT(run.starts("No copy of Demo Game was found in demo.adf."));
    } else {
      EXPECT(asked.empty() && named == std::vector<std::string>{folder});
      EXPECT(run.starts("No copy of Demo Game was found in adf-copy."));
    }
  }
}

TEST(setup_screen_find_hook_after_the_walk) {
  const std::string folder = tmp("adf-only");
  put(fs::path(folder) / "demo.adf", "a disk");
  {  // a folder the walk finds nothing in: the hook's find, the folder its path
    Run run;
    Env env;
    env.set("REKIT_SETUP_GO", "1");
    env.set("REKIT_SETUP_FRAMES", "40");
    std::vector<std::string> asked;
    SetupOptions o = options(run, tmp("u-find-folder"));
    o.look_first = folder;
    const SetupResult r = go(run, finder(run, asked), Theme{}, o);
    EXPECT(r.exit == rekit::kSetupReady && run.installs == 1 && run.out == folder && asked == std::vector<std::string>{folder});
  }
  {  // a copy the walk finds is the walk's: the hook isn't asked
    Run run;
    Env env;
    env.set("REKIT_SETUP_GO", "1");
    env.set("REKIT_SETUP_FRAMES", "40");
    std::vector<std::string> asked;
    SetupOptions o = options(run, tmp("u-find-walk"));
    o.look_first = a_copy("demo-copy-find");
    const SetupResult r = go(run, finder(run, asked), Theme{}, o);
    EXPECT(r.exit == rekit::kSetupReady && run.installs == 1 && asked.empty());
  }
}

// The first start with no copy found downloads the catalog's original files at once in the small window (2026-11-27):
// the first whole, matching source looked at and installed as a pick, the next tried after a bad one, the file deleted
// after, and a folder of that name that is not the kit's never written to. A failure, or no source, opens the setup
// window (DOWNLOAD THEM offering the download again when there is one). file:/// sources stand in for https:// ones
// (REKIT_SETUP_ALLOW_FILE).
TEST(setup_screen_downloads_the_original_files) {
  const std::string disk = "a disk", sum = rekit::sha256_hex(reinterpret_cast<const uint8_t*>(disk.data()), disk.size());
  const std::string served = tmp("original-served");
  put(fs::path(served) / "demo.adf", disk);
  const auto src = [&](const std::string& file, const std::string& s, size_t size) {
    return "{\"url\": \"" + file_url(fs::path(served) / file) + "\", \"sha256\": \"" + s + "\", \"size\": " +
           std::to_string(size) + ", \"name\": \"demo.adf\", \"note\": \"The demo's disk\"}";
  };
  struct Case {
    const char* name;
    std::string original;  // the entry's "original" ("": none)
    bool installed;
    std::string said;  // a log line
    bool foreign = false, configured = true, offered = true;
    int signer = 1;           // the test key the catalog's .sig is by (the game's is 1); 0: no .sig
    bool after_bad = false;   // an unsigned copy of it asked first, passed over
  };
  const std::string bad_sum(64, 'a');
  const std::vector<Case> cases = {
      {"good", "[" + src("demo.adf", sum, disk.size()) + "]", true, "original: downloaded demo.adf"},
      {"sum", "[" + src("demo.adf", bad_sum, disk.size()) + "]", false,
       "status The game files could not be downloaded: the file arrived damaged. Use your own copy instead."},
      {"cut", "[" + src("demo.adf", sum, disk.size() + 4) + "]", false, "original: not downloaded: it is 6 bytes, not 10"},
      {"next", "[" + src("gone.adf", sum, disk.size()) + ", " + src("demo.adf", sum, disk.size()) + "]", true, "original: downloaded demo.adf"},
      {"none", "", false, "original: none offered: the catalog lists no source of the game's files", false, true, false},
      {"http", "[{\"url\": \"http://a.example/d.adf\", \"sha256\": \"" + sum + "\", \"size\": 6, \"name\": \"demo.adf\"}]", false,
       "original: none offered: its original[0]: http://a.example/d.adf is not an https:// address", false, true, false},
      {"foreign", "[" + src("demo.adf", sum, disk.size()) + "]", false, "is not the kit's folder, so nothing was written to it", true, true, false},
      {"unasked", "[" + src("demo.adf", sum, disk.size()) + "]", false, "", false, false, false},
      {"unsigned", "[" + src("demo.adf", sum, disk.size()) + "]", false, "", false, true, false, 0},
      {"wrong-key", "[" + src("demo.adf", sum, disk.size()) + "]", false, "", false, true, false, 3},
      {"second-address", "[" + src("demo.adf", sum, disk.size()) + "]", true, "original: downloaded demo.adf", false, true, true, 1, true},
  };
  for (const Case& c : cases) {
    std::printf("  %s\n", c.name);
    Run run;
    Env env;
    env.set("REKIT_SETUP_ALLOW_FILE", "1");
    env.set("REKIT_SETUP_FRAMES", "40");  // no REKIT_SETUP_GO or DOWNLOAD: the first start downloads and installs alone
    const std::string args_file = tmp(std::string("original-args-") + c.name + ".txt");
    fs::remove(args_file);
    env.set("REKIT_CURL_ARGS_TO", args_file.c_str());
    const std::string temp = tmp(std::string("original-tmp-") + c.name), cat = tmp(std::string("original-") + c.name + ".json");
    const fs::path dir = fs::path(temp) / "rekit-original-demo";
    if (c.foreign) put(dir / "mine.txt", "mine");
    const std::string text = "{\"revision\": 4, \"games\": [{\"key\": \"demo\", \"name\": \"Demo Game\"" +
                             (c.original.empty() ? std::string() : ", \"original\": " + c.original) + "}]}";
    put(cat, text);
    if (c.signer) put(cat + ".sig", test_keys::sign(text, static_cast<uint8_t>(c.signer)));
    const std::string bad_cat = cat + ".unsigned.json";
    put(bad_cat, text);  // no .sig beside it
    std::vector<std::string> asked;
    Game g = finder(run, asked);
    if (c.configured) {
      if (c.after_bad) g.original_catalogs.push_back(file_url(bad_cat));
      g.original_catalogs.push_back(file_url(cat));
      g.original_key = "demo", g.catalog_keys = {test_keys::public_key(1)};
    }
    SetupOptions o = options(run, tmp(std::string("u-original-") + c.name));
    o.temp_dir = temp;
    const SetupResult r = go(run, g, Theme{}, o);
    EXPECT(r.exit == (c.installed ? rekit::kSetupReady : rekit::kSetupCancelled) && run.installs == (c.installed ? 1 : 0));
    const std::string said = c.foreign ? "original: none offered: " + dir.string() + " " + c.said : c.said;
    EXPECT(said.empty() || run.has(said));
    // A fresh setup searches first (none here); with a catalog it waits in the small window for its answer.
    EXPECT(run.has("start: no copy found on this computer") && c.configured == run.has("window small"));
    EXPECT(c.configured == run.has("screen asking: USE MY OWN COPY INSTEAD, CANCEL"));
    EXPECT(c.offered == run.has("work: GETTING THE ORIGINAL GAME FILES") && c.configured == run.starts("original: "));
    if (!c.installed) {  // the setup window, offering the download again after one that failed
      EXPECT(run.has("window full") && run.has(std::string("screen files: PICK A FILE, PICK A FOLDER, SEARCH AGAIN, ") + (c.offered ? "DOWNLOAD, " : "") + "QUIT"));
    } else {
      EXPECT(!run.has("window full") && !run.starts("screen files"));
    }
    if (c.configured && !c.offered) EXPECT(run.has("status No copy of Demo Game was found on this computer, and none can be downloaded now."));
    if (c.installed) EXPECT(run.out == (dir / "demo.adf").string() && run.has("original: demo.adf deleted"));
    EXPECT(!run.starts("screen confirm") && c.installed == run.has("work: INSTALLING DEMO GAME"));
    if (c.installed) EXPECT(r.install_dir == o.default_out);
    if (c.foreign) {
      EXPECT(fs::exists(dir / "mine.txt") && !fs::exists(dir / "demo.adf") && !fs::exists(dir / "rekit-original-download.txt"));
    } else {
      EXPECT(!fs::exists(dir));  // the download and its folder gone, whatever happened
    }
    EXPECT(run.pickers == 0);
    if (std::string(c.name) == "good") {  // the catalog and its .sig asked with no-cache headers, the download without
      std::ifstream af(args_file);
      const std::string a((std::istreambuf_iterator<char>(af)), std::istreambuf_iterator<char>());
      const auto fresh = [&](const std::string& u) {
        const size_t at = a.find("\n" + u + "\n"), from = at == std::string::npos ? at : a.rfind("re-setup-kit\n", at);
        return at != std::string::npos && from != std::string::npos &&
               a.substr(from, at - from + 1).find("\n--header\nCache-Control: no-cache\n--header\nPragma: no-cache\n") != std::string::npos;
      };
      const std::string cu = file_url(cat);
      EXPECT(fresh(cu) && fresh(cu + ".sig") && a.find("demo.adf\n") != std::string::npos && !fresh(file_url(fs::path(served) / "demo.adf")));
    }
    if (c.signer == 0) EXPECT(run.starts("original: none offered: " + file_url(cat) + ": no signature ("));
    if (c.signer == 3) EXPECT(run.has("original: none offered: " + file_url(cat) + ": its signature does not check against the game's keys"));
    if ((!said.empty() && !run.has(said)) || std::string(c.name) == "good") run.dump();
  }
}

// The game's own words for what to pick, and the kit's without them.
TEST(setup_screen_pick_words) {
  for (const bool own : {false, true}) {
    Run run;
    Env env;
    env.set("REKIT_SETUP_FIND", "1");
    env.set("REKIT_SETUP_PICKER", "cancel");
    env.set("REKIT_SETUP_FRAMES", "3");
    Game g = demo(run);
    if (own) g.pick_words = "a disk image, or DEMO.EXE", g.find_sub = "A disk image (.adf)", g.find_show = "a disk image (.adf)";
    go(run, g, Theme{}, options(run, tmp("u-words")));
    const std::string kit = std::string(rekit::archives_supported() ? "a download, " : "") + "or DEMO.EXE";
    EXPECT(run.has("status Not found on this computer. Pick it: " + (own ? g.pick_words : kit) + "."));
  }
}

// Break: an install that fails leaves the player on the find screen with its words.
TEST(setup_screen_failed_install_goes_back) {
  Run run;
  Env env;
  env.set("REKIT_SETUP_GO", "1");
  env.set("REKIT_SETUP_FRAMES", "3");
  SetupOptions o = options(run, tmp("u-fail"));
  o.look_first = a_copy("demo-copy4");
  const SetupResult r = go(run, demo(run, true), Theme{}, o);
  EXPECT(r.exit == rekit::kSetupCancelled && run.installs == 1);
  EXPECT(run.has("Nothing was installed: the disk is full.") && run.log.size() > 2 &&
         std::count(run.log.begin(), run.log.end(), "screen files: PICK A FILE, PICK A FOLDER, SEARCH AGAIN, QUIT") == 2);
}

// No picker opens unattended; a check's answer stands in for one.
TEST(setup_screen_pickers_never_open_hidden) {
  {
    Run run;
    Env env;
    env.set("REKIT_SETUP_FIND", "1");
    env.set("REKIT_SETUP_FRAMES", "3");
    const SetupResult r = go(run, demo(run), Theme{}, options(run, tmp("u-pick")));
    EXPECT(r.exit == rekit::kSetupCancelled && run.pickers == 0);
    EXPECT(run.has("the file picker asked for") && run.has("no picker in a run no player is at: cancelled"));
    EXPECT(run.has("status Not found on this computer. Pick it: a download, or DEMO.EXE.") || !rekit::archives_supported());
    EXPECT(run.starts("the picker answered (cancelled)"));
  }
  {
    Run run;
    Env env;
    const std::string copy = a_copy("demo-copy5");
    env.set("REKIT_SETUP_FIND", "1");
    env.set("REKIT_SETUP_PICKER", "path:" + (fs::path(copy) / "demo.dat").string());  // a file of the game: its folder
    env.set("REKIT_SETUP_FRAMES", "3");
    const SetupResult r = go(run, demo(run), Theme{}, options(run, tmp("u-pick2")));
    EXPECT(r.exit == rekit::kSetupCancelled && run.pickers == 0 && run.installs == 0);
    EXPECT(run.has("screen confirm: demo-copy5, INSTALL, CHANGE FOLDER, BACK"));
    std::string last;
    for (const std::string& l : run.log)
      if (l.rfind("status ", 0) == 0) last = l;
    EXPECT(last == "status (none)");  // the find screen's "Not found ... Pick it" gone once a find is offered
  }
}

TEST(setup_screen_keys_reach_play) {
  Run run;
  Env env;
  env.set("REKIT_SETUP_NAV", "next,prev,press");  // PICK A FILE, then back round to PLAY, the last
  env.set("REKIT_SETUP_FRAMES", "3");
  SetupOptions o = options(run, tmp("u-keys"));
  o.in_use = a_copy("in-use"), o.play_button = true;
  const SetupResult r = go(run, demo(run), Theme{}, o);
  EXPECT(r.exit == rekit::kSetupReady && r.install_dir == o.in_use && run.has("screen files: PICK A FILE, PICK A FOLDER, SEARCH AGAIN, PLAY"));
  EXPECT(run.has("focus PICK A FILE") && run.has("focus PLAY") && !run.starts("start:") && run.pickers == 0);
}

// The files in use: what is wrong with them said; picking them again says so and stays (same_words), another copy is
// offered as ever. Without same_words the game's own copy still ends the setup, ready.
TEST(setup_screen_says_the_files_are_the_ones_in_use) {
  for (const bool own : {false, true}) {  // in use where the player keeps them; the game's own copy
    for (const bool says : {true, false}) {
      Run run;
      Env env;
      env.set("REKIT_SETUP_FIND", "1");
      env.set("REKIT_SETUP_FRAMES", "60");
      SetupOptions o = options(run, tmp(std::string("u-same") + (own ? "o" : "i") + (says ? "s" : "n")));
      o.in_use = a_copy("same-in-use");
      if (own) put(fs::path(o.default_out) / "demo.dat", "DEMO v2"), o.in_use = o.default_out;
      o.notice = "DEMO.DAT is damaged.";
      if (says) o.same_words = "Those are the files in use. Pick another copy.";
      env.set("REKIT_SETUP_PICKER", "path:" + o.in_use);
      const SetupResult r = go(run, demo(run), Theme{}, o);
      EXPECT(run.has("notice DEMO.DAT is damaged.") && run.installs == 0);
      EXPECT(run.has("status Those are the files in use. Pick another copy.") == says);
      EXPECT(run.starts("found plate") == (!says && !own));
      EXPECT((r.exit == rekit::kSetupReady) == (!says && own));
    }
  }
  {  // in use elsewhere, the game's own copy picked to go back to it: ready, as without same_words
    Run run;
    Env env;
    env.set("REKIT_SETUP_FIND", "1");
    env.set("REKIT_SETUP_FRAMES", "60");
    SetupOptions o = options(run, tmp("u-same-back"));
    put(fs::path(o.default_out) / "demo.dat", "DEMO v2");
    o.in_use = a_copy("same-in-use"), o.same_words = "x";
    env.set("REKIT_SETUP_PICKER", "path:" + o.default_out);
    const SetupResult r = go(run, demo(run), Theme{}, o);
    EXPECT(r.exit == rekit::kSetupReady && r.install_dir == o.default_out && run.installs == 0);
  }
  Run run;
  Env env;
  env.set("REKIT_SETUP_FIND", "1");
  env.set("REKIT_SETUP_FRAMES", "60");
  SetupOptions o = options(run, tmp("u-same-other"));
  o.in_use = a_copy("same-in-use"), o.same_words = "x";
  env.set("REKIT_SETUP_PICKER", "path:" + a_copy("same-other"));
  go(run, demo(run), Theme{}, o);
  EXPECT(run.starts("found plate: same-other") && !run.starts("notice"));
}

// A shot's pixel at a logical point of a w x h screen, as 0xRRGGBB.
struct Shot {
  SDL_Surface* s = nullptr;
  int w = 960, h = 540;
  Shot(const std::string& file, int lw, int lh) : s(SDL_LoadBMP(file.c_str())), w(lw), h(lh) {}
  ~Shot() { SDL_DestroySurface(s); }
  int at(int x, int y) const {
    Uint8 cr = 0, cg = 0, cb = 0, ca = 0;
    SDL_ReadSurfacePixel(s, x * s->w / w, y * s->h / h, &cr, &cg, &cb, &ca);
    return (cr << 16) | (cg << 8) | cb;
  }
};

// The frame as drawn: the rules under the header band and beside the sections, the bands, the background, all the
// kit's whatever colours the game's theme gives (one look in every game, 2026-11-28).
TEST(setup_screen_draws_the_theme) {
  Run run;
  Env env;
  const std::string shot = tmp("shot.bmp");
  fs::create_directories(fs::path(shot).parent_path());
  env.set("REKIT_SETUP_SHOT", shot);
  Theme t;
  t.bg = {10, 40, 20, 255}, t.band_colour = {60, 20, 20, 255}, t.rule = {0, 200, 255, 255};
  const SetupResult r = go(run, demo(run), t, options(run, tmp("u-shot")));
  EXPECT(r.exit == rekit::kSetupCancelled && run.has("shot " + shot));
  const Shot s(shot, 960, 540);
  EXPECT(s.s != nullptr);
  if (!s.s) return;
  EXPECT(s.at(4, 72) == 0x3C4552 && s.at(180, 300) == 0x3C4552);  // the rules
  EXPECT(s.at(4, 40) == 0x11151C && s.at(100, 460) == 0x11151C);  // the bands: the header, the sections
  EXPECT(s.at(950, 300) == 0x0B0E13);                             // the background
}

// The kit's default look (the launcher's, 2026-11-27): the selected section's fill and its amber bar, a primary
// button in the accent, the panels' edges, and the kit's own fonts named in the log.
TEST(setup_screen_default_look) {
  Run run;
  Env env;
  const std::string shot = tmp("shot-default.bmp");
  fs::create_directories(fs::path(shot).parent_path());
  env.set("REKIT_SETUP_SHOT", shot);
  env.set("REKIT_SETUP_PREVIEW", "files");
  go(run, demo(run), Theme{}, options(run, tmp("u-default")));
  EXPECT(run.has("font the kit's Saira Condensed Bold") && run.has("font the kit's Saira Condensed Medium"));
  EXPECT(run.has("screen files: USE THIS, PICK A FILE, PICK A FOLDER, SEARCH AGAIN, DOWNLOAD, QUIT"));
  const Shot s(shot, 960, 540);
  EXPECT(s.s != nullptr);
  if (!s.s) return;
  EXPECT(s.at(1, 100) == 0xF2A51F && s.at(170, 90) == 0x262D37);   // GAME FILES selected: the bar, the fill
  EXPECT(s.at(783, 199) == 0xF2A51F && s.at(1, 300) == 0x11151C);  // USE THIS; the sections' band
  EXPECT(s.at(204, 200) == 0x3C4552 && s.at(300, 250) == 0x141920); // a panel's edge and inside
  EXPECT(s.at(950, 300) == 0x0B0E13);                              // the window
  EXPECT(s.at(763, 417) == 0x20262F);  // DOWNLOAD plain beside a found copy: one amber action (USE THIS)
  // A theme's accent is not used: the kit's amber in every game (2026-11-28).
  Run run2;
  Theme t;
  t.accent = {10, 200, 90, 255};
  go(run2, demo(run2), t, options(run2, tmp("u-default2")));
  const Shot s2(shot, 960, 540);
  EXPECT(s2.s && s2.at(783, 199) == 0xF2A51F);
}

// REKIT_SETUP_TEST_SHOTS=<dir> (a review, by hand): the screens saved there as BMPs, the setup window at 960x540 and
// at twice that (the text drawn at the window's pixels), the small window at its size. Pictures are never committed.
TEST(setup_screen_review_shots) {
  const char* dir = SDL_getenv("REKIT_SETUP_TEST_SHOTS");
  if (!dir || !*dir) return;
  Theme t;
  if (const char* font = SDL_getenv("REKIT_SETUP_TEST_FONT")) t.font = font;
  if (const char* badge = SDL_getenv("REKIT_SETUP_TEST_BADGE")) t.badge = badge;
  for (const char* what : {"download", "copy", "asking"}) {
    Run run;
    Env env;
    env.set("REKIT_SETUP_SHOT", std::string(dir) + "/small-" + what + ".bmp");
    env.set("REKIT_SETUP_PREVIEW", what);
    env.set("REKIT_SETUP_FRAMES", "3");
    go(run, demo(run), t, options(run, tmp("u-review-small")));
  }
  for (int scale : {1, 2}) {
    const std::string tag = scale == 1 ? "" : "-2x";
    {
      Run run;
      Env env;
      env.set("REKIT_SETUP_SHOT", std::string(dir) + "/files" + tag + ".bmp");
      env.set("REKIT_SETUP_PREVIEW", "files");
      SetupOptions o = options(run, tmp("u-review"));
      o.width = 960 * scale, o.height = 540 * scale;
      go(run, demo(run), t, o);
    }
    {
      Run run;
      Env env;
      env.set("REKIT_SETUP_SHOT", std::string(dir) + "/none" + tag + ".bmp");
      SetupOptions o = options(run, tmp("u-review-none"));
      o.width = 960 * scale, o.height = 540 * scale;
      EXPECT(go(run, demo(run), t, o).exit == rekit::kSetupCancelled);
    }
    {
      Run run;
      Env env;
      env.set("REKIT_SETUP_SHOT", std::string(dir) + "/confirm" + tag + ".bmp");
      env.set("REKIT_SETUP_FRAMES", "2");
      SetupOptions o = options(run, tmp("u-review2"));
      o.look_first = a_copy("A Copy Of The Demo Game"), o.width = 960 * scale, o.height = 540 * scale;
      EXPECT(go(run, demo(run), t, o).exit == rekit::kSetupCancelled);
    }
    {
      Run run;
      Env env;
      env.set("REKIT_SETUP_SHOT", std::string(dir) + "/refused" + tag + ".bmp");
      env.set("REKIT_SETUP_FRAMES", "2");
      env.set("REKIT_SETUP_GO", "1");
      SetupOptions o = options(run, tmp("u-review3"));
      o.look_first = a_copy("junk", "JUNK"), o.width = 960 * scale, o.height = 540 * scale;
      EXPECT(go(run, demo(run), t, o).exit == rekit::kSetupCancelled);
    }
  }
}

// A hidden run with no driver asked for takes the dummy one (no display needed: ssh, CI), as a hint only: the
// game's own choice is left as it was afterwards.
TEST(setup_screen_hidden_needs_no_display) {
  if (SDL_getenv("SDL_VIDEO_DRIVER")) return;  // a driver named for the whole run: that one is used
  Run run;
  Env env;
  env.set("REKIT_SETUP_FRAMES", "2");
  SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
  auto keep_un = rekit::sdl::unattended();
  rekit::sdl::unattended() = [] { return true; };
  const SetupResult r = rekit::sdl::run_setup(demo(run), Theme{}, options(run, tmp("u-nodisplay")));
  rekit::sdl::unattended() = keep_un;
  EXPECT(r.exit == rekit::kSetupCancelled && run.has("frames 2: ended") && run.has("video dummy"));
  EXPECT(SDL_GetHint(SDL_HINT_VIDEO_DRIVER) == nullptr);  // not left behind for the game
  // A driver the game asked for stays its own.
  SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
  Run again;
  rekit::sdl::run_setup(demo(again), Theme{}, options(again, tmp("u-nodisplay2")));
  EXPECT(SDL_GetHint(SDL_HINT_VIDEO_DRIVER) && std::string(SDL_GetHint(SDL_HINT_VIDEO_DRIVER)) == "dummy");
}

// The first start (2026-11-27): a copy on this computer is used at once in the small window, looked at and installed
// with no confirm, and the download never asked about, even with the catalog offering one; none found, the catalog's
// download starts at once in the small window and installs. Neither opens the setup window.
TEST(setup_screen_first_start_uses_a_copy_or_downloads) {
  const std::string disk = "a disk", sum = rekit::sha256_hex(reinterpret_cast<const uint8_t*>(disk.data()), disk.size());
  const std::string served = tmp("first-served"), copy = tmp("first-copy");
  put(fs::path(served) / "demo.adf", disk);
  put(fs::path(copy) / "demo.adf", disk);
  const std::string text = "{\"revision\": 4, \"games\": [{\"key\": \"demo\", \"name\": \"Demo Game\", \"original\": [{\"url\": \"" +
                           file_url(fs::path(served) / "demo.adf") + "\", \"sha256\": \"" + sum +
                           "\", \"size\": " + std::to_string(disk.size()) + ", \"name\": \"demo.adf\", \"note\": \"the Internet Archive\"}]}]}";
  const std::string cat = tmp("first.json");
  put(cat, text);
  put(cat + ".sig", test_keys::sign(text, 1));
  for (const bool here : {true, false}) {
    for (const bool catalog : {true, false}) {
      if (!here && !catalog) continue;  // the setup window: setup_screen_hidden_ends_at_its_frames
      std::printf("  %s, %s\n", here ? "a copy here" : "none here", catalog ? "a catalog" : "no catalog");
      Run run;
      Env env;
      env.set("REKIT_SETUP_ALLOW_FILE", "1");
      env.set("REKIT_SETUP_FRAMES", "40");
      std::vector<std::string> asked;
      Game g = finder(run, asked);
      if (here) g.search = [copy] { return copy; };
      if (catalog) g.original_catalogs = {file_url(cat)}, g.original_key = "demo", g.catalog_keys = {test_keys::public_key(1)};
      SetupOptions o = options(run, tmp(std::string("u-first-") + (here ? "here" : "none") + (catalog ? "-c" : "")));
      o.temp_dir = tmp(std::string("first-tmp-") + (here ? "here" : "none"));
      const SetupResult r = go(run, g, Theme{}, o);
      EXPECT(r.exit == rekit::kSetupReady && r.install_dir == o.default_out && run.installs == 1);
      EXPECT(recorded_clean(o.default_out));  // the first start's own install as well
      EXPECT(run.has("window small") && !run.has("window full") && !run.starts("screen files") && !run.starts("screen confirm"));
      if (here) {
        EXPECT(run.has("start: a copy found at " + copy) && run.out == copy && run.has("work: LOOKING AT YOUR GAME"));
        EXPECT(!run.has("work: GETTING THE ORIGINAL GAME FILES"));
      } else {
        EXPECT(run.has("start: no copy found on this computer") && run.has("original: 1 sources offered"));
        EXPECT(run.has("work: GETTING THE ORIGINAL GAME FILES") && run.has("original: demo.adf deleted"));
      }
      if (r.exit != rekit::kSetupReady) run.dump();
    }
  }
}

// The first start's copy with something to say (its files missing or damaged, an unknown edition; 2026-11-27): not
// installed at once, but shown on the confirm screen in the setup window with the game's words for it. Null
// asks_first: a find with no version asks; one with a version installs at once.
TEST(setup_screen_first_start_asks_about_a_damaged_copy) {
  const std::string copy = a_copy("first-damaged");
  for (const int how : {0, 1, 2}) {  // 0: the game's hook says yes; 1: no hook, no version; 2: no hook, a version
    std::printf("  %s\n", how == 0 ? "asks_first" : how == 1 ? "no version" : "a version");
    Run run;
    Env env;
    env.set("REKIT_SETUP_FRAMES", "3");
    Game g = demo(run);
    g.search = [copy] { return copy; };
    if (how == 0) g.asks_first = [](const rekit::Found& f) { return f.version == "2"; };
    if (how == 1) g.rules.clues[0].judge = [](const std::vector<uint8_t>&) { rekit::Identity id; id.game = "demo", id.rank = 5; return id; };
    g.describe = [](const rekit::Found&) { return std::string("Demo Game. demo.dat is damaged; it still plays."); };
    SetupOptions o = options(run, tmp("u-first-damaged"));
    const SetupResult r = go(run, g, Theme{}, o);
    const bool asks = how != 2;
    EXPECT(run.has("window small") && asks == run.has("window full") && asks == run.has("found: it asks first"));
    EXPECT(run.has("found plate: first-damaged (Demo Game. demo.dat is damaged; it still plays.)"));
    EXPECT(asks == run.has("screen confirm: first-damaged, INSTALL, CHANGE FOLDER, BACK"));
    EXPECT(r.exit == (asks ? rekit::kSetupCancelled : rekit::kSetupReady) && run.installs == (asks ? 0 : 1));
    if (asks != run.has("window full")) run.dump();
  }
}

// The first start's small window: CANCEL, or USE MY OWN COPY INSTEAD, while its install runs stops it and opens the
// setup window (an ordinary window), saying why; nothing installed. Also while the catalog is asked.
TEST(setup_screen_first_start_cancel_and_own_copy) {
  const std::string copy = a_copy("first-cancel-copy");
  for (const char* keys : {"next,next,press", "next,press", "back"}) {
    const std::string k = keys;
    std::printf("  %s\n", keys);
    Run run;
    Env env;
    env.set("REKIT_SETUP_NAV_INSTALL", k);
    env.set("REKIT_SETUP_FRAMES", "3");
    Game g = demo(run);
    g.search = [copy] { return copy; };
    g.install = [&run](const rekit::Found&, const std::string&, const std::string&, const rekit::sdl::ProgressFn& progress) {
      ++run.installs;
      rekit::sdl::InstallResult r;
      for (int i = 0; i < 5000 && progress({"Copying the game files", 0.3, "demo.dat"}); ++i) SDL_Delay(1);  // until stopped
      r.cancelled = true, r.summary = "Stopped. Nothing was changed.";
      return r;
    };
    SetupOptions o = options(run, tmp("u-first-cancel"));
    const SetupResult r = go(run, g, Theme{}, o);
    const bool own = k == "next,press";
    EXPECT(r.exit == rekit::kSetupCancelled && run.installs == 1 && !fs::exists(o.default_out));
    EXPECT(run.has("screen work: USE MY OWN COPY INSTEAD, CANCEL") && run.has(own ? "focus USE MY OWN COPY INSTEAD" : k == "back" ? "window full" : "focus CANCEL"));
    EXPECT(run.has("window small") && run.has("window full") && run.has("screen files: USE THIS, PICK A FILE, PICK A FOLDER, SEARCH AGAIN, QUIT"));
    const std::string kit = std::string(rekit::archives_supported() ? "a download, " : "") + "or DEMO.EXE";
    EXPECT(run.has(own ? "status Pick your own copy: " + kit + "." : "status Stopped. Nothing was changed."));
    if (!run.has("window full")) run.dump();
  }
  // Asking the catalog (a file:/// one that never answers in time is not possible, so a preview holds it): the link opens
  // the setup window at once.
  Run run;
  Env env;
  env.set("REKIT_SETUP_PREVIEW", "asking");
  env.set("REKIT_SETUP_NAV", "next,press");
  env.set("REKIT_SETUP_FRAMES", "3");
  go(run, demo(run), Theme{}, options(run, tmp("u-first-asking")));
  EXPECT(run.has("screen asking: USE MY OWN COPY INSTEAD, CANCEL") && run.has("window full") && run.starts("status Pick your own copy: "));
}

// A game's test run (RE_KIT_TEST=1) asks no catalog over the network and runs no curl: the setup window as with none.
TEST(setup_screen_test_run_has_no_network) {
  Run run;
  Env env;
  env.set("RE_KIT_TEST", "1");
  env.set("REKIT_SETUP_FRAMES", "3");
  const std::string args_file = tmp("test-mode-curl-args.txt");
  fs::remove(args_file);
  env.set("REKIT_CURL_ARGS_TO", args_file);
  Game g = demo(run);
  g.original_catalogs = {"https://a.example/games.json"}, g.original_key = "demo", g.catalog_keys = {test_keys::public_key(1)};
  go(run, g, Theme{}, options(run, tmp("u-test-mode")));
  EXPECT(run.has("original: not asked (RE_KIT_TEST: no network)") && !run.starts("original: asking"));
  EXPECT(run.has("window full") && !run.has("window small") && !fs::exists(args_file));
  // fetch_url itself refuses an https:// address in a test run, before any curl.
  std::string error;
  bool stopped = false;
  EXPECT(rekit::sdl::kit_test_mode() && !rekit::sdl::fetch_url("https://a.example/x", tmp("test-mode-x"), 0, 5, false, nullptr, &error, &stopped));
  EXPECT(error.find("RE_KIT_TEST") != std::string::npos && !fs::exists(args_file));
}

// curl's whole reason read back (2026-11-28): read 256 bytes at a time, a line over 256 bytes lost its end on Windows
// (SDL's read-ahead; setup_original.cpp kPipeRead). curl's own reason is at most 255 bytes (CURL_ERROR_SIZE), its
// line "curl: (37) " and that: a file:// address that is not there, its path long enough to fill it, comes back whole.
// (The loss is Windows's: on the Mac and Linux this passes with 256-byte reads too.)
TEST(fetch_url_keeps_curls_whole_reason) {
  std::string name = "a-missing-file-";
  while (name.size() < 200) name += "with-a-long-name-";
  const fs::path dir = fs::path(tmp("whole-reason")) / name;
  const fs::path missing = dir / (name + ".zip");
  const std::string url = file_url(fs::absolute(missing));
  std::string error;
  bool stopped = false;
  const bool ok = rekit::sdl::fetch_url(url, tmp("whole-reason.zip"), 0, 0, true, nullptr, &error, &stopped);
  std::printf("  %zu bytes: %s\n", error.size(), error.c_str());
  EXPECT(!ok && !stopped && error.size() >= 250 && error.rfind("Couldn't open file ", 0) == 0);
}

#if !defined(_WIN32)
// A dropped download continues where it stopped (2026-11-27): a stand-in server on this computer sends half of a
// 3 MB file and closes the connection; 5 s later the download asks from the part's end. A server that honors the
// Range sends the rest (two requests); one that ignores it (a whole 200) has the download start over (three). Either
// way the file arrives byte for byte.
TEST(setup_original_download_resumes_after_a_dropped_connection) {
  std::string body(3 * 1000 * 1000, '\0');
  for (size_t i = 0; i < body.size(); ++i) body[i] = static_cast<char>((i * 131 + i / 7) & 0xff);
  for (const bool ranges : {true, false}) {
    const int srv = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET, a.sin_addr.s_addr = htonl(INADDR_LOOPBACK), a.sin_port = 0;
    EXPECT(srv >= 0 && bind(srv, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0 && listen(srv, 4) == 0);
    socklen_t al = sizeof a;
    getsockname(srv, reinterpret_cast<sockaddr*>(&a), &al);
    std::vector<std::string> asked;
    std::thread server([&] {
      for (int n = 0; n < (ranges ? 2 : 3); ++n) {
        const int c = accept(srv, nullptr, nullptr);
        if (c < 0) return;
        std::string req;
        char buf[2048];
        while (req.find("\r\n\r\n") == std::string::npos) {
          const ssize_t got = recv(c, buf, sizeof buf, 0);
          if (got <= 0) break;
          req.append(buf, static_cast<size_t>(got));
        }
        asked.push_back(req);
        size_t from = 0;
        if (const size_t r = req.find("Range: bytes="); ranges && r != std::string::npos) from = std::strtoull(req.c_str() + r + 13, nullptr, 10);
        std::string out;
        if (from > 0) {
          out = "HTTP/1.1 206 Partial Content\r\nContent-Length: " + std::to_string(body.size() - from) + "\r\nContent-Range: bytes " +
                std::to_string(from) + "-" + std::to_string(body.size() - 1) + "/" + std::to_string(body.size()) + "\r\n\r\n" + body.substr(from);
        } else {
          out = "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + (n == 0 ? body.substr(0, body.size() / 2) : body);
        }
        for (size_t at = 0; at < out.size();) {
          const ssize_t sent = send(c, out.data() + at, out.size() - at, 0);
          if (sent <= 0) break;
          at += static_cast<size_t>(sent);
        }
        close(c);
      }
    });
    const std::string to = tmp(std::string("resume-") + (ranges ? "ranges" : "whole") + ".bin");
    fs::create_directories(fs::path(to).parent_path());  // its own folder: also when it runs alone (REKIT_TEST)
    fs::remove(to);
    Env env;
    env.set("REKIT_LOCAL_HTTP", "1");
    std::string error;
    bool cancelled = false;
    const bool ok = rekit::sdl::fetch_url("http://127.0.0.1:" + std::to_string(ntohs(a.sin_port)) + "/d.zip", to, body.size(), 0, false,
                                          [](double) { return true; }, &error, &cancelled);
    shutdown(srv, SHUT_RDWR), close(srv);
    server.join();
    std::ifstream f(to, std::ios::binary);
    const std::string got((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    std::printf("  %s: %s, %zu requests%s%s\n", ranges ? "ranges" : "whole", ok ? "whole" : "failed", asked.size(), error.empty() ? "" : ": ", error.c_str());
    EXPECT(ok && !cancelled && got == body && !fs::exists(to + ".part"));
    EXPECT(asked.size() == (ranges ? 2u : 3u));
    if (ranges) EXPECT(asked.size() > 1 && asked[1].find("Range: bytes=" + std::to_string(body.size() / 2) + "-") != std::string::npos);
  }
}
#endif

#if !defined(_WIN32)
// A slow source left for the next (2026-11-29, rekit/slow_watch.h): a stand-in server on this computer sends the first
// source at about 20 KB/s and the second at full speed; the rule's times divided by 20 (REKIT_SWITCH_DIVIDE: a 3 s
// grace, a 1.5 s window, 60 s in all). Too slow: left at the grace for the second, which arrives whole, and the work's
// line names the second's source; too long at its speed (the floor off): the same; both rules off: the first
// finishes; the player's cancel: cancelled, nothing asked of the second. A first source of no known size streaming
// at about 640 KB/s is watched by its bytes on disk, so it is never left as stalled: it arrives whole (then fails
// only its size check). The first's part never stays.
TEST(setup_original_leaves_a_slow_source_for_the_next) {
  auto body_of = [](size_t n, int seed) {
    std::string b(n, '\0');
    for (size_t i = 0; i < n; ++i) b[i] = static_cast<char>((i * 131 + i / 7 + static_cast<size_t>(seed)) & 0xff);
    return b;
  };
  const std::string big = body_of(3 * 1000 * 1000, 1), small = body_of(60 * 1000, 2), fast = body_of(2 * 1000 * 1000, 3);
  const auto sum = [](const std::string& b) { return rekit::sha256_hex(reinterpret_cast<const uint8_t*>(b.data()), b.size()); };
  const std::string prog = tmp("slow-prog");
  std::error_code ec;
  fs::create_directories(prog, ec);
  struct Case {
    const char* name;
    const char* settings;
    bool small_first, cancel;
    const char* logged;  // in the result's detail, "" none
    bool second;         // the file kept is the second source's
    bool steady_unsized = false;  // the first at about 640 KB/s, its size not given
  };
  const Case cases[] = {
      {"too slow", "{}", false, false, "too slow (", true},
      {"too long", R"({"download_switch_bytes_per_second": 0})", false, false, "would take about 3 min more", true},
      {"both off", R"({"download_switch_bytes_per_second": 0, "download_switch_max_seconds": 0})", true, false, "", false},
      {"cancelled", "{}", false, true, "", false},
      {"no size", "{}", false, false, "it is 3000000 bytes, not 0", true, true},
  };
  for (const Case& c : cases) {
    const int srv = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET, a.sin_addr.s_addr = htonl(INADDR_LOOPBACK), a.sin_port = 0;
    EXPECT(srv >= 0 && bind(srv, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0 && listen(srv, 4) == 0);
    socklen_t al = sizeof a;
    getsockname(srv, reinterpret_cast<sockaddr*>(&a), &al);
    const std::string first = c.small_first ? small : big;
    std::vector<std::string> asked;
    std::thread server([&] {
      for (;;) {
        const int k = accept(srv, nullptr, nullptr);
        if (k < 0) return;
#if defined(SO_NOSIGPIPE)
        const int one = 1;
        setsockopt(k, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
        std::string req;
        char buf[2048];
        while (req.find("\r\n\r\n") == std::string::npos) {
          const ssize_t got = recv(k, buf, sizeof buf, 0);
          if (got <= 0) break;
          req.append(buf, static_cast<size_t>(got));
        }
        const bool slow = req.rfind("GET /first", 0) == 0;
        asked.push_back(slow ? "first" : "second");
        const std::string& b = slow ? first : fast;
        const std::string out = "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(b.size()) + "\r\n\r\n" + b;
#if defined(MSG_NOSIGNAL)
        const int flags = MSG_NOSIGNAL;
#else
        const int flags = 0;
#endif
        for (size_t at = 0; at < out.size();) {  // the first: 2 KB each 100 ms (64 KB for the steady one)
          const size_t piece = slow ? std::min<size_t>(c.steady_unsized ? 64000 : 2000, out.size() - at) : out.size() - at;
          const ssize_t sent = send(k, out.data() + at, piece, flags);
          if (sent <= 0) break;
          at += static_cast<size_t>(sent);
          if (slow) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        close(k);
      }
    });
    put(fs::path(prog) / "setup-kit-settings.json", c.settings);
    rekit::reset_kit_settings();
    rekit::load_kit_settings(prog, "", nullptr);
    Env env;
    env.set("REKIT_LOCAL_HTTP", "1"), env.set("REKIT_SWITCH_DIVIDE", "20");
    const std::string base = "http://127.0.0.1:" + std::to_string(ntohs(a.sin_port));
    std::vector<rekit::OriginalSource> sources(2);
    sources[0].url = base + "/first.zip", sources[0].name = "first.zip", sources[0].size = c.steady_unsized ? 0 : first.size();
    sources[0].sha256 = sum(first), sources[0].note = "the Internet Archive";
    sources[1].url = base + "/second.zip", sources[1].name = "second.zip", sources[1].size = fast.size(), sources[1].sha256 = sum(fast);
    sources[1].compact = true, sources[1].note = "the compact copy";
    const std::string dir = tmp(std::string("slow-") + c.name);
    fs::remove_all(dir, ec), fs::create_directories(dir, ec);
    std::vector<std::string> shown, from;
    const uint64_t t0 = SDL_GetTicks();
    const rekit::sdl::InstallResult r = rekit::sdl::fetch_original(sources, dir, false, [&](const rekit::sdl::Progress& p) {
      if (shown.empty() || shown.back() != p.message) shown.push_back(p.message);
      if (from.empty() || from.back() != p.from) from.push_back(p.from);
      return !(c.cancel && SDL_GetTicks() - t0 > 1000);
    });
    const uint64_t took = SDL_GetTicks() - t0;
    shutdown(srv, SHUT_RDWR), close(srv);
    server.join();
    rekit::reset_kit_settings();
    std::printf("  %s: ok %d cancelled %d in %llu ms, asked %zu, kept %s; %s\n", c.name, r.ok, r.cancelled,
                static_cast<unsigned long long>(took), asked.size(), r.install_dir.c_str(), r.detail.c_str());
    EXPECT(!fs::exists(fs::path(dir) / "first.zip.part") && !fs::exists(fs::path(dir) / "second.zip.part"));
    if (c.cancel) {
      EXPECT(r.cancelled && !r.ok && asked == std::vector<std::string>{"first"} && !fs::exists(fs::path(dir) / "first.zip"));
      continue;
    }
    EXPECT(r.ok && !r.cancelled);
    EXPECT(r.install_dir == (fs::path(dir) / (c.second ? "second.zip" : "first.zip")).string());
    EXPECT(read(r.install_dir) == (c.second ? fast : first));
    EXPECT(asked == (c.second ? std::vector<std::string>{"first", "second"} : std::vector<std::string>{"first"}));
    if (c.steady_unsized) {  // never left for slowness: it came whole, and only its size (0 given) refused it
      EXPECT(r.detail.find(c.logged) == 0 && r.detail.find("trying") == std::string::npos && took >= 4000);
      continue;
    }
    if (c.second) {
      EXPECT((from == std::vector<std::string>{"From the Internet Archive  \xC2\xB7  3.0 MB", "From the compact copy  \xC2\xB7  2.0 MB"}));
      EXPECT(r.detail.find(std::string("first.zip from 127.0.0.1: ") + c.logged) == 0 &&
             r.detail.find(": trying second.zip from 127.0.0.1") != std::string::npos);
      EXPECT(!fs::exists(fs::path(dir) / "first.zip") && shown.size() == 2 && shown[1] == "second.zip");
      EXPECT(took >= 3000 && took < 6000);  // left at the grace (3 s here), not at curl's stall limit
    } else {
      EXPECT(r.detail.empty());
    }
  }
  fs::remove_all(prog, ec);
}
#endif

// Original files two games share (DESIGN.md, Original files two games share are fetched once): a fresh setup whose
// recipe lists the offered source's files copies them from another family game's install made from that source, with
// no download; a damaged one is passed over for the download, whose install records the source; a recipe without the
// list always downloads and records nothing.
TEST(setup_screen_shares_another_games_original_files) {
  const std::string disk = "a disk", sum = rekit::sha256_hex(reinterpret_cast<const uint8_t*>(disk.data()), disk.size());
  const std::string served = tmp("share-served");
  put(fs::path(served) / "demo.adf", disk);
  const std::string text = "{\"revision\": 4, \"games\": [{\"key\": \"demo\", \"name\": \"Demo Game\", \"original\": [{\"url\": \"" +
                           file_url(fs::path(served) / "demo.adf") + "\", \"sha256\": \"" + sum +
                           "\", \"size\": " + std::to_string(disk.size()) + ", \"name\": \"demo.adf\", \"note\": \"the Internet Archive\"}]}]}";
  const std::string cat = tmp("share.json");
  put(cat, text);
  put(cat + ".sig", test_keys::sign(text, 1));
  auto h = [](const std::string& s) { return rekit::sha256_hex(reinterpret_cast<const uint8_t*>(s.data()), s.size()); };
  std::vector<rekit::SourceFiles> lists;
  std::string why;
  EXPECT(rekit::parse_source_files("source " + sum + " demo.adf\n" + h("DEMO v2") + " 7 demo.dat\n" + h("MZ") + " 2 DEMO.EXE\n", &lists, &why));
  for (int c = 0; c < 3; ++c) {  // 0: copied; 1: the other game's copy damaged; 2: no list
    std::printf("  %s\n", c == 0 ? "copied" : c == 1 ? "damaged: downloaded" : "no list: downloaded");
    const fs::path home = tmp("share-home-" + std::to_string(c));
    std::error_code ec;
    fs::remove_all(home, ec);
    ProcessEnv penv;
    penv.set("HOME", home.string());
    penv.set("XDG_DATA_HOME", (home / "share").string());
    penv.set("REKIT_APPLICATIONS", (home / "Applications").string());
    penv.set("RE_KIT_TEST", "1");
    fs::create_directories(home / "Applications");
    const fs::path other = fs::path(rekit::default_family_root(false)) / "Demo Game Two";
    put(other / rekit::kGameFolderMark, "game=demo2\n");
    put(other / "install" / "demo.dat", c == 1 ? "DEMO v3" : "DEMO v2");
    put(other / "install" / "DEMO.EXE", "MZ");
    rekit::write_source_record((other / "install").string(), sum, "demo.adf", "", &why);
    Run run;
    Env env;
    env.set("REKIT_SETUP_ALLOW_FILE", "1");
    env.set("REKIT_SETUP_FRAMES", "40");
    std::vector<std::string> asked;
    Game g = finder(run, asked);
    g.original_catalogs = {file_url(cat)}, g.original_key = "demo", g.catalog_keys = {test_keys::public_key(1)};
    if (c < 2) g.source_files = lists;
    SetupOptions o = options(run, (home / "user").string());
    o.temp_dir = (home / "tmp").string();
    const SetupResult r = go(run, g, Theme{}, o);
    EXPECT(r.exit == rekit::kSetupReady && r.install_dir == o.default_out && recorded_clean(o.default_out));
    if (c == 0) {
      EXPECT(run.installs == 0 && run.has("work: COPYING THE GAME FILES") && !run.has("work: GETTING THE ORIGINAL GAME FILES"));
      EXPECT(read(fs::path(o.default_out) / "demo.dat") == "DEMO v2" && rekit::read_source_record(o.default_out) == sum);
    } else {
      EXPECT(run.installs == 1 && run.has("work: GETTING THE ORIGINAL GAME FILES") && read(fs::path(o.default_out) / "demo.dat") == "installed");
      EXPECT(run.has("work: COPYING THE GAME FILES") == (c == 1) && run.starts("original: shared copy not used: ") == (c == 1));
      EXPECT(rekit::read_source_record(o.default_out) == (c == 1 ? sum : std::string()));  // the download recorded when listed
    }
    EXPECT(read(other / "install" / "demo.dat") == (c == 1 ? "DEMO v3" : "DEMO v2"));  // the other game's never written
    if (r.exit != rekit::kSetupReady || c == 1) run.dump();
  }
}

// Other games a game needs (DESIGN.md, Other games a game needs): found ones read in place with no window at all;
// missing ones asked once in the small window, downloaded and installed into that game's own family folder (marked,
// recorded, its users named, the download deleted) and found there the next time; NOT NOW and a failed download open
// the rows (RETRY first, PLAY waiting); a picked folder is read in place, a picked file installed.
TEST(setup_screen_needs_other_games_files) {
  auto h = [](const std::string& s) { return rekit::sha256_hex(reinterpret_cast<const uint8_t*>(s.data()), s.size()); };
  const std::string served = tmp("needs-served"), a = "files of A", b = "files of B";
  put(fs::path(served) / "a.zip", a), put(fs::path(served) / "b.zip", b);
  const auto entry = [&](const char* key, const char* file, const std::string& bytes, bool bad, bool none = false) {
    if (none) return "{\"key\": \"" + std::string(key) + "\", \"name\": \"" + key + "\", \"downloads\": false}";  // a switched-off game: no sources
    return "{\"key\": \"" + std::string(key) + "\", \"name\": \"" + key + "\", \"original\": [{\"url\": \"" +
           file_url(fs::path(served) / file) + "\", \"sha256\": \"" + (bad ? std::string(64, 'a') : h(bytes)) +
           "\", \"size\": " + std::to_string(bytes.size()) + ", \"name\": \"" + file + "\", \"note\": \"the Internet Archive\"}]}";
  };
  const std::string own = a_copy("needs-own");
  struct Case {
    const char* name;
    bool found;        // both found by the game's own find
    bool bad_b;        // B's catalog sum wrong: its download fails
    std::string steps; // REKIT_SETUP_NEEDS
    bool ready;
    bool none = false; // the catalog lists no source for either: no DOWNLOAD or RETRY anywhere (BT-63)
  };
  const std::vector<Case> cases = {
      {"found", true, false, "", true},
      {"no_source", false, false, "", false, true},
      {"download", false, false, "download", true},
      {"later", false, false, "later", false},
      {"retry", false, true, "download,row1:get,play", false},  // PLAY pressed with B missing: nothing
      {"folder", false, true, "download,row1:folder,play", true},
      {"file", false, true, "download,row1:file", true},
  };
  for (const Case& c : cases) {
    std::printf("  %s\n", c.name);
    const fs::path home = tmp(std::string("needs-home-") + c.name);
    std::error_code ec;
    fs::remove_all(home, ec);
    fs::create_directories(home / "Applications");
    ProcessEnv penv;
    penv.set("HOME", home.string());
    penv.set("XDG_DATA_HOME", (home / "share").string());
    penv.set("APPDATA", (home / "Roaming").string());
    penv.set("LOCALAPPDATA", (home / "Local").string());
    penv.set("REKIT_APPLICATIONS", (home / "Applications").string());
    penv.set("RE_KIT_TEST", "1");
    const std::string text = "{\"revision\": 4, \"games\": [" + entry("needa", "a.zip", a, false, c.none) + ", " + entry("needb", "b.zip", b, c.bad_b, c.none) + "]}";
    const std::string cat = (home / "catalog.json").string();
    put(cat, text);
    put(cat + ".sig", test_keys::sign(text, 1));
    const fs::path mine_a = home / "mine-a", mine_b = home / "mine-b";
    put(mine_a / "data.bin", a), put(mine_b / "data.bin", b);
    Run run;
    Env env;
    env.set("REKIT_SETUP_ALLOW_FILE", "1");
    env.set("REKIT_SETUP_FRAMES", "40");
    if (!c.steps.empty()) env.set("REKIT_SETUP_NEEDS", c.steps);
    if (std::string(c.name) == "folder") env.set("REKIT_SETUP_PICKER", "path:" + mine_b.string());
    if (std::string(c.name) == "file") env.set("REKIT_SETUP_PICKER", "path:" + (fs::path(served) / "b.zip").string());
    Game g = demo(run);
    g.original_catalogs = {file_url(cat)}, g.catalog_keys = {test_keys::public_key(1)};
    g.needed_by = "Demo Remake";
    int installs = 0;
    for (int i = 0; i < 2; ++i) {
      rekit::sdl::Need n;
      n.key = i ? "needb" : "needa", n.title = i ? "Need B" : "Need A", n.folder_name = n.title, n.folder_key = n.key, n.user_folder_name = n.title;
      const std::string found = c.found ? (i ? mine_b : mine_a).string() : std::string();
      n.find = [found] { return found; };
      n.accept = [](const std::string& dir, std::string*) { return fs::exists(fs::path(dir) / "data.bin"); };
      n.install = [&installs](const std::string& source, const std::string& out, const rekit::sdl::ProgressFn& f, std::string* why) {
        ++installs;
        f({"Installing", 0.5, "data.bin"});
        std::error_code e;
        fs::create_directories(out, e);
        fs::copy_file(source, fs::path(out) / "data.bin", e);
        return !e || (*why = e.message(), false);
      };
      g.needs.push_back(n);
    }
    SetupOptions o = options(run, (home / "user").string());
    o.temp_dir = (home / "tmp").string(), o.in_use = own, o.needs_only = true, o.play_button = true;
    const SetupResult r = go(run, g, Theme{}, o);
    const fs::path root = rekit::default_family_root(false), la = root / "Need A" / "install", lb = root / "Need B" / "install";
    EXPECT((r.exit == rekit::kSetupReady) == c.ready && r.install_dir == own);
    if (c.found) {
      EXPECT(r.needs == std::vector<std::string>({mine_a.string(), mine_b.string()}) && installs == 0);
      EXPECT(!run.starts("window ") && !fs::exists(root / "Need A"));  // no window, nothing written
      continue;
    }
    if (c.none) {  // asked, answered with nothing to download: straight to the rows, none of them offering DOWNLOAD
      EXPECT(run.has("screen needs: SEARCH AGAIN, PICK A FOLDER, PICK A FILE, SEARCH AGAIN, PICK A FOLDER, PICK A FILE, PLAY, QUIT"));
      bool offered = false;
      for (const std::string& l : run.log) offered = offered || (l.rfind("screen ", 0) == 0 && (l.find("DOWNLOAD") != std::string::npos || l.find("RETRY") != std::string::npos));
      EXPECT(!offered && !run.starts("screen needs-ask: ") && installs == 0 && !fs::exists(root / "Need A"));
      EXPECT(run.has("row Need A: missing, not found on this computer, and it can't be downloaded now (the catalog lists no source of the game's files)"));
      continue;
    }
    EXPECT(run.has("window small"));
    if (c.steps != "later") {
      EXPECT(run.has("screen needs-ask: NOT NOW, DOWNLOAD") && run.has("work: GETTING NEED A'S GAME FILES"));
      EXPECT(run.has("question Demo Remake also needs Need A's and Need B's game files. Download them?"));
      EXPECT(read(la / "data.bin") == a && read(la.parent_path() / rekit::kGameFolderMark).find("game=needa\n") != std::string::npos);
      EXPECT(recorded_clean(la.string()) && rekit::read_source_record(la.string()) == h(a));
      EXPECT(rekit::need_users(la.string()) == std::vector<std::string>({"demo"}));
      EXPECT(!fs::exists(fs::path(o.temp_dir) / "rekit-original-demo-needs" / "a.zip") && !fs::exists(la.parent_path() / "install.part"));
    }
    if (std::string(c.name) == "download") {
      EXPECT(r.needs == std::vector<std::string>({la.string(), lb.string()}) && read(lb / "data.bin") == b && installs == 2);
      // The next start: both found in their own places, no window, nothing downloaded again.
      Run again;
      Game g2 = g;
      for (rekit::sdl::Need& n : g2.needs) n.find = nullptr;
      SetupOptions o2 = options(again, (home / "user").string());
      o2.in_use = own, o2.needs_only = true, o2.temp_dir = o.temp_dir;
      const SetupResult r2 = go(again, g2, Theme{}, o2);
      EXPECT(r2.exit == rekit::kSetupReady && r2.needs == r.needs && !again.starts("window ") && installs == 2);
      EXPECT(again.has("needs: Need A found at " + la.string()));
    } else if (std::string(c.name) == "later") {
      EXPECT(run.has("screen needs: RETRY, SEARCH AGAIN, PICK A FOLDER, PICK A FILE, RETRY, SEARCH AGAIN, PICK A FOLDER, PICK A FILE, PLAY, QUIT"));
      EXPECT(run.has("row Need A: missing, not downloaded (NOT NOW)") && installs == 0 && !fs::exists(root / "Need A"));
    } else {
      EXPECT(run.starts("needs: Need B not installed: the download failed: the file arrived damaged (it does not match its SHA-256)"));
      EXPECT(run.has("screen needs: RETRY, SEARCH AGAIN, PICK A FOLDER, PICK A FILE, PLAY, QUIT"));
      if (std::string(c.name) == "retry") {
        int failed = 0;
        for (const std::string& l : run.log) failed += l.rfind("needs: Need B not installed: ", 0) == 0;
        EXPECT(failed == 2 && run.has("needs: step row1:get") && run.has("needs: step play") && !fs::exists(lb));
      } else if (std::string(c.name) == "folder") {
        EXPECT(r.needs == std::vector<std::string>({la.string(), mine_b.string()}) && run.has("needs: Need B picked at " + mine_b.string() + ", read there"));
        EXPECT(!fs::exists(lb) && installs == 1);  // read where it is, never copied
      } else {
        EXPECT(r.needs == std::vector<std::string>({la.string(), lb.string()}) && read(lb / "data.bin") == b && installs == 2);
        EXPECT(run.has("work: INSTALLING NEED B'S GAME FILES") && rekit::read_source_record(lb.string()).empty());
      }
    }
    if ((r.exit == rekit::kSetupReady) != c.ready) run.dump();
  }
}
