// Safe paths, free space and the swap (rekit/files.h).
#include <filesystem>
#include <fstream>
#include <string>

#include "check.h"
#include "rekit/files.h"
#include "rekit/hash.h"

namespace fs = std::filesystem;

TEST(files_safe_relative_refuses_paths_that_leave) {
  using rekit::safe_relative;
  EXPECT(safe_relative("MechWarrior 3/zbd/reader.zbd") == "MechWarrior 3/zbd/reader.zbd");
  EXPECT(safe_relative("a\\b\\c.txt") == "a/b/c.txt" && safe_relative("./a//b") == "a/b");
  EXPECT(safe_relative("/etc/passwd") == "" && safe_relative("\\\\server\\share\\x") == "");
  EXPECT(safe_relative("C:/Windows/x") == "" && safe_relative("c:x") == "");
  EXPECT(safe_relative("../x") == "" && safe_relative("..\\x") == "" && safe_relative("a/../../x") == "");
  EXPECT(safe_relative("a/..") == "" && safe_relative("") == "" && safe_relative("./") == "");
  const std::string base = std::string(REKIT_TEST_TMP) + "/inside";
  fs::create_directories(base);
  EXPECT(rekit::path_inside(base, base + "/a/b") && !rekit::path_inside(base, base) && !rekit::path_inside(base, base + "/../x"));
}

TEST(files_has_room_says_how_much) {
  const std::string dir = REKIT_TEST_TMP;
  EXPECT(rekit::has_room(dir, 1024));
  const uint64_t keep = rekit::space_spare();
  rekit::space_spare() = uint64_t{1} << 60;
  uint64_t needed = 0, free = 0;
  EXPECT(!rekit::has_room(dir, 1024, &needed, &free) && needed == (uint64_t{1} << 60) + 1024 && free < needed);
  EXPECT(rekit::has_room(dir, -1));  // unknown size
  rekit::space_spare() = keep;
}

TEST(files_swap_replaces_only_our_own_folder) {
  const fs::path t = fs::path(REKIT_TEST_TMP) / "swap";
  auto make = [](const fs::path& d, const char* file, const char* text) {
    fs::create_directories(d);
    std::ofstream(d / file) << text;
  };
  std::error_code ec;
  make(t / "new1", "game.dat", "one");
  EXPECT(rekit::swap_in_folder((t / "new1").string(), (t / "out").string(), "ours.txt", ec));  // none there yet
  make(t / "out", "ours.txt", "marker");
  make(t / "new2", "game.dat", "two");
  make(t / "new2", "ours.txt", "marker");
  EXPECT(rekit::swap_in_folder((t / "new2").string(), (t / "out").string(), "ours.txt", ec) && !fs::exists(t / "out.old"));
  std::ifstream in(t / "out" / "game.dat");
  std::string got;
  in >> got;
  EXPECT(got == "two");
  make(t / "theirs", "photo.jpg", "keep me");
  make(t / "new3", "game.dat", "three");
  EXPECT(!rekit::swap_in_folder((t / "new3").string(), (t / "theirs").string(), "ours.txt", ec));
  EXPECT(ec == std::errc::directory_not_empty && fs::exists(t / "theirs" / "photo.jpg") && fs::exists(t / "new3"));
}

