#pragma once
// A game updating itself (docs/plan-in-game-menu.md sections 3 and 4, UPDATES; 2026-11-27): the logic, with no
// network and no SDL (rekit/sdl/update.h fetches and installs). The same shapes as mw3-re's launcher reads: the signed
// catalog's "homes" (where every repo's releases list is asked) and "counts", a releases list in GitHub's JSON
// (Forgejo answers the same), a release's SHA256SUMS and its signature. How the game was installed decides how an
// update is swapped in; the game's hook reports it. The kit names no game: the recipe gives repo, tags and files.
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace rekit {

enum class InstallKind {
  kUnknown,              // not known: no update installs (the menu points to the release page)
  kDevelopment,          // a build in its tree: never updated
  kWindowsSetupUser,     // Windows Setup for this user: the new Setup run silently, for this user
  kWindowsSetupMachine,  // Windows Setup for every user: the same, for every user (Windows asks to allow it)
  kFolder,               // a zip or tarball unpacked: the folder swapped
  kAppImage,             // Linux AppImage: $APPIMAGE replaced
  kMacApp,               // a Mac .app: replaced from the release's disk image (not while translocated)
};
const char* install_kind_name(InstallKind k);  // "windows-setup-user", for the log

// Where a game's releases are and which file updates it (the game's recipe).
struct UpdateRecipe {
  std::string key;         // its catalog entry ("mw3"), the counts' game=
  std::string repo;        // its releases list's {repo} ("mech3-re")
  std::string tag_prefix;  // its tags are this and X.Y.Z ("v", "pm-v", "mw1r-v")
  std::string tag;         // this program's tag ("v1.7.0"; a build between releases, "v1.7.0-3-gabc", counts as v1.7.0)
  std::string file;        // the release's file this install updates from, "{tag}" for the tag, "{version}" for its X.Y.Z
                           // ("Mech3-{tag}-mac.dmg", "Mech3-PM-v{version}-win64.zip")
  InstallKind kind = InstallKind::kUnknown;  // this copy's kind: picks the signed catalog's name for it (catalog_file_pattern)
};

// A catalog's update fields: "homes" ([{"key", "releases", "order"}], "releases" an https address with {repo} and
// optionally {count}) and "counts" (an https address; "" none). The catalog is checked as signed before (sign.h).
struct ReleaseHome {
  std::string key, releases;
  int order = 0;
};
struct UpdateCatalog {
  std::vector<ReleaseHome> homes;  // by order
  std::string counts;
};
constexpr int kMaxReleaseHomes = 4;
// False with `why` when it is not a catalog or lists no usable home (a bad home is left out, the rest kept).
// `allow_file`: file:/// addresses too (checks).
bool read_update_catalog(const std::string& catalog_json, bool allow_file, UpdateCatalog* out, std::string* why);
// A home's releases list for `repo`: {repo} and {count} filled in.
std::string releases_address(const ReleaseHome& home, const std::string& repo, int count);

// A releases list (an array, GitHub's JSON): each release's tag, notes, page and files.
struct ReleaseFile {
  std::string name, url;  // assets[].name, assets[].browser_download_url
  uint64_t size = 0;
};
struct Release {
  std::string tag, notes, page;  // tag_name, body (Markdown), html_url
  bool draft = false, prerelease = false;
  std::vector<ReleaseFile> files;
  const ReleaseFile* file(const std::string& name) const;
};
bool parse_releases(const std::string& json, std::vector<Release>* out, std::string* why);
// `prefix` then X.Y.Z and nothing after ("pm-v1.2.3"; not "pm-v1.2.3-rc1" or "v1.2.3" for "pm-v").
bool release_tag(const std::string& prefix, const std::string& tag);
// `pattern` with each "{tag}" as `tag` and each "{version}" as its X.Y.Z ("pm-v1.4.3" gives "1.4.3").
std::string release_file_name(const std::string& pattern, const std::string& tag);
// The signed catalog's name for this kind of copy of game `key` (DESIGN.md, Release file names from the catalog): its
// entry's "files" {"windows", "windows_setup", "mac", "linux"}, else its "assets" (the {tag} names released launchers
// read) (a Windows folder copy takes "windows", a Linux one
// "linux", as the AppImage's), which wins over the game's built-in name. "" when none, or not a plain file name
// holding {tag} or {version}. The catalog is checked as signed before.
std::string catalog_file_pattern(const std::string& catalog_json, const std::string& key, InstallKind kind);

// One home's answer: its list's JSON, or why there is none.
struct HomeAnswer {
  std::string home;  // its key
  std::string json, error;
};
// The check's verdict over the homes' answers (in the homes' order, the first asked first for a download).
struct UpdateCheck {
  enum Kind { kFailed, kUpToDate, kNewer } kind = kFailed;
  std::string tag, page;  // the newest release's (kNewer, kUpToDate)
  // The newest release as each home has it with the file and a signed sum list: its file, SHA256SUMS and
  // SHA256SUMS.sig, in download order. Empty with kNewer: no home can install it (signed only; the page instead).
  struct Source {
    std::string home;  // the home's key ("gh" or "github" for GitHub, else a mirror; see github_home)
    ReleaseFile file, sums, sig;
  };
  std::vector<Source> sources;
  // Every release newer than this program's, newest first: its tag and notes (the UPDATES page's "every version
  // between").
  std::vector<std::pair<std::string, std::string>> notes;
  std::string words;  // for the log and the page
};
// A release counts when it is not a draft or a prerelease, its tag is the recipe's, and it has the recipe's file.
// Failed only when no answer reads (the first one's reason) or this program's own version is unknown.
UpdateCheck judge_update(const UpdateRecipe& recipe, const std::vector<HomeAnswer>& answers);

// The SHA-256 SHA256SUMS gives `name` ("<64 hex>  <name>" or "<hex> *<name>"), lower case; "" when none.
std::string sums_line(const std::string& sums, const std::string& name);

// `fresh` (a file, or a folder such as a Mac app or an unpacked game) put in `target`'s place, in `target`'s folder
// only: copied beside it as <target>.new, the old moved aside as <target>.old, the new renamed in, the old removed
// last (a Mac app keeps its folder and exchanges its Contents, so the Dock keeps it). Any failure puts the old back
// and removes what was copied, so the program is never half replaced. False with `error`. Nothing outside `target`
// and those two siblings is touched; a leftover .new or .old from an earlier try is removed only when it is a file or
// holds `marker` (a path inside, "Contents/MacOS/mw3", "mw3.exe"), else it is the player's and the swap stops.
//
// `stay` (a folder target): entries directly in `target` that stay with the installed copy, such as the original game's
// files in install/ (one location per game, 2026-11-28). Each is moved (never copied) into the new copy before the old
// one goes aside, and moved back on any failure. A new copy that holds one of those names is refused: no release
// ships them. A leftover .new or .old holding a stayed entry is mended first (mend_stay), never cleared with it.
bool swap_in(const std::string& fresh, const std::string& target, const std::string& marker, std::string* error,
             const std::vector<std::string>& stay = {});

// After an update stopped between its steps (a crash, a power cut): each `stay` entry missing from `target` and found
// in <target>.new or <target>.old, when that sibling holds `marker` (the game's, as swap_in's), moved back into
// `target`. Returns a line for each entry moved back (for the game's log); nothing happens when `target` is missing.
std::vector<std::string> mend_stay(const std::string& target, const std::vector<std::string>& stay, const std::string& marker);

// After mend_stay: a <target>.old an earlier folder update left (2026-11-28: on Windows its helper then skipped every
// later swap silently, and the restart said all was well). Removed when it holds `marker` (the game's); else left,
// and `in_way` set: the update can't go on while it is there. A line for each (for the game's log).
std::vector<std::string> clear_stale_old(const std::string& target, const std::string& marker, bool* in_way);

// A folder update replaces the program's whole folder, so it may only replace a folder that is the game's (2026-11-28:
// it checked nothing, and a package unpacked flat into Downloads or the Desktop would have had that folder moved aside
// and removed). Up to `most` files under `folder` (relative, '/') that are not the game's: not named by its
// rebuild-files.sha256, not under a `stay` entry, and not the kit's own (the manifest, a top-level rekit-*.txt, the
// game-folder and games-folder marks, the launcher's rebuild-game.txt and portable.txt, .DS_Store anywhere). Links are skipped (the manifest leaves
// them out). `no_manifest` set when the folder has no readable manifest (then nothing can be judged ours); `unseen` set
// when part of it couldn't be read (a subfolder this user can't open): either one means the update is refused.
std::vector<std::string> foreign_files(const std::string& folder, const std::vector<std::string>& stay, size_t most, bool* no_manifest,
                                       bool* unseen);

// The player's files are backed up before an update changes anything with rekit/backup.h (back_up).

// The player's update choices and the last start-up check, in <user_folder>/rekit-updates.txt.
struct UpdatePrefs {
  bool ask_at_start = true;  // "Check for updates when <game> starts" (DON'T ASK AGAIN unticks it)
  int64_t last_check = 0;    // seconds since 1970, the last start-up check's
  // The highest version a start ran ("1.8.5"; "" before the counts, 2026-11-30): a newer one with no update note is an
  // update made by hand (start_count). Written by a start's check, never lowered (an older copy sharing the folder).
  std::string last_version;
};
constexpr const char* kUpdatePrefsName = "rekit-updates.txt";
UpdatePrefs read_update_prefs(const std::string& user_folder);
bool write_update_prefs(const std::string& user_folder, const UpdatePrefs& prefs);
// A start-up check is due: asked for, and none in the last day (a clock set back counts as due).
bool start_check_due(const UpdatePrefs& prefs, int64_t now);

// The counts (docs/counts.md): one request to the counts address for each install and update, sent by whoever did the
// work, never in the work's path. `kind` install|update|self; `game` the catalog key; the versions as players read
// them (`from` "" for an install); `agent` the launcher= value (the launcher's version, "launcher" for a --update it
// asked for, "game"); `via` launcher|game|hand (who did it); `src` github|mirror (where the file came from) or none
// (nothing downloaded by the sender). Each value is cut to the site's [A-Za-z0-9._-]{1,40}.
std::string count_url(const std::string& base, const std::string& kind, const std::string& game, const std::string& from,
                      const std::string& to, const std::string& agent, const std::string& via, const std::string& src);

// What a start counts besides an update note (docs/counts.md), from the version the last start ran (`last`, "" none),
// this program's `version`, whether a fresh setup of this user folder ended ready since (take_first_setup), and the
// launcher's mark over this copy (`launchers_tag`: rebuild-game.txt's tag, "" when the launcher did not install it):
// - kInstall: no earlier start recorded and a fresh setup ended ready, in a copy the launcher did not install (the
//   launcher counted its own install);
// - kHand: an earlier start ran an older version, and the launcher's mark does not name this one (it would have
//   counted its own update);
// - kNone: else (the first start after the counts came, with nothing set up fresh; the same version; an older one).
enum class StartCount { kNone, kInstall, kHand };
StartCount start_count(const std::string& last, const std::string& version, bool first_setup, const std::string& launchers_tag);

// A fresh setup (no files in use before it) ended ready in `user_folder`: noted for the next start check, which counts
// it as an install once (start_count). The kit's own setups note it (run_setup, serve_setup); a game with a setup
// screen of its own calls this when that one ends ready. Taken: read and removed, so never twice.
constexpr const char* kFirstSetupName = "rekit-first-setup.txt";
bool note_first_setup(const std::string& user_folder);
bool take_first_setup(const std::string& user_folder);

// The count of a finished update, as the launcher sends it: count_url with kind=update, via launcher when `agent` is
// "launcher" (a --update it asked for) or the launcher's version, else game.
// A catalog home that is GitHub: keyed "gh" (the live catalog) or "github" (2026-11-28: the kit looked only for
// "github", so every real update counted as the mirror's). The count's src and the update log follow it.
bool github_home(const std::string& key);
std::string update_count_url(const std::string& base, const std::string& game, const std::string& from, const std::string& to,
                             bool github, const std::string& agent);

// An update's unpacked copy `fresh` keeps what `target` had for portable mode (rekit/portable.h), before the swap:
// no portable.txt in `target`, none in `fresh` (a marked zip never turns a copy portable); one there, its text in
// `fresh`, whether the zip had one or not (the usual zips are unmarked, and portable.txt is no `stay` entry: a release
// may ship it). False with `error`.
bool carry_portable_mark(const std::string& target, const std::string& fresh, std::string* error);

// A release's archive (kFolder: a zip or a tarball) unpacked into `to` (made here, refused when it exists), its one
// top folder taken off when everything sits in one. Safe paths only (files.h). False with `error`; nothing left then.
bool unpack_release(const std::string& archive, const std::string& to, std::string* error);

// A release file that is an AppImage (an ELF program with the AppImage type 2 mark, "AI" 0x02 at byte 8).
bool is_appimage(const std::string& file);

// Not Windows: an AppImage release unpacked into `to` (refused when it exists) for a folder copy (an unpacked
// AppImage), by the AppImage itself: `file` (its checksum and signature already checked) made runnable and run with
// only --appimage-extract, in a staging folder beside `to`, with none of the game's environment (only PATH, HOME and
// TMPDIR), stopped after `seconds`. Its squashfs-root must hold `entry` (the path, inside the copy, of the program
// the player started), else nothing is kept. False with `error`; nothing left then.
bool extract_appimage(const std::string& file, const std::string& to, const std::string& entry, int seconds, std::string* error);

// Windows: the update finished outside the running game by a hidden cmd script, written by the kit and run once the
// game has quit (its process `pid` gone): the new Setup run silently in the install's scope (Inno Setup's
// /VERYSILENT, /CURRENTUSER or /ALLUSERS; same AppId, so an upgrade in place) and waited for, or (a folder install)
// the unpacked `fresh` moved into `target`'s place (the old moved aside first, put back on a failure, removed last);
// then `restart` started and the script and the download removed. Paths are UTF-8, and the script (written as UTF-8,
// no BOM) sets cmd's code page to 65001 first. "" when a path holds a character the script can't carry (% or ").
// The folder script's failure path leaves its reason in this file beside the script (the kit's update folder); the
// next start logs it with the "did not finish" notice and removes it.
inline constexpr const char* kUpdateFailedName = "rekit-update-failed.txt";
// The Windows helper's script, in the same folder; it removes itself last, whatever happened (finished or not).
inline constexpr const char* kUpdateScriptName = "rekit-update.cmd";
// The folder helper's moves that found a file held (a scanner reading what the update just wrote, 2026-12-01): one line
// per failed try ("move <name>: try N failed"), beside the script. The next start logs them and removes the file.
inline constexpr const char* kUpdateRetriesName = "rekit-update-retries.txt";
// Each move of the folder helper: tried this many times, waiting 1, 1, 2, 2, 2, 3 s between (about 11 s in all).
inline constexpr int kHelperMoveTries = 7;
// The Setup script's failure path (2026-11-28, G3): a Setup that ends with any code but 0 (a declined permission prompt,
// a cancel, a failure) leaves "setup <code> all|user" in that file, read by update_failed_words for the player.
// `dir`: the Setup's /DIR (an old-default copy moving into the family folder; "" the registered folder).
std::string windows_setup_script(const std::string& setup, bool all_users, unsigned long pid, const std::string& restart,
                                 const std::string& dir = "");
// `stay`: as swap_in's, moved from `target` into `fresh` before the old copy moves aside (so before it is removed), and
// back on a failure.
std::string windows_folder_script(const std::string& fresh, const std::string& target, unsigned long pid, const std::string& restart,
                                  const std::vector<std::string>& stay = {});

// Elsewhere: /bin/sh's arguments that wait for process `pid` to end (at most two minutes), then start `restart` (a
// program and its arguments, each passed as one word, never read by the shell).
std::vector<std::string> posix_restart_command(unsigned long pid, const std::vector<std::string>& restart);

// The finished update's note (plan section 3, the counts): left in the user folder before the game quits for it, and
// taken (read and removed, so never twice) by the next start, which reports it when its own tag is `to`. `counts` is
// the signed catalog's "counts" as the check read it (taken back only when it is an https:// address; else "").
constexpr const char* kUpdateNoteName = "rekit-updated.txt";
struct UpdateNote {
  std::string from, to, counts;
  bool github = false;
  std::string agent;  // the count's launcher= ("" a game's own update, "game"; "launcher" one the launcher asked for)
};
bool write_update_note(const std::string& user_folder, const UpdateNote& note);
bool take_update_note(const std::string& user_folder, UpdateNote* note);

// The kit's own update log, update.log in the user folder: each update's steps, one line each after the local time
// ("2026-11-28 14:12:26 "), appended by the game that updates and by the next start that reports it, so it is kept
// across the restart (a game's own log may start anew each time, and a restarted Mac app's output goes nowhere). An
// update's first line (UPDATE NOW) is marked "== " after the time. Trimmed to the last kUpdateLogUpdates updates and at
// most kUpdateLogLines lines. Writing it never stops an update: false only says the line was not kept.
inline constexpr const char* kUpdateLogName = "update.log";
inline constexpr size_t kUpdateLogUpdates = 5;
inline constexpr size_t kUpdateLogLines = 200;
bool append_update_log(const std::string& user_folder, const std::string& line, bool starts_update = false);
// The trim on its own: from the `updates`-th last update's first line (lines before any update kept only while there
// are fewer), then the last `max_lines`.
std::vector<std::string> trim_update_log(const std::vector<std::string>& lines, size_t updates, size_t max_lines);

}  // namespace rekit
