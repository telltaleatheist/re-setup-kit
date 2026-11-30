#include "rekit/portable.h"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "narrow.h"
#include "rekit/family_root.h"
#include "rekit/files.h"
#include "rekit/test_build.h"

namespace fs = std::filesystem;

namespace rekit {
namespace {

Portable& state() {
  static Portable p;
  return p;
}

bool reads_the_mark() {
#if defined(_WIN32)
  return true;
#else
  return test_build::portable_anywhere && test_build::portable_anywhere();
#endif
}

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

std::string read_text(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return f ? std::string(std::istreambuf_iterator<char>(f), {}) : std::string();
}

// A settings file that names a place: a drive letter's path ("C:\", "d:/") or a share ("\\server").
bool holds_a_path(const std::string& text) {
  for (size_t i = 0; i + 2 < text.size(); ++i) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    if (std::isalpha(c) && text[i + 1] == ':' && (text[i + 2] == '\\' || text[i + 2] == '/') &&
        (i == 0 || !std::isalnum(static_cast<unsigned char>(text[i - 1]))))
      return true;
    if (text[i] == '\\' && text[i + 1] == '\\' && std::isalnum(static_cast<unsigned char>(text[i + 2]))) return true;
  }
  return false;
}

// The entries in `dir` a carry name stands for: itself, or for "*.ext" each file of that extension.
std::vector<std::string> matches(const fs::path& dir, const std::string& name) {
  std::vector<std::string> out;
  std::error_code ec;
  if (name.size() > 2 && name[0] == '*' && name[1] == '.') {
    const std::string ext = lower(name.substr(1));
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
      std::string n;
      if (it->is_regular_file(ec) && narrow(it->path().filename(), &n) && lower(it->path().extension().string()) == ext)
        out.push_back(n);
    }
    std::sort(out.begin(), out.end());
  } else if (is_safe_relative(name) && name.find_first_of("/\\") == std::string::npos && fs::exists(dir / name, ec)) {
    out.push_back(name);
  }
  return out;
}

bool there(const fs::path& p) {
  std::error_code ec;
  return fs::exists(fs::symlink_status(p, ec));
}

std::string today() {
  const std::time_t t = std::time(nullptr);
  char b[32] = {};
  std::strftime(b, sizeof b, "%Y-%m-%d", std::localtime(&t));
  return b;
}

}  // namespace

Portable portable_mode(const std::string& program_dir) {
  Portable p;
  std::error_code ec;
  if (program_dir.empty() || !reads_the_mark() || !fs::is_regular_file(fs::path(program_dir) / kPortableMark, ec)) return p;
  p.marked = true;
  const fs::path data = fs::path(program_dir) / kPortableData;
  if (fs::is_symlink(data, ec)) return p.why = data.string() + " is a link, not a folder", p;
  fs::create_directories(data, ec);
  if (!fs::is_directory(data, ec) || !can_write_or_make(data.string()))
    return p.why = "this folder can't be written", p;
  p.on = true, p.data = data.string();
  return p;
}

void use_portable(const Portable& p) { state() = p; }
const Portable& portable() { return state(); }

PortableCopyIn copy_in_once(const std::string& user_folder, const std::string& data, const PortableCarry& what) {
  PortableCopyIn r;
  std::error_code ec;
  const fs::path to(data), from(user_folder), mark = to / kPortableCopied;
  if (data.empty() || !fs::is_directory(to, ec)) return r.error = "no portable folder", r;
  if (there(mark)) return r.done_before = true, r;
  auto write_mark = [&](const std::string& said) {
    std::ofstream f(mark, std::ios::binary);
    f << "Copied in once from " << (user_folder.empty() ? "(no user folder)" : user_folder) << " on " << today() << ": "
      << said << ". Delete this file to have it looked at again.\n";
    return static_cast<bool>(f);
  };
  bool has_saves = false;
  for (const std::string& s : what.saves) has_saves = has_saves || !matches(to, s).empty();
  if (has_saves || user_folder.empty() || !fs::is_directory(from, ec)) {
    write_mark(has_saves ? "nothing (this folder had saves of its own)" : "nothing (no user folder)");
    return r;
  }
  std::vector<fs::path> made;  // what this start copied: removed again if a later copy fails
  auto give_up = [&](const std::string& why) {
    for (const fs::path& m : made) fs::remove_all(m, ec);
    r.copied = false, r.names.clear(), r.error = why;
    return r;
  };
  auto carry = [&](const std::string& n, bool setting) -> bool {
    const fs::path a = from / n, b = to / n;
    if (fs::is_symlink(a, ec)) return r.left.push_back(n + " (a link)"), true;
    if (there(b)) return r.left.push_back(n + " (this folder has its own)"), true;
    if (fs::is_directory(a, ec)) {
      if (setting) return r.left.push_back(n + " (a folder, not a settings file)"), true;
      const CopyResult c = copy_folder(a.string(), b.string());
      if (!c.ok) return give_up(n + " could not be copied: " + c.error), false;
    } else if (fs::is_regular_file(a, ec)) {
      if (setting && holds_a_path(read_text(a))) return r.left.push_back(n + " (it names a folder of the other copy)"), true;
      fs::copy_file(a, b, ec);
      if (ec) return give_up(n + " could not be copied: " + ec.message()), false;
    } else {
      return true;
    }
    made.push_back(b), r.names.push_back(n);
    return true;
  };
  for (const std::string& s : what.saves)
    for (const std::string& n : matches(from, s))
      if (!carry(n, false)) return r;
  for (const std::string& s : what.settings)
    for (const std::string& n : matches(from, s))
      if (!carry(n, true)) return r;
  std::string list;
  for (const std::string& n : r.names) list += (list.empty() ? "" : ", ") + n;
  if (!write_mark(list.empty() ? "nothing (none of the game's saves or settings were there)" : list))
    return give_up("the mark " + mark.string() + " could not be written");
  r.copied = !r.names.empty();
  return r;
}

std::string portable_note(const Portable& p, const PortableCopyIn& c, const std::string& title, const std::string& user_folder,
                          const std::string& mods) {
  std::string s;
  auto line = [&](const std::string& l) { s += (s.empty() ? "" : "\n") + l; };
  if (p.marked && !p.on)
    line("portable.txt is here, but " + p.why + ": " + title + "'s files are kept in " +
         (user_folder.empty() ? std::string("the usual user folder") : user_folder) + " instead.");
  if (c.copied) {
    std::string list;
    for (const std::string& n : c.names) list += (list.empty() ? "" : ", ") + n;
    line("Your " + title + " saves and settings were copied here from " + user_folder + " (" + list +
         "); the originals are where they were.");
    line("Mods for this copy go in " + (fs::path(p.data) / mods).string() + ".");
  }
  if (!c.error.empty()) line("Your saves could not be copied here yet (" + c.error + "); this is tried again at the next start.");
  return s;
}

}  // namespace rekit
