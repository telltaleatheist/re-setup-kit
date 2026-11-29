// Names that aren't text in the program's code page (Windows without the UTF-8 manifest, as this test program; or not
// valid UTF-16 at all), near where the kit looks: passed over, never a throw. Elsewhere any name is text.
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "check.h"
#include "rekit/disc.h"
#include "rekit/family_folder.h"
#include "rekit/files.h"
#include "rekit/game_folder.h"
#include "rekit/game_location.h"
#include "rekit/hash.h"
#include "rekit/manifest.h"
#include "rekit/search.h"
#include "rekit/sources.h"

namespace fs = std::filesystem;

namespace {

fs::path odd_folder(const char* name) {
  const fs::path d = fs::temp_directory_path() / ("rekit-names-" + std::string(name));
  std::error_code ec;
  fs::remove_all(d, ec);
  std::vector<fs::path> odd = {fs::path(u"日"), fs::path(u"é")};
#if defined(_WIN32)
  odd.push_back(fs::path(L"\xD800"));  // half a pair: text in no code page
#endif
  for (const fs::path& o : odd) {
    fs::path file = "log ", folder = "Spiel ";
    file += o, folder += o;
    file += ".txt";
    fs::create_directories(d / folder);
    std::ofstream(d / file) << "odd";
    std::ofstream(d / folder / "inside.txt") << "odd";
  }
  std::ofstream(d / "btech.exe") << "game";
  fs::create_directories(d / "Game");
  std::ofstream(d / "Game" / "btech.exe") << "game";
  return d;
}

}  // namespace

TEST(names_outside_the_code_page_are_passed_over) {
  const fs::path d = odd_folder("walk");
  const std::string at = rekit::any_case_path(d.string(), "BTECH.EXE");
  EXPECT(!at.empty() && fs::exists(at));
  EXPECT(rekit::any_case_path(d.string(), "NONE.EXE").empty());

  rekit::SearchHints h;
  h.drop_in = true;
  const std::vector<std::string> c = rekit::install_candidates(h, d.string());
  EXPECT(std::find(c.begin(), c.end(), (d / "Game").string()) != c.end());

  rekit::Disc disc;
  std::string err;
  EXPECT(disc.open(d.string(), &err) && disc.find("Game/btech.exe") != nullptr);

  rekit::SourceRules rules;
  EXPECT(rekit::find_source(d.string(), rules, nullptr).kind == rekit::Found::kNothing);
}

TEST(names_outside_the_code_page_do_not_stop_a_copy_or_a_move) {
  const fs::path d = odd_folder("copy"), to = d.parent_path() / "rekit-names-copied", moved = d.parent_path() / "rekit-names-moved";
  std::error_code ec;
  fs::remove_all(to, ec);
  fs::remove_all(moved, ec);
  const rekit::CopyResult r = rekit::copy_folder(d.string(), to.string(), nullptr);
  EXPECT(r.ok && fs::exists(to / "btech.exe") && fs::exists(to / "Game" / "btech.exe"));
  // A folder with nothing but such a name has something of the player's in it: moved, with it.
  fs::remove_all(d / "Game", ec);
  fs::remove(d / "btech.exe", ec);
  EXPECT(rekit::move_once(d.string(), moved.string(), {}).kind == rekit::FolderMove::kMoved);
  EXPECT(!fs::is_empty(moved, ec));
}

// Files under a folder named outside the code page (a user's own name in the path: é, 日本) are hashed by path, opened
// wide on Windows (2026-11-29, no narrow form left). Where the program's narrow paths can carry the name (UTF-8: here,
// Linux, Windows under the UTF-8 manifest; é in a Western code page), the same folder is a package's (its manifest
// checks), takes the mark, and an install moves into its existing L/install by a checked copy.
TEST(names_outside_the_code_page_hash_check_and_move) {
  const fs::path top = fs::temp_directory_path() / "rekit-names-hash";
  std::error_code ec;
  fs::remove_all(top, ec);
  for (const char16_t* name : {u"Fam\u00e9", u"Fam\u00e9 \u65e5\u672c"}) {
    const fs::path root = top / fs::path(name), l = root / "Game", user = root / "user" / "install";
    fs::create_directories(l, ec);
    const std::string bytes(3000, 'g');
    std::ofstream(l / "game.exe", std::ios::binary) << bytes;
    EXPECT(rekit::sha256_path_hex(l / "game.exe") == rekit::sha256_hex(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()));
    std::string L, from;
    try {
      L = l.string(), from = user.string();
    } catch (const std::exception&) {
      std::printf("  %s: not text in this program's code page, the narrow API skipped\n", reinterpret_cast<const char*>(fs::path(name).u8string().c_str()));
      continue;
    }
    std::string err;
    EXPECT(rekit::write_manifest(L, {}, nullptr, &err) && err.empty());
    EXPECT(rekit::check_files(L, {}, nullptr).ok());
    EXPECT(rekit::mark_game_folder(L, "g", {"install", rekit::kGameFolderMark}, &err, (l / "game.exe").string()));
    fs::create_directories(user, ec);
    std::ofstream(user / "ours.txt") << "ours";
    std::ofstream(user / "data.bin", std::ios::binary) << std::string(5000, 'd');
    fs::create_directories(l / "install", ec);  // a Setup's
    const rekit::InstallMove m = rekit::move_user_install(from, (l / "install").string(),
                                                          [](const std::string& d) { return fs::exists(fs::path(d) / "ours.txt"); }, "");
    std::printf("  %s: %s\n", reinterpret_cast<const char*>(fs::path(name).u8string().c_str()), m.why.substr(0, 60).c_str());
    EXPECT(m.moved && !fs::exists(user) && fs::file_size(l / "install" / "data.bin", ec) == 5000);
  }
  fs::remove_all(top, ec);
}
