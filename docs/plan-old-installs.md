# Old installs with no uninstaller (plan, 2026-11-29; approved, with the game files, words and saves added)

The ask: "remove the old install if it doesnt have an uninstaller anymore." When a game is installed into a new
folder, an earlier copy of it that nothing will ever uninstall is removed, but only the files our Setup put there.
A player's own files stay where they are, and the player is told which. This covers all six games: MW3, Pirate's
Moon and the MW1 Remake (bt dev 1), and the MW1 Rebuild, Inception and Revenge (bt dev 3).

## 1. The cases

Here, an orphan is a folder of ours that no registered uninstaller points to any more. It happens like this:

- **A move to a new default.** An install before the family folder went to `{autopf}\MechWarrior 3 Rebuild`; the
  newer one goes to `{autopf}\BattleTech\MechWarrior 3`. Same AppId, `UsePreviousAppDir=no`. The new install rewrites
  `Uninstall\{AppId}_is1` to the new folder, and the old folder keeps an `unins000.exe` that looks like it works but
  that nothing points to.
- **A scope change.** The game was installed for one user, then for all users, or the other way round.
  `RefuseOtherScope` stops this while the other copy's folder is there, but not after its registry entry is gone.
- **A lost registry entry.** A restored disk, a cleaned registry, or an uninstall that failed halfway.
- **Not in scope:** a zip copy the player unpacked themselves. Nothing records where it went, and the player chose
  that folder, so it's left alone even though it carries `rebuild-files.sha256`. Mac apps and AppImages are out of
  scope too: Macs are already handled by `move_mac_app_into`, and an AppImage is one file the player put somewhere.

## 2. What exists today

| Game | Where | What it does |
|---|---|---|
| MW3, PM | `tools/windows/installer.iss` `RemoveOwnOld`, `TidyOldDefault` | The registered copy in an old default, once the new install is elsewhere: deletes the files the old `rebuild-files.sha256` names, plus `unins000.*`, then folders left empty. **By name, no sums.** `TidyOldDefault` only removes empty folders and the mark. |
| mw1r, chi, chr | `.iss` `RemoveOldCopy` | The same for `PreviousAppDir()`, by name, no sums; mw1r 1.0.0-1.0.2 by a fixed list of 12 names when `unins000.exe` is there. |
| MW1 Remake | — | Nothing yet (a single default, `{autopf}\MechWarrior 1 Remake`). |

So the registered-and-moved case is handled today, but without the sum check. The orphan case isn't handled at all.

## 3. The rule (one rule for the Setup and the program)

A folder `D` is a **candidate** when all of these hold:

1. it is not this install's folder (`{app}`, or the running program's own folder);
2. it is not the `InstallLocation` of any of the game's AppIds in `HKCU` or `HKLM` (MW3 has two: shared and alone),
   so a registered copy is its own uninstaller's business;
3. it holds proof that a Setup put it there: Inno's own `unins000.dat` or `unins000.exe`. Neither the record nor our
   mark is proof: a zip copy carries `rebuild-files.sha256`, and `mark_game_folder` writes `rebuild-game-folder.txt`
   into a zip copy's folder at its first start (bt dev 3). Every orphan case keeps `unins000.*` (the moved default,
   the scope change, the lost registry entry);
4. it is a real folder, not a link or junction (never followed).

From a candidate, only these are deleted:

- each file its `rebuild-files.sha256` names (the path made safe, as `SafeRel` does today: relative, nothing outside
  the folder) **whose SHA-256 still matches the record**. A changed file stays, since the player may have edited it.
  A link named there is never followed or removed;
- then `rebuild-files.sha256` itself, `unins000.exe/.dat/.msg`, and the mark, once nothing of ours that matches is left;
- then the folders this left empty, bottom up, and `D` itself only if it ends up empty.

Everything else stays: saves, cfg, mods, changed files, unknown files. The player is told what stayed.

- **The game files.** An old folder's `install/` (the imported originals, with our mark in it) isn't in
  `rebuild-files.sha256`, so this rule alone would keep it, and a big orphaned copy would stay for ever. So the
  game's existing settle step runs first: it takes an earlier game folder's `install/` (`move_user_install`, MW3's
  and PM's `mw3_recipe` move, the Remake's `settle_game_folder`), then the helper clears what's left. The helper
  never deletes an `install/` itself; one that settle couldn't take stays, and is said.
