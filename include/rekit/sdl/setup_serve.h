#pragma once
// The setup without a screen, for the launcher: a game started from it is set up on the launcher's own screens, the
// recipe still the game's (DESIGN.md, The launcher contract). After `--setup`:
//
//   --describe                     the find screen's words (title, pick_words, find_sub, find_words), into
//   --search                       a copy found on this computer (path, "" none)
//   --look <pick>                  what a pick holds: ok, words, into; or the summary why not; in_place: the game's own
//                                  copy, set up already
//   --install <pick> [--folder <dir>]   the pick looked at again and copied in: into <dir>/install, the folder claimed
//                                  for the game first, else the default; ok, where, or the summary why not
//
// and, for a game whose recipe sets the hook (Game::copies, add, first_run; 2026-11-25):
//
//   --copies                       a line for each copy on this computer (SetupMessage::copy), then done: ok
//   --add <pick>                   what the pick holds that the files in use lack, added; ok and the summary
//   --first-run <step>             a pending first-run step ("movies") done now; ok and the summary
//   --shared [--folder <dir>]      (Game::source_files; 2026-11-28) another family game's install made from one of the
//                                  game's listed sources, copied and checked in (rekit/shared_original.h): ok and
//                                  where; or the summary why not ("no other game holds these original files"), when the
//                                  launcher downloads them as before
//
// A game without the hook answers done, not ok, "not a setup this game answers", and exits kSetupFailed, as does any
// other `--<verb>` (2026-11-28): one this kit does not know, or a known one missing its pick. Only a first word that is
// not a verb (none, or one of the start options a launcher passes: kPlayOptionNames (rekit/status.h) and --with, or --then-play, the
// in-game menu's CHANGE) is the screen's.
//
// Each prints SetupMessage lines (rekit/status.h) on stdout, the last one `done`, and exits kSetupReady, kSetupCancelled
// (a "cancel" line on stdin stops a look or an install, which then leaves nothing behind) or kSetupFailed. No window,
// no picker. A game that answers these says so in its --status: Status::setup = served_setup(game).
#include <string>
#include <vector>

#include "rekit/sdl/setup_screen.h"

namespace rekit::sdl {

// `args`: what follows `--setup`. True when they ask for a served setup: a first word starting with "--" that is not
// a start option or --then-play (an empty list, or one of those first, is the screen's). An unknown verb is answered, never shown.
bool serves_setup(const std::vector<std::string>& args);

// What the game's --status says in `setup`: kServedShared when its recipe lists source_files (it answers --shared),
// else kServedSetup.
int served_setup(const Game& game);

// Answers them. `result`: exit and, after an install or a copy already in place, install_dir: the game saves it as the
// files in use, as after run_setup, before it exits.
SetupResult serve_setup(const Game& game, const SetupOptions& options, const std::vector<std::string>& args);

}  // namespace rekit::sdl
