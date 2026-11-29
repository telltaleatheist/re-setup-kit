#pragma once
#include <functional>
#include <string>
#include <vector>

#include "rekit/update.h"

// Where a game's folder L is (DESIGN.md, Where a game lives, 2026-11-28): its program beside L/install, the original
// game's files. Every game asks this and uses L/install as its setup's default_out.
namespace rekit {

struct GameLocation {
  std::string folder;         // L; "" means the user folder's install/ (the fallback; `why` says why)
  std::string why;            // for the log
  bool move_mac_app = false;  // a Mac app directly in an Applications folder: move_mac_app_into(folder) first
};

// `program`: the program's folder; for a Mac app the .app (or any path inside it: the .app is found); for an AppImage
// its file. `name`: the game's folder name
// ("MechWarrior 3"). Checked in order:
//   1. the folder holding the program (the .app, the AppImage) carries this game's mark: that folder;
//   2. by kind: a Setup's folder; a zip, tarball or unpacked AppImage's folder when it holds only its package's files
//      (its rebuild-files.sha256's names, what `stay` lists, the kit's own; never by its name alone: the original
//      game's folder is often named the same); an AppImage anywhere: <family root>/<name>; a Mac app directly in
//      /Applications or ~/Applications: <family root>/<name>, to be moved into; any other Mac app: its folder when that
//      holds only the app and what stays (the dmg's <Game> folder, wherever the player put it);
//   3. none, a development build, or L can't be made or written: "" (the user folder), with `why`.
GameLocation game_location(const std::string& program, const std::string& key, const std::string& name, InstallKind kind,
                           bool all_users = false,
                           const std::vector<std::string>& stay = {"install", "music", "video", "rebuild-game-folder.txt", "rebuild-games.txt"});

// Whether `dir` is an Applications folder a loose app gets moved out of: /Applications or ~/Applications
// (REKIT_APPLICATIONS stands in for /Applications only in checks, with RE_KIT_TEST set).
bool is_applications_folder(const std::string& dir);

// A loose Mac app moved into `folder` (DESIGN.md, Existing installs): `folder` claimed for `key` (made and marked; one
// by that name holding anything unmarked is refused), the app renamed into it (the same disk; never a copy), and the
// family root (its parent) recorded. False with `error`, the app where it was.
bool move_mac_app_into(const std::string& app, const std::string& folder, const std::string& key, std::string* moved_to,
                       std::string* error);

// The original's files a game copied into its user folder's install/ before it had a folder L (every copy so far),
// moved once into `to`, L/install (DESIGN.md, Existing installs). Only when `from` is the game's own (`owned(from)`:
// its mark or its manifest; never a player's copy read in place), it is the copy in use (`remembered`, the path the
// game's own record names, names `from`, or is ""), and `to` is missing or an empty folder. Never into `from` itself or a
// folder inside it, by their real paths (refused before anything is done). An existing `to` (a Setup
// made it, with its own rights) is never renamed over: it is filled by copy, its mark (kMoveFillMark) written first and
// turned into kMovePartMark when the copy is whole, then `from` removed; a fill stopped part way is cleared (only the
// files `from` holds) and made again. A missing `to` on the same disk is a
// rename; any other refusal of the rename than another disk (a file held open, no rights) moves nothing. Across disks,
// when `to`'s disk has room: a copy into <to>.part (each file's size and SHA-256 checked against its source, made writable: a CD's read-only files),
// renamed to `to`, its mark (kMovePartMark) removed, then `from` removed; never half moved (short of room, or any step
// failing, `from` stays and is read where it is). A <to>.part a stopped move left is cleared first; a `to` still
// holding the mark is a finished copy, the move completed. Links are never followed. The caller then repoints its own
// record (mw3.cfg's install=, a setup record) and marks L (mark_game_folder) if it is not yet.
inline constexpr const char* kMovePartMark = "rekit-move-part.txt";
inline constexpr const char* kMoveFillMark = "rekit-move-fill.txt";
struct InstallMove {
  bool moved = false;  // the files are at `to` now
  std::string why;     // what was done or why not, for the log
};
InstallMove move_user_install(const std::string& from, const std::string& to, const std::function<bool(const std::string&)>& owned,
                              const std::string& remembered);

}  // namespace rekit
