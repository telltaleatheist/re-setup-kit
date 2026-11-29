// The in-game menu (game_menu.h) in a test host: a hidden window on SDL's dummy driver with a software renderer, which
// draws a "game" frame, hands its events to the menu and draws the menu's picture over the frame, as a game does.
// REKIT_MENU_SHOTS=<dir> saves each page drawn over the frame there (menu-*.bmp).
#include <SDL3/SDL.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include "check.h"
#include "rekit/manifest.h"
#include "rekit/original.h"
#include "rekit/sdl/theme.h"
#include "rekit/sdl/child.h"
#include "rekit/sdl/game_menu.h"
#include "rekit/settings.h"

namespace fs = std::filesystem;
using rekit::sdl::GameMenu;
using rekit::sdl::MenuEntry;
using rekit::sdl::MenuHooks;
using rekit::sdl::MenuImage;

namespace {

std::string tmp(const std::string& name) { return (fs::path(REKIT_TEST_TMP) / "game-menu" / name).string(); }

struct Env {  // SDL's copy of the environment (the kit reads it there), put back as it was after
  std::vector<std::pair<std::string, std::string>> was;
  std::vector<std::string> unset;
  void set(const char* name, const char* value) {
    if (const char* v = SDL_getenv(name)) was.push_back({name, v});
    else unset.push_back(name);
    if (value) SDL_SetEnvironmentVariable(SDL_GetEnvironment(), name, value, true);
    else SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), name);
  }
  ~Env() {
    for (const auto& [n, v] : was) SDL_SetEnvironmentVariable(SDL_GetEnvironment(), n.c_str(), v.c_str(), true);
    for (const std::string& n : unset) SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), n.c_str());
  }
};

// The game: its window and renderer, what reached it, its clock's pauses, what the menu asked of it.
struct Host {
  SDL_Window* win = nullptr;
  SDL_Renderer* ren = nullptr;
  SDL_Texture* tex = nullptr;
  uint64_t serial = 0, now = 0;
  int draws = 0, uploads = 0;
  std::vector<std::string> said;  // "pause", "resume", "pick", "restart", "open <url>", "copy <text>"
  std::vector<SDL_Event> got;     // the events the game was handed
  std::vector<std::string> log;
  Host() {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_InitSubSystem(SDL_INIT_VIDEO);
    win = SDL_CreateWindow("game", 1280, 720, SDL_WINDOW_HIDDEN);
    ren = SDL_CreateRenderer(win, SDL_SOFTWARE_RENDERER);
  }
  ~Host() {
    if (tex) SDL_DestroyTexture(tex);
    if (ren) SDL_DestroyRenderer(ren);
    if (win) SDL_DestroyWindow(win);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
  }
  MenuHooks hooks() {
    MenuHooks h;
    h.window = win;
    h.draw = [this](const MenuImage& im) {
      ++draws;
      if (!tex) {
        tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, im.w, im.h);
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
      }
      if (im.serial != serial) SDL_UpdateTexture(tex, nullptr, im.pixels, im.pitch), serial = im.serial, ++uploads;
      SDL_RenderTexture(ren, tex, nullptr, nullptr);
    };
    h.deliver = [this](const SDL_Event& e) { got.push_back(e); };
    h.pause = [this] { said.push_back("pause"); };
    h.resume = [this] { said.push_back("resume"); };
    h.title = "Demo Game";
    h.version = "1.2.3";
    h.user_folder = tmp("user");
    h.log_file = tmp("user") + "/demo.log";
    h.files_in_use = tmp("user") + "/install";
    h.report_url = "https://github.com/example/demo/issues";
    h.install = rekit::InstallKind::kFolder;
    h.restart_for_setup = [this] { said.push_back("restart"); };
    h.log = [this](const std::string& l) { log.push_back(l); };
    h.open_url = [this](const std::string& u) { return said.push_back("open " + u), true; };
    h.copy_text = [this](const std::string& t) { return said.push_back("copy " + t), true; };
    h.now_ms = [this] { return now; };
    return h;
  }
  // The game's picture (a sky and a ground), then the menu over it.
  void game_and_menu(GameMenu& m) {
    SDL_SetRenderDrawColor(ren, 72, 82, 96, 255);
    SDL_RenderClear(ren);
    SDL_SetRenderDrawColor(ren, 107, 102, 86, 255);
    const SDL_FRect ground{0, 280, 1280, 440};
    SDL_RenderFillRect(ren, &ground);
    m.frame();
  }
  void frame(GameMenu& m) {
    game_and_menu(m);
    SDL_RenderPresent(ren);
  }
  SDL_Color pixel(int x, int y) {
    SDL_Color c{};
    if (SDL_Surface* s = SDL_RenderReadPixels(ren, nullptr)) {
      SDL_ReadSurfacePixel(s, x, y, &c.r, &c.g, &c.b, &c.a);
      SDL_DestroySurface(s);
    }
    return c;
  }
  void shot(GameMenu& m, const char* name) {
    const char* dir = SDL_getenv("REKIT_MENU_SHOTS");
    if (!dir || !*dir) return;
    game_and_menu(m);  // the frame read back before it is shown
    if (SDL_Surface* s = SDL_RenderReadPixels(ren, nullptr)) {
      SDL_SaveBMP(s, (fs::path(dir) / (std::string("menu-") + name + ".bmp")).string().c_str());
      SDL_DestroySurface(s);
    }
    SDL_RenderPresent(ren);
  }
  bool has(const std::string& s) const {
    for (const std::string& l : said)
      if (l == s) return true;
    return false;
  }
  bool logged(const std::string& s) const {
    for (const std::string& l : log)
      if (l.find(s) != std::string::npos) return true;
    return false;
  }
};

SDL_Event key(bool down, SDL_Keycode k, SDL_Scancode sc, SDL_Keymod mod) {
  SDL_Event e{};
  e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
  e.key.type = static_cast<SDL_EventType>(e.type);
  e.key.key = k, e.key.scancode = sc, e.key.mod = mod, e.key.down = down;
  return e;
}
// The combination's second modifier on this system: Cmd on the Mac, Alt elsewhere.
#if defined(__APPLE__)
constexpr SDL_Keycode kMod2 = SDLK_LGUI;
constexpr SDL_Scancode kMod2Sc = SDL_SCANCODE_LGUI;
constexpr SDL_Keymod kMod2Bit = SDL_KMOD_LGUI;
#else
constexpr SDL_Keycode kMod2 = SDLK_LALT;
constexpr SDL_Scancode kMod2Sc = SDL_SCANCODE_LALT;
constexpr SDL_Keymod kMod2Bit = SDL_KMOD_LALT;
#endif
// The whole combination, down then up, through the menu.
void press_keys(GameMenu& m) {
  m.event(key(true, SDLK_LSHIFT, SDL_SCANCODE_LSHIFT, SDL_KMOD_LSHIFT));
  m.event(key(true, kMod2, kMod2Sc, SDL_KMOD_LSHIFT | kMod2Bit));
  m.event(key(true, SDLK_F1, SDL_SCANCODE_F1, SDL_KMOD_LSHIFT | kMod2Bit));
  m.event(key(false, SDLK_F1, SDL_SCANCODE_F1, SDL_KMOD_LSHIFT | kMod2Bit));
  m.event(key(false, kMod2, kMod2Sc, SDL_KMOD_LSHIFT));
  m.event(key(false, SDLK_LSHIFT, SDL_SCANCODE_LSHIFT, SDL_KMOD_NONE));
}
// Every key, mouse button and pad button that went down for the game went up for it too (repeats aside).
bool balanced(const std::vector<SDL_Event>& got) {
  std::map<std::pair<Uint32, int>, int> held;
  for (const SDL_Event& e : got) {
    if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) ++held[{0, e.key.scancode}];
    if (e.type == SDL_EVENT_KEY_UP) --held[{0, e.key.scancode}];
    if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) ++held[{1, e.button.button}];
    if (e.type == SDL_EVENT_MOUSE_BUTTON_UP) --held[{1, e.button.button}];
  }
  for (const auto& [k, n] : held)
    if (n != 0) return false;
  return true;
}
bool has_key(const std::vector<SDL_Event>& got, Uint32 type, SDL_Scancode sc) {
  for (const SDL_Event& e : got)
    if (e.type == type && e.key.scancode == sc) return true;
  return false;
}
void tap(GameMenu& m, SDL_Keycode k, SDL_Scancode sc) {
  m.event(key(true, k, sc, SDL_KMOD_NONE));
  m.event(key(false, k, sc, SDL_KMOD_NONE));
}
void down(GameMenu& m, int n = 1) {
  for (int i = 0; i < n; ++i) tap(m, SDLK_DOWN, SDL_SCANCODE_DOWN);
}
void up(GameMenu& m) { tap(m, SDLK_UP, SDL_SCANCODE_UP); }
void enter(GameMenu& m) { tap(m, SDLK_RETURN, SDL_SCANCODE_RETURN); }
void right(GameMenu& m) { tap(m, SDLK_RIGHT, SDL_SCANCODE_RIGHT); }

}  // namespace

