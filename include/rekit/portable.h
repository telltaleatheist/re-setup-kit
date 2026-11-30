#pragma once
// Portable mode (docs/plan-portable.md, 2026-11-30): on Windows, a copy with portable.txt beside its program keeps
// the player's files in <program folder>\user-data (the folder fallback_data_folder already uses beside the program)
// and writes nothing outside its folder: no user folder, no family record or settings root under %APPDATA%, no
// old-install clearing, no registry. Its saves and path-free settings come in from the usual user folder once,
// copied, never moved. Mac and Linux ignore the file (a test build checks it anywhere: rekit/test_build.h).
#include <string>
#include <vector>

namespace rekit {

inline constexpr const char* kPortableMark = "portable.txt";
inline constexpr const char* kPortableData = "user-data";
inline constexpr const char* kPortableCopied = "portable-copied.txt";  // in user-data: the copy-in was done (or not needed)

struct Portable {
  bool marked = false;  // portable.txt is beside the program (on a system that reads it)
  bool on = false;      // and user-data could be made and written: the copy is portable
  std::string data;     // <program folder>\user-data when on
  std::string why;      // marked but not on: why, for the note and the log
};

// Whether the program in `program_dir` runs portable (made user-data when it is).
Portable portable_mode(const std::string& program_dir);

// The process's mode, set once at the start (before any family lookup): family_settings_root, the family record and
// fallback_data_folder then follow user-data, and old installs and family_move do nothing.
void use_portable(const Portable& p);
const Portable& portable();

// What comes in from the usual user folder: names directly in it, files or folders; "*.ext" for its files of that
// extension (any case). Settings are files only, and one holding a path (a drive letter, a share) stays out.
struct PortableCarry {
  std::vector<std::string> saves;
  std::vector<std::string> settings;
};

struct PortableCopyIn {
  bool copied = false;                 // something came in this start
  bool done_before = false;            // the mark was there: nothing looked at
  std::vector<std::string> names;      // what came in
  std::vector<std::string> left;       // what stayed out, each "name (why)"
  std::string error;                   // a copy failed: what this start copied is removed again, no mark, tried next start
};

// The copy-in, once: nothing when user-data has the mark; when user-data already holds one of the saves, only the
// mark; else each save and setting in `user_folder` copied (never over one already in user-data), then the mark.
PortableCopyIn copy_in_once(const std::string& user_folder, const std::string& data, const PortableCarry& what);

// The start note's lines in `title`'s words: a portable copy that couldn't be (why, and where the files are kept
// instead); what came in from where (once); where mods go. "" when there is nothing to say.
std::string portable_note(const Portable& p, const PortableCopyIn& c, const std::string& title, const std::string& user_folder,
                          const std::string& mods = "mods");

}  // namespace rekit
