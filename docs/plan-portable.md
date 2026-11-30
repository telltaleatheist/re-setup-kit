# Portable mode (plan, 2026-11-29)

The decision: every Windows zip (each game's and the launcher's) ships `portable.txt` beside the program, and
the Setups never do. A copy with it keeps everything in its own folder: the original game's files, settings,
pilots, saves, mods and logs, plus the launcher's family record and catalog cache. It writes nothing to the user
folder or the registry and makes no shortcuts. Mac and Linux are unchanged for now.

## The rule

1. **Portable** means a file named `portable.txt` sits beside the running program (the exe's folder) on
   Windows. Its contents don't matter (the zip's says what it is for). On Mac and Linux the file is ignored.
2. **The data folder** of a portable copy is `<program folder>\user`. Saves, settings, pilots, mods and logs go
   there, plus the kit's own user-folder files (`rekit-updates.txt`, `setup-hint.txt`, `setup-kit-live.json`).
   The original game's files stay where every copy keeps them, `<program folder>\install`. A subfolder, not the
   program folder itself: the record check, CHECK MY FILES and an update's foreign-file check then never see a
   player's file, and `user` and `portable.txt` are on every update's `stay` list.
3. **Can't be written** (a zip unpacked into Program Files, a read-only share): the copy uses the usual user
   folder and says so once, in the start note and the log: "portable.txt is here, but this folder can't be
   written: your files are kept in <user folder> instead."
4. **Saves come in once.** At the first portable start, when `user` holds none of this game's saves and the
   usual user folder does, they are copied in, never moved, and said once ("Your saves from <user folder> were
   copied here; the originals are where they were."). A mark in `user` (`portable-copied.txt`: from where,
   when) keeps it to once. What counts as saves is each game's list (MW3: pilots and saves; mw1r: its .SAV
   files; and so on). Settings aren't copied, so a portable copy starts on its own defaults; that's the open
   point (c) below.
5. **Nothing outside it.** A portable copy never:
   - writes the family record (`battletech-root.txt`) or the settings root under `%APPDATA%`;
   - moves a user folder across (`family_move`) or follows the data-folder pointer;
   - clears old installs;
   - reads or writes the registry.
   The launcher's record and catalog cache go into its own `user`.
6. **The launcher.**
   - A portable launcher's family root is its own folder (the zip's top folder `BattleTech`).
   - The games it installs there get `portable.txt` too, since each one is unpacked from its zip.
   - It updates itself and them in place from the zips (the existing `install_portable`), keeping `portable.txt`
     and `user`.
7. **A Setup over a portable copy**: a Setup never ships `portable.txt`, and an install into a folder holding
   one is refused (the foreign-folder rule already refuses a folder with files that aren't ours). That's the open
   point (d) below.

## The kit (rekit/portable.h)

- `kPortableMark` (`portable.txt`), `kPortableData` (`user`).
- `Portable portable_mode(const std::string& program_dir)`:
  - Windows: on when the mark is there and `user` can be made and written;
  - off with `why` when the mark is there but it can't be (rule 3);
  - off elsewhere.
  - `REKIT_PORTABLE_ANY_SYSTEM=1` in a test build (rekit_test_build) checks it on the Mac.
- `use_portable(const Portable&)`, set once at start: `user_data_base()`, `family_settings_root()` and the
  family record's path follow `user` (rule 5). Each kit function that writes outside the program folder checks
  it: old installs, `family_move`, the record writer.
- `PortableCopyIn copy_saves_in_once(const std::string& user_folder, const std::string& data, const
  std::vector<std::string>& saves)`, with its note (rule 4). Copies by `copy_folder` (checked); the mark is
  written last.
- `portable_note(...)`: the start note's line, in the game's words.
- Every update's `stay` gets `portable.txt` and `user` (the kit's update code).

## Each program

Each program asks `portable_mode(program folder)` first, where it picks its user folder now:

| Program | Where | Saves list |
|---|---|---|
| Launcher | mw3-re `launcher_folder.cpp` `usual_folder` | (none; its record and cache) |
| MechWarrior 3 | mech3-re `data_folder_start.h` `usual_folder` | pilots, saves |
| Pirate's Moon | mech3-pm-re, the same | the same |
| MW1 Remake | mech1-remake-re, the same | its saves |
| MW1 Rebuild | mech1-re `Setup.cpp` `pref_folder` (+ `SDLBackend_Main.cpp`) | its .SAV files |
| Inception Rebuild | inception-re `setup.cpp` `pref_folder` (+ `sdl_setup.cpp`) | Game1-6 |
| Revenge Rebuild | revenge-re `Setup.cpp` `pref_folder`, `game_paths.cpp` | its saves |

Each zip's packaging adds `portable.txt` (its text: what the file does, and that deleting it makes the copy use
the usual user folder).

## Tests

- Kit, on the Mac under the test sandbox with `REKIT_PORTABLE_ANY_SYSTEM`: on, unwritable, copy-in once, never
  moved, said once, the record and settings root following `user`, `stay` keeping it.
- Each program: a start from a folder with `portable.txt` writes nothing outside it (a sandbox HOME and APPDATA
  watched, as the isolation tests do).
- On the PC (the twin night): each zip unpacked, started portable, then unpacked into Program Files
  (unwritable: the fallback), then updated in place.

## Open points (the lead's)

- (a) `user` as the data subfolder's name (or `data`, or the program folder itself).
- (b) Mac and Linux: ignored for now (Owen). A Mac app can't write inside its signed bundle anyway, so a Mac
  portable folder would sit beside the .app.
- (c) Settings: not copied in (rule 4). Saves only, or saves and settings?
- (d) A Setup into a folder holding `portable.txt`: refused (as now, by the foreign-folder rule), or install
  over it and remove the mark?
- (e) Order: kit, launcher, MW3, PM, Remake, then mw1r, chi, chr (the last three need the kit re-pin first).
