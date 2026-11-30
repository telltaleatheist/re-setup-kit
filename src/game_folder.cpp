#include "rekit/game_folder.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "rekit/program_record.h"
#include "rekit/update.h"
#include "narrow.h"

namespace fs = std::filesystem;

namespace rekit {
namespace {

std::string read_text(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}
bool write_text(const fs::path& p, const std::string& text) {
  std::ofstream f(p, std::ios::binary | std::ios::trunc);
  f << text;
  return static_cast<bool>(f);
}
const char* const kMarkWords = "# A game's folder, made by a rebuild's launcher or the game's setup: its program and its game files.\n";

bool marked_for(const fs::path& dir, const std::string& key) {
  std::error_code ec;
  const fs::path mark = dir / kGameFolderMark;
  return fs::is_regular_file(mark, ec) && read_text(mark).find("game=" + key + "\n") != std::string::npos;
}

// The folder made (or found) a games folder: an empty or new folder gets the mark; one holding anything else without
// it is someone's own and is never written to.
bool own_root(const std::string& root, std::string* error) {
  std::error_code ec;
  if (root.empty()) return *error = "there is no folder", false;
  fs::create_directories(root, ec);
  if (fs::exists(fs::path(root) / kGamesFolderMark, ec)) return true;
  if (!fs::is_directory(root, ec)) return *error = "the folder " + root + " could not be made", false;
  if (!fs::is_empty(root, ec)) return *error = root + " holds files that are not the game's: move them and try again", false;
  if (!write_text(fs::path(root) / kGamesFolderMark, "# A rebuild's games. Each folder is one game it installed.\n"))
    return *error = "the folder " + root + " could not be written to", false;
  return true;
}

}  // namespace

std::string game_folder_in(const std::string& picked, const std::string& key, const std::string& folder_name) {
  std::error_code ec;
  const fs::path p(picked);
  if (!fs::exists(p, ec) || fs::is_empty(p, ec)) return picked;
  if (marked_for(p, key)) return picked;
  return (p / folder_name).string();
}

bool claim_game_folder(const std::string& dir, const std::string& key, std::string* error) {
  std::error_code ec;
  const fs::path mark = fs::path(dir) / kGameFolderMark;
  if (fs::is_regular_file(mark, ec)) return marked_for(dir, key) || (*error = dir + " is another game's folder: pick another", false);
  if (fs::exists(dir, ec) && !(fs::is_directory(dir, ec) && fs::is_empty(dir, ec)))
    return *error = dir + " holds files that are not this game's: pick an empty folder", false;
  if (!own_root(dir, error)) return false;  // new or empty: the games folder's mark first
  if (!write_text(mark, std::string(kMarkWords) + "game=" + key + "\n"))
    return *error = dir + " could not be written to", false;
  return true;
}

namespace {

// A folder no game's mark ever goes in: a drive's top, a home folder, and a home's Desktop, Documents or Downloads.
// Not every such folder is named here (a Desktop or Documents redirected into OneDrive, C:\Users\x\OneDrive\Desktop):
// the check of what a folder holds (mark_game_folder) refuses those by their contents.
bool never_marked(const fs::path& dir) {
  std::error_code ec;
  const fs::path d = fs::weakly_canonical(dir, ec).lexically_normal();
  if (d.empty() || d == d.root_path() || !d.has_relative_path()) return true;
  for (const char* name : {"HOME", "USERPROFILE"}) {
    const char* home = std::getenv(name);
    if (!home || !*home) continue;
    const fs::path h = fs::weakly_canonical(fs::path(home), ec).lexically_normal();
    for (const fs::path& no : {h, h / "Desktop", h / "Documents", h / "Downloads"})
      if (fs::equivalent(no, d, ec) || no == d) return true;
  }
  return false;
}

bool kit_file(const std::string& n) {
  return n == kGameFolderMark || n == kGamesFolderMark || n == "rebuild-game.txt" || n == ".DS_Store" ||
         (n.rfind("rekit-", 0) == 0 && n.size() > 4 && n.compare(n.size() - 4, 4, ".txt") == 0);
}

}  // namespace

std::string own_package_entry(const std::string& dir, const std::string& program, const std::string& appimage) {
  std::error_code ec;
  const fs::path d = fs::path(dir).lexically_normal();
  const auto directly_in = [&](const fs::path& p) {
    if (p.empty() || !p.has_parent_path() || dir.empty()) return false;
    const fs::path parent = p.parent_path();
    if (fs::exists(parent, ec) && fs::exists(d, ec)) return fs::equivalent(parent, d, ec);
    return parent.lexically_normal() == d;
  };
  if (!appimage.empty() && directly_in(fs::path(appimage))) return fs::path(appimage).filename().string();
  if (program.empty()) return "";
  for (fs::path up = fs::path(program); up.has_parent_path() && up != up.parent_path(); up = up.parent_path())
    if (up.extension() == ".app") return directly_in(up) ? up.filename().string() : "";  // the innermost app only
  return directly_in(fs::path(program)) ? fs::path(program).filename().string() : "";
}

std::string first_stranger(const std::string& dir, const std::string& own, const std::vector<std::string>& stay, bool* unreadable) {
  std::error_code ec;
  if (unreadable) *unreadable = false;
  for (auto it = fs::directory_iterator(fs::path(dir), ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
    std::string n;
    if (!narrow(it->path().filename(), &n)) return kUnnarrowed;  // no kit's or package's name: a stranger
    if (kit_file(n) || std::find(stay.begin(), stay.end(), n) != stay.end()) continue;
    // The package by identity, not by spelling: the program's path may spell it in another case (NTFS, APFS).
    std::error_code same;
    if (!own.empty() && (n == own || fs::equivalent(it->path(), fs::path(dir) / own, same))) continue;
    return n;
  }
  if (ec && unreadable) *unreadable = true;
  return "";
}

bool mark_game_folder(const std::string& dir, const std::string& key, const std::vector<std::string>& stay, std::string* error,
                      const std::string& program) {
  std::string ignored;
  std::string& why = error ? *error : ignored;
  std::error_code ec;
  const fs::path d(dir);
  if (dir.empty() || !fs::is_directory(d, ec)) return why = dir + " is not a folder", false;
  if (never_marked(d)) return why = dir + " is never made a game's folder", false;
  if (fs::is_regular_file(d / kGameFolderMark, ec))
    return marked_for(d, key) || (why = dir + " is another game's folder", false);
  bool no_manifest = false, unseen = false;
  const std::vector<std::string> other = foreign_files(dir, stay, 1, &no_manifest, &unseen);
  if (unseen) return why = "part of " + dir + " can't be read", false;
  if (no_manifest) {  // no record of the package's files: the running program's own package, what stays, the kit's own
    // self_path() is the AppImage file only when this runs from its mount ($APPDIR): an APPIMAGE inherited from a
    // launcher's AppImage is never this program's package.
    const std::string own = own_package_entry(dir, program.empty() ? self_path() : program);
    bool unreadable = false;
    const std::string n = first_stranger(dir, own, stay, &unreadable);
    if (unreadable) return why = "part of " + dir + " can't be read", false;
    if (!n.empty()) return why = dir + " holds files that are not the game's (" + n + ")", false;
  } else if (!other.empty()) {
    return why = dir + " holds files that are not the game's (" + other.front() + ")", false;
  }
  const fs::path tmp = d / (std::string(kGameFolderMark) + ".new");
  if (!write_text(tmp, std::string(kMarkWords) + "game=" + key + "\n")) {
    fs::remove(tmp, ec);
    return why = dir + " could not be written to", false;
  }
  fs::rename(tmp, d / kGameFolderMark, ec);
  if (ec) {
    fs::remove(tmp, ec);
    return why = dir + " could not be written to", false;
  }
  return true;
}

std::string media_dir(const std::string& install, const std::string& user_folder) {
  if (install.empty()) return user_folder;
  std::error_code ec;
  const fs::path up = fs::path(install).parent_path();
  return fs::is_regular_file(up / kGameFolderMark, ec) ? up.string() : user_folder;
}

}  // namespace rekit