// The keys open it with the game paused: F1 never reaches the game; Shift and Alt (Cmd) do, at once, and go up for it as
// the menu opens, their real ups then the kit's. Esc closes it back to the game, and its key-up stays the kit's too.
TEST(game_menu_keys_open_it_and_never_reach_the_game) {
  Env env;
  env.set("RE_KIT_TEST", nullptr), env.set("RE_LAUNCHER", "2.2.0");
  Host host;
  GameMenu m(host.hooks(), {});
  EXPECT(!m.event(key(true, SDLK_LSHIFT, SDL_SCANCODE_LSHIFT, SDL_KMOD_LSHIFT)) && host.got.size() == 1);  // at once
  m.event(key(true, kMod2, kMod2Sc, SDL_KMOD_LSHIFT | kMod2Bit));
  EXPECT(m.event(key(true, SDLK_F1, SDL_SCANCODE_F1, SDL_KMOD_LSHIFT | kMod2Bit)));
  EXPECT(m.is_open() && host.said == std::vector<std::string>{"pause"});
  EXPECT(host.got.size() == 4 && host.got[2].type == SDL_EVENT_KEY_UP && host.got[3].type == SDL_EVENT_KEY_UP && balanced(host.got));
  m.event(key(false, SDLK_F1, SDL_SCANCODE_F1, SDL_KMOD_LSHIFT | kMod2Bit));
  m.event(key(false, kMod2, kMod2Sc, SDL_KMOD_LSHIFT));
  m.event(key(false, SDLK_LSHIFT, SDL_SCANCODE_LSHIFT, SDL_KMOD_NONE));
  EXPECT(host.got.size() == 4 && !has_key(host.got, SDL_EVENT_KEY_DOWN, SDL_SCANCODE_F1));
  host.frame(m);
  EXPECT(host.draws == 1);
  tap(m, SDLK_A, SDL_SCANCODE_A);  // the open menu keeps the game's keys
  EXPECT(host.got.size() == 4);
  tap(m, SDLK_ESCAPE, SDL_SCANCODE_ESCAPE);
  EXPECT(!m.is_open() && host.got.size() == 4 && host.said == (std::vector<std::string>{"pause", "resume"}));
  host.frame(m);
  EXPECT(host.draws == 1);  // nothing over the game now
  tap(m, SDLK_A, SDL_SCANCODE_A);
  EXPECT(host.got.size() == 6 && host.got[4].key.key == SDLK_A);
  // Opened again, the keys close it too, their ups the kit's; window events still reach the game meanwhile.
  host.got.clear();
  press_keys(m);
  SDL_Event moved{};
  moved.type = SDL_EVENT_WINDOW_MOVED;
  EXPECT(m.is_open() && host.got.size() == 4 && !m.event(moved) && host.got.size() == 5);
  press_keys(m);
  EXPECT(!m.is_open() && host.got.size() == 5 && balanced(host.got) && host.said.back() == "resume");
}

// A Shift or Alt (Cmd) alone is the game's at once, its repeats too. A key and a mouse button the game holds as the
// menu opens go up for it then; their repeats and real ups after are the kit's. A modifier's repeat while the menu is
// open, and after it closes, never reaches the game.
TEST(game_menu_a_lone_modifier_reaches_the_game_at_once) {
  Env env;
  env.set("RE_KIT_TEST", nullptr), env.set("RE_LAUNCHER", "2.2.0");
  Host host;
  GameMenu m(host.hooks(), {});
  SDL_Event rep = key(true, SDLK_LSHIFT, SDL_SCANCODE_LSHIFT, SDL_KMOD_LSHIFT);
  EXPECT(!m.event(rep) && host.got.size() == 1);
  rep.key.repeat = true;
  EXPECT(!m.event(rep) && host.got.size() == 2 && host.got[1].key.repeat);
  m.event(key(false, SDLK_LSHIFT, SDL_SCANCODE_LSHIFT, SDL_KMOD_NONE));
  EXPECT(host.got.size() == 3 && balanced(host.got));
  // W and the left button held as the game's button opens the menu.
  host.got.clear();
  m.event(key(true, SDLK_W, SDL_SCANCODE_W, SDL_KMOD_NONE));
  SDL_Event click{};
  click.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
  click.button.type = SDL_EVENT_MOUSE_BUTTON_DOWN, click.button.button = SDL_BUTTON_LEFT, click.button.down = true;
  m.event(click);
  m.show();
  EXPECT(host.got.size() == 4 && balanced(host.got));
  m.hide();
  SDL_Event w = key(true, SDLK_W, SDL_SCANCODE_W, SDL_KMOD_NONE);
  w.key.repeat = true;
  EXPECT(m.event(w));
  EXPECT(m.event(key(false, SDLK_W, SDL_SCANCODE_W, SDL_KMOD_NONE)));
  click.type = SDL_EVENT_MOUSE_BUTTON_UP, click.button.type = SDL_EVENT_MOUSE_BUTTON_UP, click.button.down = false;
  EXPECT(m.event(click) && host.got.size() == 4);
  // A modifier held through the keys: its repeats while open and after closing stay the kit's.
  host.got.clear();
  m.event(key(true, SDLK_LSHIFT, SDL_SCANCODE_LSHIFT, SDL_KMOD_LSHIFT));
  m.event(key(true, kMod2, kMod2Sc, SDL_KMOD_LSHIFT | kMod2Bit));
  m.event(key(true, SDLK_F1, SDL_SCANCODE_F1, SDL_KMOD_LSHIFT | kMod2Bit));
  EXPECT(m.is_open() && m.event(rep) && host.got.size() == 4);
  tap(m, SDLK_ESCAPE, SDL_SCANCODE_ESCAPE);
  EXPECT(!m.is_open() && m.event(rep) && host.got.size() == 4);
  m.event(key(false, SDLK_F1, SDL_SCANCODE_F1, SDL_KMOD_LSHIFT | kMod2Bit));
  m.event(key(false, kMod2, kMod2Sc, SDL_KMOD_LSHIFT));
  m.event(key(false, SDLK_LSHIFT, SDL_SCANCODE_LSHIFT, SDL_KMOD_NONE));
  EXPECT(host.got.size() == 4 && balanced(host.got));
  // Then the keys are the game's again.
  rep.key.repeat = false;
  EXPECT(!m.event(rep) && host.got.size() == 5);
}

