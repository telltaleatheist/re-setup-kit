#pragma once
// Other games a game needs (DESIGN.md, Other games a game needs; 2026-11-28): where their files go when this game
// installs them (that game's own place in the family folder, else its user folder), the atomic install one writer wins,
// and the record of the games that rely on them. The screen's part is rekit/sdl/setup_screen.h (Game::needs).
#include <functional>
#include <string>
#include <vector>

namespace rekit {

inline constexpr const char* kUsersRecord = "rebuild-users.txt";      // in an install: a line per game relying on it
inline constexpr const char* kNeedPartMark = "rekit-need-install.txt";  // in <L>/install.part: pid= and at=

// That game's two own places, in order: <family root>/<folder_name>/install (the root this run may write: see
// need_root) and <family settings root>/<user_folder_name>/install. Either "" when it can't be named.
std::vector<std::string> need_places(const std::string& folder_name, const std::string& user_folder_name, bool all_users);
// The family root a run of this scope may write into: the recorded root unless it is an all-users one (scope=all) and
// this run is one user's, else the default for the scope; "" (`why`) when that can't be written or made. Never asks
// for rights.
std::string need_root(bool all_users, std::string* why);

struct NeedInstall {
  bool ok = false;
  bool busy = false;      // another writer has the place, or filled it first: find again, nothing was written
  bool cancelled = false;
  std::string install;    // ok: the folder now holding the files (<L>/install or the user folder's)
  std::string why;        // not ok: in plain words
};
// `fill(out, why)` (that game's installer, into `out`, a folder that does not exist yet; true when whole; it may set
// `*cancelled` through its own means and return false) run for a need, atomically:
//   - the place: <need_root>/<folder_name>, claimed with `folder_key` (claim_game_folder), else (unwritable, or a
//     folder by that name of someone else's) the user folder <family settings root>/<user_folder_name>;
//   - <place>/install.part made by one mkdir with the kit's mark (this process's id and the time); a marked one whose
//     process is gone, or whose mark is a day old, is cleared first; an unmarked one, a live one, or an install/ that holds files: busy;
//   - `fill(<place>/install.part/install)`, then renamed to <place>/install (busy if that now holds files), the
//     .part removed; rebuild-files.sha256, rebuild-source.txt (when `source_sha256` is given) and `user_key` in
//     rebuild-users.txt written into it.
NeedInstall install_need(const std::string& folder_name, const std::string& folder_key, const std::string& user_folder_name,
                         bool all_users, const std::string& user_key, const std::string& source_sha256,
                         const std::string& source_name, const std::function<bool(const std::string& out, std::string* why)>& fill);

// `key` added to `install`'s rebuild-users.txt (once); the games that rely on it, from that record.
bool add_need_user(const std::string& install, const std::string& key, std::string* error);
std::vector<std::string> need_users(const std::string& install);

}  // namespace rekit
