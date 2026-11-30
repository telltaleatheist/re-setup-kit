// A name read from a folder as the kit's narrow text. On Windows a name outside the program's code page (any but
// UTF-8's, without the UTF-8 manifest), or one that isn't valid UTF-16, can't be: path::string() throws there. No
// recipe names such a file, so the walks pass it over. Elsewhere it is always text.
#pragma once

#include <exception>
#include <filesystem>
#include <string>

namespace rekit {

inline bool narrow(const std::filesystem::path& p, std::string* out) {
  try {
    *out = p.string();
    return true;
  } catch (const std::exception&) {
    return false;
  }
}

// What a log or a screen says in place of such a name.
inline constexpr const char* kUnnarrowed = "(a name outside this program's code page)";

// `p` as narrow text, else `instead` (a path the OS gave back for one built from narrow text: canonical, absolute,
// the temporary folder, where a link or a long name can bring in what no narrow text had).
inline std::string narrow_or(const std::filesystem::path& p, const std::string& instead) {
  std::string s;
  return narrow(p, &s) ? s : instead;
}

}  // namespace rekit