// RE_KIT_TEST=1: no keys (F1 with them is the game's), no hint, no count kept; the game's own button still opens it.
TEST(game_menu_keys_off_under_test_mode) {
  Env env;
  env.set("RE_KIT_TEST", "1"), env.set("RE_LAUNCHER", nullptr);
  std::error_code ec;
  fs::remove_all(tmp("user"), ec);
  Host host;
  GameMenu m(host.hooks(), {});
  press_keys(m);
  EXPECT(!m.is_open() && host.got.size() == 6);
  host.frame(m);
  EXPECT(host.draws == 0 && !fs::exists(tmp("user") + "/setup-hint.txt") && host.logged("keys off"));
  m.show();
  EXPECT(m.is_open());
}

// The hint: at every start, for 10 seconds, the launcher's starts too (2026-11-29: it showed on the first three starts
// only, and never from the launcher). Nothing is counted: the earlier count's setup-hint.txt goes, once.
// The code-page line (rekit/code_page.h): logged once at the menu's making when the code page is not UTF-8, never
// when it is (REKIT_CODE_PAGE stands in for the system's).
TEST(game_menu_says_a_code_page_that_is_not_utf8) {
  Env env;
  env.set("RE_KIT_TEST", nullptr), env.set("RE_LAUNCHER", nullptr), env.set("RE_UPDATE_AVAILABLE", nullptr);
  Host host;
  for (const char* cp : {"1252", "65001"}) {
    env.set("REKIT_CODE_PAGE", cp);
    host.log.clear();
    GameMenu m(host.hooks(), {});
    const bool said = host.logged("Windows is not using UTF-8 for this program (code page 1252;");
    EXPECT(said == (std::string(cp) == "1252"));
    EXPECT(!host.logged("code page 65001"));
  }
  env.set("REKIT_CODE_PAGE", nullptr);
}

// The game's start note (MenuHooks::start_note): in the corner first, for the hint's time, then the SETUP hint; logged
// once; with no note the hint alone, as before; under RE_KIT_TEST logged and not shown.
TEST(game_menu_start_note_before_the_hint) {
  Env env;
  env.set("RE_KIT_TEST", nullptr), env.set("RE_LAUNCHER", nullptr), env.set("RE_UPDATE_AVAILABLE", nullptr);
  Host host;
  const std::string words = "The earlier Demo folder C:/Old/Demo was cleared; these files in it are yours and stayed: GAME1.SAV, "
                            "mods/, a much longer list of names that wraps over more than one line of the corner's box.";
  {
    host.now = 1000, host.log.clear(), host.draws = 0;
    MenuHooks h = host.hooks();
    h.start_note = words;
    GameMenu m(std::move(h), {});
    host.frame(m);
    EXPECT(!host.logged("menu: the corner: the SETUP hint") && host.draws == 1);
    host.now = 5000, host.frame(m);  // faded in
    host.shot(m, "start-note");
    EXPECT(host.logged("menu: the start note: " + words) && host.logged("menu: the corner: the start note"));
    host.now = 10999, host.frame(m);
    EXPECT(!host.logged("menu: the corner: the SETUP hint"));
    host.now = 11000, host.frame(m);  // the note's time done: the hint, for its own
    EXPECT(host.logged("menu: the corner: the SETUP hint"));
    host.now = 11001, host.frame(m);
    host.now = 20999, host.frame(m);
    const int during = host.draws;
    host.now = 21001, host.frame(m), host.frame(m);
    EXPECT(during >= 3 && host.draws == during);  // nothing after the hint
    int notes = 0;
    for (const std::string& l : host.log) notes += l.find("the corner: the start note") != std::string::npos;
    EXPECT(notes == 1);
  }
  {
    host.now = 1000, host.log.clear();
    GameMenu m(host.hooks(), {});
    host.frame(m);
    EXPECT(host.logged("menu: the corner: the SETUP hint") && !host.logged("start note"));
  }
  env.set("RE_KIT_TEST", "1");
  {
    host.now = 1000, host.log.clear(), host.draws = 0;
    MenuHooks h = host.hooks();
    h.start_note = words;
    GameMenu m(std::move(h), {});
    host.frame(m);
    EXPECT(host.logged("menu: the start note: ") && !host.logged("the corner:") && host.draws == 0);
  }
}

TEST(game_menu_hint_at_every_start) {
  Env env;
  env.set("RE_KIT_TEST", nullptr), env.set("RE_LAUNCHER", nullptr), env.set("RE_UPDATE_AVAILABLE", nullptr);
  std::error_code ec;
  fs::remove_all(tmp("user"), ec);
  fs::create_directories(tmp("user"), ec);
  std::ofstream(tmp("user") + "/setup-hint.txt") << "3\n";  // an earlier kit's count, at its end
  Host host;
  for (int start = 1; start <= 12; ++start) {
    if (start == 7) env.set("RE_LAUNCHER", "2.3.1");  // the launcher's starts show it too
    host.now = 1000, host.log.clear();
    GameMenu m(host.hooks(), {});
    if (start == 1) host.shot(m, "hint");
    host.draws = 0;
    host.frame(m);
    host.now = 10999, host.frame(m);
    const int shown = host.draws;
    host.now = 11000, host.frame(m);
    EXPECT(shown == 2 && host.draws == shown && host.logged("the hint shows"));
    EXPECT(host.logged("setup-hint.txt") == (start == 1));
    EXPECT(!fs::exists(tmp("user") + "/setup-hint.txt"));
  }
  fs::remove_all(tmp("user"), ec);
}

// hint_starts 0 in the settings: no hint at any start (any other value: every start).
TEST(game_menu_hint_starts_zero_is_never) {
  Env env;
  env.set("RE_KIT_TEST", nullptr), env.set("RE_LAUNCHER", nullptr), env.set("RE_UPDATE_AVAILABLE", nullptr);
  std::error_code ec;
  fs::remove_all(tmp("user"), ec);
  const fs::path prog = fs::path(tmp("prog-hint-off"));
  fs::create_directories(prog, ec);
  Host host;
  for (const char* value : {"0", "1", "20"}) {
    std::ofstream(prog / "setup-kit-settings.json") << "{\"hint_starts\": " << value << "}";
    rekit::reset_kit_settings();
    for (int start = 0; start < 3; ++start) {
      host.now = 1000, host.draws = 0;
      MenuHooks h = host.hooks();
      h.program_dir = prog.string();
      GameMenu m(std::move(h), {});
      host.frame(m);
      EXPECT(host.draws == (std::string(value) == "0" ? 0 : 1));
    }
  }
  rekit::reset_kit_settings();
  fs::remove_all(tmp("user"), ec), fs::remove_all(prog, ec);
}

// The game's own entry: shown after the kit's sections; picking it closes the menu, resumes the game, then calls it.
TEST(game_menu_game_entry_shows_picks_and_resumes) {
  Env env;
  env.set("RE_KIT_TEST", nullptr), env.set("RE_LAUNCHER", "2.2.0");
  Host host;
  MenuHooks h = host.hooks();
  h.entries.push_back(MenuEntry{"Upgrades", [&host] { host.said.push_back("pick"); }});
  GameMenu m(std::move(h), {});
  press_keys(m);
  down(m, 6);  // GAME FILES, UPDATES, REPORT A PROBLEM, CHECK MY FILES, RESET SETTINGS, OPEN MY DATA FOLDER, the entry
  host.shot(m, "entry");
  enter(m);
  EXPECT(!m.is_open() && host.said == (std::vector<std::string>{"pause", "resume", "pick"}));
  EXPECT(host.logged("menu: the game's UPGRADES"));
  // Without entries the sections' ring goes on to RETURN TO GAME.
  Host bare;
  GameMenu b(bare.hooks(), {});
  b.show();
  down(b, 6);
  enter(b);
  EXPECT(!b.is_open() && bare.said == (std::vector<std::string>{"pause", "resume"}));
}

