#include "rekit/game_location.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

#include "rekit/family_root.h"
#include "rekit/game_folder.h"
#include "rekit/hash.h"
#include "narrow.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace rekit {
namespace {

bool marked_for(const fs::path& dir, const std::string& key) {
  std::error_code ec;
  std::ifstream f(dir / kGameFolderMark, std::ios::binary);
  if (!f) return false;
  const std::string text(std::istreambuf_iterator<char>(f), {});
  return text.find("game=" + key + "\n") != std::string::npos;
}

GameLocation in(const std::string& folder, const std::string& why) {
  GameLocation l;
  if (!can_write_or_make(folder)) {
    l.why = folder + " can't be made or written by this user: the user folder is used";
    return l;
  }
  l.folder = folder, l.why = why;
  return l;
}

// A Mac app's folder holds only the app and what stays with a game (install/, the marks, the kit's files): the
// dmg's <Game> folder wherever it was dragged, never Downloads or the Desktop. The same judge as mark_game_folder's
// (first_stranger), with the app as the package's own (own_package_entry).
bool holds_only_the_app(const fs::path& holder, const std::string& program, const std::vector<std::string>& stay) {
  const std::string own = own_package_entry(holder.string(), program);
  bool unreadable = false;
  return !own.empty() && first_stranger(holder.string(), own, stay, &unreadable).empty() && !unreadable;
}

GameLocation fallback(const std::string& why) {
  GameLocation l;
  l.why = why + ": the user folder is used";
  return l;
}

}  // namespace

bool is_applications_folder(const std::string& dir) {
  std::error_code ec;
  const char* stand_in = std::getenv("RE_KIT_TEST") ? std::getenv("REKIT_APPLICATIONS") : nullptr;  // checks only
  const char* home = std::getenv("HOME");
  const fs::path d = fs::path(dir).lexically_normal();
  for (const fs::path& a : {fs::path(stand_in && *stand_in ? stand_in : "/Applications"),
                            home && *home ? fs::path(home) / "Applications" : fs::path()}) {
    if (a.empty()) continue;
    if (fs::exists(a, ec) && fs::exists(d, ec) ? fs::equivalent(a, d, ec) : a.lexically_normal() == d) return true;
  }
  return false;
}

GameLocation game_location(const std::string& program, const std::string& key, const std::string& name, InstallKind kind,
                           bool all_users, const std::vector<std::string>& stay) {
  if (kind == InstallKind::kUnknown || kind == InstallKind::kDevelopment) return fallback("not an installed copy");
  fs::path p(program);
  if (kind == InstallKind::kMacApp)  // the .app, from any path inside it (Contents/MacOS/<program> too)
    for (fs::path up = p; up.has_parent_path() && up != up.parent_path(); up = up.parent_path())
      if (up.extension() == ".app") {
        p = up;
        break;
      }
  const fs::path holder = kind == InstallKind::kMacApp || kind == InstallKind::kAppImage ? p.parent_path() : p;
  if (holder.empty()) return fallback("the program's place is unknown");
  if (marked_for(holder, key)) return in(holder.string(), "the folder carries this game's mark");
  std::string why;
  switch (kind) {
    case InstallKind::kWindowsSetupUser:
    case InstallKind::kWindowsSetupMachine:
      return in(holder.string(), "the Setup's folder");
    case InstallKind::kFolder: {
      // Never by its name alone: the original game's own folder is often called exactly that.
      bool no_manifest = false, unseen = false;
      const std::vector<std::string> other = foreign_files(holder.string(), stay, 1, &no_manifest, &unseen);
      if (!no_manifest && !unseen && other.empty()) return in(holder.string(), "the package's folder (only its own files)");
      return fallback("the program's folder (" + holder.string() + ") holds other files");
    }
    case InstallKind::kAppImage: {
      const std::string root = family_root(all_users, &why);
      if (root.empty()) return fallback("no family folder");
      return in((fs::path(root) / name).string(), why.empty() ? "an AppImage's files, in the family folder" : why);
    }
    case InstallKind::kMacApp: {
      if (is_applications_folder(holder.string())) {
        const std::string root = family_root(all_users, &why);
        if (root.empty()) return fallback("no family folder");
        GameLocation l = in((fs::path(root) / name).string(), why.empty() ? "a loose app, moved into the family folder" : why);
        l.move_mac_app = !l.folder.empty();
        return l;
      }
      if (p.extension() == ".app" && holds_only_the_app(holder, program, stay)) return in(holder.string(), "the app's own folder");
      return fallback("the app's folder (" + holder.string() + ") holds other files");
    }
    default:
      return fallback("not an installed copy");
  }
}

