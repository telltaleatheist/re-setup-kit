#include "rekit/update.h"
#include "rekit/settings.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#if !defined(_WIN32)
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <thread>
#endif
#if defined(__APPLE__)
#include <stdio.h>
#include <sys/time.h>
#endif

#include "json.h"
#include "rekit/archive.h"
#include "rekit/files.h"
#include "narrow.h"
#include "rekit/manifest.h"
#include "rekit/program_record.h"
#include "rekit/game_folder.h"
#include "rekit/original.h"
#include "rekit/portable.h"

namespace fs = std::filesystem;

namespace rekit {
namespace {

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

using detail::Json;

std::string text_of(const Json* j) { return j && j->type == Json::kString ? j->s : std::string(); }
bool true_of(const Json* j) { return j && j->type == Json::kBool && j->s == "true"; }
uint64_t number_of(const Json* j) {
  if (!j || j->type != Json::kNumber || j->s.empty() || j->s.find_first_not_of("0123456789") != std::string::npos) return 0;
  return std::strtoull(j->s.c_str(), nullptr, 10);
}

// An https:// address with a plain host and a printable path (file:/// too with allow_file), as the catalog's others.
bool good_address(const std::string& url, bool allow_file) {
  const bool file = allow_file && url.rfind("file:///", 0) == 0;
  if (!file && url.rfind("https://", 0) != 0) return false;
  const size_t from = file ? 7 : 8, slash = url.find('/', from);
  if (!file) {
    const std::string host = url.substr(from, slash == std::string::npos ? std::string::npos : slash - from);
    if (host.empty() || host.find('.') == std::string::npos || host.find("..") != std::string::npos || host.front() == '.' ||
        host.back() == '.' || host.front() == '-')
      return false;
    for (char c : host)
      if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '.') return false;
  }
  if (url.find("..") != std::string::npos) return false;
  for (size_t k = from; k < url.size(); ++k)
    if (url[k] <= ' ' || url[k] > '~' || url[k] == '\\') return false;
  return true;
}

}  // namespace

const char* install_kind_name(InstallKind k) {
  switch (k) {
    case InstallKind::kDevelopment: return "development";
    case InstallKind::kWindowsSetupUser: return "windows-setup-user";
    case InstallKind::kWindowsSetupMachine: return "windows-setup-machine";
    case InstallKind::kFolder: return "folder";
    case InstallKind::kAppImage: return "appimage";
    case InstallKind::kMacApp: return "mac-app";
    default: return "unknown";
  }
}

bool read_update_catalog(const std::string& catalog_json, bool allow_file, UpdateCatalog* out, std::string* why) {
  *out = UpdateCatalog{}, why->clear();
  Json root;
  if (!detail::parse_json(catalog_json, &root) || root.type != Json::kObject) return *why = "not a catalog (not JSON)", false;
  const Json* homes = root.at("homes");
  if (!homes || homes->type != Json::kArray) return *why = "the catalog lists no homes", false;
  for (const Json& h : homes->items) {
    ReleaseHome home;
    home.key = text_of(h.at("key")), home.releases = text_of(h.at("releases"));
    home.order = static_cast<int>(number_of(h.at("order")));
    const std::string probe = releases_address(home, "repo", 10);
    if (home.key.empty() || home.releases.find("{repo}") == std::string::npos || !good_address(probe, allow_file)) continue;
    if (static_cast<int>(out->homes.size()) < kMaxReleaseHomes) out->homes.push_back(home);
  }
  std::stable_sort(out->homes.begin(), out->homes.end(), [](const ReleaseHome& a, const ReleaseHome& b) { return a.order < b.order; });
  const std::string counts = text_of(root.at("counts"));
  if (good_address(counts, allow_file)) out->counts = counts;
  if (out->homes.empty()) return *why = "the catalog lists no usable home", false;
  return true;
}

std::string releases_address(const ReleaseHome& home, const std::string& repo, int count) {
  std::string url = home.releases;
  for (const auto& [mark, value] : {std::pair<std::string, std::string>{"{repo}", repo}, {"{count}", std::to_string(count)}})
    for (size_t at; (at = url.find(mark)) != std::string::npos;) url.replace(at, mark.size(), value);
  return url;
}

const ReleaseFile* Release::file(const std::string& name) const {
  for (const ReleaseFile& f : files)
    if (f.name == name) return &f;
  return nullptr;
}

bool parse_releases(const std::string& json, std::vector<Release>* out, std::string* why) {
  out->clear(), why->clear();
  Json root;
  if (!detail::parse_json(json, &root)) return *why = "the releases list is not JSON", false;
  if (root.type != Json::kArray) return *why = "the releases list is not a list", false;
  for (const Json& r : root.items) {
    if (r.type != Json::kObject) continue;
    Release rel;
    rel.tag = text_of(r.at("tag_name")), rel.notes = text_of(r.at("body")), rel.page = text_of(r.at("html_url"));
    rel.draft = true_of(r.at("draft")), rel.prerelease = true_of(r.at("prerelease"));
    if (const Json* assets = r.at("assets"); assets && assets->type == Json::kArray)
      for (const Json& a : assets->items) {
        ReleaseFile f{text_of(a.at("name")), text_of(a.at("browser_download_url")), number_of(a.at("size"))};
        if (!f.name.empty() && !f.url.empty()) rel.files.push_back(std::move(f));
      }
    if (!rel.tag.empty()) out->push_back(std::move(rel));
  }
  return true;
}

