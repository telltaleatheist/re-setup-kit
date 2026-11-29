#include "rekit/shared_original.h"
#include "rekit/files.h"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>

#include "rekit/family_root.h"
#include "rekit/game_folder.h"
#include "rekit/hash.h"
#include "rekit/manifest.h"

namespace fs = std::filesystem;

namespace rekit {
namespace {

std::string read_text(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

bool is_hex64(const std::string& s) {
  return s.size() == 64 && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c) || (c >= 'a' && c <= 'f'); });
}

// A relative path with no empty, "." or ".." part and no drive or root: never outside the install.
bool safe_path(const std::string& p) {
  if (p.empty() || p.front() == '/' || p.find('\\') != std::string::npos || p.find(':') != std::string::npos) return false;
  std::istringstream in(p);
  for (std::string part; std::getline(in, part, '/');)
    if (part.empty() || part == "." || part == "..") return false;
  return p.back() != '/';
}

bool is_link(const fs::path& p) {
  std::error_code ec;
  return fs::is_symlink(fs::symlink_status(p, ec));
}

bool real_dir(const fs::path& p) {
  std::error_code ec;
  const fs::file_status s = fs::symlink_status(p, ec);
  return !ec && fs::is_directory(s) && !fs::is_symlink(s);
}

bool same_as_any(const fs::path& p, const std::vector<std::string>& list) {
  std::error_code ec;
  for (const std::string& x : list)
    if (!x.empty() && fs::exists(x, ec) && fs::equivalent(p, x, ec)) return true;
  return false;
}

bool marked_for(const fs::path& folder, std::string* key) {
  const std::string text = read_text(folder / kGameFolderMark);
  const size_t at = text.find("game=");
  if (at == std::string::npos || (at > 0 && text[at - 1] != '\n')) return false;
  const size_t end = text.find('\n', at);
  *key = text.substr(at + 5, end == std::string::npos ? std::string::npos : end - at - 5);
  while (!key->empty() && (key->back() == '\r' || key->back() == ' ')) key->pop_back();
  return !key->empty();
}

// `from` copied to `to` as bytes (no link, no clone), hashed as it goes. False with `why`.
bool copy_checked(const fs::path& from, const fs::path& to, const SourceFile& want, uint64_t* done, uint64_t total,
                  const std::function<bool(double, const std::string&)>& progress, bool* cancelled, std::string* why) {
  std::error_code ec;
  const fs::file_status s = fs::symlink_status(from, ec);
  if (ec || !fs::exists(s)) return *why = want.path + " is missing", false;
  if (!fs::is_regular_file(s)) return *why = want.path + " is not a plain file", false;
  std::ifstream in(from, std::ios::binary);
  if (!in) return *why = want.path + " could not be read", false;
  fs::create_directories(to.parent_path(), ec);
  std::ofstream out(to, std::ios::binary | std::ios::trunc);
  if (!out) return *why = want.path + " could not be written", false;
  Sha256 h;
  uint64_t n = 0;
  std::vector<char> buf(1 << 20);
  while (in) {
    in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
    const std::streamsize got = in.gcount();
    if (got <= 0) break;
    if (n + static_cast<uint64_t>(got) > want.size) return *why = want.path + " is larger than listed", false;
    h.add(reinterpret_cast<const uint8_t*>(buf.data()), static_cast<size_t>(got));
    out.write(buf.data(), got);
    if (!out) return *why = want.path + " could not be written", false;
    n += static_cast<uint64_t>(got), *done += static_cast<uint64_t>(got);
    if (progress && !progress(total ? static_cast<double>(*done) / static_cast<double>(total) : 1.0, want.path))
      return *cancelled = true, *why = "cancelled", false;
  }
  if (in.bad()) return *why = want.path + " could not be read", false;
  out.close();
  if (!out) return *why = want.path + " could not be written", false;
  if (n != want.size) return *why = want.path + " has " + std::to_string(n) + " bytes, not " + std::to_string(want.size), false;
  if (h.hex() != want.sha256) return *why = want.path + " does not match its SHA-256", false;
  return true;
}

// <out>.part made fresh: a marked one of ours cleared, an unmarked one with anything in it refused.
bool fresh_part(const fs::path& part, std::string* why) {
  std::error_code ec;
  if (is_link(part)) return *why = part.filename().string() + " is a link", false;
  if (fs::exists(part, ec)) {
    if (!real_dir(part)) return *why = part.filename().string() + " is in the way", false;
    if (fs::exists(part / kSharedCopyMark, ec)) fs::remove_all(part, ec);
    else if (!fs::is_empty(part, ec)) return *why = part.filename().string() + " holds files of someone else's", false;
    else fs::remove(part, ec);
    if (fs::exists(part, ec)) return *why = part.filename().string() + " could not be cleared", false;
  }
  if (!fs::create_directories(part, ec) || ec) return *why = part.filename().string() + " could not be made", false;
  std::ofstream m(part / kSharedCopyMark, std::ios::binary);
  m << "# The setup kit's copy of another game's original files, in progress (rekit/shared_original.h).\n";
  m.close();
  if (!m) return fs::remove_all(part, ec), *why = part.filename().string() + " could not be marked", false;
  return true;
}

}  // namespace