bool move_mac_app_into(const std::string& app, const std::string& folder, const std::string& key, std::string* moved_to,
                       std::string* error) {
  std::error_code ec;
  const fs::path from(app), to = fs::path(folder) / fs::path(app).filename();
  if (!fs::is_directory(from, ec)) return *error = app + " is not there", false;
  if (fs::exists(to, ec)) return *error = to.string() + " is already there", false;
  if (!claim_game_folder(folder, key, error)) return false;
  fs::rename(from, to, ec);
  if (ec) return *error = "could not move " + app + " into " + folder + " (" + ec.message() + ")", false;
  *moved_to = to.string();
  std::string ignored;
  write_family_root({fs::path(folder).parent_path().string(), "user", key, ""}, &ignored);
  return true;
}

namespace {
// A symbolic link, or on Windows any reparse point (a junction, which MinGW's std::filesystem takes for a plain folder
// and would walk into): never followed by the move's copy or removal.
bool is_link(const fs::path& p) {
  std::error_code ec;
  if (fs::is_symlink(fs::symlink_status(p, ec))) return true;
#if defined(_WIN32)
  const DWORD a = GetFileAttributesW(p.wstring().c_str());
  return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
#else
  return false;
#endif
}

// The regular files under `dir` (relative) and their sizes, one level at a time; links are counted, not entered.
bool walk_files(const fs::path& dir, const fs::path& rel, std::vector<std::pair<fs::path, uintmax_t>>* files, int* links,
                std::error_code& ec) {
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    const fs::path p = it->path(), r = rel / p.filename();
    if (is_link(p)) {
      ++*links;
      continue;
    }
    if (it->is_directory(ec)) {
      if (!walk_files(p, r, files, links, ec)) return false;
    } else if (it->is_regular_file(ec)) {
      const uintmax_t n = it->file_size(ec);
      if (ec) return false;
      files->push_back({r, n});
    }
  }
  return !ec;
}

// `dir` and what is in it removed, a link inside removed as a link (never what it points at).
void writable(const fs::path& p);
void remove_tree(const fs::path& dir, std::error_code& ec) {
  std::error_code e;
  writable(dir);  // a read-only folder's entries can't go (POSIX); a read-only file can't on Windows
  for (fs::directory_iterator it(dir, e), end; !e && it != end; it.increment(e)) {
    const fs::path p = it->path();
    if (!is_link(p) && it->is_directory(e)) remove_tree(p, ec);
    else if (writable(p), !fs::remove(p, e) || e) ec = e ? e : std::make_error_code(std::errc::io_error);
  }
  if (e) ec = e;
  fs::remove(dir, e);
  if (e) ec = e;
}
}  // namespace

namespace {
// A file or folder made writable (a CD's or an ISO's copy keeps its read-only attribute): removable on Windows, and a
// later update can write over it.
void writable(const fs::path& p) {
  std::error_code ec;
  fs::permissions(p, fs::perms::owner_write, fs::perm_options::add | fs::perm_options::nofollow, ec);
}
// A rename refused because `to` is on another disk (EXDEV; Windows' ERROR_NOT_SAME_DEVICE). Windows refuses a folder
// moved to another volume as ERROR_ACCESS_DENIED instead (bt dev 2, 2026-11-29: E: to C:), so there a refused rename
// whose two volumes differ is another disk too.
bool other_disk(const std::error_code& ec, const fs::path& from, const fs::path& to) {
  if (ec == std::errc::cross_device_link) return true;
#if defined(_WIN32)
  if (ec.category() == std::system_category() && ec.value() == ERROR_NOT_SAME_DEVICE) return true;
  std::vector<wchar_t> a(32768), b(32768);
  if (GetVolumePathNameW(from.wstring().c_str(), a.data(), static_cast<DWORD>(a.size())) &&
      GetVolumePathNameW(to.parent_path().wstring().c_str(), b.data(), static_cast<DWORD>(b.size())))
    return _wcsicmp(a.data(), b.data()) != 0;
#else
  (void)from, (void)to;
#endif
  return false;
}
// What a fill copied into `to` (the files `from` holds, by name), and the folders that leaves empty, removed; anything
// else in `to` stays.
void clear_copied(const fs::path& to, const std::vector<std::pair<fs::path, uintmax_t>>& files) {
  std::error_code ec;
  for (const auto& e : files) {
    const fs::path p = to / e.first;
    if (!is_link(p) && fs::is_regular_file(p, ec)) writable(p), fs::remove(p, ec);
  }
  for (const auto& e : files)
    for (fs::path d = (to / e.first).parent_path(); d != to && d.native().size() > to.native().size(); d = d.parent_path())
      if (is_link(d) || !fs::is_directory(d, ec) || !fs::is_empty(d, ec) || !fs::remove(d, ec)) break;
}
// `inner` is `outer` or a folder inside it, by their real paths, part by part. The real path (links resolved as far as
// the path exists) also gives the folder's own case on Windows and the Mac, so another case of the same folder matches.
bool at_or_inside(const fs::path& outer, const fs::path& inner) {
  std::error_code ec;
  const auto real = [&ec](const fs::path& p) {
    fs::path r = fs::weakly_canonical(p, ec);
    if (ec) ec.clear(), r = fs::absolute(p, ec).lexically_normal();
    return r;
  };
  const fs::path o = real(outer), i = real(inner);
  auto a = o.begin(), b = i.begin();
  for (; a != o.end(); ++a, ++b) {
    if (a->empty() && std::next(a) == o.end()) break;  // a trailing separator
    if (b == i.end()) return false;
    if (*a != *b) return false;
  }
  return true;
}
bool same_place(const std::string& a, const fs::path& b) {
  std::error_code ec;
  if (fs::exists(a, ec) && fs::exists(b, ec)) return fs::equivalent(a, b, ec);
  return fs::path(a).lexically_normal() == b.lexically_normal() || fs::path(a).lexically_normal() == (b / "").lexically_normal();
}
}  // namespace