- **Saves and settings.** The never-lose-saves carry-over runs first where a game has one, and the helper never
  deletes a save or a cfg (they're never in the record). For MW3, PM and the Remake there's nothing beside the
  program to carry: every release kept them in the user folder (SDL's pref path, MW3 from before v1.0, the
  Remake from mw1-v1.0.0). bt dev 3 checks the MW1 Rebuild, Inception and Revenge histories for releases that kept
  them beside the program: none did (mw1r, chi and chr used the player folder from their first release; bt dev 3).

- **Releases that wrote no record** (mw1r 1.0.0-1.0.2; MW3 before v1.8.1, PM before pm-v1.4.0, the Remake before
  mw1-v1.2.0): by name **and sum**, never by name alone (the lead's decision, 2026-11-29). Each game ships a
  known-files table built from its pre-record releases' win64 zips: every name with every SHA-256 it shipped with,
  in sha256sum's format, one line a pair (`parse_known_files`, strict). A file goes only when its sum is one of its
  name's, beside `unins000.exe` or `unins000.dat`; an edited file stays. The log says "by name and sum: no record".
- **Words**, the same in every game. A clean removal is said in the log only. The screen is for when something
  stayed or a retry is waiting: once, in the corner notice at the program's start, which shows one thing at a
  time, in this order: UPDATE AVAILABLE, then this, then the SETUP hint. In the Setup, the finish page says it only
  when something stayed; a silent run puts it in the log.
  - "The earlier <Title> folder <D> was removed." (log only), or
  - "The earlier <Title> folder <D> was cleared; these files in it are yours and stayed: <up to 5 names>, and
    N more."
  - "The earlier <Title> folder <D> can't be cleared without an administrator; it will be tried again at the next
    start." (a standard user over an all-users folder)

## 4. Where candidates come from

- The game's list of **earlier default folders**, in both scopes (`OldDefault` in each `.iss`; e.g. MW3's
  `{autopf}\MechWarrior 3 Rebuild`, PM's `Pirate's Moon Rebuild`), plus today's default if this install isn't there.
- **`rebuild-program.txt`** (`rekit/program_record.h`): where the program last ran from.
- The **family root record**'s game folders for this game.

## 5. Who clears, and when

- **The Setup**, elevated, after the install (`ssPostInstall`): a short Pascal pass in each `.iss` with the same rule:
  `GetSHA256OfFile` per line of the old folder's record. It handles the registered-and-moved case (today's
  `RemoveOwnOld` / `RemoveOldCopy`, switched to the sums) and the orphans in the earlier default folders. It does
  not start the program it is replacing (the lead's choice: a matched `.iss` copy, not a verb).
- **The program**, at its start: the kit helper does the same for orphans the Setup didn't see. Examples: an
  install made before this rule (the next start after an update), or a folder only `rebuild-program.txt` knows.
  A folder it can't write (an all-users folder for a standard user) is said once and retried at each start (MW3's
  `note_left`/`retry_left` shape). Nothing is retried after the folder is gone.
- On Mac and Linux the helper runs but finds nothing in practice (no Setup marks or uninstallers). Its core is
  portable and tested on the Mac.

## 6. The kit helper (bt dev 3)

`rekit/old_install.h`:

```cpp
struct OldInstall { std::string dir; bool removed = false; std::vector<std::string> kept; std::string error; };
// The candidates (section 4) cleared by the rule (section 3): what was removed, what stayed and why.
std::vector<OldInstall> clear_old_installs(const OldInstallGame& game, const std::string& own_dir);
std::string old_install_words(const OldInstall& r, const std::string& title);  // section 3's words
```

`OldInstallGame` holds the earlier default folders, the AppIds and the record-less known-files table. A small Windows-only
part reads the uninstall keys (both views, both roots). The `.iss` pass follows the helper line for line.

As written (bt dev 3, 2026-11-29): `OldInstallGame { key, folders, user_folder, app_ids, known_names, registered }`
(`user_folder`: its `rebuild-program.txt`'s folder is a candidate too; `registered` stands in for the registry in
checks); `OldInstall` adds `by_name`, `retry` and `skipped` (record lines not followed). `old_install_said(r)` is
whether the screen speaks (something stayed, a retry waits, an error); `old_install_log(r, title)` is the log's
line (the words, "by name and sum: no record", each skipped line). `registered_install_locations(app_ids)` is the
Windows reader. Details the `.iss` pass matches:

- The record is read **line by line**: a line that isn't `<64 hex>  <path>` is skipped and said, never the whole
  record refused; each path goes through `SafeRel` (`\` read as `/`; absolute, a drive or any `..` skipped).
- A record that is there but **can't be opened** (locked, no rights) leaves the folder whole and is said ("couldn't
  be cleared: its record ... can't be read"), once on the screen as a retry is (the said-file) and in the log every
  start until it reads; never taken as empty, never the table.
- **The player's folders** (2026-11-29, the lead's guard): a record line, or a known name, whose first part is
  `install/` (always) or a folder the game names as the player's (`OldInstallGame::players`: `mods`, `saves`, ...),
  compared without case, is skipped and said ("in install/, the player's"), its file never removed even when the
  sum matches. "install/ is never deleted" no longer rests on records not naming it.
- **Links and junctions** (any reparse point) are never followed: the folder itself, and every part on the way to
  a record's file (that line is skipped, "a link, not followed"). A link stays and is listed.
- A file is removed only when it is a regular file whose SHA-256 is the line's (for a record-less release, one of the known-files table's sums for its name).
  A removal refused for want of rights sets the retry, and then nothing else goes: the record, `unins000.*` and the
  mark stay so the next start finds the folder again.
- Otherwise the record, `unins000.exe/.dat/.msg` and the mark go, then **every folder the record names that is now
  empty** (deepest first: one an earlier partial run emptied goes too), then the folder if it is empty.
- Skipped as no candidate: another game's mark; a Setup's folder with no record when the game has no known-files
  table, since there is nothing to go by; a folder that is this install's, around it or inside it.
- What stayed is listed with '/' between folders; a top-level folder the record never names is one entry
  (`mods/`, `install/`).

## 7. Tests: one table for both sides

Each fixture is a folder built from a list, and each one runs through both the helper (kit tests on the Mac, then
on Windows through bt dev 2) and the `.iss` pass (Setup twins with stand-in AppIds on the PC, including the
restricted-token normal-user run), with the same expected results:

| Fixture | Expected |
|---|---|
| record + `unins000.*`, every sum matches | folder gone |
| one file changed | it stays, said; the rest gone |
| a save, a cfg, a mods folder added | they stay, said |
| the player's saves or cfg in the old folder (a release that kept them beside the program) | the carry-over takes them first where the game has one; else they stay, said |
| an original's DOS save in a marked `install/` (mw1r, chi) | it goes with `install/` in the settle step (`import_dos_saves`, `bring_dos_saves`) |
| an orphan with a marked `install/` | `install/` moved by the game's settle step, the rest cleared |
| a marked `install/` that settle couldn't take | it stays, said; the rest cleared |
| record + mark, no `unins000.*` (a zip copy that has run) | untouched |
| it is a registered `InstallLocation` | untouched |
| it is this install's folder | untouched |
| a link in it, or `D` itself a link/junction | link not followed; `D` untouched |
| a record line leaving the folder (`..\x`, `C:\x`) | line skipped, said |
| read-only (all-users, standard user) | said, retried next start |
| record there but unreadable (locked, no rights) | untouched; said |
| record-less (mw1r 1.0.x, MW3/PM/Remake before their records) with `unins000.*` | files whose sum the table lists for their name gone, an edited one stays; said "by name and sum" |

Breaks: sums ignored (a changed file goes); the Setup proof ignored, or the mark taken as proof (a zip copy cleared); the registry check
ignored (a registered copy cleared); links followed.

## 8. Order

1. bt dev 3: the helper and its tests (kit), with the Windows run. At each start the game's settle step and
   carry-over run before it.
2. bt dev 1: MW3, PM and the Remake: each start calls the helper (with words and a retry); MW3's and PM's
   `RemoveOwnOld` switched to the sums and the Setup proof; `TidyOldDefault` kept; the Remake's `.iss` gets the
   pass (its earlier default list starts empty: one default so far, but the orphan case still applies).
   bt dev 3: the same for mw1r, chi and chr.
3. The Setup twins (bt dev 2) run the table on the PC for all six.