bool parse_source_files(const std::string& text, std::vector<SourceFiles>* out, std::string* why) {
  std::vector<SourceFiles> got;
  std::istringstream in(text);
  int n = 0;
  for (std::string line; std::getline(in, line);) {
    ++n;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty() || line[0] == '#') continue;
    const std::string where = "line " + std::to_string(n);
    if (line.rfind("source ", 0) == 0) {
      SourceFiles s;
      const size_t sp = line.find(' ', 7);
      s.sha256 = line.substr(7, sp == std::string::npos ? std::string::npos : sp - 7);
      s.name = sp == std::string::npos ? "" : line.substr(sp + 1);
      if (!is_hex64(s.sha256)) return *why = where + ": not a source's SHA-256", false;
      if (!got.empty() && got.back().files.empty()) return *why = where + ": the source before lists no files", false;
      got.push_back(std::move(s));
      continue;
    }
    if (got.empty()) return *why = where + ": a file before any source", false;
    const size_t a = line.find(' '), b = a == std::string::npos ? a : line.find(' ', a + 1);
    if (b == std::string::npos) return *why = where + ": not \"<sha256> <size> <path>\"", false;
    SourceFile f;
    f.sha256 = line.substr(0, a), f.path = line.substr(b + 1);
    const std::string size = line.substr(a + 1, b - a - 1);
    if (!is_hex64(f.sha256)) return *why = where + ": not a SHA-256", false;
    if (size.empty() || size.size() > 15 || !std::all_of(size.begin(), size.end(), [](unsigned char c) { return std::isdigit(c); }))
      return *why = where + ": not a size", false;
    if (!safe_path(f.path)) return *why = where + ": not a plain relative path", false;
    f.size = std::stoull(size);
    got.back().files.push_back(std::move(f));
  }
  if (got.empty()) return *why = "no source", false;
  if (got.back().files.empty()) return *why = "the last source lists no files", false;
  *out = std::move(got);
  return true;
}

bool write_source_record(const std::string& install, const std::string& sha256, const std::string& name,
                         const std::string& copied_from, std::string* error) {
  char at[32] = {};
  const std::time_t now = std::time(nullptr);
  std::tm t{};
#if defined(_WIN32)
  gmtime_s(&t, &now);
#else
  gmtime_r(&now, &t);
#endif
  std::strftime(at, sizeof at, "%Y-%m-%dT%H:%M:%SZ", &t);
  std::string text = "# The original source these files came from (rekit/shared_original.h).\nsha256=" + sha256 + "\nname=" + name +
                     "\nat=" + at + "\n";
  if (!copied_from.empty()) text += "copied_from=" + copied_from + "\n";
  const fs::path out = fs::path(install) / kSourceRecord, part = fs::path(install) / (std::string(kSourceRecord) + ".part");
  std::error_code ec;
  {
    std::ofstream f(part, std::ios::binary | std::ios::trunc);
    f << text;
    f.close();
    if (!f) return fs::remove(part, ec), *error = "the source record could not be written", false;
  }
  fs::rename(part, out, ec);
  if (ec) return fs::remove(part, ec), *error = "the source record could not be written", false;
  return true;
}

std::string read_source_record(const std::string& install) {
  const fs::path p = fs::path(install) / kSourceRecord;
  if (is_link(p)) return {};
  std::istringstream in(read_text(p));
  for (std::string line; std::getline(in, line);) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.rfind("sha256=", 0) == 0) {
      std::string s = line.substr(7);
      std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
      return is_hex64(s) ? s : std::string();
    }
  }
  return {};
}

