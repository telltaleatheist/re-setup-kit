// The kit's tests. REKIT_TEST=a,b runs only the tests whose names contain any of them; MW3_TEST likewise and MW3_SKIP
// leaves such tests out (mw3-re's tools/test_ledger.py sets those two: it runs only what has not passed on this code).
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <filesystem>
#include <string>
#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

#include "check.h"
#include "rekit/family_folder.h"
#include "rekit/family_root.h"

namespace check {
std::vector<Test>& registry() {
  static std::vector<Test> tests;
  return tests;
}
int failures = 0;
}  // namespace check

const char* rekit_test_tmp() {
  static const std::string* dir = new std::string([] {
    namespace fs = std::filesystem;
#if defined(_WIN32)
    const long me = static_cast<long>(_getpid());
#else
    const long me = static_cast<long>(getpid());
#endif
    const fs::path d = fs::path(REKIT_TEST_TMP_ROOT) / "test-tmp" / std::to_string(me);
    std::error_code ec;
    fs::remove_all(d, ec);
    fs::create_directories(d, ec);
    return d.generic_string();
  }());
  static const bool cleanup = (std::atexit([] {
    std::error_code ec;
    std::filesystem::remove_all(*dir, ec);
  }), true);
  (void)cleanup;
  return dir->c_str();
}

namespace {
namespace fs = std::filesystem;

void put_env(const char* name, const std::string& value) {
#if defined(_WIN32)
  _putenv_s(name, value.c_str());
#else
  setenv(name, value.c_str(), 1);
#endif
}

// A real family folder or record as it was before the tests: whether it was there, and when it last changed.
struct RealPlace {
  fs::path path;
  bool existed = false;
  fs::file_time_type changed{};
};
RealPlace look(const fs::path& p) {
  std::error_code ec;
  RealPlace r{p};
  r.existed = !p.empty() && fs::exists(p, ec);
  if (r.existed) r.changed = fs::last_write_time(p, ec);
  return r;
}
// "" when it is as it was; else what happened to it.
std::string touched(const RealPlace& was) {
  if (was.path.empty()) return "";
  const RealPlace now = look(was.path);
  if (now.existed != was.existed) return was.path.string() + (now.existed ? " was made" : " was removed");
  if (now.existed && now.changed != was.changed) return was.path.string() + " was changed";
  return "";
}

// Every test in a home of its own (2026-11-28: a test made the real %LOCALAPPDATA%\Programs\BattleTech on Windows,
// where HOME moves nothing). Each variable the kit reads for a user's or the machine's folders points inside the
// tests' folder; a test that sets one restores it. The real family folders and record are noted first, and a test that
// made or changed one fails, naming it.
std::vector<RealPlace> own_home() {
  std::vector<RealPlace> real;
#if defined(__APPLE__)
  // The Mac default probes the folder it picks (a file made and removed): the real places by name, only looked at.
  const char* real_home = std::getenv("HOME");
  std::vector<std::string> places = {std::string("/Applications/") + rekit::kFamilyOrg};
  if (real_home && *real_home) places.push_back((fs::path(real_home) / "Applications" / rekit::kFamilyOrg).string());
#else
  std::vector<std::string> places = {rekit::default_family_root(false), rekit::default_family_root(true)};
#endif
  places.push_back(rekit::family_root_record_path());
  places.push_back(rekit::family_settings_root());
  for (const std::string& p : places) real.push_back(look(p));
  if (const char* w = std::getenv("REKIT_GUARD_WATCH"); w && *w) real.push_back(look(w));  // checks of the guard itself
  const fs::path home = fs::path(rekit_test_tmp()) / "home";
  struct Var { const char* name; const char* under; };
  for (const Var& v : {Var{"HOME", ""}, Var{"USERPROFILE", ""}, Var{"XDG_DATA_HOME", "share"}, Var{"APPDATA", "Roaming"},
                       Var{"LOCALAPPDATA", "Local"}, Var{"ProgramFiles", "Program Files"}, Var{"ProgramW6432", "Program Files"},
                       Var{"ProgramFiles(x86)", "Program Files (x86)"}, Var{"ProgramData", "ProgramData"},
                       Var{"REKIT_APPLICATIONS", "Applications-shared"}}) {
    const fs::path at = *v.under ? home / v.under : home;
    std::error_code ec;
    fs::create_directories(at, ec);
    put_env(v.name, at.string());
  }
  return real;
}
}  // namespace

int main() {
  // A stand-in Windows Setup for the update helper's failure path (test_update_sdl.cpp): this program, copied, ends with
  // the code asked for and does nothing else.
  if (const char* code = std::getenv("REKIT_STAND_IN_SETUP_EXIT"); code && *code) return std::atoi(code);
  // A program that runs a while and nothing else (test_old_mac_apps.cpp: one running from inside an app), at most 60 s.
  if (const char* secs = std::getenv("REKIT_TEST_SLEEP_SECONDS"); secs && *secs) {
    for (int i = 0; i < std::min(std::atoi(secs), 60) * 10; ++i) usleep(100 * 1000);
    return 0;
  }
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  const std::vector<RealPlace> real = own_home();
  // Silent: no test, and no program a test starts, plays through the speakers (a driver already asked for stays).
#if defined(_WIN32)
  if (!std::getenv("SDL_AUDIO_DRIVER")) _putenv_s("SDL_AUDIO_DRIVER", "dummy");
#else
  setenv("SDL_AUDIO_DRIVER", "dummy", 0);
#endif
  const char* only = std::getenv("REKIT_TEST");
  if (!only || !*only) only = std::getenv("MW3_TEST");
  const char* skip = std::getenv("MW3_SKIP");
  auto listed = [](const char* list_c, const char* name) {
    const std::string list = list_c;
    for (size_t at = 0; at <= list.size();) {
      const size_t end = std::min(list.find(',', at), list.size());
      const std::string part = list.substr(at, end - at);
      if (!part.empty() && std::strstr(name, part.c_str())) return true;
      at = end + 1;
    }
    return false;
  };
  auto wanted = [&](const char* name) {
    if (skip && *skip && listed(skip, name)) return false;
    return !only || !*only || listed(only, name);
  };
  int ran = 0;
  for (const check::Test& t : check::registry()) {
    if (!wanted(t.name)) continue;
    const int before = check::failures;
    t.fn();
    ++ran;
    for (const RealPlace& r : real)
      if (const std::string what = touched(r); !what.empty()) {
        std::printf("  FAILED %s touched a real folder: %s\n", t.name, what.c_str());
        ++check::failures;
      }
    std::printf("%s %s\n", check::failures == before ? "ok  " : "FAIL", t.name);
  }
  std::printf("%d tests, %d failed checks\n", ran, check::failures);
  return check::failures ? 1 : 0;
}