// REPORT A PROBLEM: the log's folder opened (a file:// address, escaped), its path copied, the report page opened (a
// catalog's address in place of the game's built-in one; anything not https:// ignored).
TEST(game_menu_report_page_opens_and_copies) {
  Env env;
  env.set("RE_KIT_TEST", nullptr), env.set("RE_LAUNCHER", "2.2.0");
  Host host;
  MenuHooks h = host.hooks();
  h.log_file = tmp("user") + "/my logs/demo.log";
  GameMenu m(std::move(h), {});
  m.show();
  down(m, 2);
  host.shot(m, "report");
  right(m), enter(m);
  EXPECT(host.said.size() == 2 && host.said[1].rfind("open file://", 0) == 0 &&
         host.said[1].find("game-menu/user/my%20logs") != std::string::npos);
  down(m), enter(m);
  EXPECT(host.has("copy " + tmp("user") + "/my logs/demo.log"));
  down(m), enter(m);
  EXPECT(host.has("open https://github.com/example/demo/issues"));
  m.set_report_url("http://example.org/plain");
  enter(m);
  EXPECT(host.said.back() == "open https://github.com/example/demo/issues");
  m.set_report_url("https://example.org/report");
  enter(m);
  EXPECT(host.said.back() == "open https://example.org/report" && m.is_open());
}

// GAME FILES' CHANGE asks first; KEEP PLAYING goes back; CLOSE AND CHANGE closes the menu and the game's hook restarts it.
TEST(game_menu_change_asks_then_restarts) {
  Env env;
  env.set("RE_KIT_TEST", nullptr), env.set("RE_LAUNCHER", "2.2.0");
  Host host;
  GameMenu m(host.hooks(), {});
  m.show();
  host.shot(m, "files");
  right(m), enter(m);  // CHANGE: the question, KEEP PLAYING lit
  host.shot(m, "files-change");
  enter(m);
  EXPECT(m.is_open() && !host.has("restart"));
  enter(m);      // CHANGE again
  up(m), enter(m);  // CLOSE AND CHANGE
  EXPECT(!m.is_open() && host.said == (std::vector<std::string>{"pause", "resume", "restart"}));
  // A game with no restart hook offers no CHANGE.
  Host bare;
  MenuHooks h = bare.hooks();
  h.restart_for_setup = nullptr;
  GameMenu b(std::move(h), {});
  b.show();
  right(b), enter(b);
  EXPECT(b.is_open() && bare.said == std::vector<std::string>{"pause"});
}

// OPEN MY DATA FOLDER and the mouse: a click on a section shows its page; its buttons answer the keys.
TEST(game_menu_data_folder_and_the_mouse) {
  Env env;
  env.set("RE_KIT_TEST", nullptr), env.set("RE_LAUNCHER", "2.2.0");
  Host host;
  GameMenu m(host.hooks(), {});
  m.show();
  SDL_Event click{};
  click.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
  click.button.button = SDL_BUTTON_LEFT, click.button.x = 260, click.button.y = 70 + 86 + 46 * 5 + 20;  // its row
  EXPECT(m.event(click));
  host.shot(m, "data");
  enter(m);  // OPEN THE FOLDER, lit by the click
  EXPECT(host.said.size() == 2 && host.said[1].rfind("open file://", 0) == 0);
  down(m), enter(m);
  EXPECT(host.has("copy " + tmp("user")));
  tap(m, SDLK_LEFT, SDL_SCANCODE_LEFT);
  up(m), up(m), up(m), up(m);  // UPDATES: an empty page for now (step 3)
  host.shot(m, "updates");
  EXPECT(m.is_open());
}

// The sounds: a click on any section plays the click alone (its page lighting its first button plays no hover,
// which once cut the click off on every section but UPDATES); a move with the keys plays the hover.
TEST(game_menu_section_click_is_not_cut_by_a_hover) {
  Env env;
  env.set("RE_KIT_TEST", nullptr), env.set("RE_LAUNCHER", "2.2.0");
  Host host;
  std::vector<std::string> sounds;
  MenuHooks h = host.hooks();
  h.play_sound = [&](bool hover) { sounds.push_back(hover ? "hover" : "click"); };
  GameMenu m(std::move(h), {});
  m.show();
  host.frame(m);
  int clean = 0;
  for (int row = 0; row < 6; ++row) {
    sounds.clear();
    SDL_Event click{};
    click.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    click.button.button = SDL_BUTTON_LEFT, click.button.x = 260, click.button.y = 70 + 86 + 46 * row + 20;
    m.event(click);
    host.frame(m);
    std::string got;
    for (const std::string& s : sounds) got += s + " ";
    std::printf("  section %d: %s\n", row, got.c_str());
    if (sounds == std::vector<std::string>{"click"}) ++clean;
  }
  sounds.clear();
  tap(m, SDLK_LEFT, SDL_SCANCODE_LEFT);
  up(m);
  const bool moved = sounds == std::vector<std::string>{"hover", "hover"} || sounds == std::vector<std::string>{"hover"};
  sounds.clear();
  enter(m);
  std::printf("  keys: a move %s, a section's Enter %zu sound(s)\n", moved ? "hovers" : "is silent", sounds.size());
  EXPECT(clean == 6 && moved && sounds == std::vector<std::string>{"click"});
}

// The picture: the scrim over the game, the panel, sent again only when it changes.
TEST(game_menu_draws_over_the_game) {
  Env env;
  env.set("RE_KIT_TEST", nullptr), env.set("RE_LAUNCHER", "2.2.0");
  Host host;
  rekit::sdl::Theme theme;
  theme.panel = {0, 90, 90, 255}, theme.accent = {85, 255, 255, 255};  // a game's own colours: not used (one look)
  GameMenu m(host.hooks(), theme);
  theme = rekit::sdl::Theme{};
  m.show();
  host.frame(m);
  host.frame(m);
  EXPECT(host.draws == 2 && host.uploads == 1);
  // The frame read back before it is shown: the game dimmed outside the panel, the panel's colour inside it.
  host.game_and_menu(m);
  const SDL_Color out = host.pixel(40, 40), in = host.pixel(900, 600);
  EXPECT(out.r < 72 / 2 && out.r > 5 && out.b < 96 / 2);
  EXPECT(in.r == theme.panel.r && in.g == theme.panel.g && in.b == theme.panel.b);
  SDL_RenderPresent(host.ren);
  down(m);
  host.frame(m);
  EXPECT(host.uploads == 2);
}

TEST(catalog_report_reads_the_entrys_page) {
  const std::string cat = R"({"games": [{"key": "demo", "report": "https://example.org/demo/issues"},)"
                          R"({"key": "plain", "report": "http://example.org/x"}, {"key": "none"}]})";
  EXPECT(rekit::catalog_report(cat, "demo") == "https://example.org/demo/issues");
  EXPECT(rekit::catalog_report(cat, "plain").empty() && rekit::catalog_report(cat, "none").empty());
  EXPECT(rekit::catalog_report(cat, "other").empty() && rekit::catalog_report("not json", "demo").empty());
}