bool release_tag(const std::string& prefix, const std::string& tag) {
  if (tag.size() <= prefix.size() || tag.compare(0, prefix.size(), prefix) != 0) return false;
  int parts = 0;
  for (size_t i = prefix.size(); i < tag.size();) {
    const size_t from = i;
    while (i < tag.size() && std::isdigit(static_cast<unsigned char>(tag[i]))) ++i;
    if (i == from) return false;
    ++parts;
    if (i == tag.size()) break;
    if (tag[i] != '.' || ++i == tag.size()) return false;
  }
  return parts == 3;
}

std::string release_file_name(const std::string& pattern, const std::string& tag) {
  std::string s = pattern;
  for (size_t at; (at = s.find("{tag}")) != std::string::npos;) s.replace(at, 5, tag);
  const std::string version = version_number(tag);
  for (size_t at; (at = s.find("{version}")) != std::string::npos;) s.replace(at, 9, version);
  return s;
}

std::string catalog_file_pattern(const std::string& catalog_json, const std::string& key, InstallKind kind) {
  const char* slot = nullptr;
  switch (kind) {
    case InstallKind::kWindowsSetupUser:
    case InstallKind::kWindowsSetupMachine: slot = "windows_setup"; break;
#if defined(_WIN32)
    case InstallKind::kFolder: slot = "windows"; break;
#else
    case InstallKind::kFolder: slot = "linux"; break;
#endif
    case InstallKind::kAppImage: slot = "linux"; break;
    case InstallKind::kMacApp: slot = "mac"; break;
    default: return {};
  }
  Json root;
  if (key.empty() || !detail::parse_json(catalog_json, &root) || root.type != Json::kObject) return {};
  const Json* games = root.at("games");
  if (!games || games->type != Json::kArray) return {};
  for (const Json& g : games->items) {
    if (g.type != Json::kObject || text_of(g.at("key")) != key) continue;
    // "files" first (launcher 2.3.0 and this kit on; {version} allowed), then "assets", which released launchers read
    // and which therefore keeps {tag} names.
    std::string p;
    for (const char* list : {"files", "assets"})
      if (const Json* names = g.at(list); p.empty() && names && names->type == Json::kObject) p = text_of(names->at(slot));
    if (p.empty() || p.size() > 160 || (p.find("{tag}") == std::string::npos && p.find("{version}") == std::string::npos)) return {};
    for (const char c : p)  // a plain file name: never a path, never anything a shell or URL treats specially
      if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == '.' || c == '{' || c == '}' || c == '+'))
        return {};
    if (p.find("..") != std::string::npos) return {};
    return p;
  }
  return {};
}

UpdateCheck judge_update(const UpdateRecipe& recipe, const std::vector<HomeAnswer>& answers) {
  UpdateCheck c;
  const std::string current = version_number(recipe.tag);
  if (current.empty() || recipe.tag.compare(0, recipe.tag_prefix.size(), recipe.tag_prefix) != 0)
    return c.words = "This copy's version is unknown, so it cannot be checked for updates.", c;
  // Each home's usable releases, and the newest tag over all of them.
  std::vector<std::vector<Release>> lists(answers.size());
  std::string first_error;
  int read = 0;
  std::string newest;
  for (size_t h = 0; h < answers.size(); ++h) {
    const HomeAnswer& a = answers[h];
    std::string why;
    std::vector<Release> all;
    if (a.json.empty() || !parse_releases(a.json, &all, &why)) {
      if (first_error.empty()) first_error = a.json.empty() ? a.error : why;
      continue;
    }
    ++read;
    const std::string file_of = recipe.file;
    for (Release& r : all) {
      if (r.draft || r.prerelease || !release_tag(recipe.tag_prefix, r.tag) || !r.file(release_file_name(file_of, r.tag))) continue;
      if (newest.empty() || compare_versions(version_number(r.tag), version_number(newest)) > 0) newest = r.tag;
      lists[h].push_back(std::move(r));
    }
  }
  if (read == 0) return c.words = "No update could be checked for: " + (first_error.empty() ? std::string("no home to ask") : first_error) + ".", c;
  if (newest.empty()) return c.kind = UpdateCheck::kUpToDate, c.words = "No release of this game was found.", c;
  c.tag = newest;
  // Notes of every release newer than this program's, newest first, each tag once (the first home with notes for it).
  std::vector<std::pair<std::string, std::string>> notes;
  for (const auto& list : lists)
    for (const Release& r : list) {
      if (compare_versions(version_number(r.tag), current) <= 0) continue;
      const auto had = std::find_if(notes.begin(), notes.end(), [&](const auto& n) { return n.first == r.tag; });
      if (had == notes.end()) notes.emplace_back(r.tag, r.notes);
      else if (had->second.empty()) had->second = r.notes;
    }
  std::stable_sort(notes.begin(), notes.end(), [](const auto& a, const auto& b) {
    return compare_versions(version_number(a.first), version_number(b.first)) > 0;
  });
  c.notes = std::move(notes);
  // The newest as each home has it, with its file, SHA256SUMS and its signature: the download's sources, in order.
  const std::string name = release_file_name(recipe.file, newest);
  for (size_t h = 0; h < lists.size(); ++h)
    for (const Release& r : lists[h]) {
      if (r.tag != newest) continue;
      if (c.page.empty()) c.page = r.page;
      const ReleaseFile *f = r.file(name), *sums = r.file("SHA256SUMS"), *sig = r.file("SHA256SUMS.sig");
      if (f && sums && sig) c.sources.push_back({answers[h].home, *f, *sums, *sig});
    }
  const std::string plain = version_number(newest);
  if (compare_versions(plain, current) <= 0) return c.kind = UpdateCheck::kUpToDate, c.words = "Up to date (" + current + ").", c;
  c.kind = UpdateCheck::kNewer;
  c.words = c.sources.empty() ? "Version " + plain + " is out, but it carries no signed checksums, so it cannot be installed from here."
                              : "Version " + plain + " is available (this copy is " + current + ").";
  return c;
}

