#include "rekit/old_install.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <system_error>

#include "rekit/portable.h"
#include "narrow.h"
#include "rekit/files.h"
#include "rekit/game_folder.h"
#include "rekit/hash.h"
#include "rekit/manifest.h"
#include "rekit/program_record.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace rekit {
namespace {

// Inno Setup's own files in a folder it installed: the only proof a Setup made it (a zip copy carries the record, and
// gets the mark at its first start).
const char* const kUninstaller[] = {"unins000.exe", "unins000.dat", "unins000.msg"};

// A link, or on Windows any reparse point (a junction too): never followed, never removed.
bool is_link(const fs::path& p) {
  std::error_code ec;
  if (fs::is_symlink(fs::symlink_status(p, ec))) return true;
#if defined(_WIN32)
  const DWORD a = GetFileAttributesW(p.c_str());
  if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT)) return true;
#endif
  return false;
}

bool regular(const fs::path& p) {
  std::error_code ec;
  return !is_link(p) && fs::is_regular_file(fs::symlink_status(p, ec));
}

std::string text_of(const fs::path& p) {
  std::string s;
  if (!narrow(p, &s)) s = "(a name outside this program's code page)";
  return s;
}

// The game=<key> line of the folder's mark; "" without a mark.
std::string mark_key(const fs::path& dir) {
  std::ifstream in(dir / kGameFolderMark, std::ios::binary);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.rfind("game=", 0) == 0) return line.substr(5);
  }
  return "";
}

// The same place, or one inside the other.
bool overlaps(const fs::path& a, const fs::path& b) {
  const fs::path r = a.lexically_relative(b), s = b.lexically_relative(a);
  auto inside = [](const fs::path& rel) { return !rel.empty() && *rel.begin() != ".."; };
  return inside(r) || inside(s);
}

fs::path canon(const std::string& dir) {
  std::error_code ec;
  fs::path p = fs::weakly_canonical(fs::path(dir), ec);
  if (ec) p = fs::path(dir).lexically_normal();
#if defined(_WIN32)
  std::wstring w = p.wstring();  // Windows paths compare without case
  CharLowerBuffW(w.data(), static_cast<DWORD>(w.size()));
  p = w;
#endif
  return p;
}

// The record's lines one by one, as the Setup's pass reads them: "<64 hex>  <path>" (or " *<path>"); any other line
// is skipped and said, never the whole record refused (a path's safety is judged after, line by line).
void record_lines(const std::string& text, std::vector<ManifestEntry>* out, std::vector<std::string>* skipped) {
  size_t at = 0;
  while (at < text.size()) {
    const size_t end = std::min(text.find('\n', at), text.size());
    std::string line = text.substr(at, end - at);
    at = end + 1;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty()) continue;
    bool hex = line.size() >= 67 && line[64] == ' ' && (line[65] == ' ' || line[65] == '*');
    for (size_t i = 0; hex && i < 64; ++i) hex = std::isxdigit(static_cast<unsigned char>(line[i])) != 0;
    if (!hex) {
      skipped->push_back(line.substr(0, 80) + ": not a record line");
      continue;
    }
    std::string sum = line.substr(0, 64);
    std::transform(sum.begin(), sum.end(), sum.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    out->push_back({sum, line.substr(66)});
  }
}

// A first part the game names as the player's (install/ always), compared without case.
bool players_part(const std::string& rel, const OldInstallGame& game) {
  const size_t slash = rel.find('/');
  if (slash == std::string::npos) return false;  // a file at the top is never a folder of the player's
  auto same = [](const std::string& a, const std::string& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](unsigned char x, unsigned char y) {
             return std::tolower(x) == std::tolower(y);
           });
  };
  const std::string first = rel.substr(0, slash);
  if (same(first, "install")) return true;
  return std::any_of(game.players.begin(), game.players.end(), [&](const std::string& p) { return same(first, p); });
}

bool permission(const std::error_code& ec) {
  return ec == std::errc::permission_denied || ec == std::errc::operation_not_permitted || ec == std::errc::read_only_file_system;
}

