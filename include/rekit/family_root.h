#pragma once
#include <string>

// The family folder (DESIGN.md, Where a game lives, 2026-11-28): every game's folder L sits in one family root, the
// launcher at its top. battletech-root.txt, in the family's settings folder, keeps the root last placed into, so each
// next game defaults to where the others are. Only placements write it (a Setup, the launcher, an explicit pick, the
// Mac first-run move, or a run whose game folder already sits in a family root: may_record_run).
namespace rekit {

inline constexpr const char* kFamilyRootRecord = "battletech-root.txt";

struct FamilyRoot {
  std::string root;   // required
  std::string scope;  // "user" or "all" ("" unknown)
  std::string by;     // who wrote it: "launcher", "mw3", "pm", ...
  std::string at;     // an ISO date
};

// The per-user data folder SDL_GetPrefPath builds on: %APPDATA% (else the account's Roaming folder), ~/Library/
// Application Support, ${XDG_DATA_HOME:-~/.local/share} (an empty XDG_DATA_HOME as unset). An empty HOME is taken
// from the account (getpwuid). "" when none can be named.
std::string user_data_base();

// The family's settings folder, the parent of every game's user folder: user_data_base()/BattleTech ("" without one).
std::string family_settings_root();

// A game's user folder when SDL_GetPrefPath names none (2026-11-29: XDG_DATA_HOME set but empty, no HOME):
// user_data_base()/BattleTech/<game>, else <program_dir>/user-data, the first that can be made and written, made.
// `why` says what was used and why (to log); "" when neither can be (`why` names each folder tried).
std::string fallback_data_folder(const std::string& game, const std::string& program_dir, std::string* why);
std::string family_root_record_path();  // family_settings_root()/battletech-root.txt

// The record's UTF-8 key=value lines (split at the first '='; unknown keys ignored); false without a root.
bool parse_family_root(const std::string& text, FamilyRoot* out);
std::string family_root_text(const FamilyRoot& r);
bool read_family_root(FamilyRoot* out);
// Written atomically (a temp file, then a rename); `at` filled with today's date when empty.
bool write_family_root(const FamilyRoot& r, std::string* error);

// The platform default: %LOCALAPPDATA%\Programs\BattleTech (per-user) or %ProgramFiles%\BattleTech (all users);
// /Applications/BattleTech when this user can make or write it, else ~/Applications/BattleTech; ~/BattleTech.
// REKIT_APPLICATIONS stands in for /Applications only in checks (with RE_KIT_TEST set).
std::string default_family_root(bool all_users);

// The root a new game defaults to: the record's, unless it is gone and can't be made again, can't be written, or is
// of the other scope (an all-users root for a per-user install only when this user can write it; never a per-user
// root for an all-users install); else the default. `why` says a fallback, for the log.
std::string family_root(bool all_users, std::string* why);

// Whether a run (not an install) may record its game folder's parent: only when that parent already is the recorded
// root, the default root, or a folder named BattleTech. A zip run from Downloads never makes Downloads the default.
bool may_record_run(const std::string& game_folder, bool all_users);

// This user can make a file in `dir`, or make `dir` (its nearest existing folder writable).
bool can_write_or_make(const std::string& dir);

}  // namespace rekit
