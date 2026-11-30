# re-setup-kit: design

The shared "find your game files" kit for the -re games (Owen, 2026-11-21:
one setup kit for Mac, Windows and Linux). Every game, started on its own,
finds or takes the player's original files the same way, and the launcher
drives the same code through each game, so there is one setup to maintain,
not one per game.

## What it is for

- A player starts any game (mech3-re, mech3-pm-re, mech1-remake-re,
  mech1-re, inception-re, ...) without the launcher. With no game files
  found it opens the setup screen: point at an installed copy, the disc or
  its drive, a disc image (.iso, .cue/.bin), or any of those inside an
  archive (.zip, .7z, .rar, .tar...), at any depth. Nothing is unpacked or
  installed by hand.
- From a disc, an image or an archive, the game is installed into a folder
  the player chooses (default: the common games folder), never by running
  the original's Windows installer.
- The launcher asks each game what it has (`--status`) and asks it to set
  itself up (`--setup`). It never carries a game's recipe.

## The rule

The kit knows no game. Nothing in it names MechWarrior or Inception; a game
describes itself through its **recipe** (below), which lives in the game's
own repo. Anything that is true of every old PC game (archives, disc images,
CD audio, InstallShield cabinets, safe paths, free space, the system's
pickers) is the kit's.

That holds for what a player sees too (Owen, 2026-11-21: the same screen
serves MechWarrior 3, Pirate's Moon, MW1 and Inception). The setup screen
carries no "MW3 Rebuild" or any game's name, art or wording of its own: its
title and badge come from the game's **theme** (part of the recipe), and its
sentences name the game through the recipe ("Find MechWarrior 1's files",
"Copied into ..."). Everything else is one look in every game (2026-11-28:
a game's own colours, fonts, art and sounds are not used, `one_look`; a
badge keeps its own shape and should be a square emblem). That look is the
launcher's, the kit's default (2026-11-27, `rekit/sdl/theme.h`): dark slate panels with #3c4552 edges, the amber
accent #f2a51f, light words on #20262f buttons, Saira Condensed Bold and
Medium (OFL) and the launcher's click and hover sounds, built into
`rekit_sdl` (`assets/`, THIRD-PARTY). The same Theme draws the menu over a
running game (docs/plan-in-game-menu.md).

## Layers

1. **core** (C++20, no SDL; libarchive, zlib, liblzma):
   - sources: walking whatever was picked (folder, file, archive in archive,
     disc image) into a list of what it holds, read forward once;
   - archives (libarchive: zip/zip64, 7z, RAR4/5, tar and compressions,
     ISO 9660), raw CD sectors as 2048-byte data (`cooked_sectors`);
   - cue sheets and their CD audio as `trackNN.wav`;
   - InstallShield 5 cabinets (DATA1.HDR/.CAB), read in place, MD5-checked;
   - plain ZIP (self-extracting stubs too) and raw deflate;
   - staging: an install written to `<dir>.new` and renamed, a failure or a
     cancel leaving nothing; free-space checks; `safe_relative` paths;
   - the install search: registry values, default folders, Wine, Proton,
     Lutris, CrossOver and Whisky prefixes, beside the program;
   - the `--status` JSON and the `--setup` result.
2. **sdl** (SDL3): the system's file and folder pickers (never opened in a
   run no player is at), helper programs started with piped output, the
   setup screen itself (its own font and drawing, no game engine). It
   builds against SDL 3.2 or later; 3.4 is recommended (2026-11-28: a 3.4
   name is used only where 3.2 has another way, as the update helper's
   working folder, which the swap script also sets itself).
3. **recipe** (in each game's repo, against the kit's interface).

## The recipe

What a game tells the kit, roughly:

```cpp
namespace rekit {
struct Recipe {
  std::string id;      // "mech3", "mech3-pm", "mech1-remake", ...
  std::string title;   // "MechWarrior 3", for the screen's words
  // An installed copy: is this folder the game, which version, what is missing.
  std::function<Identity(const Folder&)> identify_install;
  // A disc or image: is this file list (an installer's, a disc's) the game.
  std::function<Identity(const FileList&)> identify_disc;
  // Installing a found disc into `out_dir` (most games: the kit's cabinet
  // reader plus a file list; a game may supply its own).
  std::function<Result(const Found&, const std::string& out_dir, const ProgressFn&)> install;
  // Where its installer wrote, for the search (registry keys, folder names).
  SearchHints search;
  // Work after the files are found, once: movies, a patch, our own data.
  std::vector<FirstRunStep> first_run;
  // Other games it needs (the MW1 remake: MechWarrior 3 and Pirate's Moon).
  std::vector<std::string> needs;
};
}
```

The setup screen's recipe (`rekit::sdl::Game`) may also carry `recognise`: when the
kit's walk finds no copy in what the player picked, the screen asks it what the pick
is, and shows its one sentence, as plain text, instead of "No copy of <title> was
found in <pick>." (Inception names its Amiga, C64 and Apple II copies this way, which
the kit can't read.) An empty answer, a throw or no hook keeps the kit's sentence.

`find` goes further: when the walk finds no copy, the screen asks it for one (a
`Found` the recipe's own `install` understands: Inception's Amiga disk image) and
offers it like any find. With it set, a picked file of no kind the kit knows is asked
about itself before its folder. `pick_words`, `find_sub` and `find_show` are the
screen's words for what to pick. A game that sets none of these has the screen as it
was.

## The launcher contract

Each game program answers:

- `game --status`: one JSON object on stdout, exit 0, nothing on screen.
  ```json
  {"kit": 1, "game": "mech3", "version": "1.2.2",
   "files": {"state": "ready", "where": "/path", "data": "1.2"},
   "first_run": {"pending": ["movies"]},
   "needs": []}
  ```
  `state` is `ready`, `missing` (nothing found) or `incomplete` (found, with
  `missing` listing what).
- `game --setup`: opens the setup screen; exit 0 when the game is ready,
  1 when the player cancelled, 2 on a failure (the reason on stdout as JSON).
- plain `game`: plays, opening the setup screen first when its files are
  missing.