namespace {
void put(const std::string& path, const std::string& bytes) {
  fs::create_directories(fs::path(path).parent_path());
  std::ofstream(path, std::ios::binary) << bytes;
}
std::string read(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}
// Frames until the check is done (it runs on a thread), at most a few seconds.
void until_checked(Host& host, GameMenu& m) {
  for (int i = 0; i < 500 && !host.logged("menu: check: The game files"); ++i) host.now += 50, host.frame(m), SDL_Delay(5);
}
}  // namespace

// CHECK MY FILES: the program's files and the game files against their records, on a thread; the result in words
// and in the log; a changed or missing file named; no record said as such.
TEST(game_menu_check_my_files) {
  Env env;
  env.set("RE_KIT_TEST", nullptr), env.set("RE_LAUNCHER", "2.2.0");
  std::error_code ec;
  fs::remove_all(tmp("check"), ec);
  const std::string program = tmp("check/program"), files = tmp("check/install");
  put(program + "/demo", "program"), put(program + "/data/ui.pak", "ui");
  put(files + "/demo.dat", "DEMO"), put(files + "/maps/one.map", "map");
  std::string why;
  EXPECT(rekit::write_manifest(program, {}, nullptr, &why) && rekit::write_manifest(files, {}, nullptr, &why));
  Host host;
  MenuHooks h = host.hooks();
  h.program_dir = program, h.files_in_use = files;
  GameMenu m(std::move(h), {});
  m.show();
  down(m, 3), right(m), enter(m);  // CHECK NOW
  until_checked(host, m);
  EXPECT(host.logged("menu: check: The program: 2 as installed, 0 changed, 0 missing") &&
         host.logged("menu: check: The game files: 2 as installed, 0 changed, 0 missing"));
  // A file changed and one gone, then CHECK AGAIN.
  put(files + "/demo.dat", "XXXX");
  fs::remove(files + "/maps/one.map");
  host.log.clear();
  enter(m);
  until_checked(host, m);
  EXPECT(host.logged("menu: check: The game files: 0 as installed, 1 changed, 1 missing") &&
         host.logged("menu: check: changed: demo.dat") && host.logged("menu: check: missing: maps/one.map"));
  host.shot(m, "check");
  // No record for the program: said, not counted as damage.
  fs::remove(program + "/" + rekit::kFilesManifest);
  host.log.clear();
  enter(m);
  until_checked(host, m);
  EXPECT(host.logged("menu: check: The program: no record"));
  // Closing the menu stops a check under way.
  enter(m);
  tap(m, SDLK_ESCAPE, SDL_SCANCODE_ESCAPE);
  EXPECT(!m.is_open());
}

// RESET SETTINGS asks first; KEEP THEM changes nothing; RESET copies the settings to Backups, then the game resets
// them. A copy that fails resets nothing. No game hook: no button.
TEST(game_menu_reset_settings_asks_and_backs_up) {
  Env env;
  env.set("RE_KIT_TEST", nullptr), env.set("RE_LAUNCHER", "2.2.0");
  std::error_code ec;
  fs::remove_all(tmp("user"), ec);
  put(tmp("user") + "/settings.cfg", "volume=3\n");
  Host host;
  MenuHooks h = host.hooks();
  h.settings = {tmp("user") + "/settings.cfg"};
  h.reset_settings = [&host] {
    put(tmp("user") + "/settings.cfg", "volume=8\n");
    host.said.push_back("reset");
    return true;
  };
  GameMenu m(std::move(h), {});
  m.show();
  down(m, 4), right(m), enter(m);  // RESET SETTINGS: the question, KEEP THEM lit
  host.shot(m, "reset-ask");
  enter(m);
  EXPECT(!host.has("reset") && !fs::exists(tmp("user") + "/Backups"));
  enter(m), up(m), enter(m);  // RESET
  EXPECT(host.has("reset") && read(tmp("user") + "/settings.cfg") == "volume=8\n");
  std::string copy;
  for (const auto& e : fs::directory_iterator(tmp("user") + "/Backups", ec))
    if (e.path().filename().string().find(" settings") != std::string::npos) copy = read((e.path() / "settings.cfg").string());
  EXPECT(copy == "volume=3\n" && host.logged("menu: reset: done"));
  host.shot(m, "reset-done");
  // The copy cannot be made (a file where Backups goes): nothing reset.
  fs::remove_all(tmp("user") + "/Backups", ec);
  put(tmp("user") + "/Backups", "in the way");
  host.said.clear();
  enter(m), up(m), enter(m);
  EXPECT(!host.has("reset") && host.logged("menu: reset: no copy, nothing reset"));
  fs::remove(tmp("user") + "/Backups", ec);
  // No hook: no RESET SETTINGS button.
  Host bare;
  MenuHooks b = bare.hooks();
  GameMenu n(std::move(b), {});
  n.show();
  down(n, 4), right(n), enter(n);
  EXPECT(n.is_open() && bare.said == std::vector<std::string>{"pause"});
}

// Game files with no record (installed before records): the game's own check says what it finds; when it finds
// nothing, the record is written and the next check uses it. Its files the game rewrites are never reported.
TEST(game_menu_check_without_a_record_asks_the_game) {
  Env env;
  env.set("RE_KIT_TEST", nullptr), env.set("RE_LAUNCHER", "2.2.0");
  std::error_code ec;
  fs::remove_all(tmp("old"), ec);
  const std::string files = tmp("old/install");
  put(files + "/demo.dat", "DEMO"), put(files + "/SCORES.DAT", "1");
  Host host;
  std::vector<std::string> found = {"demo.dat is not the 1.2 one"};
  int asked = 0;
  MenuHooks h = host.hooks();
  h.files_in_use = files, h.rewritten = {{"scores.dat", ""}};
  h.check_game_files = [&found, &asked] { return ++asked, found; };
  GameMenu m(std::move(h), {});
  m.show();
  down(m, 3), right(m), enter(m);
  until_checked(host, m);
  EXPECT(asked == 1 && host.logged("menu: check: The game files: the game's own check, problems: 1") &&
         host.logged("menu: check: demo.dat is not the 1.2 one") && !fs::exists(files + "/" + rekit::kFilesManifest));
  host.shot(m, "check-own");
  found.clear(), host.log.clear();
  enter(m);
  until_checked(host, m);
  EXPECT(asked == 2 && host.logged("menu: check: The game files: the game's own check, problems: 0, record written") &&
         fs::exists(files + "/" + rekit::kFilesManifest));
  // From now on the record: the hook is not asked; the score table the game rewrites is not damage.
  put(files + "/SCORES.DAT", "99");
  host.log.clear();
  enter(m);
  until_checked(host, m);
  EXPECT(asked == 2 && host.logged("menu: check: The game files: 1 as installed, 0 changed, 0 missing"));
}

