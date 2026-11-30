// The counts a game sends at its start (docs/counts.md; rekit/sdl/update.h, count_start): an install after a fresh
// setup and an update made by hand, each once, with every field, to a stand-in server on this computer (never the
// site); nothing with the player's switch off, no address, an update note taken or in a test run; the catalog's address
// before the game's; a dead or silent server never holding the start or the game's quit.
#include <SDL3/SDL.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <thread>

#include "check.h"
#include "count_server.h"
#include "rekit/sdl/update.h"
#include "rekit/update.h"
#include "update_world.h"

namespace fs = std::filesystem;
using count_server::Server;
using rekit::StartCount;
using update_world::Env;
using update_world::World;

namespace {

// A world whose program is demo 1.2.0, its user folder empty, counted at `url` by the game's own address.
struct Start {
  Env env;
  World w;
  fs::path user;
  Start(const std::string& name, const std::string& url) : w(name, "Demo-{tag}.AppImage", "x") {
    env.set("RE_KIT_TEST", nullptr), env.set("REKIT_LOCAL_HTTP", "1"), env.set("RE_LAUNCHER", nullptr);
    user = w.root / "user";
    w.src.counts_url = url;
  }
  std::string last() const { return rekit::read_update_prefs(user.string()).last_version; }
  void set_last(const std::string& v) const {
    rekit::UpdatePrefs p = rekit::read_update_prefs(user.string());
    p.last_version = v;
    rekit::write_update_prefs(user.string(), p);
  }
};

double seconds_since(std::chrono::steady_clock::time_point t) {
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
}

bool wait_for(const std::function<bool()>& done, double most) {
  const auto t = std::chrono::steady_clock::now();
  while (!done()) {
    if (seconds_since(t) > most) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  return true;
}

}  // namespace

// A fresh setup ended ready: the next start sends the install once, every field in place, from= empty; the version is
// recorded and the note taken, so a second start sends nothing.
TEST(counts_install_sent_once) {
  Server site(Server::kAnswer);
  Start s("counts-install", site.url());
  EXPECT(rekit::note_first_setup(s.user.string()));
  EXPECT(rekit::sdl::count_start(s.w.src, s.user.string(), "", false) == StartCount::kInstall);
  const auto asked = site.asked();
  EXPECT(asked.size() == 1 &&
         asked[0] == "GET /launcher/hit?kind=install&game=demo&from=&to=1.2.0&launcher=game&via=game&src=none HTTP/1.1");
  EXPECT(s.last() == "1.2.0" && !fs::exists(s.user / rekit::kFirstSetupName));
  EXPECT(rekit::sdl::count_start(s.w.src, s.user.string(), "", false) == StartCount::kNone && site.asked().size() == 1);
  // The first start after the counts came, with nothing set up fresh: no install, only the record.
  Start t("counts-first-record", site.url());
  EXPECT(rekit::sdl::count_start(t.w.src, t.user.string(), "", false) == StartCount::kNone && t.last() == "1.2.0" && site.asked().size() == 1);
}

// An older version recorded and no update note: an update by hand, sent once (from the recorded version, via=hand,
// src=none). With an update note taken this start (the menu's or the launcher's --update, counted by that note) only
// the record. Two copies of different versions started in turn count the newer one once.
TEST(counts_hand_update_sent_once) {
  Server site(Server::kAnswer);
  Start s("counts-hand", site.url());
  s.set_last("1.1.0");
  EXPECT(rekit::sdl::count_start(s.w.src, s.user.string(), "", false) == StartCount::kHand);
  auto asked = site.asked();
  EXPECT(asked.size() == 1 && asked[0] == "GET /launcher/hit?kind=update&game=demo&from=1.1.0&to=1.2.0&launcher=game&via=hand&src=none HTTP/1.1");
  EXPECT(s.last() == "1.2.0" && rekit::sdl::count_start(s.w.src, s.user.string(), "", false) == StartCount::kNone && site.asked().size() == 1);
  s.set_last("1.1.0");
  EXPECT(rekit::sdl::count_start(s.w.src, s.user.string(), "", true) == StartCount::kNone && s.last() == "1.2.0" && site.asked().size() == 1);
  // Two copies sharing the user folder (a Setup copy and an older zip), started in turn: the newer one's arrival is
  // counted once; the older one's starts record nothing (the highest version kept), so 1.2.0 never counts again.
  Start t("counts-alternate", site.url());
  rekit::sdl::UpdateSource older = t.w.src;
  older.recipe.tag = "v1.1.0";
  t.set_last("1.1.0");
  int hands = 0;
  for (int i = 0; i < 3; ++i) {
    hands += rekit::sdl::count_start(t.w.src, t.user.string(), "", false) == StartCount::kHand;
    EXPECT(rekit::sdl::count_start(older, t.user.string(), "", false) == StartCount::kNone && t.last() == "1.2.0");
  }
  EXPECT(hands == 1 && site.asked().size() == 2);
}

// The catalog's address, when the start's check read one, before the game's own.
TEST(counts_catalog_address_first) {
  Server catalog(Server::kAnswer), game(Server::kAnswer);
  Start s("counts-catalog", game.url());
  rekit::note_first_setup(s.user.string());
  EXPECT(rekit::sdl::count_start(s.w.src, s.user.string(), catalog.url(), false) == StartCount::kInstall);
  EXPECT(catalog.asked().size() == 1 && game.asked().empty());
}

// Nothing sent with the player's switch off (installs, hand updates, and an update note's count), with no address,
// or in a test run; the record is kept each time, so turning the switch on later sends nothing old.
TEST(counts_none_when_off_without_an_address_or_in_a_test_run) {
  Server site(Server::kAnswer);
  {
    Start s("counts-off", site.url());
    bool on = false;
    s.w.src.counts_on = [&on] { return on; };
    rekit::note_first_setup(s.user.string());
    EXPECT(rekit::sdl::count_start(s.w.src, s.user.string(), site.url(), false) == StartCount::kInstall && s.last() == "1.2.0");
    s.set_last("1.1.0");
    EXPECT(rekit::sdl::count_start(s.w.src, s.user.string(), "", false) == StartCount::kHand);
    EXPECT(site.asked().empty());
    // An update note's count obeys the same switch (it went to the catalog's https address, here written down only).
    const fs::path args = s.w.root / "curl-args.txt";
    s.env.set("REKIT_CURL_ARGS_TO", args.string().c_str());
    rekit::write_update_note(s.user.string(), {"1.1.0", "1.2.0", "https://counts.example/count", true});
    EXPECT(rekit::sdl::report_finished_update(s.w.src, s.user.string()).empty() && !fs::exists(args));
    on = true;
    rekit::write_update_note(s.user.string(), {"1.1.0", "1.2.0", "https://counts.example/count", true});
    rekit::sdl::report_finished_update(s.w.src, s.user.string());
    EXPECT(update_world::read(args).find("https://counts.example/count?kind=update&game=demo&from=1.1.0&to=1.2.0&launcher=game&via=game&src=github\n") !=
           std::string::npos);
  }
  {
    Start s("counts-no-address", "");
    rekit::note_first_setup(s.user.string());
    EXPECT(rekit::sdl::count_start(s.w.src, s.user.string(), "", false) == StartCount::kInstall && s.last() == "1.2.0");
  }
  {
    Start s("counts-test-run", site.url());
    s.env.set("RE_KIT_TEST", "1");
    rekit::note_first_setup(s.user.string());
    EXPECT(rekit::sdl::count_start(s.w.src, s.user.string(), "", false) == StartCount::kInstall && s.last() == "1.2.0");
  }
  EXPECT(site.asked().empty());
}

// A server that takes the request and never answers: the count gives up at its cap (3 s); a port nothing listens on
// fails at once. The start check runs it on its own thread: made at once, and the game's quit (its destructor) stops a
// count in flight without waiting for it.
TEST(counts_dead_or_silent_server_never_holds_the_game) {
  {
    Server silent(Server::kHold);
    Start s("counts-silent", silent.url());
    rekit::note_first_setup(s.user.string());
    const auto t = std::chrono::steady_clock::now();
    EXPECT(rekit::sdl::count_start(s.w.src, s.user.string(), "", false) == StartCount::kInstall);
    const double took = seconds_since(t);
    std::printf("  a silent server: %.2f s\n", took);
    EXPECT(took < 5.0 && silent.asked().size() == 1);
  }
  {
    Server dead(Server::kDead);
    Start s("counts-dead", dead.url());
    rekit::note_first_setup(s.user.string());
    const auto t = std::chrono::steady_clock::now();
    EXPECT(rekit::sdl::count_start(s.w.src, s.user.string(), "", false) == StartCount::kInstall);
    const double took = seconds_since(t);
    std::printf("  a dead port: %.2f s\n", took);
#if defined(_WIN32)
    EXPECT(took < 3.0);  // Windows retries a refused connect for about 2 s before curl hears of it
#else
    EXPECT(took < 2.0);
#endif
  }
  {
    Server silent(Server::kHold);
    Start s("counts-quit", silent.url());
    s.env.set("RE_LAUNCHER", "1");  // no check of its own: the count goes to the game's address
    rekit::note_first_setup(s.user.string());
    auto t = std::chrono::steady_clock::now();
    auto check = std::make_unique<rekit::sdl::StartUpdateCheck>(s.w.src, s.user.string());
    const double made = seconds_since(t);
    EXPECT(wait_for([&] { return silent.asked().size() == 1; }, 5.0));
    t = std::chrono::steady_clock::now();
    check.reset();  // the game quits while the count waits on the server
    const double stopped = seconds_since(t);
    std::printf("  the start check: made in %.3f s, stopped in %.2f s\n", made, stopped);
    EXPECT(made < 0.5 && stopped < 1.5);
  }
}
