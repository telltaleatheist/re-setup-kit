#include "rekit/old_mac_apps.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "narrow.h"
#include "rekit/files.h"
#include "rekit/manifest.h"
#include "rekit/test_build.h"

#if defined(__APPLE__)
#include <fcntl.h>
#include <libproc.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace fs = std::filesystem;

namespace rekit {
namespace {

std::string read_text(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return f ? std::string(std::istreambuf_iterator<char>(f), {}) : std::string();
}

// The <string> after <key>name</key>, "" when there is none.
std::string plist_string(const std::string& text, const std::string& name) {
  const std::string key = "<key>" + name + "</key>";
  const size_t k = text.find(key);
  if (k == std::string::npos) return "";
  size_t at = k + key.size();
  while (at < text.size() && std::isspace(static_cast<unsigned char>(text[at]))) ++at;
  static const std::string open = "<string>", close = "</string>";
  if (text.compare(at, open.size(), open) != 0) return "";
  const size_t end = text.find(close, at + open.size());
  return end == std::string::npos ? std::string() : text.substr(at + open.size(), end - at - open.size());
}

bool same_or_inside(const fs::path& a, const fs::path& b) {  // a is b, or inside it
  std::error_code ec;
  const fs::path ca = fs::weakly_canonical(a, ec), cb = fs::weakly_canonical(b, ec);
  auto ai = ca.begin(), bi = cb.begin();
  for (; bi != cb.end(); ++ai, ++bi)
    if (ai == ca.end() || *ai != *bi) return false;
  return true;
}

#if defined(__APPLE__)
bool system_trash(const std::string& path, std::string* error) {
  auto cls = [](const char* n) { return reinterpret_cast<id>(objc_getClass(n)); };
  auto sel = [](const char* n) { return sel_registerName(n); };
  auto msg = reinterpret_cast<id (*)(id, SEL)>(objc_msgSend);
  auto msg_s = reinterpret_cast<id (*)(id, SEL, const char*)>(objc_msgSend);
  auto msg_o = reinterpret_cast<id (*)(id, SEL, id)>(objc_msgSend);
  auto trash = reinterpret_cast<BOOL (*)(id, SEL, id, id*, id*)>(objc_msgSend);
  auto utf8 = reinterpret_cast<const char* (*)(id, SEL)>(objc_msgSend);
  id pool = msg(msg(cls("NSAutoreleasePool"), sel("alloc")), sel("init"));
  id url = msg_o(cls("NSURL"), sel("fileURLWithPath:"), msg_s(cls("NSString"), sel("stringWithUTF8String:"), path.c_str()));
  id err = nullptr;
  const bool ok = trash(msg(cls("NSFileManager"), sel("defaultManager")), sel("trashItemAtURL:resultingItemURL:error:"), url, nullptr, &err);
  if (!ok) {
    const char* w = err ? utf8(msg(err, sel("localizedDescription")), sel("UTF8String")) : nullptr;
    *error = w ? w : "the system would not move it to the Trash";
  }
  msg(pool, sel("drain"));
  return ok;
}

bool system_running(const std::string& app) {
  const int n = proc_listallpids(nullptr, 0);
  if (n <= 0) return true;  // can't tell: as if it were
  std::vector<pid_t> pids(static_cast<size_t>(n) + 32);
  const int got = proc_listallpids(pids.data(), static_cast<int>(pids.size() * sizeof(pid_t)));
  if (got <= 0) return true;
  char path[PROC_PIDPATHINFO_MAXSIZE];
  for (int i = 0; i < got && i < static_cast<int>(pids.size()); ++i)
    if (proc_pidpath(pids[i], path, sizeof path) > 0 && same_or_inside(path, app)) return true;
  return false;
}

bool system_signature(const std::string& app, std::string* why) {
  const char* argv[] = {"/usr/bin/codesign", "--verify", "--deep", "--strict", app.c_str(), nullptr};
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
  posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
  pid_t pid = 0;
  const int e = posix_spawn(&pid, argv[0], &fa, nullptr, const_cast<char* const*>(argv), environ);
  posix_spawn_file_actions_destroy(&fa);
  if (e != 0) return *why = "codesign could not be run", false;
  int status = 0;
  while (waitpid(pid, &status, 0) < 0)
    if (errno != EINTR) return *why = "codesign could not be run", false;
  if (WIFEXITED(status) && WEXITSTATUS(status) == 0) return true;
  return *why = "its signature does not verify (unsigned, or a file in it changed)", false;
}
#else
bool system_trash(const std::string&, std::string* error) { return *error = "no Trash here", false; }
bool system_running(const std::string&) { return true; }
bool system_signature(const std::string&, std::string* why) { return *why = "no signature check here", false; }
#endif

}  // namespace

bool read_info_plist(const std::string& text, std::string* bundle_id, std::string* version) {
  *bundle_id = plist_string(text, "CFBundleIdentifier");
  *version = plist_string(text, "CFBundleShortVersionString");
  return !bundle_id->empty() && !version->empty();
}

int compare_versions(const std::string& a, const std::string& b, bool* ok) {
  auto parts = [](std::string s, std::vector<long>* out) {
    if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) s.erase(0, 1);
    if (s.empty()) return false;
    for (size_t at = 0; at <= s.size();) {
      const size_t dot = std::min(s.find('.', at), s.size());
      const std::string p = s.substr(at, dot - at);
      if (p.empty() || p.size() > 9 || p.find_first_not_of("0123456789") != std::string::npos) return false;
      out->push_back(std::atol(p.c_str()));
      at = dot + 1;
    }
    return true;
  };
  std::vector<long> x, y;
  *ok = parts(a, &x) && parts(b, &y);
  if (!*ok) return 0;
  for (size_t i = 0; i < std::max(x.size(), y.size()); ++i) {
    const long p = i < x.size() ? x[i] : 0, q = i < y.size() ? y[i] : 0;
    if (p != q) return p < q ? -1 : 1;
  }
  return 0;
}

