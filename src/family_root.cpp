#include "rekit/family_root.h"

#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <vector>

#include "narrow.h"
#include "rekit/family_folder.h"
#include "rekit/portable.h"
#include "rekit/test_build.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
#else
#include <pwd.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace rekit {
namespace {

std::string env(const char* name) {
  const char* v = std::getenv(name);
  return v ? v : "";
}

std::string trim(const std::string& s) {
  const size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
  return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

bool writable_dir(const fs::path& dir) {
  std::error_code ec;
  if (!fs::is_directory(dir, ec)) return false;
  const fs::path probe = dir / ".rekit-write-probe";
  {
    std::ofstream f(probe, std::ios::binary);
    if (!f) return false;
  }
  fs::remove(probe, ec);
  return true;
}

// Paths compared as the file system sees them when both exist, else as normalized text.
bool same_folder(const fs::path& a, const fs::path& b) {
  std::error_code ec;
  if (a.empty() || b.empty()) return false;
  if (fs::exists(a, ec) && fs::exists(b, ec)) return fs::equivalent(a, b, ec);
  return a.lexically_normal() == b.lexically_normal();
}

}  // namespace

bool can_write_or_make(const std::string& dir) {
  std::error_code ec;
  if (dir.empty()) return false;
  fs::path p = fs::path(dir);
  while (!p.empty() && !fs::exists(p, ec)) {
    if (p == p.parent_path()) return false;
    p = p.parent_path();
  }
  return !p.empty() && writable_dir(p);
}

std::string user_data_base() {
#if defined(_WIN32)
  std::string base = env("APPDATA");
  if (base.empty()) {
    PWSTR w = nullptr;
    // Named even when it is not there yet (the default verifies it): the fallback makes it. A name outside the
    // program's code page can't be the kit's narrow text (narrow.h): "", and the caller's next place decides.
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, KF_FLAG_DONT_VERIFY, nullptr, &w)) && w &&
        !narrow(fs::path(w), &base))
      base.clear();
    CoTaskMemFree(w);
  }
  return base;
#else
  std::string home = env("HOME");
  if (home.empty())
    if (const passwd* pw = getpwuid(getuid()); pw && pw->pw_dir && *pw->pw_dir) home = pw->pw_dir;
#if defined(__APPLE__)
  return home.empty() ? std::string() : home + "/Library/Application Support";
#else
  const std::string xdg = env("XDG_DATA_HOME");
  if (!xdg.empty()) return xdg;
  return home.empty() ? std::string() : home + "/.local/share";
#endif
#endif
}

std::string family_settings_root() {
  if (portable().on) return portable().data;  // a portable copy keeps the family's settings and record in its folder
  const std::string base = user_data_base();
  return base.empty() ? std::string() : (fs::path(base) / kFamilyOrg).string();
}

std::string fallback_data_folder(const std::string& game, const std::string& program_dir, std::string* why) {
  if (portable().on) return portable().data;
  std::vector<std::string> tried;
  auto made = [&](const fs::path& dir) {
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (writable_dir(dir)) return true;
    tried.push_back(dir.string());
    return false;
  };
  const std::string base = user_data_base();
  if (!base.empty() && made(fs::path(base) / kFamilyOrg / game)) {
    if (why) *why = "the system named no folder for the game's settings and saves; using " +
                    (fs::path(base) / kFamilyOrg / game).string();
    return (fs::path(base) / kFamilyOrg / game).string();
  }
  if (!program_dir.empty() && made(fs::path(program_dir) / "user-data")) {
    if (why) *why = "the system named no folder for the game's settings and saves" +
                    std::string(base.empty() ? "" : ", and " + tried.front() + " cannot be made or written") +
                    "; using " + (fs::path(program_dir) / "user-data").string() + " beside the program";
    return (fs::path(program_dir) / "user-data").string();
  }
  if (why) {
    std::string list;
    for (const std::string& t : tried) list += (list.empty() ? "" : ", and ") + t;
    *why = list.empty() ? "the system names no folder for the game's settings and saves, and no other could be named"
                        : "the system names no folder for the game's settings and saves, and " + list +
                              " cannot be made or written";
  }
  return std::string();
}

std::string family_root_record_path() {
  const std::string s = family_settings_root();
  return s.empty() ? std::string() : (fs::path(s) / kFamilyRootRecord).string();
}