TEST(files_copy_folder_copies_what_a_game_needs_and_leaves_nothing_on_failure) {
  namespace fs = std::filesystem;
  const std::string root = std::string(REKIT_TEST_TMP) + "/copy";
  const std::string from = root + "/Game Folder";
  fs::create_directories(from + "/zbd/sub");
  std::ofstream(from + "/zbd/reader.zbd", std::ios::binary) << std::string(3u << 20, 'r');  // past one buffer
  std::ofstream(from + "/zbd/sub/a.txt") << "a";
  std::ofstream(from + "/Mech3.exe") << "MZ";
  std::error_code ec;
  fs::create_directory_symlink(from, from + "/zbd/up", ec);  // a link back up: skipped, not followed round
  fs::create_directories(root + "/elsewhere");
  std::ofstream(root + "/elsewhere/intro.avi") << "avi";
  fs::create_directory_symlink(root + "/elsewhere", from + "/video", ec);  // a folder linked in: copied
  uint64_t last = 0;
  int calls = 0;
  const rekit::CopyResult a = rekit::copy_folder(from, root + "/out", [&](uint64_t done, uint64_t total, const std::string&) {
    ++calls, last = done;
    return done <= total;
  });
  EXPECT(a.ok && a.files == 4 && a.bytes == (3u << 20) + 6 && last == a.bytes && calls >= 4);
  EXPECT(fs::file_size(root + "/out/zbd/reader.zbd") == (3u << 20) && fs::exists(root + "/out/zbd/sub/a.txt"));
  EXPECT(!fs::exists(root + "/out/zbd/up") && fs::exists(root + "/out/video/intro.avi") && !fs::is_symlink(root + "/out/video"));
  // The source can go: the copy stands alone.
  fs::remove_all(from + "/zbd", ec);
  EXPECT(fs::file_size(root + "/out/zbd/reader.zbd") == (3u << 20));
  // Refused: an existing target, a copy into itself, a missing source.
  EXPECT(!rekit::copy_folder(root + "/out", root + "/out").ok);
  EXPECT(!rekit::copy_folder(root + "/out", root + "/out/inner").ok && !fs::exists(root + "/out/inner"));
  EXPECT(!rekit::copy_folder(root + "/none", root + "/x").ok && !fs::exists(root + "/x"));
  // A cancel halfway removes what was copied.
  int n = 0;
  const rekit::CopyResult c = rekit::copy_folder(root + "/out", root + "/cut", [&](uint64_t, uint64_t, const std::string&) { return ++n < 2; });
  EXPECT(!c.ok && c.cancelled && !fs::exists(root + "/cut"));
  // No room: said, nothing made.
  const uint64_t spare = rekit::space_spare();
  rekit::space_spare() = uint64_t{1} << 60;
  const rekit::CopyResult d = rekit::copy_folder(root + "/out", root + "/full");
  rekit::space_spare() = spare;
  EXPECT(!d.ok && d.no_space && d.needed > d.free && !fs::exists(root + "/full"));
}

TEST(files_copy_folder_leaves_out_what_a_game_names) {
  namespace fs = std::filesystem;
  const std::string root = std::string(REKIT_TEST_TMP) + "/leave_out";
  fs::remove_all(root);
  const std::string from = root + "/MECHWAR";
  fs::create_directories(from + "/sub");
  std::ofstream(from + "/BTECH.EXE") << "MZ game";
  std::ofstream(from + "/NEV_UNIV.EXE") << "MZ tool";
  std::ofstream(from + "/sub/nev_univ.exe") << "MZ tool";  // any folder, any case
  std::ofstream(from + "/README.TXT") << "other";
  std::ofstream(from + "/sub/README.TXT") << "the game's own";
  const std::string other_sha = rekit::sha256_path_hex(fs::path(from) / "README.TXT");
  // By name; by name and hash (only that exact file).
  const std::vector<rekit::LeaveOut> list = {{"nev_univ.exe", ""}, {"README.TXT", other_sha}};
  const rekit::CopyResult a = rekit::copy_folder(from, root + "/out", nullptr, list);
  EXPECT(a.ok && a.files == 2);
  EXPECT(fs::exists(root + "/out/BTECH.EXE") && fs::exists(root + "/out/sub/README.TXT"));
  EXPECT(!fs::exists(root + "/out/NEV_UNIV.EXE") && !fs::exists(root + "/out/sub/nev_univ.exe") && !fs::exists(root + "/out/README.TXT"));
  // No list: everything, as before.
  EXPECT(rekit::copy_folder(from, root + "/all").files == 5);
  // left_out alone: the hash is read only when an entry with that name asks for it.
  int asked = 0;
  EXPECT(!rekit::left_out(list, "BTECH.EXE", [&] { return ++asked, std::string("x"); }) && asked == 0);
  EXPECT(rekit::left_out(list, "Nev_Univ.Exe", [&] { return ++asked, std::string("x"); }) && asked == 0);
  EXPECT(!rekit::left_out(list, "readme.txt", [&] { return ++asked, std::string("different"); }) && asked == 1);
  EXPECT(rekit::left_out(list, "readme.txt", [&] { return other_sha; }));
}
