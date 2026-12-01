#pragma once
// A game updating itself (docs/plan-in-game-menu.md sections 3 and 4): the check against the signed catalog's homes,
// the download (signed SHA256SUMS only), the backup, the swap by install type and the restart, the start-up check and
// the update count. The logic is rekit/update.h; this half fetches with the system's curl (setup_original.h) and
// starts processes. The kit names no game: the game's UpdateSource says what to ask and what to replace.
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "rekit/sdl/setup_screen.h"
#include "rekit/update.h"

namespace rekit::sdl {

struct UpdateSource {
  UpdateRecipe recipe;                 // repo, tags, this program's tag and the release file it updates from
  std::vector<std::string> catalogs;   // the signed catalog's addresses, asked in order (the setup screen's)
  std::vector<std::string> keys;       // the keys the catalog and each release's SHA256SUMS must be signed by
  // What an update replaces; "": found from this program's path (self_path): kMacApp the .app holding it, kAppImage
  // the AppImage, kFolder the program's folder. Windows Setup needs none (the Setup finds its install).
  std::string target;
  // kFolder: a path inside the folder that marks it the game's ("mw3.exe"); "": the program's own name.
  std::string marker;
  // In the user folder, what is backed up before anything changes (saves, pilots, settings); the newest kBackupsKept.
  std::vector<std::string> keep;
  // When set, asked at backup time instead of `keep` (saves made after the start, loose files a pattern would miss).
  std::function<std::vector<std::string>()> keep_now;
  // kFolder: entries directly in the program's folder that stay with the installed copy across an update (moved into
  // the new copy, never removed with the old; swap_in). "install": the original game's files beside the program (one
  // location per game); "music" and "video": what media_dir puts beside it (a disc's music, the converted movies);
  // the game-folder mark and the games-folder mark claim_game_folder also puts there; "user-data": the player's files
  // beside the program (a portable copy's, and fallback_data_folder's: docs/plan-portable.md). A game adds its own
  // (Revenge's REVENGE.CFG). Never in a release: one holding a name here is refused (so not portable.txt, which a
  // portable zip ships and every update brings again).
  std::vector<std::string> stay = {"install", "music", "video", "rebuild-game-folder.txt", "rebuild-games.txt", "user-data"};
  std::vector<std::string> restart_args;  // the restarted program's arguments
  // The game's folder name in the family folder ("MechWarrior 3", "Pirate's Moon"; DESIGN.md, Where a game lives).
  std::string game_name;
  // Windows Setup: the folder names its earlier Setups defaulted to ("MechWarrior 3 Rebuild"), under Program Files,
  // Program Files (x86) or %LOCALAPPDATA%\Programs. A copy in one moves into <family root>\<game_name> at its update
  // (the Setup's /DIR); any other folder is the player's pick and stays.
  std::vector<std::string> old_defaults;
  // The update count's launcher= this update's note carries ("": kCountAgent, the game's own UPDATE NOW; --update
  // sets kCountAgentLauncher: the launcher asked for it and sends no count of its own).
  std::string count_agent;
  // The counts (docs/counts.md), optional. `counts_url`: where an install or a hand update is counted when the start's
  // check read no catalog naming "counts" (the catalog's wins); "": only the catalog's. `counts_on`: the player's
  // switch, from the game's own settings; false sends no count of any kind (installs, updates). Null: on.
  std::string counts_url;
  std::function<bool()> counts_on;
  // --- For checks.
  std::string temp;          // the downloads' folder's parent; "": the system's temp folder
  bool allow_file = false;   // file:/// catalogs, homes and files
  bool no_restart = false;   // swap, but start nothing
  std::function<int64_t()> now_s;  // the clock for the once-a-day check; null: the system's
  bool usable() const { return !recipe.repo.empty() && !catalogs.empty() && !keys.empty(); }
};
constexpr int kBackupsKept = 5;
constexpr int kAppImageSeconds = 120;  // an AppImage release unpacking itself for a folder copy (extract_appimage)
constexpr const char* kUpdateMark = "rekit-update-download.txt";
constexpr const char* kCountAgent = "game";  // the count's launcher= when a game updated itself
constexpr const char* kCountAgentLauncher = "launcher";  // when the launcher asked the game to (--update)

// The Setup's /DIR for an update of a Windows Setup copy in `program_dir`: <family root>\<game_name> when that folder is
// one of src.old_defaults, else "" (the registered folder: a player's pick is never moved).
std::string setup_move_dir(const UpdateSource& src, const std::string& program_dir, bool all_users);

// A Mac app run from directly in /Applications or ~/Applications, at its start (DESIGN.md, Existing installs): moved
// into <family root>/<name> (game_location, move_mac_app_into) and started again from there; true when it was, and
// this program should quit now. Never from a translocated or read-only place; a failure is logged and the game goes on
// where it is. Nothing on other systems.
bool move_loose_mac_app_at_start(const std::string& key, const std::string& name, const std::function<void(const std::string&)>& log);

// RE_LAUNCHER is set: the launcher started this program (it checks for updates itself and passes a newer release's tag
// in RE_UPDATE_AVAILABLE: game_menu.h; no start-up check of the game's own).
bool launched_by_launcher();

// <temp>/rekit-update-<key>, made and marked as the kit's; "" with `error` when that name holds someone else's folder.
std::string update_dir(const std::string& temp, const std::string& key, std::string* error);

// The signed catalog (the first of `catalogs` signed by one of `keys`), its homes asked in order for the recipe's
// releases, judged (judge_update). `counts`: the catalog's "counts" ("" none). Each fetch is capped (20 s), so an
// offline or slow start never waits long; `go_on` false stops it (the game quitting). Never a network request in a
// test run (RE_KIT_TEST).
UpdateCheck check_update(const UpdateSource& src, std::string* counts, const std::function<bool()>& go_on);

// The newest release's file from the check's sources in order, each source's SHA256SUMS fetched with its .sig and
// checked against src.keys first, then the file (resumed after a dropped connection) checked against its line.
// `file` the download's path in `dir`, `github` whether it came from GitHub's home (github_home; the count's src).
bool download_update(const UpdateSource& src, const UpdateCheck& check, const std::string& dir, const ProgressFn& progress,
                     std::string* file, bool* github, std::string* error, bool* cancelled);

// Why this copy can't update itself ("" when it can): an unknown or development install, a copy the launcher installed
// (it updates it), a Mac app run translocated, or a folder this user can't change (where the swap writes beside the
// program: a Mac app in an admin's Applications). The UPDATES page then offers the release page instead.
std::string update_blocked(const UpdateSource& src, InstallKind kind);

// The update's helper (the swap script, a restart) started on its own and not waited for, in `in` ("" this program's
// folder). On Windows it gets none of this program's handles: a file the game has open (a portable copy's log in its
// own user-data) would keep the helper from moving the folder it is in.
bool start_helper(const std::vector<std::string>& args, const std::string& in);

// What install_update did.
struct UpdateInstall {
  bool quit = false;    // true: the game quits now (the swap and the restart are done or waiting for it to go)
  std::string backup;   // the backup's folder ("" when nothing was backed up)
  std::string words;    // for the page and the log: why not, or what happens next
};
// UPDATE NOW, after the player agreed to close the game: the player's files backed up (back_up, src.keep), the
// update note written (the next start counts it), then by install kind: Windows Setup, a hidden helper script run
// that waits for this process to end, runs the Setup silently in the install's scope and restarts the game; Windows
// folder, the same helper moving the unpacked folder in; elsewhere the swap done now (swap_in: the AppImage, the
// folder, the Mac app from the release's disk image) and a helper that restarts the game once this one is gone.
// Nothing changes for an unknown or development install, a copy the launcher installed (it updates it), or a Mac app
// run translocated (it says to move the app to Applications).
UpdateInstall install_update(const UpdateSource& src, InstallKind kind, const std::string& user_folder, const std::string& file,
                             bool github, const std::string& to, const std::string& counts);

// The app a Mac update's disk image holds, mounted at `mount` (DESIGN.md, Release file names): the one .app directly in
// it (every release up to 2026-11-28, still the old-name copies), else the one .app directly in its one folder (the
// <Game>/<Game>.app layout). Files, links that are not apps (the Applications link) and names starting with '.'
// (.background, .DS_Store, .fseventsd) are not counted. "" with `why` (for the log) when it holds none, an .app that is
// a link, two apps, or two folders. Any system: it reads folders only (install_update mounts the image).
std::string disk_image_app(const std::string& mount, std::string* why);

// A start: the update note an earlier UPDATE NOW left, taken, and its count sent when this program is the version it
// installed and src.counts_on allows (blocking, capped at count_seconds, `go_on` false stops it; nothing in a test
// run). Returns the version that update meant to reach when this program is still older (the update did not finish: a
// declined Windows prompt), else "". `finished`: "1.2.0 to 1.4.0 (github)" when this program is the version it
// installed, else "". `noted`: a note was there (this start's version change is that update's, not a hand update).
std::string report_finished_update(const UpdateSource& src, const std::string& user_folder,
                                   const std::function<bool()>& go_on = nullptr, std::string* finished = nullptr,
                                   bool* noted = nullptr);

// A start's other count (docs/counts.md, start_count): an install (a fresh setup ended ready) or an update made by
// hand, sent to `catalog_counts` (the start's check's, "" none) or else src.counts_url, when src.counts_on allows;
// then this version recorded when it is newer than UpdatePrefs::last_version (never lowered). `noted`: report_finished_update took an
// update note (then only the record). Blocking, as report_finished_update; nothing sent in a test run (RE_KIT_TEST).
// Returns what this start counts (sent or not: the switch, no address).
StartCount count_start(const UpdateSource& src, const std::string& user_folder, const std::string& catalog_counts, bool noted,
                       const std::function<bool()>& go_on = nullptr);

// An update handed to a Setup or a helper that did not finish (its failure file, kUpdateFailedName, in the kit's update
// folder), in a player's words: "" while there is none. Read only: the next start logs and removes it
// (report_finished_update), --update clears a stale one first. `detail`: what the file holds (the Setup's exit code),
// for a log. For --status's update_failed.
std::string update_failed_words(const UpdateSource& src, std::string* detail = nullptr);
// The words for what a failure file holds ("setup <code> all|user", or the folder helper's line).
std::string update_failed_words_for(const std::string& said);

// The start-up check (plan section 4) on its own thread: the finished update's count, then, unless the launcher
// started this program or the player unticked "Check for updates when <game> starts" or one ran in the last day, one
// check. Offline or slow, it says nothing. An update that did not finish is always checked again (the menu says so
// once, with UPDATE NOW). The destructor stops it (no wait for a slow server).
class StartUpdateCheck {
 public:
  StartUpdateCheck(UpdateSource src, std::string user_folder);
  ~StartUpdateCheck();
  StartUpdateCheck(const StartUpdateCheck&) = delete;
  StartUpdateCheck& operator=(const StartUpdateCheck&) = delete;
  // Once, when it finished: the check (kNewer means ask the player), the catalog's counts and the version an earlier
  // update did not reach ("" none).
  bool take(UpdateCheck* check, std::string* counts, std::string* unfinished = nullptr, std::string* finished = nullptr);
  bool running() const;

  struct State;

 private:
  std::shared_ptr<State> state_;
};

}  // namespace rekit::sdl