bool parse_family_root(const std::string& text, FamilyRoot* out) {
  *out = FamilyRoot{};
  std::istringstream in(text);
  for (std::string line; std::getline(in, line);) {
    const size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    const std::string k = trim(line.substr(0, eq)), v = trim(line.substr(eq + 1));
    if (k == "root") out->root = v;
    else if (k == "scope") out->scope = v;
    else if (k == "by") out->by = v;
    else if (k == "at") out->at = v;
  }
  return !out->root.empty();
}

std::string family_root_text(const FamilyRoot& r) {
  std::string t = "root=" + r.root + "\n";
  if (!r.scope.empty()) t += "scope=" + r.scope + "\n";
  if (!r.by.empty()) t += "by=" + r.by + "\n";
  if (!r.at.empty()) t += "at=" + r.at + "\n";
  return t;
}

bool read_family_root(FamilyRoot* out) {
  *out = FamilyRoot{};
  const std::string path = family_root_record_path();
  if (path.empty()) return false;
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  return parse_family_root(std::string(std::istreambuf_iterator<char>(f), {}), out);
}

bool write_family_root(const FamilyRoot& r, std::string* error) {
  if (r.root.empty()) return *error = "no root to record", false;
  const std::string path = family_root_record_path();
  if (path.empty()) return *error = "this computer names no home folder", false;
  FamilyRoot w = r;
  if (w.at.empty()) {
    const std::time_t now = std::time(nullptr);
    char day[16] = {};
    std::strftime(day, sizeof day, "%Y-%m-%d", std::localtime(&now));
    w.at = day;
  }
  std::error_code ec;
  fs::create_directories(fs::path(path).parent_path(), ec);
  const fs::path tmp = path + ".part";
  {
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    f << family_root_text(w);
    if (!f) return *error = "could not write " + tmp.string(), false;
  }
  fs::rename(tmp, path, ec);
  if (ec) {
    fs::remove(tmp, ec);
    return *error = "could not write " + path, false;
  }
  return true;
}

namespace test_build {
const char* (*applications_stand_in)() = nullptr;
bool (*portable_anywhere)() = nullptr;
}  // namespace test_build

const char* applications_folder() {
  if (test_build::applications_stand_in) return test_build::applications_stand_in();
  const char* check = std::getenv("RE_KIT_TEST");
  return check && *check ? kNoApplications : "/Applications";
}

std::string default_family_root(bool all_users) {
#if defined(_WIN32)
  if (all_users) {
    const std::string pf = env("ProgramFiles");
    return pf.empty() ? std::string() : (fs::path(pf) / kFamilyOrg).string();
  }
  const std::string local = env("LOCALAPPDATA");
  return local.empty() ? std::string() : (fs::path(local) / "Programs" / kFamilyOrg).string();
#elif defined(__APPLE__)
  (void)all_users;
  const fs::path shared = fs::path(applications_folder()) / kFamilyOrg;  // a test build's stand-in (test_build.h)
  if (can_write_or_make(shared.string())) return shared.string();
  const std::string home = env("HOME");
  return home.empty() ? shared.string() : (fs::path(home) / "Applications" / kFamilyOrg).string();
#else
  (void)all_users;
  const std::string home = env("HOME");
  return home.empty() ? std::string() : (fs::path(home) / kFamilyOrg).string();
#endif
}

std::string family_root(bool all_users, std::string* why) {
  why->clear();
  FamilyRoot r;
  if (read_family_root(&r)) {
    if (all_users && r.scope == "user") {
      *why = "the recorded family folder " + r.root + " is one user's, and this install is for every user";
    } else if (!can_write_or_make(r.root)) {
      *why = "the recorded family folder " + r.root + " can't be made or written by this user";
    } else {
      return r.root;
    }
  }
  const std::string d = default_family_root(all_users);
  if (!why->empty()) *why += ": the default " + d + " is used";
  return d;
}

bool may_record_run(const std::string& game_folder, bool all_users) {
  const fs::path parent = fs::path(game_folder).parent_path();
  if (parent.empty()) return false;
  if (parent.filename() == kFamilyOrg) return true;
  FamilyRoot r;
  if (read_family_root(&r) && same_folder(parent, r.root)) return true;
  return same_folder(parent, default_family_root(all_users));
}

}  // namespace rekit
