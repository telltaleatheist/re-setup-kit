#include "rekit/files.h"

#include <algorithm>
#include <cctype>
#include <functional>
#include <cstdio>
#include <vector>
#include <filesystem>
#include <fstream>

#include "narrow.h"
#include "rekit/hash.h"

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
uint64_t g_spare = 64u << 20;
}  // namespace

uint64_t& space_spare() { return g_spare; }

std::string safe_relative(const std::string& entry) {
  std::string out;
  size_t at = 0;
  std::string p = entry;
  std::replace(p.begin(), p.end(), '\\', '/');
  if (p.empty() || p[0] == '/') return "";  // absolute, a share
  for (const char c : p)  // a drive or a stream (':'), a control character: never a file we write
    if (c == ':' || static_cast<unsigned char>(c) < 0x20 || c == 0x7f) return "";
  while (at <= p.size()) {
    const size_t end = std::min(p.find('/', at), p.size());
    const std::string part = p.substr(at, end - at);
    at = end + 1;
    if (part.empty() || part == ".") continue;
    if (part == "..") return "";
    out += (out.empty() ? "" : "/") + part;
  }
  return out;
}

bool is_safe_relative(const std::string& p) { return !p.empty() && safe_relative(p) == p; }

std::string temp_folder(std::string* why) {
  std::error_code ec;
  const fs::path t = fs::temp_directory_path(ec);
  if (ec || t.empty()) return why ? *why = "this computer has no temp folder" : std::string(), std::string();
  std::string s;
  if (narrow(t, &s)) return s;
#if defined(_WIN32)
  wchar_t brief[MAX_PATH];
  const DWORD n = GetShortPathNameW(t.c_str(), brief, MAX_PATH);
  if (n > 0 && n < MAX_PATH && narrow(fs::path(std::wstring(brief, n)), &s)) return s;
#endif
  if (why) *why = "the temp folder's name is outside this program's code page, and it has no short name";
  return {};
}

bool path_inside(const std::string& base, const std::string& p) {
  std::error_code ec;
  const fs::path b = fs::weakly_canonical(fs::path(base), ec), q = fs::weakly_canonical(fs::path(p), ec);
  if (ec) return false;
  const fs::path rel = q.lexically_relative(b);
  return !rel.empty() && rel != "." && *rel.begin() != "..";
}

bool has_room(const std::string& dir, int64_t size, uint64_t* needed, uint64_t* free) {
  std::error_code ec;
  const fs::space_info sp = fs::space(fs::path(dir), ec);
  if (ec || size < 0 || sp.available >= static_cast<uint64_t>(size) + g_spare) return true;
  if (needed) *needed = static_cast<uint64_t>(size) + g_spare;
  if (free) *free = sp.available;
  return false;
}

bool swap_in_folder(const std::string& tmp, const std::string& out, const std::string& marker, std::error_code& ec) {
  const fs::path old = out + ".old";
  std::error_code e2;
  const bool had = fs::exists(out, e2);
  if (had && !fs::exists(fs::path(out) / marker, e2) && !fs::is_empty(out, e2)) {
    ec = std::make_error_code(std::errc::directory_not_empty);
    return false;
  }
  if (fs::exists(old / marker, e2)) fs::remove_all(old, e2);
  if (had) {
    fs::rename(out, old, ec);
    if (ec) return false;
  }
  fs::create_directories(fs::path(out).parent_path(), e2);
  fs::rename(tmp, out, ec);
  if (ec) {
    if (had) fs::rename(old, out, e2);  // the old one back
    return false;
  }
  fs::remove_all(old, e2);
  return true;
}

namespace {
bool fill_name(const fs::path& name) {
  const std::string n = name.string();
  return n == kFillStage || n == kFillOld || n == kFillMark || n == kFillLock;
}

bool write_phase(const fs::path& out, const char* phase) {
  std::ofstream f(out / kFillMark, std::ios::trunc);
  f << "A new copy being put in place here (re-setup-kit); removed when it is done.\nphase=" << phase << "\n";
  f.close();
  return static_cast<bool>(f);
}

std::string read_phase(const fs::path& out) {
  std::ifstream f(out / kFillMark);
  std::string line, phase;
  while (std::getline(f, line))
    if (line.rfind("phase=", 0) == 0) phase = line.substr(6);
  while (!phase.empty() && (phase.back() == '\r' || phase.back() == ' ')) phase.pop_back();
  return phase;
}

// Every entry of `from` but the kit's names renamed into `to` (made here); the names moved into `moved`.
bool move_entries(const fs::path& from, const fs::path& to, std::vector<fs::path>* moved, std::error_code& ec) {
  fs::create_directories(to, ec);
  if (ec) return false;
  std::vector<fs::path> names;
  for (auto it = fs::directory_iterator(from, ec); !ec && it != fs::directory_iterator(); it.increment(ec))
    if (!fill_name(it->path().filename())) names.push_back(it->path().filename());
  if (ec) return false;
  for (const fs::path& n : names) {
    std::error_code e;
    if (fs::exists(fs::symlink_status(to / n, e))) fs::remove_all(to / n, e);  // a stopped run's half: the newer wins
    fs::rename(from / n, to / n, ec);
    if (ec) return false;
    if (moved) moved->push_back(n);
  }
  return true;
}

// Up from phase=up: the stage's entries into `out`, then the old and the stage removed, the mark last.
bool fill_up(const fs::path& out, std::error_code& ec) {
  const fs::path stage = out / kFillStage, old = out / kFillOld;
  std::error_code e;
  if (fs::is_directory(stage, e) && !move_entries(stage, out, nullptr, ec)) return false;
  fs::remove_all(old, e);
  fs::remove_all(stage, e);
  fs::remove(out / kFillMark, ec);
  return !ec;
}
}  // namespace