// One old install, already judged a candidate.
OldInstall clear_one(const fs::path& d, const std::string& dir, const OldInstallGame& game) {
  OldInstall r;
  r.dir = dir;
  std::vector<ManifestEntry> lines;
  std::map<std::string, std::set<std::string>> known;  // a record-less release's: each name's every shipped sum
  std::error_code ec;
  const fs::path record = d / kFilesManifest;
  if (regular(record)) {
    std::ifstream in(record, std::ios::binary);
    if (!in.is_open()) {  // locked or no rights: never read as empty (that cleared the proof and kept the rest), left whole
      r.error = std::string("its record, ") + kFilesManifest + ", can't be read; nothing in it was touched";
      return r;
    }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    record_lines(text, &lines, &r.skipped);
  } else {
    r.by_name = true;  // no record: the known-files table, one line per name (its sums in `known`)
    for (const ManifestEntry& e : game.known_files)
      if (known[e.path].insert(e.sha256).second && known[e.path].size() == 1) lines.push_back({"", e.path});
  }
  std::set<fs::path> folders;  // the record's folders (an earlier run's partial clear may have emptied some)
  std::set<std::string> ours;  // the record's first parts: a folder of the record's is listed file by file
  for (const ManifestEntry& e : lines) {
    const std::string rel = safe_relative(e.path);
    if (rel.empty()) {
      r.skipped.push_back(e.path + ": leaves the folder");
      continue;
    }
    if (players_part(rel, game)) {
      r.skipped.push_back(rel + ": in " + rel.substr(0, rel.find('/')) + "/, the player's");
      continue;
    }
    ours.insert(rel.substr(0, rel.find('/')));
    fs::path p = d;
    bool link = false;
    for (const fs::path& part : fs::path(rel)) {
      p /= part;
      if (is_link(p)) {
        link = true;
        break;
      }
    }
    if (link) {
      r.skipped.push_back(rel + ": a link, not followed");
      continue;
    }
    for (fs::path f = p.parent_path(); f.native().size() > d.native().size(); f = f.parent_path()) folders.insert(f);
    if (!regular(p)) continue;  // gone already, or not a file
    const std::string sum = sha256_path_hex(p);
    if (r.by_name ? !known[e.path].count(sum) : sum != e.sha256) continue;  // changed: the player's now
    if (!fs::remove(p, ec) && ec) {
      if (permission(ec)) r.retry = true;
      if (r.error.empty()) r.error = rel + ": " + ec.message();
      continue;
    }
  }
  if (r.error.empty() && !r.retry) {
    // Nothing of ours that matches is left: the record, the uninstaller and the mark go too.
    for (const char* n : kUninstaller)
      if (regular(d / n)) fs::remove(d / n, ec);
    if (regular(record)) fs::remove(record, ec);
    if (regular(d / kGameFolderMark)) fs::remove(d / kGameFolderMark, ec);
    // The record's folders left empty, deepest first (an empty one is all fs::remove takes); then the folder itself.
    std::vector<fs::path> up(folders.begin(), folders.end());
    std::sort(up.begin(), up.end(), [](const fs::path& a, const fs::path& b) { return a.native().size() > b.native().size(); });
    for (const fs::path& f : up)
      if (!is_link(f) && fs::is_directory(fs::symlink_status(f, ec)) && fs::is_empty(f, ec) && !ec) fs::remove(f, ec);
    if (fs::is_empty(d, ec) && !ec && fs::remove(d, ec)) {
      r.removed = true;
      return r;
    }
  }
  // What stayed: a folder the record never named as one entry ("mods/", "install/"), anything else file by file.
  for (auto it = fs::recursive_directory_iterator(d, fs::directory_options::skip_permission_denied, ec);
       !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
    const fs::path rel = it->path().lexically_relative(d);
    const bool top = std::distance(rel.begin(), rel.end()) == 1;
    std::string name = text_of(rel);
    std::replace(name.begin(), name.end(), '\\', '/');
    if (is_link(it->path())) {
      r.kept.push_back(name);
      it.disable_recursion_pending();
    } else if (it->is_directory(ec)) {
      if (top && !ours.count(name)) {
        r.kept.push_back(name + "/");
        it.disable_recursion_pending();
      }
    } else {
      r.kept.push_back(name);
    }
  }
  std::sort(r.kept.begin(), r.kept.end());
  return r;
}

}  // namespace

std::vector<fs::path> registered_install_locations(const std::vector<std::string>& app_ids) {
  std::vector<fs::path> out;
#if defined(_WIN32)
  for (HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE})
    for (REGSAM view : {KEY_WOW64_64KEY, KEY_WOW64_32KEY})
      for (const std::string& id : app_ids) {
        const std::wstring key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" +
                                 std::wstring(id.begin(), id.end()) + L"_is1";  // a GUID: ASCII
        HKEY k = nullptr;
        if (RegOpenKeyExW(root, key.c_str(), 0, KEY_READ | view, &k) != ERROR_SUCCESS) continue;
        wchar_t value[2048];
        DWORD size = sizeof(value) - sizeof(wchar_t), type = 0;
        if (RegQueryValueExW(k, L"InstallLocation", nullptr, &type, reinterpret_cast<BYTE*>(value), &size) == ERROR_SUCCESS &&
            (type == REG_SZ || type == REG_EXPAND_SZ)) {
          value[size / sizeof(wchar_t)] = 0;
          if (value[0]) out.emplace_back(std::wstring(value));
        }
        RegCloseKey(k);
      }
#else
  (void)app_ids;
#endif
  return out;
}