// A game that runs on under the menu (a network game; hooks.runs_on): the header says THE GAME IS NOT PAUSED while
// the hook says so, asked at each frame, and THE GAME IS PAUSED again when it stops (the longer line: more of the accent).
TEST(game_menu_header_says_when_the_game_runs_on) {
  Env env;
  env.set("RE_KIT_TEST", "1");
  Host host;
  MenuHooks h = host.hooks();
  bool runs = false;
  int asked = 0;
  h.runs_on = [&] { return ++asked, runs; };
  GameMenu m(std::move(h), {});
  m.show();
  auto accent = [&] {
    host.game_and_menu(m);
    int n = 0;
    if (SDL_Surface* s = SDL_RenderReadPixels(host.ren, nullptr)) {
      for (int y = 0; y < s->h; y += 1)
        for (int x = 0; x < s->w; x += 1) {
          Uint8 r, g, b, a;
          SDL_ReadSurfacePixel(s, x, y, &r, &g, &b, &a);
          if (std::abs(r - 242) < 30 && std::abs(g - 165) < 30 && b < 80) ++n;
        }
      SDL_DestroySurface(s);
    }
    SDL_RenderPresent(host.ren);
    return n;
  };
  const int paused = accent();
  runs = true;
  host.now += 1000;
  const int on = accent();
  host.shot(m, "runs-on");
  runs = false;
  host.now += 1000;
  const int back = accent();
  std::printf("  accent pixels: paused %d, running on %d, paused again %d; asked %d\n", paused, on, back, asked);
  EXPECT(asked >= 3 && on > paused + 30 && back == paused);
}

// Under RE_KIT_TEST the menu's hover and click play nothing, even with the game's SDL audio up: a test run's presses
// are silent. SDL numbers the audio devices it opens in turn, so a device opened by a press shows as a gap.
TEST(game_menu_kit_test_presses_open_no_audio) {
  Env env;
  env.set("RE_KIT_TEST", "1");
  SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
  const bool up = SDL_InitSubSystem(SDL_INIT_AUDIO);
  if (!up) std::printf("  no audio: %s\n", SDL_GetError());
  EXPECT(up);
  if (!up) return;
  const SDL_AudioSpec spec{SDL_AUDIO_S16, 1, 22050};
  auto open_one = [&] {
    const SDL_AudioDeviceID d = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec);
    if (d) SDL_CloseAudioDevice(d);
    return d;
  };
  const SDL_AudioDeviceID a = open_one(), b = open_one();
  {
    Host host;
    GameMenu m(host.hooks(), {});
    m.show();
    host.frame(m);
    for (const auto& [k, sc] : {std::pair{SDLK_DOWN, SDL_SCANCODE_DOWN}, {SDLK_RETURN, SDL_SCANCODE_RETURN}})
      m.event(key(true, k, sc, SDL_KMOD_NONE)), m.event(key(false, k, sc, SDL_KMOD_NONE)), host.frame(m);
    std::printf("  log: %s\n", host.log.empty() ? "" : host.log.back().c_str());
  }
  const SDL_AudioDeviceID c = open_one();
  SDL_QuitSubSystem(SDL_INIT_AUDIO);
  SDL_ResetHint(SDL_HINT_AUDIO_DRIVER);
  std::printf("  device ids: %u %u, after the presses %u\n", a, b, c);
  EXPECT(a && b > a && c - b == b - a);
}

// The hint's picture at a frame: its most opaque pixel (-1: nothing drawn), the box of its pixels that are not clear,
// and the picture's serial.
struct HintSeen {
  int alpha = -1, x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1;
  uint64_t serial = 0;
};
MenuHooks hint_hooks(Host& host, HintSeen& seen) {
  MenuHooks h = host.hooks();
  h.draw = [draw = h.draw, &seen](const MenuImage& im) {
    draw(im);
    seen = HintSeen{}, seen.alpha = 0, seen.serial = im.serial;
    for (int y = 0; y < im.h; ++y)
      for (int x = 0; x < im.w; ++x) {
        const int a = static_cast<const uint8_t*>(im.pixels)[static_cast<size_t>(y) * im.pitch + x * 4 + 3];
        if (!a) continue;
        seen.alpha = std::max(seen.alpha, a);
        seen.x0 = std::min(seen.x0, x), seen.y0 = std::min(seen.y0, y), seen.x1 = std::max(seen.x1, x), seen.y1 = std::max(seen.y1, y);
      }
  };
  return h;
}
void click(GameMenu& m, SDL_Window* win, float x, float y) {
  for (const bool down : {true, false}) {
    SDL_Event e{};
    e.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    e.button.type = static_cast<SDL_EventType>(e.type);
    e.button.windowID = SDL_GetWindowID(win), e.button.button = SDL_BUTTON_LEFT, e.button.down = down, e.button.x = x, e.button.y = y;
    m.event(e);
  }
}

// The hint fades in over 0.4 s, holds (the same picture: no new serial), and fades out over the 0.8 s before its
// 10 s are up, by the clock.
TEST(game_menu_hint_fades_in_holds_and_out) {
  Env env;
  env.set("RE_KIT_TEST", nullptr), env.set("RE_LAUNCHER", nullptr);
  std::error_code ec;
  fs::remove_all(tmp("user"), ec);
  Host host;
  HintSeen seen;
  host.now = 1000;
  GameMenu m(hint_hooks(host, seen), {});
  auto at = [&](uint64_t t) {
    host.now = 1000 + t, seen = HintSeen{};
    host.frame(m);
    return seen.alpha;
  };
  const int a0 = at(0), a200 = at(200), a400 = at(400);
  const uint64_t held = seen.serial;
  const int a5000 = at(5000);
  const uint64_t still = seen.serial;
  const int a9600 = at(9600), a9990 = at(9990), a10000 = at(10000);
  std::printf("  alpha: 0 s %d, 0.2 s %d, 0.4 s %d, 5 s %d, 9.6 s %d, 9.99 s %d, 10 s %d; serial %llu then %llu\n", a0, a200, a400,
              a5000, a9600, a9990, a10000, static_cast<unsigned long long>(held), static_cast<unsigned long long>(still));
  EXPECT(a0 == 0 && a200 > 90 && a200 < 170 && a400 == 255 && a5000 == 255 && held == still);
  EXPECT(a9600 > 90 && a9600 < 170 && a9990 < 10 && a10000 == -1);
  fs::remove_all(tmp("user"), ec);
}

// The hint's time and fades come from the game's shipped settings file (setup-kit-settings.json beside its program).
TEST(game_menu_hint_time_from_the_settings_file) {
  Env env;
  env.set("RE_KIT_TEST", nullptr), env.set("RE_LAUNCHER", nullptr);
  std::error_code ec;
  fs::remove_all(tmp("user"), ec);
  const fs::path prog = fs::path(tmp("prog-settings"));
  fs::create_directories(prog, ec);
  std::ofstream(prog / "setup-kit-settings.json") << R"({"hint_seconds": 4, "hint_fade_in_seconds": 0, "hint_fade_out_seconds": 0})";
  rekit::reset_kit_settings();
  Host host;
  HintSeen seen;
  host.now = 1000;
  MenuHooks h = hint_hooks(host, seen);
  h.program_dir = prog.string();
  GameMenu m(std::move(h), {});
  auto at = [&](uint64_t t) {
    host.now = 1000 + t, seen = HintSeen{};
    host.frame(m);
    return seen.alpha;
  };
  const int a0 = at(0), a50 = at(50), a3900 = at(3900), a4000 = at(4000);
  rekit::reset_kit_settings();
  fs::remove_all(tmp("user"), ec), fs::remove_all(prog, ec);
  std::printf("  alpha: 0 s %d, 0.05 s %d, 3.9 s %d, 4 s %d\n", a0, a50, a3900, a4000);
  EXPECT(a0 == 0 && a50 == 255 && a3900 == 255 && a4000 == -1);  // no fade: whole from the next frame
}

