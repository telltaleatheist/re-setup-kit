# Counts

A game built with the kit can report each install and each update to a counts address, once, so the site can count
installs and updates apart from GitHub's download totals. The kit names no game and no address: each game turns it on
through its `UpdateSource` and gives the player a switch. Each event is counted by whoever did the work. The BattleTech
launcher counts what it installs and updates itself; the kit counts what the game did.

## What is sent

One `GET` to the counts address, its answer ignored, never retried, capped at `count_seconds` (3 s by default):

    <counts>?kind=<install|update>&game=<key>&from=<version>&to=<version>&launcher=<agent>&via=<who>&src=<where>

- `game`: the recipe's key, the catalog's (`mw3`).
- `from`, `to`: the versions as players read them. An install's `from` is empty.
- `launcher`: `game` when the game did it, `launcher` for a `--update` the launcher asked for.
- `via`: who did it. `game` (the game's own setup or its menu's UPDATE NOW), `launcher` (a `--update` the launcher
  asked for), `hand` (a newer version put in place by hand: a Setup run over an older copy, a new disk image, a new
  zip).
- `src`: where the package came from, `github` or `mirror`; `none` when the game downloaded nothing (an install, an
  update by hand).

Each value is cut to `[A-Za-z0-9._-]{1,40}`. Nothing else is sent: no name, no account, no machine id, no path.

## When

All of it on the start check's thread (`StartUpdateCheck`), after the game's window is up, never in a setup's or an
update's path. A dead or silent server costs the game nothing; quitting stops a count in flight.

| Event | Sent | Fields |
|---|---|---|
| A fresh setup ended ready | the next start (the same run, for a game whose setup comes before its menu) | `kind=install`, `via=game`, `src=none` |
| UPDATE NOW from the menu | the next start, from the update note | `kind=update`, `via=game`, `src=github\|mirror` |
| A `--update` the launcher asked for | the next start, from the update note | `kind=update`, `launcher=launcher`, `via=launcher` |
| A newer version put in place by hand | its first start | `kind=update`, `from=<last version>`, `via=hand`, `src=none` |

- **A fresh setup** is one with no files in use before it (`SetupOptions::in_use` empty) that ends with the game's
  files. The kit's setups note it in the user folder (`rekit-first-setup.txt`, `note_first_setup`); a game with a setup
  screen of its own calls `note_first_setup` when that one ends ready. The note is taken once.
- **The highest version** a start ran is kept in `rekit-updates.txt` (`last_version`), never lowered: two copies of
  different versions sharing one user folder (a Setup copy and an older zip), started in turn, count the newer one's
  arrival once, and an older copy's start records nothing. An install is counted only when no earlier start was
  recorded: choosing the game files again, or a copy set up before the counts came, counts nothing. The first start
  after the counts came records the version and sends nothing.
- **The launcher's copies.** A copy the launcher installed (its `rebuild-game.txt` above the program) was counted by
  the launcher: no install is counted for it, and no update by hand when that mark's `tag` is this version (the
  launcher's own UPDATE). A newer version put over it by hand still counts.
- **Where.** The signed catalog's `counts`, when the start's check read a catalog naming one, so the site can change or
  stop it without a release. Otherwise `UpdateSource::counts_url`, the game's own. Neither: nothing sent. The update
  note's count goes to the address the update's check read, as before.
- **Off.** `UpdateSource::counts_on`, the player's switch from the game's own settings, returning false sends nothing,
  installs and updates alike. The version is still recorded, so turning it on later sends nothing old.
- **Tests.** A test run (`RE_KIT_TEST=1`) sends nothing. The checks use a stand-in server on this computer
  (`tests/count_server.h`, through `REKIT_LOCAL_HTTP`), never the site.