bool filling(const std::string& out) {
  std::error_code ec;
  return fs::is_regular_file(fs::path(out) / kFillMark, ec);
}

bool finish_fill(const std::string& out) {
  if (!filling(out)) return false;
  const fs::path o(out);
  std::error_code ec;
  if (read_phase(o) == "up") {
    fill_up(o, ec);
    return true;
  }
  // phase=clear (or a mark cut short): the old copy's entries go on into .rekit-old, then up as above. The stage was
  // whole when the mark was written, so the copy put in is the new one either way.
  if (!fs::is_directory(o / kFillStage, ec)) {  // no new copy to put in: the old one back
    move_entries(o / kFillOld, o, nullptr, ec);
    fs::remove_all(o / kFillOld, ec);
    fs::remove(o / kFillMark, ec);
    return true;
  }
  if (move_entries(o, o / kFillOld, nullptr, ec) && write_phase(o, "up")) fill_up(o, ec);
  return true;
}

std::string stage_folder(const std::string& out) {
  const fs::path o(out);
  std::error_code ec;
  if (!fs::is_directory(o, ec) || fs::is_symlink(fs::symlink_status(o, ec))) return out + ".new";
  finish_fill(out);
  if (!filling(out)) {  // a stage or old folder with no mark: a run stopped while staging, the copy here is whole
    fs::remove_all(o / kFillStage, ec);
    fs::remove_all(o / kFillOld, ec);
  }
  return (o / kFillStage).string();
}

std::string fill_lock(const std::string& out) {
  std::error_code ec;
  return fs::is_directory(out, ec) ? (fs::path(out) / kFillLock).string() : out + ".lock";
}

bool put_in_folder(const std::string& stage, const std::string& out, const std::string& marker, std::error_code& ec) {
  const fs::path o(out), s(stage);
  std::error_code e;
  if (s.lexically_normal() != (o / kFillStage).lexically_normal()) return swap_in_folder(stage, out, marker, ec);
  if (!fs::is_directory(s, e)) {
    ec = std::make_error_code(std::errc::no_such_file_or_directory);
    return false;
  }
  if (!fs::exists(o / marker, e)) {  // only our own copy is replaced, or a folder holding nothing but the kit's names
    for (auto it = fs::directory_iterator(o, e); !e && it != fs::directory_iterator(); it.increment(e))
      if (!fill_name(it->path().filename())) {
        ec = std::make_error_code(std::errc::directory_not_empty);
        return false;
      }
  }
  fs::remove_all(o / kFillOld, e);
  if (!write_phase(o, "clear")) {
    ec = std::make_error_code(std::errc::permission_denied);
    fs::remove(o / kFillMark, e);
    return false;
  }
  std::vector<fs::path> cleared, up;
  auto back = [&] {  // every move undone: the new entries back to the stage, the old back to `out`
    std::error_code b;
    for (const fs::path& n : up) fs::rename(o / n, s / n, b);
    for (const fs::path& n : cleared) fs::rename(o / kFillOld / n, o / n, b);
    fs::remove_all(o / kFillOld, b);
    fs::remove(o / kFillMark, b);
    return false;
  };
  if (!move_entries(o, o / kFillOld, &cleared, ec)) return back();
  // phase=up before the first new entry goes up: a stop from here on is finished forward (finish_fill), never
  // taken for the clearing (which would move the new entries already up into the old).
  if (!write_phase(o, "up")) {
    ec = std::make_error_code(std::errc::permission_denied);
    return back();
  }
  if (!move_entries(s, o, &up, ec)) return back();
  fs::remove_all(o / kFillOld, e);
  fs::remove_all(s, e);
  fs::remove(o / kFillMark, ec);
  return !ec;
}

