#pragma once
// Old installs no uninstaller points to (docs/plan-old-installs.md, 2026-11-29). An earlier Setup's folder of this
// game that no registered uninstaller names any more (a move to a new default, a scope change, a lost registry entry)
// is cleared of the files our Setup put there, and only those: each file its rebuild-files.sha256 names whose sum
// still matches, then the record, Inno's unins000.* and the mark, then the folders that left empty. Everything else
// stays and is said: a changed file, a save, a cfg, a mod, an install/ the game's settle step couldn't take (the
// helper never deletes an install/). The game's settle step and saves carry-over run before it.
//
// A folder is looked at only when it is not this install's, not a registered InstallLocation of the game's AppIds,
// a real folder (never a link or junction), and holds Inno's unins000.dat or unins000.exe. Our mark is not proof: a
// zip copy's first start writes it (mark_game_folder), and a zip copy is the player's, left alone.
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "rekit/manifest.h"

namespace rekit {

struct OldInstallGame {
  std::string key;                       // the game's key, as its mark says it ("mw1r"); a folder of another game's is never touched
  std::vector<std::string> folders;      // the candidates: its earlier default folders (both scopes), today's default, the
                                         // family root's folder for it
  std::string user_folder;               // its rebuild-program.txt's program folder is a candidate too ("": none)
  std::vector<std::string> app_ids;      // its Inno AppIds ("{GUID}"); their InstallLocation is never touched
  // The releases that wrote no record: every name they shipped with every SHA-256 it had (parse_known_files: one line
  // a pair). A file there goes only when its sum is one of its name's, and only beside unins000.exe or unins000.dat.
  std::vector<ManifestEntry> known_files;
  // The player's folders in a game's folder ("mods", "saves"): a record line, or a known name, in one of them, or in
  // install/ (always the player's: the imported originals), is never followed but skipped and said.
  std::vector<std::string> players;
  // The registered InstallLocations; checks stand in for the registry (default: registered_install_locations(app_ids)).
  std::function<std::vector<std::filesystem::path>()> registered;
};

struct OldInstall {
  std::string dir;
  bool removed = false;              // the folder is gone
  bool by_name = false;              // a release with no record: by name and sum (known_files)
  bool retry = false;                // couldn't be written (no administrator): tried again at the next start
  std::vector<std::string> kept;     // what stayed, relative with '/'; a folder of the player's as "name/"
  std::vector<std::string> skipped;  // record lines not followed: one leaving the folder, a link
  std::string error;                 // what went wrong, beside `retry` or alone
};

// Each candidate (OldInstallGame's folders and its program record's folder, once each) that is an old install of this
// game, cleared by the rule. `own_dir`: this install's folder, never touched (nor a folder inside it or around it).
std::vector<OldInstall> clear_old_installs(const OldInstallGame& game, const std::string& own_dir);

// The words: for the screen only when something stayed or a retry waits (old_install_said), else for the log alone.
bool old_install_said(const OldInstall& r);
std::string old_install_words(const OldInstall& r, const std::string& title);
// The log's line: the words, and how (by name; the lines skipped).
std::string old_install_log(const OldInstall& r, const std::string& title);

// Where a retry (or an error) already said is kept, in the game's user folder: one folder a line.
inline constexpr const char* kOldInstallsSaid = "rekit-old-installs.txt";
// The game's start note (MenuHooks::start_note) for this start's results: the words of each one the screen speaks for
// (old_install_said), together; "" for none. A folder left waiting, a retry or one with an `error` (an unreadable
// record), is said once: kOldInstallsSaid keeps it, so later starts try again quietly (the log says each one); a
// folder there that waits no more this time (cleared, gone) leaves it, and the file goes when empty. No
// `user_folder`: nothing kept, said each start. Portable mode skips the helper, so the file is never made.
std::string old_install_note(const std::string& user_folder, const std::vector<OldInstall>& results, const std::string& title);

// A game's known-files table (OldInstallGame::known_files): sha256sum's lines, "<64 hex>  <name>" (or " *<name>"), a
// name relative with '/' between folders and repeated once for each sum it shipped with; '#' lines and blank lines
// skipped. Strict, being shipped: any other line, or a name safe_relative would change, refuses the whole table (false,
// `why` naming the line).
bool parse_known_files(const std::string& text, std::vector<ManifestEntry>* out, std::string* why);

// The InstallLocation of each AppId's uninstall entry ("<AppId>_is1"), per user and for all users, in both registry
// views. Windows only; empty elsewhere.
std::vector<std::filesystem::path> registered_install_locations(const std::vector<std::string>& app_ids);

}  // namespace rekit