- `game --setup --describe | --search | --look <pick> | --install <pick>
  [--folder <dir>]`: the same setup without a screen (`rekit/sdl/setup_serve.h`,
  2026-11-24), for a launcher that shows it on its own screens. JSON lines on
  stdout, `done` on the last; a `cancel` line on stdin stops it. The recipe
  stays the game's. A game that answers these says `"setup": 1` in its status
  (`Status::setup = kServedSetup`); a launcher starts any other plain, as
  before. One that also answers `--shared` (its recipe lists source_files)
  says `"setup": 2` (`kServedShared`); a game fills it with
  `rekit::sdl::served_setup(game)`. A launcher sends only the verbs a game's
  status names (2026-11-28): every release before this one started the game
  on `--setup --shared`. From now on any other `--setup --<verb>` (one this
  kit does not know, or a known one missing its pick) is answered done, not
  ok, "not a setup this game answers", exit 2, never the screen or the game;
  only no word, a start option (`kPlayOptions`' and `--with`) or
  `--then-play` (the in-game menu's CHANGE) first opens the screen. The game saves the returned `install_dir` as after its setup screen.
- For a launcher that starts and sets up every game this way (2026-11-25), each
  optional and left out when a game has nothing to say:
  - the status's `notes` (sentences for the player before playing), `user`
    (the game's user folder) and `play` (`kPlayOptions`: it takes
    `--windowed`, `--window WxH`, `--nosound`, `--hidden`, `--write-dir` and
    `--ready-file`, so a launcher may close at its first frame);
  - `game --setup --copies` (a line for each copy of the game on this computer:
    its folder, data version, whether it is in use, what it lacks),
    `--add <pick>` (what a disc holds that the files in use lack, added) and
    `--first-run <step>` (a pending step done now, with progress). A recipe
    answers them through `Game::copies`, `add` and `first_run`; without the
    hook the answer is "not a setup this game answers".
  - (2026-11-26) the status's `notes_once` and `files.lacks`. `notes_once`: N
    means the first N `notes` are shown once until they change (the launcher
    keeps a hash of the N it showed), the rest every time; left out, 0, every
    note every time. `lacks`, with `ready`: what the files in use lack and play
    without, in the words a `--copies` row's `missing` uses ("music",
    "movies", ...), which a game fills from the same code. `missing` stays
    what keeps a game from being ready; the two are never mixed.
  `kStatusVersion` stays 1: no field changes meaning, and a launcher that knows
  none of these reads a game that sets them as before.
- `game --update --to <tag>` (2026-11-28, G3; `rekit/sdl/update_serve.h`): a
  copy the launcher must not write over (one the game's own Setup installed,
  or one the player unpacked) updated at the launcher's asking. A game that
  answers it says `"update": 1` in its status (`kServedUpdate`, from
  `served_update(src)`). The launcher keeps its own swap for copies it
  installed; those are refused here ("update it from the launcher").
  - The game trusts only `<tag>`: its own check (the signed catalog's homes, a
    SHA256SUMS signed with the game's keys) must find that tag as the newest
    release and newer than itself, or it refuses with the reason. Then UPDATE
    NOW's steps: the backup, update.log, the update note, the swap by kind,
    never a restart (the launcher starts the game).
  - JSON lines on stdout (`UpdateMessage`): `{"done": false, "step":
    "download", "fraction": 0.42, "got": 123456, "words": "..."}` for
    `check`, `download`, `backup`, `install`; the last `{"done": true, "ok":
    true, "version": "1.4.0"}`, or `"pending": "setup"` / `"folder"` (Windows:
    the kit's helper finishes it once the game has ended), or `"ok": false`
    with `why` (a player's words) or `cancelled`. A `cancel` line on stdin
    stops it before the install. Exit 0 done or handed over, 1 cancelled, 2
    refused or failed. The game's own log lines go to stderr.
  - After a hand-over the launcher waits for the helper's script (`helper` on the
    last line, kUpdateScriptName: it removes itself last, finished or not), never
    starting the program the helper is replacing (a running copy fails the folder
    swap and can fail a Setup's file replace), then asks `--status` once. A game
    whose line has no `helper` is asked `--status` every 2 s instead: the version is
    the tag's, done; `update_failed` (a player's words, "The update did not
    finish.") says the helper or the Setup did not finish; neither in 10
    minutes, "not finished yet". The helper's failure note
    (`rekit-update-failed.txt` in the kit's update folder; the Setup's exit
    code when it is not 0, so a declined permission prompt too) is what
    `update_failed` reads, read only: the next start logs and removes it, and
    `--update` clears a stale one first. A status without `update_failed`
    says nothing (unknown, never failed); an older launcher ignores both keys.
  - Counted once, by the game's next start, with `launcher=launcher` (the
    note's `agent`); the launcher sends no count of its own.

Settings stay each game's own (its write folder and config); the kit reads
and writes only through the recipe's callbacks.

## Original files (2026-11-26)

A game may name a catalog where its original files can be downloaded.
Nothing is fetched unless the catalog lists a source and the player asks.

- **The first start does it alone (2026-11-27, docs/plan-in-game-menu.md
  section 1).** A fresh setup (no files in use) searches this computer
  first. A copy found is used at once: looked at and installed in a small
  window (what is coming, its size, the progress, CANCEL and USE MY OWN
  COPY INSTEAD), with no question. A copy with something to say (its files
  missing or damaged, an unknown edition: the recipe's `asks_first`, else
  a find with no version) stops on the confirm screen in the setup window
  instead, with the game's words for it: it may still be usable. None found, the catalog's download
  starts at once in the same small window, then installs. A failure, a
  cancel, the link or no source opens the setup window (an ordinary
  window, never fullscreen, so the system's pickers behave) on GAME FILES:
  FOUND ON THIS COMPUTER (USE THIS), USE MY OWN COPY (PICK A FILE, PICK A
  FOLDER, SEARCH AGAIN) and DOWNLOAD THEM. A game that already has its
  files never opens the setup at all.
- **A test run has no network (2026-11-27).** `RE_KIT_TEST=1` (a game's
  test runs set it): no catalog is asked and `fetch_url` refuses any
  address but file:///, before curl.
- **Two lists.** An entry's `"original"` sources come first, in order (the
  original download, such as a disc image), then its `"compact"` ones: a
  smaller repack of the same files that only newer games read. A compact
  source may give `"game_min"` (a dotted version); it is skipped unless
  `Game::version` (the program's version or release tag, `pm-v1.2.12`
  read as 1.2.12) is known and not lower.
- **A slow source is left for the next (2026-11-29).** Each source is
  tried in turn, and curl still gives one up when it stalls
  (`download_slow_*`). While a later source is listed, `fetch_original`
  also leaves one that is too slow or would take too long
  (`rekit/slow_watch.h`, the same rule for the launcher's own fetch). After
  `download_switch_after_seconds` (60) from its first request, its speed
  is the average over the last `download_switch_window_seconds` (30, at
  most the grace). Under `download_switch_bytes_per_second` (256 KB/s), it
  is too slow. At that speed, if it would end after
  `download_switch_max_seconds` (20 min) from its first request, it is
  too long: a 600 MB image at 400 KB/s moves on, and a nearly done one
  stays. 0 turns either rule off.
  - The next source is another file (the compact repack has its own bytes,
    size and SHA-256), so it starts from its first byte, and the part of
    the one left is removed.
  - The last source is never left this way.
  - The player sees the same stage words, with the next file's name on the
    second line. The log says which source was left, why and for which
    ("too slow (90 KB/s over the last 30 s, under 256 KB/s after 60 s)",
    "would take about 25 min more"), also when the next one arrives.
  - The values are in the kit's settings, clamped, so the shipped file,
    the catalog's live layer and the player's own file can set them
    (Settings below).

- **The recipe names it**: `Game::original_catalogs` (the https://
  addresses of one catalog, JSON shaped as mw3-re's `catalog/games.json`,
  asked in order), `Game::catalog_keys` (the public keys its signature must
  check against, Signed data below) and `Game::original_key` (the game's
  entry there). Any of them left empty means none is asked for, and the
  screen is as before. The kit names no catalog, key or game.
- **Only a signed catalog is read.** Each address's `<address>.sig` is
  fetched with it. The first catalog whose signature checks against one of
  the recipe's keys is used. An unsigned or wrongly signed copy is passed
  over and the next address asked, with each reason kept for the log line.
- **The entry's `"original"`** is a list of sources, the same file at each
  address, tried in order: `{"url", "sha256", "size", "name", "note"}`, at
  most four (`rekit/original.h`, `read_original`). Each address must be
  https:// with a plain host. The sha256 is 64 hex digits, the size is in
  bytes, and the name is a plain file name. One bad source and the whole
  list is not used. file:/// is taken only in checks
  (`REKIT_SETUP_ALLOW_FILE`).
- **The setup** asks the catalog on its own thread at the start, and the
  setup window stays usable while it waits. Only when the entry lists
  sources does DOWNLOAD THEM offer DOWNLOAD, with the first source's `note`
  and size. A catalog that doesn't answer, has no entry, or lists nothing
  says no download is available, with one log line (`original: none
  offered: ...`).
- **Starting it is the player's consent** (the first start's, or
  DOWNLOAD): no further question.
  "GETTING THE ORIGINAL GAME FILES" shows the progress and a CANCEL. The
  system's curl fetches each source in turn (`rekit/sdl/setup_original.h`),
  HTTPS only (redirects too), into `<temp>/rekit-original-<id>/<name>`. That
  folder is made with the kit's mark, `rekit-original-download.txt`, and a
  folder of that name without the mark that holds anything is never written
  to. A file of the wrong size or SHA-256 is deleted and the next source
  tried. The first good one is looked at exactly as a pick of that file
  would be, then installed at once into the default place, with no "Use
  these game files?" (the press was the go; 2026-11-26). Another folder
  stays a pick's (then CHANGE FOLDER).
- **The file is deleted** once it is installed, refused, passed over (BACK,
  pick other files) or the screen closes. The folder goes with its mark once
  nothing else is in it.
- **The launcher** does the same for a game it installs, before any screen.
  It reads the catalog it already has, fetches with the same checks into a
  marked folder of its own, and hands the file to the game's served
  `--setup` (`--look`, then `--install`), as PICK A FILE does (mw3-re
  docs/launcher.md, Games on demand). A game run by the launcher therefore
  needs nothing beyond its served setup.

### Original files two games share are fetched once (2026-11-28)

The MW1 Remake (`mw1`) and MW1 Rebuild (`mw1r`) take the same 1989 zip: the
same url and the same SHA-256 in both catalog entries. Whichever game gets it
first, the other never downloads it again. The same goes for any later shared
source.

- **The record.** When an install succeeds from a file whose SHA-256 is one
  of the sources the game lists (`source_files`), whether the setup's own
  download or the launcher's handed to `--setup --install`, the kit writes
  `rebuild-source.txt` into that install folder. It is UTF-8 `key=value`:
  `sha256=<the source's>`, `name=` and `at=`, beside the
  `rebuild-files.sha256` the install already writes into the folder the kit
  gave it (`default_out` or `L/install`). An install from a player's folder,
  or into another folder, writes no record.
- **Before any download** (the fresh setup's, DOWNLOAD THEM's, and the
  launcher's), `copy_shared_original` looks for another family game whose
  install came from one of this game's catalog sources:
  - **Where it looks:** each marked game folder in the family root (the
    record's and the default; `family_root.h`), its `install/`; and each game's
    user folder in the family settings root, its `install/` (every install
    before the family folder).
  - **What it takes:** only an `install/` holding a `rebuild-source.txt`
    whose sha256 is one of this game's sources, in a folder that is not this
    game's own. Nothing else is ever a source
    to copy.
- **The copy:**
  - The files go into `<L>/install.part`, made fresh. The kit's mark comes
    first, and an unmarked `.part` that holds anything is never written to.
    When everything is in and checked, the folder is renamed to
    `<L>/install`, so an interrupted copy never looks complete. The mark
    stays until the rename is done and comes out of `<L>/install` after it:
    a kill at any point leaves a marked `.part` or a marked `install`, which
    the next try knows as the kit's own and makes again. The source is
    only read, never written.
  - **Real copies:** each file is read and written as bytes, with no
    hardlink, no symlink and no clone (not even an APFS copy-on-write
    clone: `std::filesystem::copy_file` may clone on a Mac, so it isn't
    used). Two games then never share a file, and uninstalling either
    leaves the other whole.
  - **The check, against this game's own list:** the copy runs only when
    the receiving game's recipe carries `source_files` for that source: the
    name, size and sha256 of each file the source unpacks to. No other
    install's record is a trust anchor. Without the list the game downloads,
    as before. Games sharing a source ship the same list, generated once from
    the catalog's file by the kit's `tools/source_files.py`, so both lists
    come from one run. Hashes and sizes are not game material.
    - The list is what each game's install of the source holds, at the same
      paths: the zip's files, with the one top folder they all share left
      out, or (`--program BTECH.EXE`) those under the folder holding the
      game's program, less what the installs never take (`--leave-out`). `tools/source_files.py --check <list> <install>` on a fresh
      install made by each game confirms it; a game whose install lays the
      files out otherwise never matches and always downloads.
    - Every listed file is copied, hashed as it is written, and its size and
      sha256 must match the list; the copied result must also pass this
      game's own find rules (`find_source`), as a pick would.
    - On any mismatch, a missing or unreadable file, a source folder gone
      part way, or the rules refusing it, the `.part` folder is removed and
      the setup downloads as before. The reason goes in the log (`original:
      shared copy not used: ...`).
  - Then this game writes its own `rebuild-files.sha256` and
    `rebuild-source.txt` (adding `copied_from=<folder>`), and counts as set
    up. The setup's small window shows it as COPYING, with progress.
- **A player's own copy is never copied.** A copy the player installed or
  picked is read in place by each game that finds it: recorded as that game's
  found folder, exactly as its own search would, never copied into
  `L/install` and never written. Copying applies only to a family game's own
  `install/`, as above.
- **The launcher** has no game's list, so it asks the game: `--setup --shared
  [--folder L]` (served, rekit/sdl/setup_serve.h) runs the same copy into
  `L/install` and answers ok and where, or why not ("no other game holds
  these original files"). On a failure the launcher downloads as before and
  hands the file to `--setup --install`, whose install records the source. The launcher and the game behave the same, and the
  file is fetched once whichever side gets there first.
- **Checks:** a recipe without `source_files` never copies; a match copies;
  a source of another sha256 downloads; a
  corrupted file downloads; the source vanishing part way downloads (nothing
  left in `L`); a player's copy is read in place, not copied; an
  interrupted copy leaves only the `.part`, which the next try clears.

### Other games a game needs (2026-11-28)

The MW1 Remake plays on MechWarrior 3's and Pirate's Moon's original files as
well as its own (the 1989 game's). Started on its own, it gets everything
itself, and the setup window appears only when something fails or the
player declines. Under a launcher nothing here runs: the launcher gives the
other games with `--with` and installs what is missing through its own needs
flow.

- **`Game::needs`**, one entry for each other game, in order. Each gives:
  - `key`: its catalog entry ("mw3");
  - `title`: "MechWarrior 3";
  - `folder_name` and `folder_key`: its game folder's name and mark
    ("MechWarrior 3", "mw3"), as that game's own setup makes them;
  - `user_folder_name`: its user folder in the family settings root;
  - `find()`: where its files are now, or "". The game looks wherever that
    game's files may be: the saved and given paths, the family root's marked
    game folders' `install/`, the user folders' `install/`. The kit then also
    looks in that game's own two places below (`<root>/<folder_name>/install`
    and its user folder's `install/`) before any download, so a copy made
    earlier by that game's own setup, the launcher or an earlier run is
    always reused, never downloaded twice;
  - `accept(pick, &why)`: whether a picked folder is a copy it reads;
  - `install(found, out, progress)`: that game's own installer, for a disc,
    image or download (the game's code for that game, as its served
    `--install` runs it);
  - `version`: the version of that game's code the game carries, for the
    catalog's compact sources.
- **Found copies are read in place.** A copy `find()` or a pick names is used
  where it is and never copied. MechWarrior 3's and Pirate's Moon's files
  (625 MB and 323 MB) are not worth duplicating, so the shared-originals copy
  above is only for small sources, such as the 1989 zip.
- **Missing ones are downloaded, after one question.** After the game's own
  files (the fresh setup above, unchanged), the small window asks once for
  everything missing that the catalog offers: "MechWarrior 1 Remake also
  needs MechWarrior 3's and Pirate's Moon's game files. Download them?" with
  the total size, DOWNLOAD and NOT NOW. The launcher asks the same question.
  - Each need's first source that comes whole and matches is installed.
    Sources are fetched one after another, with the same checks, temp folder
    and progress as the game's own ("GETTING MECHWARRIOR 3'S GAME FILES",
    1 of 2), and each file is deleted once installed.
- **Where they go.** Into that game's own place, so the rebuilt game,
  installed later, reads them in place: `<family root>/<folder_name>/install`,
  with the folder claimed with that game's mark (`claim_game_folder`). This
  is the same `L/install` its own setup and the launcher use.
  - When the family root can't be written, or a folder by that name holds
    someone else's files, they go into that game's user folder's `install/`
    (`<family settings root>/<user_folder_name>/install`), where its setup
    looked before the family folder.
  - **Atomic, and one writer wins.** The kit claims the place by making
    `<L>/install.part` (a single `mkdir`, so two writers can't both succeed)
    with its mark, the writer's process id and the time inside. The
    installer fills `<L>/install.part/install`, and when that is whole it is
    renamed to `<L>/install`. A rename over an `install/` that holds files
    fails, and the writer then re-finds.
    - A writer that finds a non-empty `install/`, a `.part` without the
      kit's mark (another setup's), or a marked `.part` whose process is
      still running, writes nothing and re-finds. A marked `.part` whose
      process is gone is a killed try: it is cleared and made again.
  - **Who relies on it.** Each install the kit makes for another game
    writes `rebuild-files.sha256`, `rebuild-source.txt` and
    `rebuild-users.txt` (one line per game that relies on these files:
    `mw1`). That game's uninstall question and the launcher's remove read
    it to name the other games that use these files ("MechWarrior 1 Remake
    uses these files too"; the answer still defaults to No). The game never
    writes into another game's folder in any other way, and never into a
    copy it found.
  - **Scope.** The needs go into the same scope as the game's own install:
    a run for one user uses that user's family root, and never writes into
    an all-users root (a recorded root with `scope=all`, or one it cannot
    write). It never asks for rights; it falls back to the user folder.
  - **On a Mac** such a folder holds only `install/` and the mark. When that
    game's app is later dragged in or moved there (`move_mac_app_into`), the
    folder is its own: marked for its key.
- **The window, only after a failure or NOT NOW.** It opens on a section
  WHAT <GAME> NEEDS with one row each: the game's own files first, then each
  need.
  - A row shows FOUND and where, or MISSING and why (not downloaded, a
    checksum mismatch, offline, declined).
  - Its buttons: RETRY first after a failed or declined download (DOWNLOAD
    when none was tried), then SEARCH AGAIN, PICK A FOLDER and PICK A FILE (a
    disc, image or download, installed into its place as above). GET IT
    FROM THE LAUNCHER is an extra choice when a launcher is beside the game.
  - The own row's actions are the GAME FILES section's, as before.
  - PLAY is enabled only when every row is found, and the status line names
    what is still missing.
- **`SetupResult::needs`**: each need's folder, in order (the game saves them
  as it saves `--with`'s). A game without needs sees nothing new.
- **Checks:**
  - everything found shows no window;
  - a missing need is asked once and installed into the family folder, marked;
  - the root unwritable falls back to the user folder;
  - NOT NOW, a download failure and a mismatch each open the rows with RETRY first;
  - a pick is read in place, or installed when it is a disc or download;
  - PLAY stays off until every row is found;
  - a found copy is never copied;
  - two writers: the second writes nothing and re-finds, and a killed
    try's `.part` is cleared;
  - the users record is written;
  - a per-user run never writes into an all-users root;
  - a Mac app moves into a folder made this way.

## Signed data (2026-11-26)

`rekit/sign.h` checks Ed25519 signatures (RFC 8032) with Monocypher 4.0.2
(`third_party/monocypher`, CC0 or BSD 2-clause, THIRD-PARTY.md). It is the
family's one copy of that code: mw3-re's launcher checks its catalog and
each release's SHA256SUMS with it too.

- **A signed file** is published with a detached `<file>.sig` beside it.
  The `.sig` holds one or more lines of 128 hex digits, each a signature of
  the whole file's bytes by one key. Keys are 64 hex digits.
- **Several lines are for moving keys.** While a new key comes in, the file
  carries the old key's signature and the new one's. Programs that know
  either key take it, and the old line is dropped once every copy knows the
  new key. A game's recipe lists its keys. mw3-re's launcher also learns a
  catalog's `next_keys` (docs/launcher.md there); the kit has no cache to
  remember them in, so a game relies on the lines.
- **The kit never signs.** The private key is kept outside every repo.
  mw3-re's `tools/package/sign.py` signs, with the key's path in an
  environment variable. The checks sign with test keys only
  (`tests/test_keys.h`, seeded from one byte).
- **Fresh copies.** A catalog and its `.sig` are asked with
  `Cache-Control: no-cache` and `Pragma: no-cache` (`fetch_url`'s `fresh`),
  so a proxy between serves no stale copy: a site may mark its static files
  good for years. A game's files are downloaded without them (their SHA-256
  is in the signed catalog).

## The menu inside a game (2026-11-27)

`rekit/sdl/game_menu.h` is the setup menu over a running game
(docs/plan-in-game-menu.md, step 2b). The game makes one `GameMenu` at its
start from a `MenuHooks` it fills in and its `Theme` (theme.h), and calls
it in two places in its loop:

- **`event(e)` for every SDL event, first.** The game's own events reach it
  through `hooks.deliver`, at once and in order. F1 of the keys
  (Shift+Alt+F1, Cmd+Shift+F1 on the Mac) never reaches the game, down or
  up. Shift and Alt (Cmd) do reach it at once, as every key does, because
  a game may bind them alone (sprint, a held fire mode) and a delay would
  show in play. As the menu opens, everything the game holds down (those
  modifiers, a movement key, a mouse or pad button) gets its up sent to
  the game, and the real ups and key repeats that follow are the kit's.
  Whatever goes down in the menu stays the kit's after it closes. Held
  keys never stick on either side. Esc closes the menu. While it is open,
  the menu keeps all input; window, device and quit events still reach
  the game.
- **`frame()` after the game's frame, before it is shown.** When the menu
  or the hint shows, `hooks.draw` gets the picture. That is one RGBA image
  (straight alpha) at the window's pixel size, drawn over the whole window.
  Its `serial` changes only when the picture does. The kit draws it on a
  software renderer of its own (`SDL_CreateSoftwareRenderer`), so every
  game draws it the same way, whatever it renders with: SDL_Renderer, SDL
  GPU or GL.
- **The clock.** `hooks.pause` runs when the menu opens and `hooks.resume`
  when it closes. Each game defines its own pause. A game that runs on
  under the menu even so (a network game) says so with `hooks.runs_on`,
  and the header reads THE GAME IS NOT PAUSED while it does.
- **The pages:**
  - GAME FILES: the copy in use, and CHANGE (RESTARTS THE GAME). That asks
    first, then calls `hooks.restart_for_setup`; the game closes and
    `relaunch_for_setup({"--setup"})` starts it again with its windowed
    setup. No picker opens over a running game.
  - UPDATES (step 3; see Updates below): the newest version and every
    newer version's notes, a "Check for updates when <game> starts"
    checkbox, CHECK NOW, the backup line and UPDATE NOW, which asks to
    close the game first. The section shows a count of newer versions.
  - REPORT A PROBLEM: the log's folder, with OPEN THE LOG FOLDER and COPY
    THE PATH, and OPEN THE REPORT PAGE. That page is `hooks.report_url`,
    replaced by the catalog's "report" for the game when one is read
    (`catalog_report`, `set_report_url`; https only).
  - CHECK MY FILES (step 4): the program's folder (`hooks.program_dir`)
    and the game files (`hooks.files_in_use`), each against its record,
    `rebuild-files.sha256` at its top (`rekit/manifest.h`, sha256sum's
    format). The kit writes the game files' record when it installs them
    (`install()` in setup_ops.cpp, the last stage "Recording the files"),
    the one install both the setup window (its first start included) and
    `--serve` go through.
    A game's packaging writes the program's with `tools/files_manifest.py`
    on the finished folder: on the Mac before codesign, on the app's
    `Contents/Resources` (the game's `program_dir` points there; codesign
    refuses a plain file at the top of `Contents`, and the signature seals
    `Info.plist` and the Mach-Os itself; the record is inside the signed
    .app, so writing it afterwards breaks the seal; any Mach-O in Resources
    is left out, as codesign rewrites each), on Linux before the AppImage is squashed, and on Windows before
    the zip and the Setup (`tools/files_manifest.ps1` where the package step
    has no Python: the same bytes). A folder-install update swaps the whole
    folder, so the new record comes with it. The check runs on a thread with a
    progress bar and CANCEL, and closing the menu stops it. Files added
    later (mods, saves) are not looked at, and nor are the files the
    recipe leaves out (`hooks.leave_out`). The page lists up to six
    changed or missing files and logs them all. It says when there is
    no record (a development build, an install from before records).
    Game files with no record go to the game's own check instead
    (`hooks.check_game_files`, the problems in its words). When it finds
    none, the kit writes their record, so later checks use it. A program
    folder with no record only says so. Files the game rewrites in its own
    folder (an original's config file, a high-score table) are listed in
    `hooks.rewritten`: in the record, never compared.
    It repairs nothing. It points to GAME FILES' CHANGE for the game
    files and to installing again over the copy for the program.
  - RESET SETTINGS (step 4): asks first, then copies `hooks.settings`
    (files or folders) to `Backups/<date time> settings` in the user
    folder (`rekit/backup.h`, the newest five kept), then calls
    `hooks.reset_settings`. The game resets them, in memory and on disk,
    because only the running game can. A copy that fails resets nothing.
    The page says where the copy is. Without the hook, the page says the
    game resets its settings in its own options.
  - OPEN MY DATA FOLDER: the user folder, with OPEN and COPY THE PATH.
- **The game's own entries** (`hooks.entries`, each a label and a
  callback) come after the sections. Picking one closes the menu and
  resumes the game, then calls the callback. The callback runs after the
  game has resumed, so a game whose page must open over a paused battle
  pauses again itself. An entry's `available` (null: always) is asked as
  the menu draws. While it says false, the entry is dimmed with its
  `unavailable_note` as a sub-line: the keys and the mouse still light it,
  so the note can be read, but a click or Enter does not pick it (the log
  says why). Revenge's UPGRADES opens only at certain points; MechWarrior
  3's is not reachable in a debug mission run.
- **The hint** is "SETUP Shift + Alt + F1", bottom left, for the first 10
  seconds of every start, from the launcher or not (2026-11-29: it showed
  on the first three starts only, and never from the launcher). Nothing is
  counted; an earlier kit's `setup-hint.txt` is removed once.
  `hint_starts` in the settings is its switch: 0 never, any other value
  every start. `RE_KIT_TEST=1` turns off both the hint and the keys, though a
  game's own button (`show()`) still opens the menu. The hint fades in over
  0.4 s and out over the last 0.8 s, by the clock (the game's frame rate
  does not change it); its `serial` changes only while it fades. It has no ×
  (2026-11-28: the one it had could not be clicked in the games): every
  click, on the hint included, is the game's, and it fades away on its own.
- **Sounds** play nothing under `RE_KIT_TEST`, on the setup screen and in
  the menu, so a test run's presses are silent. The kit's test runner asks
  SDL for its dummy audio driver as well (unless one is set), for every
  test and every program a test starts.
- **Keys in the menu:** Up and Down move through a column. Right goes into
  the page's buttons, and Left goes back to the sections. Enter (a pad's A)
  presses. Esc (a pad's Start) closes. A pad's B goes back, then closes.
  The mouse lights what it is over and clicks it.
- **Checks:** tests/test_game_menu.cpp, in a test host, with
  `REKIT_MENU_SHOTS=<dir>` saving each page's picture.

## Updates (2026-11-27)

`rekit/update.h` is the logic, with no network and no SDL;
`rekit/sdl/update.h` fetches, installs and restarts. A game fills in
`hooks.update` (an `UpdateSource`): its recipe (repo, tag prefix, this
program's tag, the release file it updates from), the signed catalog's
addresses and keys, the paths in the user folder that are backed up, and
for a folder install the path that marks the folder as the game's.

- **The check.** The signed catalog's `homes` (as the launcher reads
  them) are asked in order for the repo's releases. A release counts
  when it is not a draft or a prerelease, its tag is the game's, and it
  has the game's file. Every fetch is capped at 20 s. With
  `RE_KIT_TEST=1` nothing goes over the network.
- **Signed only.** An update installs only from a release whose
  SHA256SUMS has a `.sig` that checks against the game's keys, and whose
  file matches its line there. There is no unsigned fallback; without a
  signature, the page offers the release page.
- **The start-up check** (`StartUpdateCheck`, on its own thread) runs at
  most once a day. It does not run when the launcher started the game
  (`RE_LAUNCHER`), when the player unticked the checkbox, or in a test
  run. Offline it says nothing and does not delay the start. With a newer
  release it shows the corner's UPDATE AVAILABLE notice, whose keys open
  the prompt: UPDATE NOW (to the page, asking to close), NOT NOW, and
  DON'T ASK AGAIN (which unticks the checkbox). The choices live in
  `rekit-updates.txt` in the user folder.
- **The launcher's find** (2026-11-29). The launcher checks for every
  game itself. When it starts a game it knows a newer release of, it sets
  `RE_UPDATE_AVAILABLE=<that release's tag>` (`chr-v1.2.0`) beside
  `RE_LAUNCHER`. The kit takes it only under `RE_LAUNCHER`, and only as
  this game's own tag prefix and X.Y.Z, newer than this copy; anything else
  is logged and ignored. Taken, it shows the same corner notice with no
  request of the game's own. Its prompt and the UPDATES page say to update
  the game from the launcher, with LATER alone: nothing downloads. CHECK
  NOW on the page still asks for itself, as any check the player starts.
- **UPDATE NOW**, once the player agrees to close the game: download (a
  dropped connection resumes), check the signed sums, back up into
  `Backups/<date> update` (the newest five kept, `back_up`), leave the
  update note, then put the update in by install kind:
  - Windows Setup, per-user or per-machine: a hidden helper script waits
    for the game to quit, runs the new Setup silently in the same scope
    (`/CURRENTUSER` or `/ALLUSERS`), and starts the game again.
  - A Windows folder: the same helper moves the unpacked folder in.
  - A folder elsewhere, an AppImage, a Mac app (from the release's disk
    image, swapping its Contents): `swap_in` now. A helper starts the
    game again once this process has gone.
  - A folder elsewhere whose release has only an AppImage (the copy is
    that AppImage unpacked): the AppImage unpacks itself
    (`extract_appimage`: run with only `--appimage-extract` in a staging
    folder, none of the game's environment, stopped after two minutes),
    kept only when it holds the program the player started, then
    swapped in as a folder.
  - Nothing changes for an unknown or development install, a copy the
    launcher installed (the launcher updates it), or a Mac app run
    translocated (the page says to move it to Applications).
  - A folder (Windows or elsewhere) keeps what stays with it
    (`UpdateSource::stay`, default `install`: the original game's files
    beside the program, one location per game): each entry is moved
    into the new copy before the old one goes aside, and back on any
    failure. A release holding one of those names is refused. An update
    that stopped between its steps is mended at the next start
    (`mend_stay`: an entry left in `<folder>.new` or `.old` moved back,
    and logged).
  - A `<folder>.old` an earlier update left is removed at start and
    before an update when it holds the game's marker
    (`clear_stale_old`); anyone else's stays, and the update says it
    can't go on while it is there. The Windows helper never skips: a
    `.old` still there, or a move that fails, takes its failure path,
    which leaves the reason (`rekit-update-failed.txt` beside it) for
    the next start to log with its "did not finish" notice.

  The game then quits through `hooks.quit` (null pushes
  `SDL_EVENT_QUIT`).
- **The count.** The next start takes the update note and, when it is
  the version the update installed, sends the catalog's `counts` address
  with `kind=update` and `launcher=game`, as the launcher sends its own.
- **An update that did not finish.** When the next start is still the
  older version (a declined Windows prompt), nothing is counted, the
  start-up check runs whatever the day and the checkbox say, and the
  prompt says so once: UPDATE NOW, RELEASE PAGE, NOT NOW (only OK when
  offline). The note is taken either way, so the next start says nothing.
- **Only a folder that is the game's is replaced** (2026-11-28). A folder
  update replaces the program's whole folder, so before anything is
  downloaded (`update_blocked`, ahead of both the Windows script and the
  rename) the kit lists the folder's files (`foreign_files`). It refuses,
  with the release page offered, a folder with no `rebuild-files.sha256`,
  or one holding a file the manifest doesn't name. A file is allowed
  without being named when it is: under a `stay` entry; the manifest
  itself; a top-level `rekit-*.txt`; the game-folder mark or the
  launcher's `rebuild-game.txt`; or `.DS_Store`. Links are skipped (the
  manifest leaves them out, and moving one loses nothing). The first few
  strangers are named in the words and the log. Before this, a package
  unpacked flat into Downloads would have had the whole of Downloads
  moved aside and removed. `stay` defaults to `install`, `music`, `video`
  and the mark; a game adds whatever else it keeps there.
- **The kit's own update log** (2026-11-28). Each step of an update is
  also appended to `update.log` in the user folder (never beside the
  program), one line after the local time: UPDATE NOW (marked `== `),
  the download and its source with the signed sums checked, the swap (or
  the Windows swap after the game closes), the updated words with the
  backup, any failure, and from the next start "finished A to B" or "did
  not finish" with the helper's reason. A game's own log may start anew
  each time, and a restarted Mac app's output goes nowhere; this file is
  kept across the restart. It is rewritten whole through a `.new` file,
  trimmed to the last 5 updates and 200 lines (`append_update_log`,
  `trim_update_log`), and writing it never stops an update.
- **Checks:** tests/test_update.cpp (the logic), test_update_sdl.cpp and
  test_update_menu.cpp against `file:///` stand-ins signed with test keys
  (tests/update_world.h), with `REKIT_MENU_SHOTS=<dir>` saving the prompt
  and the page.

## Where a game lives: the family folder (2026-11-28)

The one reference all six games (MechWarrior 3, Pirate's Moon, the MW1 Remake,
MW1 Rebuild, Inception, Revenge) and the launcher build from.

**The rule** (decided 2026-11-22 and 2026-11-28). The player picks where a game
installs, and the pick is followed. The default is where the other games already
are. Each game has one folder, L, holding its program and the original game's
files (`L/install`). Saves, settings and mods stay in the game's user folder
(`SDL_GetPrefPath("BattleTech", "<Game>")`). Every game's folder sits in one
family folder, with the launcher at its root.

### The family folder and each game's folder

| Platform | Family root (the default) | A game's folder L |
|---|---|---|
| Windows, per-user (the default) | `%LOCALAPPDATA%\Programs\BattleTech` | `<root>\MechWarrior 3\` |
| Windows, all users (an option) | `%ProgramFiles%\BattleTech` | the same under it |
| Mac | `/Applications/BattleTech`; if that can't be written, `~/Applications/BattleTech` (logged) | `<root>/MechWarrior 3/`, holding the .app |
| Linux | `~/BattleTech` | `<root>/MechWarrior 3/` |

Game folder names, the same everywhere (the launcher's `game_folder_in` names):
"MechWarrior 3", "Pirate's Moon", "MechWarrior 1 Remake", "MechWarrior 1
Rebuild", "Inception Rebuild", "Inception Remake", "Revenge Rebuild". "Pirate's Moon" has an
apostrophe: every Setup `[Code]` string, batch script and shell command quotes
it, and each piece that builds these paths has a test with that name.

**Tests never touch the real Mac folders (2026-11-29).** The Mac default probes
the folder it picks (a file made and removed), which changed a player's real
`/Applications/BattleTech` during a kit test run. A test program links the
`rekit_test_build` target (`src/test_build.cpp`, compiled with
`REKIT_TEST_BUILD`; `rekit/test_build.h`), and in it `REKIT_APPLICATIONS`
stands in for `/Applications`, with or without `RE_KIT_TEST`. A shipped program
never links it, so no variable moves its `/Applications`. A program run under
`RE_KIT_TEST` without the test build (a game's test that starts the shipped
program, or a test target that hasn't linked `rekit_test_build` yet) gets
`/var/empty/rekit-test-applications`, which no one can write: it fails, never
touching the real folder. Every game's test target that reaches the kit's Mac
paths links `rekit_test_build`. Kit, setup and `--setup` test runs on the Mac go
through `tools/macos/test_sandbox.sh <command>`: a write under `/Applications`
or the account's real `~/Applications` kills the run (exit 137), so a test that
reaches a real install dies instead of changing it.

- The program sits directly in L, beside `install/`, for every kind, including
  a copy the launcher installs. So a copy installed either way is the same copy.
- L carries the game's mark, `rebuild-game-folder.txt` (`game=<key>`). The
  Setup writes it from `[Code]`, a game writes it on its first run, and the
  launcher writes it when it installs a game. No release ships it.
- `/Applications/BattleTech` (or any root) already holding other games'
  folders is simply the family root: a game folder inside it is made and marked
  beside them. Only a game folder by this game's name that holds something and
  is not marked is refused.
- A game never loads code from `install/`. In an all-users install, `install/`
  can be written by every user: it is made with `[Dirs] Name:
  "{app}\install"; Permissions: users-modify`.
- Only those folders (`install/`, and a game's `video/` and `music/`) can be
  written there: `{app}` itself is the administrators'. So nothing is put
  together beside them. A new copy of a folder that is there is staged inside
  it (`stage_folder`: `<out>/.rekit-stage`) and put in place there
  (`put_in_folder`): the old entries are moved aside into `.rekit-old`, the new
  ones moved up, and `.rekit-filling.txt` holds the phase. The folder itself
  is never renamed or removed, so its rights stay. A stop while staging leaves
  the old copy whole, and the stale stage is cleared. A stop after the mark is
  finished forward (`finish_fill`). The swap beside (`<out>.new`) stays for a
  folder that isn't there yet (2026-11-29).

### `rekit::game_location(program, key, name, kind)`

Every game asks this for L and uses `L/install` as its setup's `default_out`.
Checked in order:
1. **The folder holding the program carries this game's mark:** that folder is
   L. On a Mac, the folder holding the .app.
2. **By kind:**
   - **A Setup copy:** its folder (`{app}`).
   - **A zip, tarball or unpacked AppImage:** its own folder, only when that
     folder is marked (step 1) or holds nothing but the package's own files
     (those its `rebuild-files.sha256` names) plus the `stay` entries and the
     kit's files. Never by its name alone: the original game's own folder is
     often called exactly "MechWarrior 3". Otherwise (unpacked flat onto the
     Desktop, or dropped into the original's folder) it goes to step 3, logged.
   - **An AppImage, wherever it is:** `<family root>/<Game>`. A moved or
     replaced AppImage keeps its files.
   - **A Mac app, or its game folder, directly in /Applications or
     ~/Applications:** the first-run move below.
   - **Any other Mac app:** the folder holding it, only when marked (step 1)
     or holding nothing but the app plus the `stay` entries and the kit's
     files: the dmg's `<Game>` folder wherever the player put it. An app
     dragged loose into Downloads or the Desktop goes to step 3. Either way
     the app is never moved: it is the player's pick.
3. **When L can't be written:** the user folder's `install/`, as before,
   logged. A game never fails to set up because of where it was put.

### The family record: `battletech-root.txt`

It lives in the family's settings root, the parent of every game's user folder:
- Windows: `%APPDATA%\BattleTech\battletech-root.txt`
- Mac: `~/Library/Application Support/BattleTech/battletech-root.txt`
- Linux: `${XDG_DATA_HOME:-~/.local/share}/BattleTech/battletech-root.txt`

The format is UTF-8 `key=value` lines, read as plain lines (Inno Pascal:
`LoadStringsFromFile`, then split at the first `=`). Unknown keys are ignored. It
is written atomically (a temp file, then a rename):

    root=C:\Users\x\AppData\Local\Programs\BattleTech
    scope=user
    by=mw3
    at=2026-11-28

- `root` (required): the family root last used.
- `scope`: `user` or `all`.
- `by`: who wrote it: `launcher`, `mw3`, `pm`, `mw1`, ...
- `at`: an ISO date.

**Read** for every default: the Setups' `DefaultDirName` (`[Code]`), the
launcher's install question, `game_location`, and the finds of an existing copy
(the launcher's link and the mark rule look in the recorded root as well as the
platform default). With no record, the platform default.

**Written** only by a placement:
- a Setup, after it installs;
- the launcher;
- an explicit pick in a game's own setup or files screen;
- a Mac first-run move into `<root>/<Game>`.

An install to the default writes it too, so the first install pins it, and the
last explicit pick wins. A zip, tarball, AppImage or Mac app that is simply run
writes it only when its game folder's parent is already the recorded root, the
platform default root, or a folder named BattleTech. A zip run from Downloads
never makes Downloads the family default. A copy run from a read-only or
translocated place (the dmg, a quarantined app) never writes it.

**A pick** follows `game_folder_in(pick, key, name)`: the pick itself when it is
missing, empty or already this game's; else `<pick>/<Game>`. The root recorded
is the parent of the resulting game folder. Picking `D:\Games` gives
`D:\Games\MechWarrior 3` and `root=D:\Games`, so the next game defaults to
`D:\Games\<its name>`.

**Edge cases:**
- A recorded root that is gone or can't be written: the platform default,
  logged, never a failed install. A missing root that can be made again is made.
- Scope: a per-user install skips an `all` root it can't write. An all-users
  root never becomes a per-user default for a user who can't write there.
- Uninstalling the last game leaves the record. That is fine: it falls back as
  above.

### Updates keep L's files

`UpdateSource::stay` defaults to `{"install", "music", "video", "rebuild-game-folder.txt"}` (`music/` and `video/` are what `media_dir` puts in a marked L). A
game that keeps more in L adds its own names (Revenge's `REVENGE.CFG`). A folder
update moves them into the new copy before the old one goes aside (the Updates
section).

**A folder update only replaces a folder that is the game's** (merged
2026-11-28, the Updates section): one with no `rebuild-files.sha256`, one
holding a file it doesn't name outside `stay` and the kit's own files, or one
the walk couldn't fully read, is refused before anything is downloaded. So
`game_location` never treats a flat-unpacked folder as L, and the update never
moves one aside. A launcher-installed copy is updated by the launcher through
`swap_in` with the same list, plus what the launcher keeps there.

**One copy, one updater**, decided by the copy's kind:
- **A Setup copy** (an Inno uninstaller beside the program) is only ever
  updated by its Setup. When the launcher finds one, it updates it through the
  game (`--update`, the kit then runs the Setup), so Add/Remove stays right. The
  launcher never writes over a Setup copy's files.
- **A launcher-installed copy** (no uninstaller) is updated by the launcher.

### Existing installs (moved over correctly)

A player's own pick is never moved. Only a copy in an **old default place**
moves into the family folder. The old defaults:

| Game | Old Setup default |
|---|---|
| MechWarrior 3 (combined, and alone through 1.8.2) | `{autopf}\MechWarrior 3 Rebuild` |
| Pirate's Moon | `{autopf}\Pirate's Moon Rebuild` |
| MechWarrior 1 Remake | `{autopf}\MechWarrior 1 Remake` |
| MW1 Rebuild, Inception, Revenge | `{autopf}\MechWarrior 1 Rebuild`, `{autopf}\Inception Rebuild`, `{autopf}\Revenge Rebuild` (all users by default; per-user under `%LOCALAPPDATA%\Programs`) |
| A game the launcher installed (all six) | `%LOCALAPPDATA%\BattleTech\games\<key>` (mw3, pm, mw1, mw1r, chi, chr); the launcher moves these itself |
| The original's files so far (every game) | the user folder's `install/`: `%APPDATA%\BattleTech\<Game>\install`, Mac `~/Library/Application Support/BattleTech/<Game>/install`, Linux `~/.local/share/BattleTech/<Game>/install` (the one-time move below) |
| Mac, every game | an app loose in /Applications |

- **The scope stays the previous install's.** Every Setup published
  before this defaulted to all users (an HKLM record in Program Files). A
  new Setup, run by hand or by an update, finds a previous install of the
  same AppId in either scope and keeps that scope: Inno's
  `UsePreviousPrivileges=yes` (the default) with
  `PrivilegesRequiredOverridesAllowed=dialog commandline` skips the
  scope question and elevates for an all-users install. There is never a
  second install or a second Add/Remove entry. Per-user is the default
  only for a first install. An all-users copy in an old default moves to
  `%ProgramFiles%\BattleTech\<Game>` by the rules below, and its record
  stays HKLM. Moving an all-users copy to per-user isn't offered: that
  would need the HKLM copy's uninstaller run elevated, for no gain.
  Tested on a real all-users install when built (the in-game update
  already passes `/ALLUSERS` for one).
- **An interactive Setup over an older one:** `UsePreviousAppDir=no`, and
  `DefaultDir` returns the previous InstallLocation when it is not an old
  default (the player can still change it on the folder page). An old-default
  copy is moved:
  1. It installs into the family folder, with one registration following.
  2. The old copy's program files are removed from the old folder. Only the
     files in the old install's own record are removed: its uninstaller, or its
     file list. The folder goes only if it is then empty, since a player may
     have put things there.
  3. Shortcuts are made again, and a pin is moved only on an exact target.
- **A silent Setup run by an older kit's in-game update:** installs in place.
  That kit restarts the old path, so a move would leave a "Windows cannot find"
  box. The `[Code]` `DefaultDir` returns the previous InstallLocation when
  `WizardSilent` and no `/DIR` was given (`GetPreviousData`, or the registry).
  - Proof: an old kit runs the new Setup silently. One record, the old path
    runs the new version, and the next update moves it.
- **This kit's Setup update** passes `/DIR=<family path>` only for an
  old-default copy, and otherwise passes the registered InstallLocation. It
  restarts from the registered InstallLocation, not the old path. So an
  old-default copy moves at its next update.
- **The Mac dmg** never contains a "BattleTech" folder. Dragging one onto
  /Applications where one exists makes Finder offer Replace, which would delete
  the other games. It ships the `<Game>` folder (the .app and nothing else) and
  an Applications link, so a drag gives `/Applications/<Game>/`.
- **A Mac game folder or app directly in /Applications or ~/Applications**
  (every Mac install so far, and a fresh drag from the dmg): the first run of
  this kit's game, or its in-game update, moves it into `<root>/<Game>/`, once,
  and records the root. Not from a read-only or translocated path (run from the
  dmg, or quarantined). Anywhere else is the player's pick and stays.
  1. It makes and marks the folder, refusing one by that name that holds
     anything and is not marked.
  2. It swaps the update in.
  3. It renames the app into the folder (same disk).
  4. It restarts from there.

  A failure leaves it updated where it was. Whether the Dock's icon follows is
  checked on a real Dock before the notes say anything.
- **Zip and tarball copies** stay where they are: their folder is their L.
- **The original's files in the user folder's `install/`** (every copy so far):
  read there through the fallback, then moved once into `L/install` on the
  first start of the new version.
  - It moves only when the game owns that folder (its manifest or mark): never
    a player's own copy, and never a re-download.
  - On the same disk it is a rename. Across disks, free space is checked first:
    if it is short, the files are read where they are and that is logged.
    Otherwise a copy, a check, then a removal; never half moved.
  - The move also repoints what names the folder: the game's own record (MW3
    `mw3.cfg` `install=`, a kit game's setup record) and the launcher's. The
    launcher re-reads the game's `--status` `where` at its next look and saves
    that. It never keeps pointing at the old folder.
  - The kit's `move_user_install(from, to, owned, remembered)`
    (`rekit/game_location.h`) does the move. The game says what it owns
    (`owned`) and which copy its record names (`remembered`: a player who
    chose another copy since keeps theirs, nothing moved), then repoints its
    record and marks L. Only another disk turns a refused rename into a copy;
    a file held open or no rights moves nothing. Every copied file is checked
    against its source (size and SHA-256) before the old copy is removed:
    copy, verify, then remove. The copy's files are made
    writable (a CD's are read-only), and removals clear read-only first. A
    stopped copy leaves `<to>.part` holding `rekit-move-part.txt`, which the
    next start clears; a `to` still holding it is a finished copy, completed
    then. Anything else by that name is left alone and the files are read
    where they are.
  - An `L/install` that already exists (an all-users Setup makes it, with
    rights for every user) is never renamed over, on any disk: a renamed
    folder keeps the user folder's rights, and Windows renames onto no
    folder. It is filled by copy, the files taking its rights:
    `rekit-move-fill.txt` is written first, turned into
    `rekit-move-part.txt` when the copy checks, and the old copy is removed
    after that. A fill stopped part way is cleared on the next start (only
    the files the old copy holds, by name), then made again; anything else
    found in that folder is left alone and nothing moves (2026-11-29).
  - On Windows, a folder renamed to another volume is refused as "access
    denied", not as "another disk": a refused rename whose two volumes
    differ is copied too.

### Earlier copies of a Mac app go to the Trash (2026-11-29)

`rekit::trash_old_mac_apps` (`rekit/old_mac_apps.h`): a release from before the
family folder sat loose in `/Applications` or `~/Applications`. Once a game
runs from its family folder, an earlier copy of the same app is moved to the
Trash, as the player would drag it there, only when every one of these holds:
- it is a real `.app` folder directly in one of those folders, not a link;
- it isn't this program's app;
- its `Info.plist` names this game's bundle id;
- its version is not newer than this program's;
- its files are unchanged: the record inside it
  (`Contents/Resources/rebuild-files.sha256`) checks clean, and
  `codesign --verify --deep --strict` passes;
- nothing runs from inside it.

Anything else stays and is logged with why. A newer copy, a changed one, one
without a record and an unreadable version are all kept. The player's note
names what went. The Trash (NSFileManager), the running check (libproc) and the
signature check are the system's by default and stand-ins in checks
(tests/test_old_mac_apps.cpp), so no test reaches the real Trash.

### A player's own copy is read where it is

A found installed copy is used where it is, at once, on a first start; CHANGE
stays in the menu. Only a disc, an image or a download is copied, into
`L/install`.

**Read in place means never written.** A game never writes into a player's own
copy that it reads in place: no saves, no settings, no temp files. An original
that saved into its own folder is redirected to the user folder. If the copy
becomes read-only or goes away, the files screen opens. Each game's port is
checked against this rule.

The launcher contract: `--setup --look <pick>` answers `in_place: true` with
`where` set to the player's folder for an installed copy. The launcher sets it
up at once, with no INSTALL step. A disc, image or download answers `ok` with
`into: <L>/install`.

**One rule, the game's** (2026-11-28): `Game::in_place(found)` returns the
folder (or file) a find is read from where it is, or "" when it is copied.
`--look`'s `in_place` and `where`, the confirm screen's words ("Played from"
for a copy read in place, "Into" for one copied) and the install
(`detail::install`, used by the screen's GO and by `--install`) all ask the
same `detail::in_place_dir`. It is never asked for a download's find (a
temporary folder) or when the player picked a folder to copy into. The game's
own copy (`default_out`) is always used where it is, as before. A copy read in
place is not claimed and gets no record (`rebuild-files.sha256`) from the kit:
nothing is written into it.

### The mark (2026-11-28)

`rebuild-game-folder.txt` says which game's folder L is. It is written by
`claim_game_folder` (a new or empty folder), by `mark_game_folder` (a folder
that already holds the game's program, which it judges itself: with a
`rebuild-files.sha256`, only the files that record names, the `stay` entries
and the kit's own files; without one, only the `stay` entries and the kit's
own files; never a drive's top, a home folder or its Desktop, Documents or
Downloads, nor a folder carrying another game's mark), by a Setup's `[Code]`
and by the launcher.

**A mark never licenses a delete.** It decides where a game's files go and
which folder `game_location` names, nothing more. Removal code deletes only
what it installed: an install's own marker file inside a folder it made
(`swap_in_folder`, `clear_stale_old`'s `.old`), the program's own file and the
manifest's check (`foreign_files`) for a folder update, or a Setup's own file
record. Checked 2026-11-28: no `remove_all` or delete in the kit is gated on the
game-folder mark.

### How it is built (2026-11-28)

- `rekit/family_root.h`: the record (`read_family_root`, `write_family_root`),
  `default_family_root`, `family_root` (the record with its fallbacks) and
  `may_record_run` (the BattleTech-parent rule).
- `rekit/game_location.h`: `game_location` (returns L, or "" with `why` for the
  user folder, and `move_mac_app` for a loose app), `move_mac_app_into`.
- `rekit/sdl/update.h`:
  - `move_loose_mac_app_at_start`, which a game calls first thing; true means
    it was moved and started again from its new place, and this run quits.
    An in-game update restarts the app where it was, so the move happens at
    that restart: one path for both.
  - `setup_move_dir` with `UpdateSource::game_name` and `old_defaults`: the
    Setup update's `/DIR` for an old-default copy, restarting the program from
    that folder.
- A game sets `UpdateRecipe::kind` to its kind so the catalog's name for that
  kind is used.
- `rekit/game_folder.h`: `mark_game_folder` for a package's own folder once the
  original's files are set up in its `install/` (The mark, above), so no game
  writes the mark's words itself.
- `rekit/sdl/setup_screen.h`: `Game::in_place`, the game's read-in-place rule
  (A player's own copy is read where it is).

### Release file names from the signed catalog

Released kits ask for one exact name: the game's built-in `UpdateRecipe::file`,
with `{tag}` replaced by the whole tag. From this kit on, the game's entry in the
signed catalog (keyed by `recipe.key`) may give the names, which win over the
built-in ones, in a key of their own:

    "files": {"windows": "Mech3-v{version}-win64.zip", "windows_setup": "Mech3-Setup-v{version}.exe",
              "mac": "Mech3-v{version}-mac.dmg", "linux": "Mech3-v{version}-x86_64.AppImage"}

- The order: `files`, then `assets`, then the built-in name. `assets` stays as
  it is: launchers up to 2.2.0 read it, require `{tag}` in each name, and drop
  an entry that breaks that, so `{version}` names never go there.

- `{version}` is `X.Y.Z` without the tag's prefix (tag `pm-v1.4.3` gives
  `1.4.3`); `{tag}` stays the whole tag.
- The launcher reads `files` too from 2.3.0, with `assets` as its fallback.
- A later rename then needs only the catalog. Releases also carry copies under
  every name a released kit still asks for, until the download counts show
  those copies are no longer fetched.

Names from 2026-11-28: `<Name>-v<version>-<platform>` and
`<Name>-Setup-v<version>.exe`, with no tag prefix repeated: Mech3, Mech3-PM,
Mech1-Remake, Mech1, Inception, Inception-Remake, Revenge, BattleTech-Launcher.

A Mac disk image (2026-11-28) holds the game's folder `<Game>/` with the app inside, the Applications link and
`Read me.txt`, so the folder dragged to Applications is the game's (Where a game lives). A released kit's update
takes only an .app at the image's root, so the old-name copies stay flat (the app at the root): a separate image of
the same signed app, never a byte copy of the new one. The update (`disk_image_app`) takes the root .app, else the one
.app in the one folder; files, other links and dot names are not counted; an .app that is a link, two apps or two
folders are refused, the detail in the update log.

## Settings (2026-11-28)

The kit's tunable values live in data, not in the code (`rekit/settings.h`, `assets/setup-kit-settings.json`):
the hint's starts, time and fades, CHECK MY FILES' list length, the menu's volumes, REPORT A PROBLEM's page, where
the signed catalog is asked, how often the update check and the live values run, and the network time limits.

Layers, each over the one before:

1. the kit's defaults (equal to its behavior before the file, so a missing file changes nothing);
2. the shipped file, `setup-kit-settings.json` beside the game's program (`program_dir`: Contents/Resources on the
   Mac). Each game ships its own copy, with its own `report_url` and `catalogs`, and lists it in its record;
3. the live values from the signed catalog: its top-level `setup_kit` (every game), then the game's entry's
   `report` and `setup_kit`. The menu asks the catalog on its own thread at most every `live_every_hours` and keeps
   what it read in `<user_folder>/setup-kit-live.json`, so a change reaches players without a release, offline too;
4. the player's own copy of the file in the data folder.

Each value is clamped to its range; a wrong type, or an address that is not https://, keeps the value before, and
the log says which. Never in the file: the signing keys, https-only, checksum and signature checks. The catalog's
values are trusted only because its signature checks against the keys the game was built with.

When the kit contacts the network on its own: the start-up update check (at most every `update_check_hours`, only
when the player left "Check for updates when <game> starts" ticked, never under the launcher), and the live values
above (at most every `live_every_hours`, under the same two conditions, or when the player opens the menu). Nothing
in a test run (RE_KIT_TEST). Everything else (CHECK NOW, UPDATE NOW, the original files' download) is the player's
press.

The update source's `keep_now` (2026-11-28) is asked at backup time, for saves made after the start.

## Names on Windows (2026-11-29)

SDL gives every path as UTF-8 (the user folder, the program's folder, a
picked file), and the kit and the games hand those bytes to
`std::filesystem` and the C file calls, which read them in the process's
ANSI code page. Each game's program carries a manifest naming UTF-8 as that
code page (`<activeCodePage>UTF-8</activeCodePage>`), so the two are the
same, and every game's package build refuses a program without it. Windows
before 10 version 1903 ignores that setting; a name outside the system's
code page (a user name like "José" on some systems) is then read wrong.
Nothing is changed for that case. The menu inside a game logs one line at
its start when the code page is not UTF-8 (`rekit/code_page.h`), so a
player's report on such a system explains itself; a program without the
menu (the launcher) calls `code_page_note()` itself.

## Where the code comes from (mw3-re, 2026-11-21)

| Kit piece | From | Notes |
|---|---|---|
| archives, cooked sectors | `src/mech3/source_archive` | already game-free |
| cue sheets, CD audio | `src/platform/cue_audio` | already game-free |
| InstallShield 5 | `src/mech3/patch_import` (`read_installshield`, the in-place reader) | split from the 1.2 patch's recipe |
| ZIP, deflate | `src/gamez/zutil/zutl_zip` | game-free |
| staging, safe paths, space | `src/mech3/source_install` | split from MW3's layout |
| walking sources | `src/mech3/source_map` | the game test moves to recipes |
| disc reading | `src/mech3/disc_install` (`Disc`) | MW3's install steps become its recipe |
| install search | `src/frontend/sdl/sdl_install` | registry keys become recipe hints |
| pickers | `src/frontend/sdl/system_pickers` | game-free |
| helper programs | `src/frontend/sdl/sdl_child` | game-free |
| the user folder elsewhere | `src/mech3/data_folder` (2026-11-25: `rekit/data_folder.h`) | the game's name and settings files given |
| the program's record | `src/frontend/sdl/sdl_games` `record_self` (`rekit/program_record.h`) | the same file and lines |
| movie import runner | `src/frontend/sdl/movie_import`, `first_run_import` | a first-run step type |
| MW1's finder | `src/frontend/sdl/mw1_files`, mw1's `mw1_start` | becomes MW1's recipes |
| setup screen | the launcher's FIND THE GAME and GAME FILES | redrawn without the engine |

Recipes that stay in their game: MechWarrior 3's (data versions, the 1.2
patch, the disc's file groups, `Found::Game`), Pirate's Moon's, the MW1
remake's (three installs, the first-run conversions, the arctic worlds),
MechWarrior 1's (BTECH.EXE and its revisions).

## Order

1. This design; the repo; CMake target `rekit` (core) and `rekit_sdl`.
2. The game-free leaves, moved with their tests: archives, cue, ZIP,
   InstallShield, safe paths and staging, pickers, helper programs.
   mw3-re uses the kit as a git submodule (`extern/re-setup-kit`) on a
   branch, merged after its 1.2.2 release; behaviour unchanged, every
   existing setup test passing.
3. The recipe interface; MechWarrior 3's and Pirate's Moon's recipes in
   mech3-re / mech3-pm-re; `source_map` and the search split.
   Done so far: the walk (`rekit/sources.h`: `find_source` over a recipe's
   `Clue`s, each judged into an `Identity`) and the disc reader
   (`rekit/disc.h`); mw3-re's `map_source` is now MechWarrior 3's and Pirate's
   Moon's clues (zbd/reader.zbd, DATA1.HDR) over it; the install search
   (`rekit/search.h`) takes each game's registry keys and folder names as
   `SearchHints`. Step 3 is done.
4. `--status` and `--setup` in mw3 and mw3pm; the launcher switched to them.
5. The setup screen in the kit; each game opens it on its own, with its
   own theme (mech3-re's launcher art and font for MechWarrior 3 and
   Pirate's Moon; MW1's and Inception's their own). The screen's words are
   the kit's with the game's name filled in; nothing game-specific stays in
   the kit.
   Done so far (branch `setup-screen`): `rekit/sdl/setup_screen.h`,
   `run_setup(Game, Theme, SetupOptions)` returning the contract's
   `SetupExit`: FIND THE GAME (the search, then the picker), "Use these game
   files?" (INSTALL, CHANGE FOLDER, BACK, the find's plate to pick others)
   and the working screen (progress, CANCEL), on a worker thread; mouse,
   keys and gamepads. Drawn with SDL's renderer at 854x480, letterboxed; the
   text through stb_truetype at the window's pixels (sharp on HiDPI); a
   theme's PNG art (badge, background, bands, a nine-sliced plate) through
   stb_image; flat plates in the theme's colours without art. The game
   folder and its mark (`rekit/game_folder.h`: `game_folder_in`,
   `claim_game_folder`, `media_dir`) are mw3-re's, with the same files and
   `game=<key>` line. The log keeps mw3-re's lines (`screen <name>: ...`,
   `header <title>`, `work: <TITLE>`, `Nothing was copied: ...`); the
   checks drive it through `REKIT_SETUP_*` (the header lists them) and
   never open a picker or show a window.
   Since 2026-11-27 (step 2a of docs/plan-in-game-menu.md): the first
   start's small window (600x270) and the setup window (960x540,
   resizable, GAME FILES), the launcher's look as the default theme, two
   fonts (bold and body), and `REKIT_SETUP_PREVIEW` for review pictures.
   FIND THE GAME's old way stays behind `REKIT_SETUP_FIND`.
6. MW1 remake's and MechWarrior 1's recipes; then Inception's.

Each step ships with its tests and leaves every game working.