InstallMove move_user_install(const std::string& from, const std::string& to, const std::function<bool(const std::string&)>& owned,
                              const std::string& remembered) {
  InstallMove r;
  std::error_code ec;
  const fs::path f(from), t(to), part = fs::path(to + ".part");
  if (from.empty() || to.empty()) return r.why = "no game files to move", r;
  // Never into the same folder or one inside it (2026-11-29): a copy there would be removed with the old copy, and a
  // stopped move's mark there would remove the folder holding it. Checked before anything else is looked at or done.
  if (at_or_inside(f, t))
    return r.why = at_or_inside(t, f) ? "the game files are already in " + to
                                      : to + " is inside " + from + ", and a folder can't move into itself: the game files are read where they are",
           r;
  // A copy put in place by a move stopped before its mark went (the mark goes last): finished now, the old copy removed
  // when it is still the game's own one in use.
  if (!is_link(t) && fs::is_regular_file(t / kMovePartMark, ec)) {
    fs::remove(t / kMovePartMark, ec);
    r.why = "an earlier move into " + to + " finished";
    if (fs::is_directory(f, ec) && !is_link(f) && owned && owned(from) && (remembered.empty() || same_place(remembered, f))) {
      remove_tree(f, ec);
      r.moved = true;
      r.why += ec ? ", but the old copy could not be removed: delete " + from + " by hand" : ", the old copy removed";
    }
    return r;
  }
  if (!fs::is_directory(f, ec)) return r.why = "no game files in " + from + " to move", r;
  if (fs::exists(t, ec) && fs::equivalent(f, t, ec)) return r.why = "the game files are already in " + to, r;
  if (is_link(f)) return r.why = from + " is a link to somewhere else: the game files are read where they are", r;
  if (!owned || !owned(from)) return r.why = from + " is not the game's own copy: read where it is", r;
  if (!remembered.empty() && !same_place(remembered, f))  // the player chose another copy since: nothing behind their back
    return r.why = "the game uses " + remembered + ", not " + from + ": nothing moved", r;
  if (is_link(t)) return r.why = to + " is a link to somewhere else: the game files stay in " + from, r;
  // A fill stopped part way (its mark still in `to`, which was empty when it began): what it copied cleared (only the
  // files `from` holds, by name), then the move again; anything else found there is left alone, and nothing moves.
  if (fs::is_regular_file(t / kMoveFillMark, ec)) {
    std::vector<std::pair<fs::path, uintmax_t>> had;
    int skipped = 0;
    walk_files(f, fs::path(), &had, &skipped, ec);
    if (ec) return r.why = from + " could not be read through (" + ec.message() + "): the game files stay there", r;
    clear_copied(t, had);
    fs::remove(t / kMoveFillMark, ec);
    if (!fs::is_empty(t, ec)) return r.why = to + " holds files besides a stopped move's: the game files stay in " + from, r;
    r.why = "a stopped move into " + to + " cleared; ";
  }
  if (fs::exists(t, ec) && !(fs::is_directory(t, ec) && fs::is_empty(t, ec)))
    return r.why += to + " already holds files: the game files stay in " + from, r;
  // An existing (empty) `to` is never renamed over: a Setup made it with its own rights (users-modify for all users),
  // which a renamed folder would not have (it keeps its own), and Windows renames onto no folder. Filled by copy, the
  // files taking `to`'s rights.
  const bool fill = fs::is_directory(t, ec);
  fs::create_directories(t.parent_path(), ec);
  if (!fill) {
    if (fs::exists(part, ec)) {  // a stopped move's, by its mark; anything else is left alone
      if (is_link(part) || !fs::is_regular_file(part / kMovePartMark, ec))
        return r.why += part.string() + " is in the way: the game files stay in " + from, r;
      remove_tree(part, ec);
      if (ec) return r.why += "a stopped move's " + part.string() + " could not be cleared: the game files stay in " + from, r;
    }
    const char* copy_check = std::getenv("RE_KIT_TEST") ? std::getenv("REKIT_MOVE_COPY") : nullptr;  // checks: another disk
    const bool force_copy = copy_check && *copy_check;
    if (!force_copy) {
      fs::rename(f, t, ec);
      if (!ec) return r.moved = true, r.why += "the game files moved from " + from + " to " + to, r;
      // Only another disk is copied across; any other refusal (a file held open, no rights) moves nothing.
      if (!other_disk(ec, f, t)) return r.why += from + " could not be moved (" + ec.message() + "): the game files are read where they are", r;
    }
  }
  // A copy, a check, then a removal: into <to>.part, renamed to `to` (another disk), or into `to` itself (a fill, its
  // mark first and last). Links inside are not copied (nor followed).
  uintmax_t need = 0;
  std::vector<std::pair<fs::path, uintmax_t>> files;
  int links = 0;
  walk_files(f, fs::path(), &files, &links, ec);
  for (const auto& e : files) need += e.second;
  if (ec) return r.why += from + " could not be read through (" + ec.message() + "): the game files stay there", r;
  uintmax_t free = fs::space(t.parent_path(), ec).available;
  if (const char* s = std::getenv("RE_KIT_TEST") ? std::getenv("REKIT_MOVE_FREE") : nullptr; s && *s)  // checks: the room
    free = std::strtoull(s, nullptr, 10), ec.clear();
  if (ec || free < need + need / 20 + (64u << 20))
    return r.why += "not enough room beside " + to + " for the game files (" + std::to_string(need >> 20) + " MB): read where they are, in " + from, r;
  const fs::path dest = fill ? t : part;
  auto give_up = [&](const std::string& what) {
    std::error_code e;
    if (fill) clear_copied(t, files), fs::remove(t / kMoveFillMark, e);
    else remove_tree(part, e);
    r.why += what + ": nothing moved, the game files stay in " + from;
    return r;
  };
  if (fill) {
    if (!(std::ofstream(t / kMoveFillMark) << "A game's files being copied here; removed when the move is done.\n"))
      return give_up("could not write in " + to);
  } else {
    fs::create_directories(part, ec);
    if (ec || !(std::ofstream(part / kMovePartMark) << "A game's files being moved here; removed when the move is done.\n"))
      return give_up("could not write " + part.string());
  }
  for (const auto& [rel, size] : files) {
    fs::create_directories((dest / rel).parent_path(), ec);
    if (!ec) fs::copy_file(f / rel, dest / rel, fs::copy_options::overwrite_existing, ec);
    if (ec) return give_up("could not copy " + narrow_or(rel, kUnnarrowed) + " (" + ec.message() + ")");
    writable(dest / rel);
    if (const char* x = std::getenv("RE_KIT_TEST") ? std::getenv("REKIT_MOVE_FLIP") : nullptr; x && *x && rel == x)  // checks
      if (std::fstream io(dest / rel, std::ios::in | std::ios::out | std::ios::binary); io) io.seekp(0), io.put('#');
    if (fs::file_size(dest / rel, ec) != size || ec) return give_up(narrow_or(rel, kUnnarrowed) + " did not copy whole");
    // Copy, verify, then remove: each file's bytes checked against its source before the old copy can go.
    const std::string want = sha256_path_hex(f / rel);
    if (want.empty() || sha256_path_hex(dest / rel) != want) return give_up(narrow_or(rel, kUnnarrowed) + " did not copy the same");
  }
  // The copy whole: the part mark in `to` (a stop from here on is finished by the next start), then away.
  if (fill) fs::rename(t / kMoveFillMark, t / kMovePartMark, ec);
  else fs::rename(part, t, ec);
  if (ec) return give_up("could not put the copy in place (" + ec.message() + ")");
  fs::remove(t / kMovePartMark, ec);
  r.moved = true;
  if (is_link(f)) ec = std::make_error_code(std::errc::operation_not_permitted);  // changed since it was looked at
  else remove_tree(f, ec);
  r.why += "the game files copied from " + from + " to " + to + (fill ? " (its folder already there" : " (another disk") +
           (links ? ", " + std::to_string(links) + " links inside not copied" : std::string()) + ")" +
           (ec ? ", but the old copy could not be removed: delete " + from + " by hand" : " and the old copy removed");
  return r;
}

}  // namespace rekit
