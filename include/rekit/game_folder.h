#pragma once
#include <string>
#include <vector>

// Where a game goes (from mw3-re's sdl_games and sdl_install, its "Where a game goes"): each game has a folder of its
// own that the player may pick, holding its program and its game files (<folder>/install); saves and settings stay
// in the game's user folder. A folder is a game's when it carries the game's mark, rebuild-game-folder.txt with a
// "game=<key>" line (the key the launcher names the game by: "mw3", "pm", "mw1", "mw1r"); a folder holding it is
// made a games folder first (rebuild-games.txt). The files and their lines are the same as mw3-re writes, so a
// folder either made is read by both.
namespace rekit {

inline constexpr const char* kGameFolderMark = "rebuild-game-folder.txt";
inline constexpr const char* kGamesFolderMark = "rebuild-games.txt";

// The folder the game goes in for a pick: the pick itself when it is missing, empty or already this game's (its
// mark's game=<key>), else a folder named `folder_name` inside it ("MechWarrior 3"): a drive's top or someone's
// folder is never filled loose.
std::string game_folder_in(const std::string& picked, const std::string& key, const std::string& folder_name);

// `dir` made this game's before anything goes in: true when it already carries this game's mark; else, when it is
// missing or empty, made, given the games folder's mark and the game's. A folder holding anything else, or another
// game's, is refused (false, `error` in plain words) and nothing is written.
bool claim_game_folder(const std::string& dir, const std::string& key, std::string* error);

// The entry directly in `dir` that is the program's own package: the .app that holds `program` (a Mac app, from any
// path inside it), the AppImage file `appimage` names, or `program` itself when it sits directly in `dir`. "" when
// the program is not in `dir`. Only that one, by its path: some other app in the folder is never the package's.
std::string own_package_entry(const std::string& dir, const std::string& program, const std::string& appimage = "");

// The first entry directly in `dir` that is none of: `own` (own_package_entry's, matched as the same file however its
// case is spelled), what `stay` lists, the kit's own files (its two marks, rebuild-game.txt, rekit-*.txt, .DS_Store).
// A program alone counts its libraries beside it as strangers: a Setup's or a zip's folder is judged by its
// rebuild-files.sha256 instead (mark_game_folder). "" when there is none; `unreadable` true when the
// folder can't be read through. game_location and mark_game_folder judge a folder without a package record by it,
// so the two never disagree.
std::string first_stranger(const std::string& dir, const std::string& own, const std::vector<std::string>& stay, bool* unreadable);

// A folder that already holds the game's program, judged the game's by what it holds (game_location: a package's
// own folder), given the game's mark: true when it carries this game's mark already or it was written. The folder
// is judged here, never on the caller's word: with a rebuild-files.sha256, only the files it names, what `stay` lists
// and the kit's own (foreign_files); without one, only the running program's own package (own_package_entry: the
// dmg's app, the AppImage), what `stay` lists and the kit's own (first_stranger). `program` stands for the running
// program in checks ("": self_path(), the AppImage file only when this runs from its mount, never an $APPIMAGE
// inherited from a launcher's). Refused (false, `error`):
// a missing folder, a drive's top, a home folder or its Desktop, Documents or Downloads, another game's mark, a
// stranger file or a part that can't be read. The mark only says which game's folder this is: nothing is ever deleted
// on its word (DESIGN.md, The mark).
bool mark_game_folder(const std::string& dir, const std::string& key,
                      const std::vector<std::string>& stay = {"install", "music", "video", "rebuild-game-folder.txt", "rebuild-games.txt"},
                      std::string* error = nullptr, const std::string& program = "");

// Where a game's music and converted movies go: the folder above its install when that folder carries a game's
// mark (a picked game folder), else the user folder.
std::string media_dir(const std::string& install, const std::string& user_folder);

}  // namespace rekit