std::string sums_line(const std::string& sums, const std::string& name) {
  size_t at = 0;
  while (at < sums.size()) {
    const size_t nl = sums.find('\n', at);
    std::string line = sums.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
    at = nl == std::string::npos ? sums.size() : nl + 1;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.size() < 66) continue;
    std::string hash = line.substr(0, 64);
    for (char& ch : hash) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (hash.find_first_not_of("0123456789abcdef") != std::string::npos || line[64] != ' ') continue;
    std::string file = line.substr(65);
    if (!file.empty() && (file[0] == ' ' || file[0] == '*')) file.erase(0, 1);  // "  name" (text) or " *name" (binary)
    if (file == name) return hash;
  }
  return {};
}

namespace {
// A name that stays across an update: one entry directly in the folder ("install"), never a path.
bool stay_name(const std::string& n) { return !n.empty() && n != "." && n != ".." && n.find_first_of("/\\") == std::string::npos; }
bool there(const fs::path& p) {
  std::error_code ec;
  return fs::exists(fs::symlink_status(p, ec));
}
}  // namespace

std::vector<std::string> mend_stay(const std::string& target, const std::vector<std::string>& stay, const std::string& marker) {
  std::vector<std::string> said;
  std::error_code ec;
  const fs::path to(target);
  if (stay.empty() || marker.empty() || !fs::is_directory(to, ec)) return said;
  for (const fs::path& side : {fs::path(target + ".new"), fs::path(target + ".old")}) {
    if (!fs::is_directory(side, ec) || !there(side / marker)) continue;
    for (const std::string& n : stay) {
      if (!stay_name(n) || there(to / n) || !there(side / n)) continue;
      fs::rename(side / n, to / n, ec);
      said.push_back(ec ? (side / n).string() + " could not be moved back into " + to.string() + " (" + ec.message() + ")"
                        : (side / n).string() + " moved back into " + to.string() + " (an update had stopped part way)");
    }
  }
  return said;
}

std::vector<std::string> clear_stale_old(const std::string& target, const std::string& marker, bool* in_way) {
  std::vector<std::string> said;
  if (in_way) *in_way = false;
  std::error_code ec;
  const fs::path old(target + ".old");
  const fs::file_status st = fs::symlink_status(old, ec);
  if (!fs::exists(st)) return said;
  if (!fs::is_directory(st) || marker.empty() || !there(old / marker)) {
    if (in_way) *in_way = true;
    said.push_back(old.string() + " is in the way and is not this game's: it stays, and the game can't update while it is there");
    return said;
  }
  fs::remove_all(old, ec);
  if (ec && in_way) *in_way = true;
  said.push_back(old.string() + (ec ? " (left by an earlier update) could not be removed (" + ec.message() + ")"
                                    : " (left by an earlier update) removed"));
  return said;
}

std::vector<std::string> foreign_files(const std::string& folder, const std::vector<std::string>& stay, size_t most, bool* no_manifest,
                                       bool* unseen) {
  std::vector<std::string> out;
  *no_manifest = false, *unseen = false;
  std::error_code ec;
  const fs::path root(folder);
  std::ifstream f(root / kFilesManifest, std::ios::binary);
  std::vector<ManifestEntry> entries;
  if (!f || !parse_manifest(std::string(std::istreambuf_iterator<char>(f), {}), &entries) || entries.empty()) {
    *no_manifest = true;
    return out;
  }
  std::vector<std::string> named;
  for (const ManifestEntry& e : entries) named.push_back(e.path);
  std::sort(named.begin(), named.end());
  for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::none, ec);
       !ec && it != fs::recursive_directory_iterator() && out.size() < most; it.increment(ec)) {
    const fs::path rel = it->path().lexically_relative(root);
    std::string top, path;  // a name outside the code page: no manifest names it, so it may not be the game's
    if (!narrow(*rel.begin(), &top) || !narrow(rel, &path)) {
      *unseen = true;
      if (it->is_directory(ec) && !it->is_symlink(ec)) it.disable_recursion_pending();
      if (ec) break;
      continue;
    }
    std::replace(path.begin(), path.end(), '\\', '/');
    if (std::find(stay.begin(), stay.end(), top) != stay.end()) {  // what stays with the copy: not looked inside
      if (it->is_directory(ec) && !it->is_symlink(ec)) it.disable_recursion_pending();
      if (ec) break;
      continue;
    }
    // A link is never followed and never judged: the manifest leaves links out (an AppImage's AppRun, a library's
    // .so names), and moving one aside loses nothing.
    if (it->is_symlink(ec)) {
      it.disable_recursion_pending();
      continue;
    }
    if (it->is_directory(ec)) continue;
    const std::string name = rel.filename().string();
    if (name == ".DS_Store" || path == kFilesManifest) continue;
    if (!rel.has_parent_path() &&
        ((name.rfind("rekit-", 0) == 0 && rel.extension() == ".txt") || name == kGameFolderMark || name == kGamesFolderMark ||
         name == kInstalledMark || lower(name) == kPortableMark))
      continue;
    if (!std::binary_search(named.begin(), named.end(), path)) out.push_back(path);
  }
  if (ec) *unseen = true;  // the walk stopped on something it couldn't read: what it didn't see may not be the game's
  return out;
}

