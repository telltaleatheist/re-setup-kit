#include "rekit/needs.h"

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>

#include "rekit/family_root.h"
#include "rekit/files.h"
#include "rekit/game_folder.h"
#include "rekit/manifest.h"
#include "rekit/shared_original.h"
#include "narrow.h"

#if defined(_WIN32)
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace rekit {
namespace {

std::string read_text(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

long this_pid() {
#if defined(_WIN32)
  return static_cast<long>(GetCurrentProcessId());
#else
  return static_cast<long>(getpid());
#endif
}

bool pid_alive(long pid) {
  if (pid <= 0) return false;
#if defined(_WIN32)
  HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
  if (!h) return false;
  DWORD code = 0;
  const bool alive = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE;
  CloseHandle(h);
  return alive;
#else
  return kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM;
#endif
}

// Something there but the kit's own fill names (rekit/files.h): a stage or a put in place's mark alone is no copy.
bool holds_files(const fs::path& p) {
  std::error_code ec;
  if (!fs::exists(fs::symlink_status(p, ec))) return false;
  if (!fs::is_directory(fs::symlink_status(p, ec))) return true;
  for (fs::directory_iterator it(p, ec), end; !ec && it != end; it.increment(ec)) {
    std::string n;
    if (!narrow(it->path().filename(), &n)) return true;  // not one of the fill's names: something else is there
    if (n != kFillStage && n != kFillOld && n != kFillMark && n != kFillLock) return true;
  }
  return false;
}

}  // namespace

std::string need_root(bool all_users, std::string* why) {
  FamilyRoot rec;
  std::string root;
  if (read_family_root(&rec) && !rec.root.empty() && (all_users || rec.scope != "all")) root = rec.root;
  if (root.empty()) root = default_family_root(all_users);
  if (root.empty()) return *why = "no family folder can be named here", std::string();
  if (!can_write_or_make(root)) return *why = root + " can't be written", std::string();
  return root;
}

std::vector<std::string> need_places(const std::string& folder_name, const std::string& user_folder_name, bool all_users) {
  std::string why;
  const std::string root = need_root(all_users, &why), settings = family_settings_root();
  return {root.empty() || folder_name.empty() ? std::string() : (fs::path(root) / folder_name / "install").string(),
          settings.empty() || user_folder_name.empty() ? std::string() : (fs::path(settings) / user_folder_name / "install").string()};
}

bool add_need_user(const std::string& install, const std::string& key, std::string* error) {
  std::vector<std::string> users = need_users(install);
  if (std::find(users.begin(), users.end(), key) != users.end()) return true;
  users.push_back(key);
  std::string text = "# The games that rely on these files besides their own (rekit/needs.h): an uninstall names them.\n";
  for (const std::string& u : users) text += u + "\n";
  const fs::path out = fs::path(install) / kUsersRecord, part = fs::path(install) / (std::string(kUsersRecord) + ".part");
  std::error_code ec;
  {
    std::ofstream f(part, std::ios::binary | std::ios::trunc);
    f << text;
    f.close();
    if (!f) return fs::remove(part, ec), *error = "the users record could not be written", false;
  }
  fs::rename(part, out, ec);
  if (ec) return fs::remove(part, ec), *error = "the users record could not be written", false;
  return true;
}

std::vector<std::string> need_users(const std::string& install) {
  std::vector<std::string> out;
  std::istringstream in(read_text(fs::path(install) / kUsersRecord));
  for (std::string line; std::getline(in, line);) {
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    if (!line.empty() && line[0] != '#' && std::find(out.begin(), out.end(), line) == out.end()) out.push_back(line);
  }
  return out;
}

NeedInstall install_need(const std::string& folder_name, const std::string& folder_key, const std::string& user_folder_name,
                         bool all_users, const std::string& user_key, const std::string& source_sha256,
                         const std::string& source_name, const std::function<bool(const std::string& out, std::string* why)>& fill) {
  NeedInstall r;
  std::error_code ec;
  // The place: that game's own folder in the family root, else its user folder.
  std::string why, place;
  bool made = false;  // the game folder made here: removed again when nothing comes of it
  const std::string root = need_root(all_users, &why);
  if (!root.empty() && !folder_name.empty()) {
    const std::string l = (fs::path(root) / folder_name).string();
    std::string claim;
    made = !fs::exists(l, ec);
    if (claim_game_folder(l, folder_key, &claim)) place = l;
    else why = claim, made = false;
  }
  if (place.empty()) {
    const std::string settings = family_settings_root();
    if (settings.empty() || user_folder_name.empty()) return r.why = "nowhere to put them (" + why + ")", r;
    place = (fs::path(settings) / user_folder_name).string();
    fs::create_directories(place, ec);
    if (ec) return r.why = place + " could not be made", r;
  }
  const fs::path to = fs::path(place) / "install", part = fs::path(place) / "install.part";
  // Filled already: busy before any claim. A put in place stopped part way (its mark) is finished under the claim.
  if (holds_files(to) && !filling(to.string())) return r.busy = true, r.why = to.string() + " holds files already", r;
  // The claim: one mkdir. A killed try's (its mark, its process gone) is cleared first.
  if (fs::exists(fs::symlink_status(part, ec))) {
    const std::string mark = read_text(part / kNeedPartMark);
    const size_t at = mark.find("pid="), when = mark.find("\nat=");
    const long pid = at == std::string::npos ? 0 : std::atol(mark.c_str() + at + 4);
    const long long made = when == std::string::npos ? 0 : std::atoll(mark.c_str() + when + 4);
    if (mark.empty() || fs::is_symlink(fs::symlink_status(part, ec))) return r.busy = true, r.why = part.string() + " is another setup's", r;
    // A killed try's: its process gone, or its mark a day old (the pid since reused by something else).
    const bool old = made > 0 && static_cast<long long>(std::time(nullptr)) - made > 24 * 60 * 60;
    if (pid_alive(pid) && !old) return r.busy = true, r.why = part.string() + " is being filled by another setup", r;
    fs::remove_all(part, ec);
  }
  if (!fs::create_directory(part, ec) || ec) return r.busy = true, r.why = part.string() + " could not be claimed", r;
  {
    std::ofstream m(part / kNeedPartMark, std::ios::binary);
    m << "# The setup kit installing another game's files here (rekit/needs.h).\npid=" << this_pid() << "\nat=" << std::time(nullptr) << "\n";
    m.close();
    if (!m) return fs::remove_all(part, ec), r.why = part.string() + " could not be marked", r;
  }
  // install\ there already (an all-users Setup's): only under the claim is a stopped fill of it finished, or a stage
  // it left cleared; before it, a second setup would clear the stage of one still filling.
  if (fs::is_directory(fs::symlink_status(to, ec))) stage_folder(to.string());
  if (holds_files(to)) return fs::remove_all(part, ec), r.busy = true, r.why = to.string() + " holds files already", r;
  const fs::path inner = part / "install";
  std::string fill_why;
  bool filled = false;
  try {
    filled = fill(inner.string(), &fill_why);
  } catch (const std::exception& e) {
    fill_why = e.what();
  }
  // Only a folder made here, holding nothing but the marks claim_game_folder wrote, is removed: never one with anything else in it.
  const auto unmake = [&] {
    if (!made) return;
    for (fs::directory_iterator it(place, ec), end; !ec && it != end; it.increment(ec))
      if (it->path().filename() != kGameFolderMark && it->path().filename() != kGamesFolderMark) return;
    if (ec) return;
    fs::remove(fs::path(place) / kGameFolderMark, ec);
    fs::remove(fs::path(place) / kGamesFolderMark, ec);  // claim_game_folder's, both
    fs::remove(place, ec);
  };
  if (!filled || !fs::is_directory(inner, ec)) {
    fs::remove_all(part, ec);
    unmake();
    r.cancelled = fill_why == "cancelled";
    return r.why = fill_why.empty() ? std::string("the files could not be installed") : fill_why, r;
  }
  if (holds_files(to)) {  // another writer finished first
    fs::remove_all(part, ec);
    return r.busy = true, r.why = to.string() + " was filled by another setup meanwhile", r;
  }
  if (fs::is_directory(fs::symlink_status(to, ec))) {
    // There and empty (an all-users Setup's install\, with rights for every account its parent lacks): filled in
    // place (rekit/files.h), never removed and replaced, so the folder and its rights stay (2026-11-29).
    const std::string stage = stage_folder(to.string());
    fs::rename(inner, stage, ec);
    if (!ec && !put_in_folder(stage, to.string(), kFilesManifest, ec) && !ec) ec = std::make_error_code(std::errc::io_error);
    if (ec) {
      std::error_code e;
      fs::remove_all(stage, e);
    }
  } else {  // not there: the copy renamed in
    fs::rename(inner, to, ec);
  }
  if (ec) {
    fs::remove_all(part, ec);
    return r.busy = true, r.why = to.string() + " could not be put in place", r;
  }
  fs::remove_all(part, ec);
  std::string error;
  write_manifest(to.string(), {}, nullptr, &error);
  if (!source_sha256.empty()) write_source_record(to.string(), source_sha256, source_name, "", &error);
  if (!user_key.empty()) add_need_user(to.string(), user_key, &error);
  r.ok = true, r.install = to.string();
  return r;
}

}  // namespace rekit