std::vector<std::string> old_mac_app_folders() {
  std::vector<std::string> out = {applications_folder()};
  if (const char* home = std::getenv("HOME"); home && *home) out.push_back((fs::path(home) / "Applications").string());
  return out;
}

std::vector<OldMacApp> trash_old_mac_apps(const OldMacAppsGame& game) {
  std::vector<OldMacApp> out;
  if (game.bundle_id.empty() || game.version.empty()) return out;
  const auto trash = game.trash ? game.trash : system_trash;
  const auto running = game.running ? game.running : system_running;
  const auto signature = game.signature ? game.signature : system_signature;
  std::vector<fs::path> seen;
  for (const std::string& folder : game.folders) {
    std::error_code ec;
    if (folder.empty() || fs::is_symlink(folder, ec) || !fs::is_directory(folder, ec)) continue;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
      std::string app;
      if (!narrow(it->path(), &app) || it->path().extension() != ".app") continue;
      if (it->is_symlink(ec) || !it->is_directory(ec)) continue;  // a link to an app is the player's, never followed
      bool again = false;
      for (const fs::path& s : seen) again = again || fs::equivalent(s, it->path(), ec);
      if (again) continue;
      seen.push_back(it->path());
      std::string id, version;
      if (!read_info_plist(read_text(it->path() / "Contents" / "Info.plist"), &id, &version) || id != game.bundle_id) continue;
      OldMacApp r{app, version};
      bool ok = false;
      const int newer = compare_versions(version, game.version, &ok);
      if (!game.own_app.empty() && (same_or_inside(it->path(), game.own_app) || same_or_inside(game.own_app, it->path())))
        r.why = "this program's own app";
      else if (!ok)
        r.why = "its version (" + version + ") can't be compared with " + game.version;
      else if (newer > 0)
        r.why = "newer (" + version + ") than this program (" + game.version + ")";
      else if (const FilesCheck c = check_files((it->path() / "Contents" / "Resources").string(), {}, nullptr); !c.ok())
        r.why = !c.has_manifest ? "no record of its files inside it"
                : !c.error.empty() ? c.error
                : !c.changed.empty() ? "a file in it was changed: " + c.changed.front()
                                     : "a file it shipped with is gone: " + c.missing.front();
      else if (std::string why; !signature(app, &why))
        r.why = why;
      else if (running(app))
        r.why = "it is running";
      else if (std::string error; trash(app, &error))
        r.trashed = true;
      else
        r.why = "the Trash would not take it: " + error;
      out.push_back(r);
    }
  }
  return out;
}

std::string old_mac_app_log(const OldMacApp& r) {
  return r.trashed ? "trashed: " + r.app + " (" + r.version + ")" : "kept: " + r.app + " (" + r.why + ")";
}

std::string old_mac_apps_note(const std::vector<OldMacApp>& results, const std::string& title) {
  std::vector<std::string> gone;
  for (const OldMacApp& r : results)
    if (r.trashed) gone.push_back(r.app);
  if (gone.empty()) return "";
  std::string s = gone.size() == 1 ? "An earlier copy of " + title + " was moved to the Trash: " + gone[0] + "."
                                   : "Earlier copies of " + title + " were moved to the Trash:";
  if (gone.size() > 1)
    for (const std::string& g : gone) s += "\n  " + g;
  return s;
}

}  // namespace rekit