bool swap_in(const std::string& fresh, const std::string& target, const std::string& marker, std::string* error,
             const std::vector<std::string>& stay) {
  std::error_code ec;
  const fs::path to(target), staged(target + ".new"), old(target + ".old");
  mend_stay(target, stay, marker);  // a stopped try's stayed entries back first: the leftovers below are then cleared
  if (!fs::exists(fresh, ec)) return *error = "the new copy is not there: " + fresh, false;
  if (!fs::exists(to, ec)) return *error = "the program to replace is not there: " + target, false;
  for (const fs::path& left : {staged, old}) {  // an earlier try's leftovers, cleared only when they are ours
    const fs::file_status st = fs::symlink_status(left, ec);
    if (!fs::exists(st)) continue;
    const bool ours = fs::is_regular_file(st) || (fs::is_directory(st) && !marker.empty() && fs::exists(left / marker, ec));
    if (!ours) return *error = left.string() + " is in the way and is not this game's: move it and try again", false;
    fs::remove_all(left, ec);
  }
  fs::copy(fresh, staged, fs::copy_options::recursive | fs::copy_options::copy_symlinks, ec);
  if (ec) {
    const std::string why = ec.message();
    fs::remove_all(staged, ec);
    return *error = "the new copy could not be written beside the old one (" + why + ")", false;
  }
  fs::permissions(staged, fs::status(fresh, ec).permissions(), ec);  // an AppImage's execute bit
#if defined(__APPLE__)
  // A Mac app keeps its own folder and takes the new one's Contents, the two exchanged in one step: the Dock follows
  // the folder it was shown (mw3-re docs/launcher.md). Where the disk can't exchange, the whole folder moves.
  if (fs::is_directory(staged, ec) && fs::is_directory(staged / "Contents", ec) && fs::is_directory(to / "Contents", ec) &&
      renamex_np((staged / "Contents").c_str(), (to / "Contents").c_str(), RENAME_SWAP) == 0) {
    utimes(to.c_str(), nullptr);  // the Finder and the Dock read the new icon and name
    fs::remove_all(staged, ec);   // the old Contents; a failure leaves a .new, cleared by the next update
    return true;
  }
#endif
  // What stays with the installed copy goes into the new one before the old moves aside (and is never removed with it).
  std::vector<std::string> carried;
  const auto carry_back = [&]() {
    std::error_code back;
    for (const std::string& n : carried) fs::rename(staged / n, to / n, back);
  };
  if (fs::is_directory(to, ec)) {
    for (const std::string& n : stay)
      if (stay_name(n) && there(staged / n)) {
        fs::remove_all(staged, ec);
        return *error = "the new copy holds " + n + ", which stays with the installed copy (no release ships it)", false;
      }
    for (const std::string& n : stay) {
      if (!stay_name(n) || !there(to / n)) continue;
      fs::rename(to / n, staged / n, ec);
      if (ec) {
        const std::string why = ec.message();
        carry_back();
        fs::remove_all(staged, ec);
        return *error = (to / n).string() + " could not be carried into the new copy (" + why + "); nothing changed", false;
      }
      carried.push_back(n);
    }
  }
  fs::rename(to, old, ec);
  if (ec) {
    const std::string why = ec.message();
    carry_back();
    fs::remove_all(staged, ec);
    return *error = "the old copy could not be moved aside (" + why + ")", false;
  }
  fs::rename(staged, to, ec);
  if (ec) {
    const std::string why = ec.message();
    std::error_code back;
    fs::rename(old, to, back);  // the old one back in its place
    carry_back();
    fs::remove_all(staged, back);
    return *error = "the new copy could not be put in place (" + why + "); the old one is kept", false;
  }
  fs::remove_all(old, ec);  // a failure leaves a .old, cleared by the next update
  return true;
}

