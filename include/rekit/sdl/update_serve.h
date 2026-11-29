#pragma once
// A game updated at the launcher's asking (DESIGN.md, The launcher contract, `--update`; 2026-11-28, G3), for a copy the
// launcher must not write over: one the game's own Setup installed, or one the player unpacked. The launcher keeps
// its own swap for copies it installed (those are refused here).
//
//   game --update --to <tag>
//
// No window. UpdateMessage lines (rekit/status.h) on stdout, `done` on the last; a "cancel" line on stdin stops it
// until the hand-over. The game trusts nothing from the launcher but <tag>: its own check (the signed catalog's homes,
// a SHA256SUMS signed with the game's keys) must find <tag> as the newest release, newer than this program, or it
// refuses. Then the steps UPDATE NOW takes (the backup, update.log, the update note, the swap by install kind), with
// no restart: the launcher starts the game. A Windows Setup copy (and a Windows folder copy) is finished by the kit's
// helper once this process has ended: the last line says `pending`, and the launcher asks --status until the version
// is the tag's or `update_failed` says why not. The count is the game's, at its next start (launcher=launcher).
//
// Exit: 0 done or handed over, 1 cancelled, 2 refused or failed (the last line's `why`, a player's words).
#include <string>
#include <vector>

#include "rekit/sdl/update.h"

namespace rekit::sdl {

// `args`: the program's arguments after its name. True when they start with --update.
bool serves_update(const std::vector<std::string>& args);

// What the game's --status says in `update`: kServedUpdate when it has an update source, else 0.
int served_update(const UpdateSource& src);

// Answers it. `args`: what follows --update ("--to <tag>"). `kind`: this copy's install kind; `user_folder`: the
// game's user folder (the backup, update.log and the update note go there).
int serve_update(const UpdateSource& src, InstallKind kind, const std::string& user_folder, const std::vector<std::string>& args);

}  // namespace rekit::sdl