std::vector<std::string> shared_original_candidates(const std::string& key, const std::vector<std::string>& sha256s,
                                                    const std::vector<std::string>& exclude,
                                                    const std::vector<std::string>& extra_roots) {
  std::vector<std::string> out;
  std::error_code ec;
  auto consider = [&](const fs::path& install) {
    if (!real_dir(install) || same_as_any(install, exclude)) return;
    for (const std::string& o : out)
      if (fs::equivalent(install, o, ec)) return;
    const std::string sha = read_source_record(install.string());
    if (!sha.empty() && std::find(sha256s.begin(), sha256s.end(), sha) != sha256s.end()) out.push_back(install.string());
  };
  auto children = [&](const fs::path& root, bool marked) {
    if (root.empty() || !real_dir(root)) return;
    std::vector<fs::path> dirs;
    for (fs::directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec))
      if (real_dir(it->path())) dirs.push_back(it->path());
    std::sort(dirs.begin(), dirs.end());
    for (const fs::path& d : dirs) {
      std::string k;
      if (marked && (!marked_for(d, &k) || k == key)) continue;
      consider(d / "install");
    }
  };
  FamilyRoot rec;
  std::vector<std::string> roots;
  if (read_family_root(&rec) && !rec.root.empty()) roots.push_back(rec.root);
  roots.push_back(default_family_root(false));
  roots.push_back(default_family_root(true));
  for (size_t i = 0; i < roots.size(); ++i) {
    bool seen = false;
    for (size_t j = 0; j < i; ++j) seen = seen || roots[j] == roots[i];
    if (!seen) children(roots[i], true);
  }
  children(family_settings_root(), false);
  for (const std::string& r : extra_roots) children(r, false);
  return out;
}

SharedCopy copy_shared_original(const std::vector<SourceFiles>& lists, const std::string& key, const std::string& out,
                                const std::vector<std::string>& exclude,
                                const std::function<bool(const std::string& folder, std::string* why)>& accept,
                                const std::function<bool(double, const std::string&)>& progress,
                                const std::vector<std::string>& extra_roots) {
  SharedCopy r;
  if (lists.empty() || out.empty()) return r;
  std::vector<std::string> shas;
  for (const SourceFiles& l : lists) shas.push_back(l.sha256);
  std::vector<std::string> ex = exclude;
  ex.push_back(out);
  const std::vector<std::string> from = shared_original_candidates(key, shas, ex, extra_roots);
  if (from.empty()) return r;
  const fs::path to(out);
  std::error_code ec;
  // A try killed after its put in place and before its mark came out: ours, made again. Emptied, never removed: an
  // all-users Setup's install\ keeps its rights (rekit/files.h, A folder filled in place).
  if (real_dir(to) && fs::is_regular_file(fs::symlink_status(to / kSharedCopyMark, ec)))
    for (const auto& e : std::vector<fs::directory_entry>(fs::directory_iterator(to, ec), fs::directory_iterator()))
      fs::remove_all(e.path(), ec);
  // Put together inside an install folder that is there (a Setup's), else beside it; nothing beside one that is.
  const fs::path part = real_dir(to) ? fs::path(stage_folder(out)) : fs::path(out + ".part");
  if (is_link(to) || (fs::exists(to, ec) && (!real_dir(to) || !fs::is_empty(to, ec))))
    return r.why = "the install folder already holds files", r;
  std::vector<std::string> reasons;
  for (const std::string& src : from) {
    const std::string sha = read_source_record(src);
    const SourceFiles* list = nullptr;
    for (const SourceFiles& l : lists)
      if (l.sha256 == sha) list = &l;
    if (!list) continue;
    std::string why;
    if (!fresh_part(part, &why)) {
      reasons.push_back(why);
      break;  // nothing of ours can be made there: no other source helps
    }
    uint64_t total = 0, done = 0;
    for (const SourceFile& f : list->files) total += f.size;
    bool ok = true, cancelled = false;
    for (const SourceFile& f : list->files) {
      fs::path s(src), d(part);
      std::istringstream in(f.path);
      for (std::string p; std::getline(in, p, '/');) s /= p, d /= p;
      if (!(ok = copy_checked(s, d, f, &done, total, progress, &cancelled, &why))) break;
    }
    if (ok && !real_dir(src)) ok = false, why = "the other game's files went away";
    // The mark stays until the rename is done: a kill at any point leaves a folder the next try knows as its own.
    if (ok && accept && !accept(part.string(), &why)) ok = false, fs::remove_all(part, ec);
    if (ok) {
      if (!put_in_folder(part.string(), to.string(), kSharedCopyMark, ec))  // `to` is empty or missing, checked above
        ok = false, why = "the copied files could not be put in place", fs::remove_all(part, ec);
      else fs::remove(to / kSharedCopyMark, ec);
    } else {
      fs::remove_all(part, ec);
    }
    if (cancelled) return r.cancelled = true, r.why = "cancelled", r;
    if (!ok) {
      reasons.push_back(src + ": " + why);
      continue;
    }
    std::string error;
    write_manifest(to.string(), {}, nullptr, &error);
    write_source_record(to.string(), sha, list->name, src, &error);
    r.ok = true, r.from = src, r.sha256 = sha;
    return r;
  }
  for (size_t i = 0; i < reasons.size(); ++i) r.why += (i ? "; " : "") + reasons[i];
  return r;
}

}  // namespace rekit