UpdatePrefs read_update_prefs(const std::string& user_folder) {
  UpdatePrefs p;
  std::ifstream f(fs::path(user_folder) / kUpdatePrefsName, std::ios::binary);
  for (std::string line; std::getline(f, line);) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line == "ask_at_start=0") p.ask_at_start = false;
    else if (line.rfind("last_check=", 0) == 0) p.last_check = std::strtoll(line.c_str() + 11, nullptr, 10);
    else if (line.rfind("last_version=", 0) == 0) p.last_version = line.substr(13);
  }
  return p;
}

bool write_update_prefs(const std::string& user_folder, const UpdatePrefs& p) {
  std::error_code ec;
  fs::create_directories(user_folder, ec);
  const fs::path path = fs::path(user_folder) / kUpdatePrefsName, part = path.string() + ".part";
  {
    std::ofstream f(part, std::ios::binary | std::ios::trunc);
    f << "# Update choices (re-setup-kit): the start-up check, and when it last asked.\nask_at_start=" << (p.ask_at_start ? 1 : 0)
      << "\nlast_check=" << p.last_check << "\n";
    if (!p.last_version.empty()) f << "last_version=" << p.last_version << "\n";
    if (!f) return false;
  }
  fs::rename(part, path, ec);
  return !ec;
}

bool start_check_due(const UpdatePrefs& p, int64_t now) {
  return p.ask_at_start && (p.last_check > now || now - p.last_check >= static_cast<int64_t>(kit_settings().update_check_hours) * 60 * 60);
}

namespace {
// A value as the site takes it, [A-Za-z0-9._-]{1,40}: anything else becomes '_' (mw3-re's query_part).
std::string query_part(const std::string& s) {
  std::string out;
  for (unsigned char c : s.substr(0, 40)) out += std::isalnum(c) || c == '-' || c == '.' || c == '_' ? static_cast<char>(c) : '_';
  return out.empty() ? std::string("unknown") : out;
}
}  // namespace

bool github_home(const std::string& key) { return key == "gh" || key == "github"; }

std::string count_url(const std::string& base, const std::string& kind, const std::string& game, const std::string& from,
                      const std::string& to, const std::string& agent, const std::string& via, const std::string& src) {
  // An install's from= is empty (nothing was there before); any other empty value is "unknown", as ever.
  return base + (base.find('?') == std::string::npos ? "?" : "&") + "kind=" + query_part(kind) + "&game=" + query_part(game) +
         "&from=" + (kind == "install" ? std::string() : query_part(from)) + "&to=" + query_part(to) + "&launcher=" + query_part(agent) +
         "&via=" + query_part(via) + "&src=" + query_part(src);
}

std::string update_count_url(const std::string& base, const std::string& game, const std::string& from, const std::string& to,
                             bool github, const std::string& agent) {
  return count_url(base, "update", game, from, to, agent, agent == "game" ? "game" : "launcher", github ? "github" : "mirror");
}

StartCount start_count(const std::string& last, const std::string& version, bool first_setup, const std::string& launchers_tag) {
  if (version.empty()) return StartCount::kNone;
  if (last.empty()) return first_setup && launchers_tag.empty() ? StartCount::kInstall : StartCount::kNone;
  if (compare_versions(last, version) >= 0) return StartCount::kNone;
  return !launchers_tag.empty() && compare_versions(version_number(launchers_tag), version) == 0 ? StartCount::kNone : StartCount::kHand;
}

bool note_first_setup(const std::string& user_folder) {
  if (user_folder.empty()) return false;
  std::error_code ec;
  fs::create_directories(user_folder, ec);
  std::ofstream f(fs::path(user_folder) / kFirstSetupName, std::ios::binary | std::ios::trunc);
  f << "# A fresh setup ended ready: the next start counts it once as an install (re-setup-kit, docs/counts.md)\n";
  return static_cast<bool>(f);
}

bool take_first_setup(const std::string& user_folder) {
  if (user_folder.empty()) return false;
  std::error_code ec;
  return fs::remove(fs::path(user_folder) / kFirstSetupName, ec);
}

bool carry_portable_mark(const std::string& target, const std::string& fresh, std::string* error) {
  std::error_code ec;
  const fs::path old = fs::path(target) / kPortableMark, now = fs::path(fresh) / kPortableMark;
  if (!fs::is_regular_file(old, ec)) {
    if (fs::exists(fs::symlink_status(now, ec)) && !fs::remove(now, ec))
      return *error = "the update's " + std::string(kPortableMark) + " could not be taken out (" + ec.message() + ")", false;
    return true;
  }
  std::ifstream in(old, std::ios::binary);
  const std::string text((std::istreambuf_iterator<char>(in)), {});
  if (!in.good() && !in.eof()) return *error = old.string() + " could not be read", false;
  fs::remove(now, ec);
  std::ofstream out(now, std::ios::binary | std::ios::trunc);
  out << text;
  if (!out.flush()) return *error = now.string() + " could not be written", false;
  return true;
}

