#include "rekit/game_location.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "rekit/family_root.h"
#include "rekit/game_folder.h"

namespace fs = std::filesystem;

namespace rekit {
namespace {

bool marked_for(const fs::path& dir, const std::string& key) {
  std::error_code ec;
  std::ifstream f(dir / kGameFolderMark, std::ios::binary);
  if (!f) return false;
  const std::string text(std::istreambuf_iterator<char>(f), {});
  return text.find("game=" + key + "\n") != std::string::npos;
}

GameLocation in(const std::string& folder, const std::string& why) {
  GameLocation l;
  if (!can_write_or_make(folder)) {
    l.why = folder + " can't be made or written by this user: the user folder is used";
    return l;
  }
  l.folder = folder, l.why = why;
  return l;
}

// A Mac app's folder holds only the app and what stays with a game (install/, the marks, the kit's files): the
// dmg's <Game> folder wherever it was dragged, never Downloads or the Desktop.
bool holds_only_the_app(const fs::path& holder, const fs::path& app, const std::vector<std::string>& stay) {
  std::error_code ec;
  for (auto it = fs::directory_iterator(holder, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
    const std::string n = it->path().filename().string();
    if (it->path().filename() == app.filename() || n == ".DS_Store" || n == kGameFolderMark || n == kGamesFolderMark ||
        n == "rebuild-game.txt" || (n.rfind("rekit-", 0) == 0 && it->path().extension() == ".txt") ||
        std::find(stay.begin(), stay.end(), n) != stay.end())
      continue;
    return false;
  }
  return !ec;
}

GameLocation fallback(const std::string& why) {
  GameLocation l;
  l.why = why + ": the user folder is used";
  return l;
}

}  // namespace

bool is_applications_folder(const std::string& dir) {
  std::error_code ec;
  const char* stand_in = std::getenv("RE_KIT_TEST") ? std::getenv("REKIT_APPLICATIONS") : nullptr;  // checks only
  const char* home = std::getenv("HOME");
  const fs::path d = fs::path(dir).lexically_normal();
  for (const fs::path& a : {fs::path(stand_in && *stand_in ? stand_in : "/Applications"),
                            home && *home ? fs::path(home) / "Applications" : fs::path()}) {
    if (a.empty()) continue;
    if (fs::exists(a, ec) && fs::exists(d, ec) ? fs::equivalent(a, d, ec) : a.lexically_normal() == d) return true;
  }
  return false;
}

GameLocation game_location(const std::string& program, const std::string& key, const std::string& name, InstallKind kind,
                           bool all_users, const std::vector<std::string>& stay) {
  if (kind == InstallKind::kUnknown || kind == InstallKind::kDevelopment) return fallback("not an installed copy");
  fs::path p(program);
  if (kind == InstallKind::kMacApp)  // the .app, from any path inside it (Contents/MacOS/<program> too)
    for (fs::path up = p; up.has_parent_path() && up != up.parent_path(); up = up.parent_path())
      if (up.extension() == ".app") {
        p = up;
        break;
      }
  const fs::path holder = kind == InstallKind::kMacApp || kind == InstallKind::kAppImage ? p.parent_path() : p;
  if (holder.empty()) return fallback("the program's place is unknown");
  if (marked_for(holder, key)) return in(holder.string(), "the folder carries this game's mark");
  std::string why;
  switch (kind) {
    case InstallKind::kWindowsSetupUser:
    case InstallKind::kWindowsSetupMachine:
      return in(holder.string(), "the Setup's folder");
    case InstallKind::kFolder: {
      // Never by its name alone: the original game's own folder is often called exactly that.
      bool no_manifest = false, unseen = false;
      const std::vector<std::string> other = foreign_files(holder.string(), stay, 1, &no_manifest, &unseen);
      if (!no_manifest && !unseen && other.empty()) return in(holder.string(), "the package's folder (only its own files)");
      return fallback("the program's folder (" + holder.string() + ") holds other files");
    }
    case InstallKind::kAppImage: {
      const std::string root = family_root(all_users, &why);
      if (root.empty()) return fallback("no family folder");
      return in((fs::path(root) / name).string(), why.empty() ? "an AppImage's files, in the family folder" : why);
    }
    case InstallKind::kMacApp: {
      if (is_applications_folder(holder.string())) {
        const std::string root = family_root(all_users, &why);
        if (root.empty()) return fallback("no family folder");
        GameLocation l = in((fs::path(root) / name).string(), why.empty() ? "a loose app, moved into the family folder" : why);
        l.move_mac_app = !l.folder.empty();
        return l;
      }
      if (p.extension() == ".app" && holds_only_the_app(holder, p, stay)) return in(holder.string(), "the app's own folder");
      return fallback("the app's folder (" + holder.string() + ") holds other files");
    }
    default:
      return fallback("not an installed copy");
  }
}

bool move_mac_app_into(const std::string& app, const std::string& folder, const std::string& key, std::string* moved_to,
                       std::string* error) {
  std::error_code ec;
  const fs::path from(app), to = fs::path(folder) / fs::path(app).filename();
  if (!fs::is_directory(from, ec)) return *error = app + " is not there", false;
  if (fs::exists(to, ec)) return *error = to.string() + " is already there", false;
  if (!claim_game_folder(folder, key, error)) return false;
  fs::rename(from, to, ec);
  if (ec) return *error = "could not move " + app + " into " + folder + " (" + ec.message() + ")", false;
  *moved_to = to.string();
  std::string ignored;
  write_family_root({fs::path(folder).parent_path().string(), "user", key, ""}, &ignored);
  return true;
}

}  // namespace rekit