// The hint has no ×: every click on it, its right end included, is the game's, and it stays until it fades on its own
// (2026-11-28: the × could not be clicked in the games, so it was taken out).
TEST(game_menu_hint_clicks_are_the_games) {
  Env env;
  env.set("RE_KIT_TEST", nullptr), env.set("RE_LAUNCHER", nullptr);
  std::error_code ec;
  fs::remove_all(tmp("user"), ec);
  Host host;
  HintSeen seen;
  host.now = 1000;
  GameMenu m(hint_hooks(host, seen), {});
  host.frame(m);
  host.now = 2000, host.frame(m);
  host.shot(m, "hint");
  const float d = SDL_GetWindowPixelDensity(host.win);
  const HintSeen box = seen;
  const float wy = (box.y0 + box.y1) / 2.0f / d;
  click(m, host.win, (box.x0 + 20) / d, wy);  // the words
  click(m, host.win, (box.x1 - 8) / d, (box.y0 + 12) / d);  // the right end, where the × was
  const size_t got = host.got.size();
  host.now = 2800, seen = HintSeen{}, host.frame(m);
  const int still = seen.alpha;
  std::printf("  the hint %d,%d to %d,%d, alpha %d; clicks the game got %zu; alpha 0.8 s later %d\n", box.x0, box.y0, box.x1,
              box.y1, box.alpha, got, still);
  EXPECT(box.alpha == 255 && got == 4 && still == 255);
  fs::remove_all(tmp("user"), ec);
}

// An entry the game says is not available now: dimmed with its note as a sub-line, lit by the keys but not picked by
// Enter (a click takes the same way); once available() says true, it picks as before. available() is asked as the menu
// draws, so the change shows without anything else happening.
TEST(game_menu_entry_unavailable_shows_its_note_and_is_not_picked) {
  Env env;
  env.set("RE_KIT_TEST", nullptr), env.set("RE_LAUNCHER", "2.2.0");
  bool can = false;
  auto picture = [](Host& host, GameMenu& m) {
    host.game_and_menu(m);
    std::vector<uint32_t> px;
    if (SDL_Surface* s = SDL_RenderReadPixels(host.ren, nullptr)) {
      for (int y = 0; y < s->h; ++y)
        for (int x = 0; x < s->w; ++x) {
          Uint8 r, g, b, a;
          SDL_ReadSurfacePixel(s, x, y, &r, &g, &b, &a);
          px.push_back(static_cast<uint32_t>(r) << 16 | static_cast<uint32_t>(g) << 8 | b);
        }
      SDL_DestroySurface(s);
    }
    SDL_RenderPresent(host.ren);
    return px;
  };
  auto differ = [](const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
    int n = 0;
    for (size_t i = 0; i < a.size() && i < b.size(); ++i) n += a[i] != b[i];
    return n;
  };
  Host host, plain;
  MenuHooks h = host.hooks();
  h.entries.push_back(MenuEntry{"Upgrades", [&host] { host.said.push_back("pick"); }, [&can] { return can; }, "Only in a mission"});
  GameMenu m(std::move(h), {});
  MenuHooks hp = plain.hooks();  // the same with another note: only the note's pixels differ
  hp.entries.push_back(MenuEntry{"Upgrades", [] {}, [] { return false; }, "Later"});
  GameMenu mp(std::move(hp), {});
  press_keys(m), press_keys(mp);
  down(m, 6), down(mp, 6);
  host.shot(m, "entry-unavailable");
  const std::vector<uint32_t> with_note = picture(host, m), without = picture(plain, mp);
  enter(m);
  const bool stayed = m.is_open() && !host.has("pick");
  const bool said = host.logged("menu: the game's UPGRADES is not available: Only in a mission");
  can = true;
  const std::vector<uint32_t> before = picture(host, m);  // available() asked as it draws: no longer dimmed
  enter(m);
  const int note_px = differ(with_note, without), now_px = differ(before, with_note);
  std::printf("  the note's pixels %d; redrawn when available %d; stayed %d, said %d\n", note_px, now_px, stayed, said);
  EXPECT(note_px > 100 && stayed && said);
  EXPECT(now_px > 100 && !m.is_open() && host.has("pick"));
}

// A badge keeps its own shape inside its square (2026-11-28: MechWarrior 1 Rebuild's wide wordmark was squeezed).
TEST(game_menu_badge_keeps_its_shape) {
  Host host;
  SDL_Texture* wide = SDL_CreateTexture(host.ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, 200, 40);
  SDL_Texture* square = SDL_CreateTexture(host.ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, 64, 64);
  const SDL_FRect a = rekit::sdl::badge_fit(wide, {10, 20, 40, 40}), b = rekit::sdl::badge_fit(square, {10, 20, 40, 40});
  std::printf("  wide %.0f,%.0f %.0fx%.0f; square %.0fx%.0f\n", a.x, a.y, a.w, a.h, b.w, b.h);
  EXPECT(a.x == 10 && a.y == 36 && a.w == 40 && a.h == 8);
  EXPECT(b.x == 10 && b.y == 20 && b.w == 40 && b.h == 40);
  SDL_DestroyTexture(wide), SDL_DestroyTexture(square);
}

// The window resized (a game going full screen) while the hint shows: the picture is made again with a new renderer,
// often at the old one's address, and the hint's words are drawn again, not lost with the old renderer's textures
// (2026-11-28: an empty SETUP hint in MW3 and Pirate's Moon; the hint's scale stays, so nothing else drops them).
TEST(game_menu_words_survive_a_new_picture) {
  Env env;
  env.set("RE_KIT_TEST", nullptr), env.set("RE_LAUNCHER", nullptr);
  std::error_code ec;
  fs::remove_all(tmp("user"), ec);
  Host host;
  HintSeen seen;
  host.now = 1000;
  GameMenu m(hint_hooks(host, seen), {});
  host.frame(m);
  host.now = 2000;
  const auto amber = [&] {  // the word SETUP, in the accent, in the window's lower left
    int n = 0, w = 0, hgt = 0;
    host.game_and_menu(m);
    SDL_GetCurrentRenderOutputSize(host.ren, &w, &hgt);
    if (SDL_Surface* s = SDL_RenderReadPixels(host.ren, nullptr)) {
      for (int y = hgt - 90; y < hgt; ++y)
        for (int x = 0; x < 400 && x < w; ++x) {
          Uint8 r, g, b, a;
          SDL_ReadSurfacePixel(s, x, y, &r, &g, &b, &a);
          n += r > 200 && g > 120 && g < 200 && b < 90;
        }
      SDL_DestroySurface(s);
    }
    SDL_RenderPresent(host.ren);
    return n;
  };
  const int before = amber();
  int least = before;
  for (int i = 0; i < 12; ++i) {
    SDL_SetWindowSize(host.win, 1281 + (i % 2) * 320 + i, 721 + (i % 2) * 180);  // never the size before
    SDL_SyncWindow(host.win);
    if (host.tex) SDL_DestroyTexture(host.tex), host.tex = nullptr, host.serial = 0;  // the game's copy, made again
    least = std::min(least, amber());
  }
  std::printf("  SETUP's amber pixels: %d before, at least %d after 12 new pictures\n", before, least);
  EXPECT(before > 100 && least > before / 2);
  fs::remove_all(tmp("user"), ec);
}