bool left_out(const std::vector<LeaveOut>& list, const std::string& name, const std::function<std::string()>& sha256) {
  const auto lower = [](std::string t) {
    for (char& c : t) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return t;
  };
  const std::string n = lower(name);
  std::string have;  // the file's hash, read once if asked
  for (const LeaveOut& o : list) {
    if (o.name.empty() || lower(o.name) != n) continue;
    if (o.sha256.empty()) return true;
    if (have.empty() && sha256) have = lower(sha256());
    if (!have.empty() && have == lower(o.sha256)) return true;
  }
  return false;
}

CopyResult copy_folder(const std::string& from, const std::string& to, const CopyProgress& progress,
                       const std::vector<LeaveOut>& leave_out) {
  CopyResult r;
  std::error_code ec;
  if (!fs::is_directory(from, ec)) return r.error = from + " is not a folder", r;
  if (fs::exists(to, ec)) return r.error = to + " already exists", r;
  if (path_inside(from, to) || path_inside(to, from)) return r.error = "cannot copy a folder into itself", r;
  // What is copied, and its size.
  struct Item {
    fs::path src;
    std::string rel;
    uint64_t size;
  };
  std::vector<Item> items;
  uint64_t total = 0;
  // Links are followed (a folder linked in from elsewhere is part of the game), each folder once on the way
  // down: a link back up is skipped.
  std::vector<fs::path> down;
  bool too_many = false;
  std::function<void(const fs::path&, const std::string&, int)> walk = [&](const fs::path& dir, const std::string& rel, int depth) {
    std::error_code e;
    const fs::path real = fs::canonical(dir, e);
    if (e || depth > 16 || std::find(down.begin(), down.end(), real) != down.end()) return;
    down.push_back(real);
    for (auto it = fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, e);
         !e && it != fs::directory_iterator(); it.increment(e)) {
      if (items.size() > 200000) {
        too_many = true;
        break;
      }
      std::string name, whole;
      if (!narrow(it->path().filename(), &name) || !narrow(it->path(), &whole)) continue;  // no game names it
      const std::string child = rel.empty() ? name : rel + "/" + name;
      std::error_code e2;
      if (fs::is_directory(it->path(), e2)) {
        walk(it->path(), child, depth + 1);
      } else if (fs::is_regular_file(it->path(), e2) && !safe_relative(child).empty() &&
                 !left_out(leave_out, name, [&] { return sha256_path_hex(it->path()); })) {
        const uint64_t size = fs::file_size(it->path(), e2);
        if (!e2) items.push_back({it->path(), child, size}), total += size;
      }
    }
    down.pop_back();
  };
  walk(from, "", 0);
  if (too_many) return r.error = from + " has too many files", r;
  if (ec) return r.error = "cannot read " + from + ": " + ec.message(), r;
  fs::create_directories(fs::path(to).parent_path(), ec);
  ec.clear();
  if (!has_room(fs::path(to).parent_path().string(), static_cast<int64_t>(total), &r.needed, &r.free)) {
    r.no_space = true;
    r.error = "not enough free space";
    return r;
  }
  auto fail = [&](const std::string& why) {
    std::error_code e2;
    fs::remove_all(to, e2);
    r.ok = false;
    r.error = why;
    return r;
  };
  if (!fs::create_directories(to, ec) || ec) return fail("cannot make " + to);
  std::vector<char> buf(1 << 20);
  for (const Item& item : items) {
    if (progress && !progress(r.bytes, total, item.rel)) {
      r.cancelled = true;
      return fail("cancelled");
    }
    const fs::path dst = fs::path(to) / item.rel;
    fs::create_directories(dst.parent_path(), ec);
    std::FILE* in = std::fopen(item.src.string().c_str(), "rb");
    if (!in) return fail("cannot read " + item.src.string());
    std::FILE* out = std::fopen(dst.string().c_str(), "wb");
    if (!out) {
      std::fclose(in);
      return fail("cannot write " + dst.string());
    }
    bool good = true;
    uint64_t done_here = 0;
    for (size_t n; (n = std::fread(buf.data(), 1, buf.size(), in)) > 0;) {
      if (std::fwrite(buf.data(), 1, n, out) != n) {
        good = false;
        break;
      }
      done_here += n;
      if (progress && done_here % (8u << 20) < n && !progress(r.bytes + done_here, total, item.rel)) {
        std::fclose(in);
        std::fclose(out);
        r.cancelled = true;
        return fail("cancelled");
      }
    }
    good = good && !std::ferror(in);
    std::fclose(in);
    if (std::fclose(out) != 0) good = false;
    if (!good) return fail("cannot copy " + item.rel + " (is the disk full?)");
    r.bytes += done_here;
    ++r.files;
  }
  if (progress) progress(r.bytes, total, "");
  r.ok = true;
  return r;
}

}  // namespace rekit
