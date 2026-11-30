#pragma once
// Earlier copies of this game's Mac app left loose where the player once dragged them (2026-11-29, kit 6(a)): a
// release before the family folder sat in /Applications; once the game lives in its family folder, an older copy of
// the same app goes to the Trash, the way the player would drag it there, and only when all of these hold:
//   - it is a real .app folder (never a link), directly in one of the folders looked in;
//   - it is not this program's app, nor inside it or around it;
//   - its Info.plist names this game's bundle id;
//   - its version is not newer than this program's (an unreadable version: kept);
//   - its files are unchanged: the record inside it (Contents/Resources/rebuild-files.sha256) checks clean, and its
//     signature verifies (the whole bundle);
//   - nothing runs from inside it.
// Anything else stays where it is and is logged. The Trash, the running check and the signature check are the
// system's by default and stand-ins in checks.
#include <functional>
#include <string>
#include <vector>

namespace rekit {

struct OldMacAppsGame {
  std::string bundle_id;             // this program's CFBundleIdentifier ("com.owenmorgan.mw3rebuild")
  std::string version;               // this program's CFBundleShortVersionString ("v1.8.4" or "1.8.4")
  std::string own_app;               // the running program's .app: never touched
  std::vector<std::string> folders;  // where earlier copies were dragged (default: old_mac_app_folders())
  // The system's Trash (NSFileManager trashItemAtURL:); false with `error` when it would not.
  std::function<bool(const std::string& app, std::string* error)> trash;
  // Whether a running process's program is inside `app` (default: every process's path, libproc).
  std::function<bool(const std::string& app)> running;
  // Whether `app`'s signature verifies (default: codesign --verify --deep --strict); false with `why`.
  std::function<bool(const std::string& app, std::string* why)> signature;
};

struct OldMacApp {
  std::string app;
  std::string version;  // as its Info.plist says it ("" unreadable)
  bool trashed = false;
  std::string why;      // why it stayed, or what the Trash said
};

// The Applications folders an app was dragged into: /Applications (a test build's stand-in: rekit/test_build.h) and
// ~/Applications.
std::vector<std::string> old_mac_app_folders();

// Each .app directly in `game.folders` with this game's bundle id, trashed by the rule or kept with why. Apps of other
// bundle ids are not listed.
std::vector<OldMacApp> trash_old_mac_apps(const OldMacAppsGame& game);

// One log line for a result ("trashed: ..." or "kept: ... (why)").
std::string old_mac_app_log(const OldMacApp& r);

// The player's line for what went to the Trash, in `title`'s words ("" when nothing did).
std::string old_mac_apps_note(const std::vector<OldMacApp>& results, const std::string& title);

// The bundle id and the short version of an Info.plist's text (XML); false when either is missing.
bool read_info_plist(const std::string& text, std::string* bundle_id, std::string* version);

// -1, 0 or 1 as version `a` is older, the same or newer than `b` ("v1.8.4", "1.8"; a missing part is 0); false in
// *ok when either is not dotted numbers.
int compare_versions(const std::string& a, const std::string& b, bool* ok);

}  // namespace rekit