bool unpack_release(const std::string& archive, const std::string& to, std::string* error) {
  std::error_code ec;
  if (fs::exists(fs::symlink_status(to, ec))) return *error = to + " is in the way", false;
  ArchiveReader r;
  if (!r.open_file(archive)) return *error = "the download could not be opened (" + r.error() + ")", false;
  fs::create_directories(to, ec);
  const auto fail = [&](const std::string& why) {
    fs::remove_all(to, ec);
    *error = why;
    return false;
  };
  ArchiveReader::Entry e;
  std::vector<uint8_t> buf(1 << 16);
  int files = 0;
  while (r.next(&e)) {
    if (e.other) continue;  // links and devices: a game never needs them
    const std::string rel = safe_relative(e.path);
    if (rel.empty()) {
      if (e.path.empty() || e.path == "/" || e.path == "./") continue;
      return fail("the download holds an unsafe path: " + e.path);
    }
    const fs::path out = fs::path(to) / rel;
    if (e.dir) {
      fs::create_directories(out, ec);
      continue;
    }
    fs::create_directories(out.parent_path(), ec);
    std::ofstream f(out, std::ios::binary | std::ios::trunc);
    for (int64_t n; (n = r.read(buf.data(), buf.size())) != 0;) {
      if (n < 0) return fail("the download could not be read (" + r.error() + ")");
      f.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(n));
    }
    if (!f) return fail("a file could not be written: " + rel);
    f.close();
#if !defined(_WIN32)
    // Runnable when the archive says so, else by its name: no '.', or a library (2026-11-28: the whole path was judged,
    // so a top folder like Game-v1.1.3-linux-x86_64/ left the program without its execute bit).
    const std::string name = fs::path(rel).filename().string();
    if ((e.mode > 0 && (e.mode & 0111) != 0) || name.find('.') == std::string::npos || name.find(".so") != std::string::npos)
      fs::permissions(out, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec, fs::perm_options::add, ec);
#endif
    ++files;
  }
  if (!r.error().empty()) return fail("the download could not be read (" + r.error() + ")");
  if (files == 0) return fail("the download holds no files");
  // One top folder holding everything: its contents are the game's folder.
  fs::path only;
  int entries = 0;
  for (const auto& d : fs::directory_iterator(to, ec)) ++entries, only = d.path();
  if (entries == 1 && fs::is_directory(only, ec)) {
    const fs::path lifted = fs::path(to + ".lift");
    fs::remove_all(lifted, ec);
    fs::rename(only, lifted, ec);
    if (!ec) fs::remove(to, ec), fs::rename(lifted, to, ec);
    if (ec) return fail("the download's folder could not be moved (" + ec.message() + ")");
  }
  return true;
}

namespace {
bool script_safe(const std::string& s) { return s.find('%') == std::string::npos && s.find('"') == std::string::npos; }
// The script's start: the code page set to UTF-8 (the script is written in UTF-8, so a path such as C:\Users\José
// reads as written whatever the system's OEM code page is), then wait (at most about two minutes) until the game's process is gone. tasklist lists it as
// "<name> <pid> ..."; ping stands in for a sleep, as timeout refuses to run without a console.
std::string wait_for(unsigned long pid) {
  const std::string p = std::to_string(pid);
  // Out of the game's folder first (FIX, 2026-11-28): cmd starts in the caller's folder, and Windows won't move a folder
  // that is a process's current folder, so the folder swap failed for a game started in its own folder.
  return "@echo off\r\nchcp 65001 >nul\r\nsetlocal\r\ncd /d \"%~dp0\"\r\nset /a tries=0\r\n:wait\r\ntasklist /FI \"PID eq " + p + "\" /NH 2>nul | find \" " + p +
         " \" >nul || goto gone\r\nset /a tries+=1\r\nif %tries% GEQ 120 goto gone\r\nping -n 2 127.0.0.1 >nul\r\ngoto wait\r\n:gone\r\n";
}
// `call :mv "from" "to"`: a move tried again while a file in it is held (a scanner reading what the update just wrote
// keeps it from moving for a moment, 2026-12-01), each failed try noted beside the script (kUpdateRetriesName: by its
// name alone, as the script works in its own folder and %0 is the label here). After the script's last line, which ends
// it: reached only by call.
std::string move_routine() {
  return std::string(":mv\r\nset /a n=0\r\n:mvtry\r\nmove %1 %2 >nul 2>nul && exit /b 0\r\nset /a n+=1\r\necho move %~nx1: try %n% failed>> \"") +
         kUpdateRetriesName + "\"\r\nif %n% GEQ " + std::to_string(kHelperMoveTries) +
         " exit /b 1\r\nset /a w=n/3+2\r\nping -n %w% 127.0.0.1 >nul\r\ngoto mvtry\r\n";
}
// The game started again in its own folder, as Explorer and its shortcuts start it.
std::string finish(const std::string& restart) {
  const size_t slash = restart.find_last_of("\\/");
  const size_t keep = slash == 2 && restart[1] == ':' ? 3 : slash;  // a drive's root keeps its \ ("C:" is C:'s current folder)
  const std::string in = slash == std::string::npos ? std::string() : "/d \"" + restart.substr(0, keep) + "\" ";
  return (restart.empty() ? std::string() : "start \"\" " + in + "\"" + restart + "\"\r\n") + "(goto) 2>nul & del \"%~f0\"\r\n";
}
}  // namespace