// A game with no CHANGE can say where its files are changed (files_note): drawn under the files in use, the page
// otherwise the same (2026-11-28, MechWarrior 1 Remake: its files are chosen in the launcher).
TEST(game_menu_files_note_without_change) {
  Env env;
  env.set("RE_KIT_TEST", nullptr), env.set("RE_LAUNCHER", "2.2.0");
  const auto page = [](const std::string& note, bool change) {
    Host host;
    MenuHooks h = host.hooks();
    if (!change) h.restart_for_setup = nullptr;
    h.files_note = note;
    GameMenu m(std::move(h), {});
    m.show();
    host.frame(m);
    std::vector<uint32_t> px;
    if (SDL_Surface* s = SDL_RenderReadPixels(host.ren, nullptr)) {
      for (int y = 0; y < s->h; ++y)
        for (int x = 0; x < s->w; ++x) {
          Uint8 r, g, b, a;
          SDL_ReadSurfacePixel(s, x, y, &r, &g, &b, &a);
          px.push_back(static_cast<uint32_t>(r) << 16 | g << 8 | b);
        }
      SDL_DestroySurface(s);
    }
    return px;
  };
  const auto differ = [](const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
    size_t n = 0;
    for (size_t i = 0; i < a.size() && i < b.size(); ++i) n += a[i] != b[i];
    return n;
  };
  const std::string note = "To use other game files, change them in the launcher.";
  const auto none = page("", false), with = page(note, false), change = page("", true), change_note = page(note, true);
  const size_t noted = differ(none, with), ignored = differ(change, change_note);
  std::printf("  pixels the note changes: %zu without CHANGE, %zu with it\n", noted, ignored);
  EXPECT(noted > 500 && ignored == 0);
}

// A game that hides the cursor (Revenge draws its own) gets it shown while the menu is up and hidden again after;
// a game whose pause already shows it is left alone (2026-11-28: no pointer over Revenge's menu).
TEST(game_menu_shows_the_cursor_the_game_hid) {
  Env env;
  env.set("RE_KIT_TEST", nullptr), env.set("RE_LAUNCHER", "2.2.0");
  Host host;
  GameMenu m(host.hooks(), {});
  SDL_HideCursor();
  const bool before = SDL_CursorVisible();
  m.show();
  const bool open = SDL_CursorVisible();
  m.hide();
  const bool after = SDL_CursorVisible();
  SDL_ShowCursor();
  m.show();
  const bool shown_open = SDL_CursorVisible();
  m.hide();
  const bool shown_after = SDL_CursorVisible();
  std::printf("  hidden by the game: %d, menu up %d, closed %d; shown by the game: up %d, closed %d\n", before, open, after,
              shown_open, shown_after);
  EXPECT(!before && open && !after && shown_open && shown_after);
  EXPECT(std::find(host.log.begin(), host.log.end(), "menu: the mouse let go (absolute, cursor hidden before)") != host.log.end());
}

// CHANGE's setup works in the program's folder, never the game's (Revenge's setup couldn't swap in the files in use on
// Windows while it worked in them, 2026-11-28).
TEST(game_menu_setup_works_in_the_programs_folder) {
  using rekit::sdl::setup_working_folder;
  EXPECT(setup_working_folder("/home/p/Games/CHR-Rebuild-linux-x86_64/chr") == "/home/p/Games/CHR-Rebuild-linux-x86_64");
  EXPECT(setup_working_folder("/home/p/Applications/CHR-Rebuild-x86_64.AppImage") == "/home/p/Applications");
  EXPECT(setup_working_folder("/Applications/Revenge Rebuild.app/Contents/MacOS/chr") ==
         "/Applications/Revenge Rebuild.app/Contents/MacOS");
  EXPECT(setup_working_folder("/chr") == "/");
  EXPECT(setup_working_folder("chr").empty());
  EXPECT(setup_working_folder("").empty());
#if defined(_WIN32)
  EXPECT(setup_working_folder("C:\\Users\\p\\AppData\\Local\\Programs\\Revenge Rebuild\\chr.exe") ==
         "C:\\Users\\p\\AppData\\Local\\Programs\\Revenge Rebuild");
  EXPECT(setup_working_folder("E:/x/chr.exe") == "E:/x");
  EXPECT(setup_working_folder("D:\\chr.exe") == "D:\\");
#endif
}

// CHANGE's setup waits for the game that started it (run_setup, REKIT_SETUP_AFTER): a process still running is waited
// for until the time is up; one that has ended (or never was) is not.
TEST(game_menu_setup_waits_for_the_game_to_end) {
  using rekit::sdl::wait_for_process_end;
  EXPECT(!wait_for_process_end(rekit::sdl::this_process_id(), 50));
#if defined(_WIN32)
  const char* args[] = {"cmd.exe", "/c", "exit", "0", nullptr};
#else
  const char* args[] = {"/bin/sh", "-c", "exit 0", nullptr};
#endif
  SDL_Process* p = SDL_CreateProcess(args, false);
  EXPECT(p != nullptr);
  if (!p) return;
  const unsigned long pid = static_cast<unsigned long>(SDL_GetNumberProperty(SDL_GetProcessProperties(p), SDL_PROP_PROCESS_PID_NUMBER, 0));
  int code = -1;
  EXPECT(SDL_WaitProcess(p, true, &code));
  SDL_DestroyProcess(p);
  EXPECT(pid != 0);
  EXPECT(wait_for_process_end(pid, 2000));
}

// The setup clears the game's id once it has read it: SDL's environment no longer has it, nor does a child it starts
// afterwards with SDL's default environment (mw3 lead, 2026-11-28: a stale id could cost a later setup a 15 s wait on
// a reused id). An ended game is reported closed; this process's own id is not waited for.
TEST(game_menu_setup_wait_clears_the_games_id) {
  using rekit::sdl::kSetupAfterVariable;
  using rekit::sdl::wait_for_starting_game;
  SDL_Environment* env = SDL_GetEnvironment();
  EXPECT(wait_for_starting_game(1000).empty());  // nothing set
  SDL_SetEnvironmentVariable(env, kSetupAfterVariable, std::to_string(rekit::sdl::this_process_id()).c_str(), true);
  EXPECT(SDL_getenv(kSetupAfterVariable) != nullptr);
  EXPECT(wait_for_starting_game(1000).empty());  // its own id: nothing to wait for, still cleared
  EXPECT(SDL_getenv(kSetupAfterVariable) == nullptr);
  EXPECT(SDL_GetEnvironmentVariable(env, kSetupAfterVariable) == nullptr);
#if defined(_WIN32)
  const char* ended_args[] = {"cmd.exe", "/c", "exit", "0", nullptr};
  const char* show_args[] = {"cmd.exe", "/c", "echo", "[%REKIT_SETUP_AFTER%]", nullptr};
  const std::string unset = "[%REKIT_SETUP_AFTER%]";
#else
  const char* ended_args[] = {"/bin/sh", "-c", "exit 0", nullptr};
  const char* show_args[] = {"/bin/sh", "-c", "echo \"[${REKIT_SETUP_AFTER-unset}]\"", nullptr};
  const std::string unset = "[unset]";
#endif
  SDL_Process* ended = SDL_CreateProcess(ended_args, false);
  EXPECT(ended != nullptr);
  if (!ended) return;
  const unsigned long pid = static_cast<unsigned long>(SDL_GetNumberProperty(SDL_GetProcessProperties(ended), SDL_PROP_PROCESS_PID_NUMBER, 0));
  int code = -1;
  SDL_WaitProcess(ended, true, &code);
  SDL_DestroyProcess(ended);
  SDL_SetEnvironmentVariable(env, kSetupAfterVariable, std::to_string(pid).c_str(), true);
  EXPECT(wait_for_starting_game(2000).rfind("the game that started it closed (", 0) == 0);
  SDL_Process* show = SDL_CreateProcess(show_args, true);
  EXPECT(show != nullptr);
  if (!show) return;
  size_t n = 0;
  char* out = static_cast<char*>(SDL_ReadProcess(show, &n, &code));
  std::string seen = out ? std::string(out, n) : std::string();
  SDL_free(out);
  SDL_DestroyProcess(show);
  while (!seen.empty() && (seen.back() == '\n' || seen.back() == '\r')) seen.pop_back();
  EXPECT(seen == unset);
}
