#pragma once
#include <cstdint>
#include <string>
#include <functional>
#include <system_error>
#include <vector>

// Writing an install safely (from mw3-re's source_install and disc_install): archive paths that cannot leave the
// folder, free space checked before each write, and a new install swapped in whole, replacing only a folder this
// kit made (its marker file) or an empty one, never anything else the player named.
namespace rekit {

// An entry's path made safe to write under a folder ('\\' read as '/', empty and "." parts dropped); "" for an
// absolute path, a share, any ".." part, a ':' anywhere (a drive, an NTFS stream "name:x") or a control character.
// The kit's one rule for a path a record, an archive or a list names (every reader uses it or is_safe_relative).
std::string safe_relative(const std::string& entry);

// Whether `p` is already safe and in that form: what safe_relative gives back unchanged (no '\\', no empty or "."
// part, no '/' at either end). For records the kit writes itself, which are never read loosely.
bool is_safe_relative(const std::string& p);

// This system's temporary folder as narrow text, the kit's paths' kind; "" with `why` when there is none, or (Windows)
// when its name is outside the program's code page and it has no short (8.3) name that isn't: a user named outside
// it on a system without the UTF-8 manifest's support (rekit/code_page.h).
std::string temp_folder(std::string* why = nullptr);

// Whether `p` resolves to a place inside `base` (links followed); `base` itself is not inside.
bool path_inside(const std::string& base, const std::string& p);

// The free space kept beside what is written (64 MB by default; tests raise it).
uint64_t& space_spare();

// Whether `dir`'s disk has `size` bytes plus the spare free. On false, `needed` and `free` say how much (a size
// below zero, unknown, or a disk that cannot be asked counts as room).
bool has_room(const std::string& dir, int64_t size, uint64_t* needed = nullptr, uint64_t* free = nullptr);

// `tmp` (a finished install) put in `out`'s place: `out` moved to `out`.old, `tmp` renamed in, the old removed
// last; on a failure the old comes back. `out` is replaced only when it holds `marker` (a file our install wrote)
// or is empty; anything else fails with directory_not_empty and is left as it was.
bool swap_in_folder(const std::string& tmp, const std::string& out, const std::string& marker, std::error_code& ec);

// A folder filled in place (2026-11-29): an all-users Setup makes install\ (and video\, music\) with rights for every
// account, and only those folders; their parent ({app}) is the administrators'. So a new copy of an existing folder is
// put together inside it and moved up there: the folder itself is never renamed or removed (its rights stay) and
// nothing is written beside it. The kit's names inside a folder being filled, never a game's file:
inline constexpr const char* kFillStage = ".rekit-stage";        // the new copy, put together here
inline constexpr const char* kFillOld = ".rekit-old";            // the old copy's entries, while the new ones go in
inline constexpr const char* kFillMark = ".rekit-filling.txt";   // a put in place under way, its phase inside
inline constexpr const char* kFillLock = ".rekit-lock";          // a caller's lock, where fill_lock puts it

// Where a new copy of `out` is put together before put_in_folder: `out`.new beside it when `out` is missing (the swap),
// else `out`/.rekit-stage inside it. A put in place stopped part way (its mark) is finished first; a stage or old
// folder left without a mark (a run stopped while staging: the copy in `out` is whole) is cleared. Not made here.
std::string stage_folder(const std::string& out);

// A caller's lock file for a fill of `out`: inside it when it is there (out/.rekit-lock), else `out`.lock.
std::string fill_lock(const std::string& out);

// The copy in `stage` (from stage_folder) put in `out`'s place. A stage beside `out` is swap_in_folder's. A stage
// inside it: `out` must hold `marker` or nothing but the kit's names (else directory_not_empty and nothing changes);
// the mark is written, `out`'s entries renamed into .rekit-old, the stage's renamed up, then the old, the stage and
// the mark removed. On a failure before every new entry is up, all go back: the old copy as it was, false.
bool put_in_folder(const std::string& stage, const std::string& out, const std::string& marker, std::error_code& ec);

// A put in place of `out` stopped part way (the stage was whole when its mark was written) finished from its phase.
// True when there was one, whether or not it could be finished (filling() says).
bool finish_fill(const std::string& out);

// `out` holds a put in place's mark: not a whole copy until finish_fill.
bool filling(const std::string& out);

// A folder's regular files copied into `to` (made here; a folder already there is refused), keeping their
// relative paths: links, devices and anything that cannot be read as a file are skipped, as an installed game
// never needs them. The free space is checked first. A failure or a cancel removes `to`, so nothing half-copied
// is left. `to` may not be inside `from` (nor `from` inside `to`).
struct CopyResult {
  bool ok = false, cancelled = false, no_space = false;
  int files = 0;
  uint64_t bytes = 0;                 // copied
  uint64_t needed = 0, free = 0;      // no_space: on the disk that holds `to`
  std::string error;                  // why not, in plain words
};
// The bytes copied so far of all, and the file being copied; false cancels.
using CopyProgress = std::function<bool(uint64_t done, uint64_t total, const std::string& file)>;

// A file a game's install leaves out though it sits among the game's files (a download's added tool, such as a
// copy-protection remover beside the program): its name, matched without case against the file's own name in any
// folder, and optionally its SHA-256 (lowercase hex) so that only that exact file is left out. Optional: a game names
// none and everything is copied as before.
struct LeaveOut {
  std::string name;    // "NEV_UNIV.EXE"
  std::string sha256;  // "" : any file of that name
};
// Whether a file named `name` (its own name, no folder) is on `list`; `sha256` is asked only when an entry with that
// name gives one (the file's hash, read lazily).
bool left_out(const std::vector<LeaveOut>& list, const std::string& name, const std::function<std::string()>& sha256);

CopyResult copy_folder(const std::string& from, const std::string& to, const CopyProgress& progress = nullptr,
                       const std::vector<LeaveOut>& leave_out = {});

}  // namespace rekit