std::string windows_setup_script(const std::string& setup, bool all_users, unsigned long pid, const std::string& restart,
                                 const std::string& dir) {
  if (!script_safe(setup) || !script_safe(restart) || !script_safe(dir)) return {};
  return wait_for(pid) + "start \"\" /wait \"" + setup + "\" /VERYSILENT /SUPPRESSMSGBOXES /NORESTART " +
         (all_users ? "/ALLUSERS" : "/CURRENTUSER") + (dir.empty() ? std::string() : " \"/DIR=" + dir + "\"") +
         // Its exit code, negative ones too (if errorlevel 1 misses those), for the next start and the launcher.
         "\r\nif not \"%errorlevel%\"==\"0\" echo setup %errorlevel% " + (all_users ? "all" : "user") + "> \"%~dp0" + kUpdateFailedName +
         "\"\r\ndel \"" + setup + "\" >nul 2>nul\r\n" + finish(restart);
}

std::string windows_folder_script(const std::string& fresh, const std::string& target, unsigned long pid, const std::string& restart,
                                  const std::vector<std::string>& stay) {
  if (!script_safe(fresh) || !script_safe(target) || !script_safe(restart)) return {};
  std::vector<std::string> names;
  for (const std::string& n : stay)
    if (stay_name(n)) {
      if (!script_safe(n)) return {};
      names.push_back(n);
    }
  const std::string old = target + ".old";
  std::string carry, back;  // what stays: into the new copy first, back into the old on a failure
  for (const std::string& n : names) {
    const std::string in = "\"" + target + "\\" + n + "\"", out = "\"" + fresh + "\\" + n + "\"";
    carry += "if exist " + in + " call :mv " + in + " " + out + " || goto back\r\n";
    back += "if exist " + out + " if not exist " + in + " call :mv " + out + " " + in + "\r\n";
  }
  // Never a silent skip (2026-11-28: a .old left behind made every later update do nothing while the game restarted as
  // if updated): a .old still there, or a move that fails, takes the failure path, which leaves the reason beside the
  // script for the next start (kUpdateFailedName). The game clears its own .old before writing this (clear_stale_old).
  // Each move waits out a held file (move_routine) before it counts as failed.
  return wait_for(pid) + "if exist \"" + old + "\" goto back\r\n" + carry + "call :mv \"" + target + "\" \"" + old +
         "\" || goto back\r\ncall :mv \"" + fresh + "\" \"" + target + "\" || (call :mv \"" + old + "\" \"" + target +
         "\" & goto back)\r\nrd /s /q \"" + old + "\"\r\ngoto keep\r\n:back\r\n" + back +
         "echo The update was not put in place: the old copy could not be moved aside or replaced.> \"%~dp0" + kUpdateFailedName +
         "\"\r\n:keep\r\n" + finish(restart) + move_routine();
}

std::vector<std::string> posix_restart_command(unsigned long pid, const std::vector<std::string>& restart) {
  std::vector<std::string> args = {"/bin/sh", "-c",
                                   "n=0; while kill -0 " + std::to_string(pid) +
                                       " 2>/dev/null && [ $n -lt 600 ]; do n=$((n+1)); sleep 0.2; done; exec \"$0\" \"$@\""};
  args.insert(args.end(), restart.begin(), restart.end());
  return args;
}

bool write_update_note(const std::string& user_folder, const UpdateNote& note) {
  std::error_code ec;
  fs::create_directories(user_folder, ec);
  std::ofstream f(fs::path(user_folder) / kUpdateNoteName, std::ios::binary | std::ios::trunc);
  f << "# An update this game installed, reported once by its next start (re-setup-kit)\nfrom=" << note.from << "\nto=" << note.to
    << "\nsrc=" << (note.github ? "github" : "mirror") << "\ncounts=" << note.counts << "\n";
  if (!note.agent.empty()) f << "agent=" << note.agent << "\n";
  return static_cast<bool>(f);
}

bool take_update_note(const std::string& user_folder, UpdateNote* note) {
  const fs::path p = fs::path(user_folder) / kUpdateNoteName;
  std::ifstream f(p, std::ios::binary);
  if (!f) return false;
  *note = UpdateNote{};
  for (std::string line; std::getline(f, line);) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.rfind("from=", 0) == 0) note->from = line.substr(5);
    else if (line.rfind("to=", 0) == 0) note->to = line.substr(3);
    else if (line == "src=github") note->github = true;
    else if (line.rfind("counts=https://", 0) == 0) note->counts = line.substr(7);
    else if (line == "agent=launcher") note->agent = "launcher";  // only the values the kit writes
  }
  f.close();
  std::error_code ec;
  fs::remove(p, ec);  // taken: never reported twice, whatever comes of it
  return !note->to.empty();
}

namespace {

constexpr size_t kLogTime = 20;  // "2026-11-28 14:12:26 "

bool starts_update_line(const std::string& line) { return line.size() >= kLogTime + 3 && line.compare(kLogTime, 3, "== ") == 0; }

std::string log_time() {
  const std::time_t now = std::time(nullptr);
  std::tm local{};
#if defined(_WIN32)
  localtime_s(&local, &now);
#else
  localtime_r(&now, &local);
#endif
  char at[32];
  std::strftime(at, sizeof at, "%Y-%m-%d %H:%M:%S ", &local);
  return at;
}

}  // namespace

