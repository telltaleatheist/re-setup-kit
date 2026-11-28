#pragma once
// Original files two games share, fetched once (DESIGN.md, Original files two games share are fetched once;
// 2026-11-28). An install made from a downloaded source records the source's SHA-256 (rebuild-source.txt); before a
// download, a game whose recipe lists that source's files copies them from another family game's install instead:
// real byte copies into <out>.part, each checked against the game's own list, then renamed. A player's own copy is
// never copied (it is read in place by each game's own find).
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace rekit {

inline constexpr const char* kSourceRecord = "rebuild-source.txt";
inline constexpr const char* kSharedCopyMark = "rekit-shared-copy.txt";  // inside <out>.part while it is being filled

// One file a source unpacks to: its path under the install ('/'-separated, relative, no ".."), size and SHA-256.
struct SourceFile {
  std::string path, sha256;
  uint64_t size = 0;
};
// A catalog source (its file's SHA-256 and name) and the files it unpacks to: a game's own trusted list.
struct SourceFiles {
  std::string sha256, name;
  std::vector<SourceFile> files;
};

// The text tools/source_files.py writes: a "source <sha256> <name>" line, then a "<sha256> <size> <path>" line a file;
// several sources one after another; "#" lines and blank lines skipped. False with `why` (nothing kept) on any line
// that is not one, an unsafe path, or a source with no files.
bool parse_source_files(const std::string& text, std::vector<SourceFiles>* out, std::string* why);

// rebuild-source.txt in `install`: sha256=, name=, at= (and copied_from= when given). Written whole or not at all.
bool write_source_record(const std::string& install, const std::string& sha256, const std::string& name,
                         const std::string& copied_from, std::string* error);
// The record's sha256 (lower case), "" when there is none or it is not one.
std::string read_source_record(const std::string& install);

// The installs another family game made from one of `sha256s`, in the order they are tried: each marked game folder
// in the family root (the recorded one, then the defaults for one user and all users) whose mark is not `key`'s, its
// install/; then each folder in the family settings root (the games' user folders), its install/; then each folder in
// `extra_roots` the same way (a launcher's own). A link (the install/ or the folder holding it) is never one; nor is
// any folder equivalent to one of `exclude` (this game's own install and user folder).
std::vector<std::string> shared_original_candidates(const std::string& key, const std::vector<std::string>& sha256s,
                                                    const std::vector<std::string>& exclude,
                                                    const std::vector<std::string>& extra_roots = {});

struct SharedCopy {
  bool ok = false, cancelled = false;
  std::string from;    // the install copied from
  std::string sha256;  // the source it was made from
  std::string why;     // not ok: each try's reason, "; " between; "" when there was nothing to copy from
};
// The first candidate whose files all copy and match `lists` into `out` (made only through `out`.part, renamed when
// whole; `out` must be missing or empty), then `accept(out.part)` (the game's own find rules; null: none) before the
// rename; rebuild-files.sha256 and rebuild-source.txt (copied_from) written into `out` after. Nothing is written
// outside `out` and `out`.part; a failed try leaves neither. `progress(fraction, file)`: false cancels.
SharedCopy copy_shared_original(const std::vector<SourceFiles>& lists, const std::string& key, const std::string& out,
                                const std::vector<std::string>& exclude,
                                const std::function<bool(const std::string& folder, std::string* why)>& accept,
                                const std::function<bool(double, const std::string&)>& progress,
                                const std::vector<std::string>& extra_roots = {});

}  // namespace rekit