std::vector<OldInstall> clear_old_installs(const OldInstallGame& game, const std::string& own_dir) {
  if (portable().on) return {};  // a portable copy touches nothing outside its folder (rekit/portable.h)
  std::vector<std::string> candidates = game.folders;
  if (!game.user_folder.empty()) {
    const ProgramRecord rec = read_program_record(game.user_folder);
    if (!rec.program.empty() && (rec.game.empty() || rec.game == game.key))
      candidates.push_back(fs::path(rec.program).parent_path().string());
  }
  std::vector<fs::path> registered;
  for (const fs::path& p : game.registered ? game.registered() : registered_install_locations(game.app_ids)) {
    std::string s;
    // A location this program can't spell can't be told apart from a candidate: none is cleared then.
    if (!narrow(p, &s)) return {};
    registered.push_back(canon(s));
  }
  const fs::path own = own_dir.empty() ? fs::path() : canon(own_dir);
  std::vector<OldInstall> out;
  std::set<fs::path> seen;
  for (const std::string& dir : candidates) {
    if (dir.empty()) continue;
    const fs::path d = canon(dir);
    if (!seen.insert(d).second) continue;
    std::error_code ec;
    const fs::path real(dir);
    if (is_link(real) || !fs::is_directory(fs::symlink_status(real, ec))) continue;  // gone, a file, or a link
    if (!own.empty() && overlaps(d, own)) continue;                                   // this install's
    if (std::any_of(registered.begin(), registered.end(), [&](const fs::path& r) { return r == d; })) continue;
    if (!regular(real / "unins000.dat") && !regular(real / "unins000.exe")) continue;  // not a Setup's
    const std::string key = mark_key(real);
    if (!key.empty() && key != game.key) continue;  // another game's
    // Nothing to go by: no record, and no names for a release that wrote none (then only beside its unins000.exe).
    if (!regular(real / kFilesManifest) && game.known_files.empty()) continue;
    out.push_back(clear_one(real, dir, game));
  }
  return out;
}

bool parse_known_files(const std::string& text, std::vector<ManifestEntry>* out, std::string* why) {
  out->clear();
  size_t at = 0;
  int number = 0;
  while (at < text.size()) {
    const size_t end = std::min(text.find('\n', at), text.size());
    std::string line = text.substr(at, end - at);
    at = end + 1, ++number;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty() || line[0] == '#') continue;
    bool ok = line.size() >= 67 && line[64] == ' ' && (line[65] == ' ' || line[65] == '*');
    for (size_t i = 0; ok && i < 64; ++i) ok = std::isxdigit(static_cast<unsigned char>(line[i])) != 0;
    const std::string name = ok ? line.substr(66) : std::string();
    if (!ok || !is_safe_relative(name)) {
      out->clear();
      *why = "line " + std::to_string(number) + ": " + (ok ? "not a plain relative name" : "not \"<sha256>  <name>\"");
      return false;
    }
    std::string sum = line.substr(0, 64);
    std::transform(sum.begin(), sum.end(), sum.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    out->push_back({sum, name});
  }
  return true;
}

bool old_install_said(const OldInstall& r) {
  return !r.removed && (r.retry || !r.kept.empty() || !r.error.empty());
}

std::string old_install_words(const OldInstall& r, const std::string& title) {
  const std::string head = "The earlier " + title + " folder " + r.dir;
  if (r.removed) return head + " was removed.";
  if (r.retry) return head + " can't be cleared without an administrator; it will be tried again at the next start.";
  if (!r.kept.empty()) {
    std::string s = head + " was cleared; these files in it are yours and stayed: ";
    const size_t shown = std::min<size_t>(r.kept.size(), 5);
    for (size_t i = 0; i < shown; ++i) s += (i ? ", " : "") + r.kept[i];
    if (r.kept.size() > shown) s += ", and " + std::to_string(r.kept.size() - shown) + " more";
    return s + ".";
  }
  return head + " couldn't be cleared: " + r.error + ".";
}

std::string old_install_note(const std::string& user_folder, const std::vector<OldInstall>& results, const std::string& title) {
  const fs::path file = user_folder.empty() ? fs::path() : fs::path(user_folder) / kOldInstallsSaid;
  std::set<std::string> said;
  if (!file.empty()) {
    std::ifstream in(file, std::ios::binary);
    for (std::string line; std::getline(in, line);) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (!line.empty()) said.insert(line);
    }
  }
  std::string words;
  std::vector<std::string> retries;  // each folder left to wait (a retry, or an error such as an unreadable record)
  for (const OldInstall& r : results) {
    const bool waits = !r.removed && (r.retry || !r.error.empty());
    if (waits) retries.push_back(r.dir);
    if (!old_install_said(r) || (waits && said.count(r.dir))) continue;
    words += (words.empty() ? "" : " ") + old_install_words(r, title);
  }
  if (!file.empty()) {
    std::error_code ec;
    if (retries.empty()) {
      fs::remove(file, ec);
    } else if (std::set<std::string>(retries.begin(), retries.end()) != said) {
      fs::create_directories(file.parent_path(), ec);
      std::ofstream out(file, std::ios::binary | std::ios::trunc);
      for (const std::string& d : retries) out << d << "\n";
    }
  }
  return words;
}

std::string old_install_log(const OldInstall& r, const std::string& title) {
  std::string s = old_install_words(r, title);
  if (r.by_name) s += " (by name and sum: no record)";
  if (!r.error.empty() && (r.retry || !r.kept.empty())) s += " (" + r.error + ")";
  for (const std::string& k : r.skipped) s += " [line skipped: " + k + "]";
  return s;
}

}  // namespace rekit