std::vector<std::string> trim_update_log(const std::vector<std::string>& lines, size_t updates, size_t max_lines) {
  size_t from = 0, seen = 0;
  for (size_t i = lines.size(); i-- > 0;)
    if (starts_update_line(lines[i]) && ++seen == updates) {
      from = i;
      break;
    }
  if (lines.size() - from > max_lines) from = lines.size() - max_lines;
  return std::vector<std::string>(lines.begin() + static_cast<std::ptrdiff_t>(from), lines.end());
}

bool append_update_log(const std::string& user_folder, const std::string& line, bool starts_update) {
  if (user_folder.empty()) return false;
  std::error_code ec;
  fs::create_directories(user_folder, ec);
  const fs::path file = fs::path(user_folder) / kUpdateLogName, fresh = fs::path(user_folder) / (std::string(kUpdateLogName) + ".new");
  std::vector<std::string> lines;
  {
    std::ifstream in(file, std::ios::binary);
    for (std::string l; std::getline(in, l);) {
      if (!l.empty() && l.back() == '\r') l.pop_back();
      lines.push_back(l);
    }
  }
  std::string said = line;
  for (char& ch : said)
    if (ch == '\n' || ch == '\r') ch = ' ';  // one step, one line
  lines.push_back(log_time() + (starts_update ? "== " : "") + said);
  lines = trim_update_log(lines, kUpdateLogUpdates, kUpdateLogLines);
  {
    std::ofstream out(fresh, std::ios::binary | std::ios::trunc);
    for (const std::string& l : lines) out << l << '\n';
    if (!out) {
      out.close();
      fs::remove(fresh, ec);
      return false;
    }
  }
  fs::rename(fresh, file, ec);  // whole or not at all
  if (!ec) return true;
  fs::remove(fresh, ec);
  return false;
}

bool is_appimage(const std::string& file) {
  std::ifstream f(file, std::ios::binary);
  char head[11] = {};
  if (!f.read(head, sizeof head)) return false;
  return head[0] == 0x7f && head[1] == 'E' && head[2] == 'L' && head[3] == 'F' && head[8] == 'A' && head[9] == 'I' && head[10] == 2;
}

bool extract_appimage(const std::string& file, const std::string& to, const std::string& entry, int seconds, std::string* error) {
#if defined(_WIN32)
  (void)file, (void)to, (void)entry, (void)seconds;
  return *error = "an AppImage can't be unpacked on Windows", false;
#else
  std::error_code ec;
  if (fs::exists(fs::symlink_status(to, ec))) return *error = to + " is in the way", false;
  const fs::path stage = to + ".appimage";
  fs::remove_all(stage, ec);
  if (!fs::create_directories(stage, ec)) return *error = "the unpacking folder could not be made (" + ec.message() + ")", false;
  const auto fail = [&](const std::string& why) {
    fs::remove_all(stage, ec);
    fs::remove_all(to, ec);
    return *error = why, false;
  };
  fs::permissions(file, fs::perms::owner_exec, fs::perm_options::add, ec);
  // Only what the runtime needs: nothing of the game's (its variables could make the AppImage start the game).
  std::vector<std::string> env = {"PATH=/usr/local/bin:/usr/bin:/bin"};
  for (const char* name : {"HOME", "TMPDIR"})
    if (const char* v = std::getenv(name)) env.push_back(std::string(name) + "=" + v);
  std::vector<char*> envp;
  for (std::string& e : env) envp.push_back(e.data());
  envp.push_back(nullptr);
  const std::string program = fs::absolute(file, ec).string(), flag = "--appimage-extract", in = stage.string();
  char* argv[] = {const_cast<char*>(program.c_str()), const_cast<char*>(flag.c_str()), nullptr};
  const pid_t pid = fork();
  if (pid < 0) return fail("the update could not be unpacked (it could not be started)");
  if (pid == 0) {
    const int null = open("/dev/null", O_RDWR);
    if (null >= 0) dup2(null, 0), dup2(null, 1), dup2(null, 2);
    if (chdir(in.c_str()) == 0) execve(argv[0], argv, envp.data());
    _exit(127);
  }
  int status = 0;
  bool done = false;
  for (int waited = 0; waited < seconds * 10; ++waited) {
    const pid_t w = waitpid(pid, &status, WNOHANG);
    if (w == pid) {
      done = true;
      break;
    }
    if (w < 0 && errno != EINTR) break;  // a signal only interrupted the wait
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  if (!done) {
    kill(pid, SIGKILL);
    waitpid(pid, &status, 0);
    return fail("the update could not be unpacked: the AppImage did not finish in " + std::to_string(seconds) + " s");
  }
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
    return fail("the update could not be unpacked: the AppImage's --appimage-extract failed");
  const fs::path root = stage / "squashfs-root";
  if (entry.empty() || !fs::is_regular_file(root / entry, ec) || access((root / entry).c_str(), X_OK) != 0)
    return fail("the update could not be unpacked: it does not hold " + (entry.empty() ? std::string("the program") : entry));
  fs::rename(root, to, ec);
  if (ec) return fail("the unpacked update could not be moved into place (" + ec.message() + ")");
  fs::remove_all(stage, ec);
  return true;
#endif
}

}  // namespace rekit
