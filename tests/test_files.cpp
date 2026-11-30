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
  // A ':' in any part (a drive anywhere, an NTFS stream) and control characters: refused (2026-11-29).
  EXPECT(safe_relative("a/c:/x") == "" && safe_relative("data/a.txt:hidden") == "" && safe_relative("x:") == "");
  EXPECT(safe_relative("a/b\tc") == "" && safe_relative(std::string("a\nb")) == "" && safe_relative("a\x7f") == "");
  EXPECT(safe_relative("caf\xc3\xa9/\xe6\x97\xa5.txt") == "caf\xc3\xa9/\xe6\x97\xa5.txt");  // UTF-8 names stay
  // is_safe_relative: already in that form, nothing to tidy.
  using rekit::is_safe_relative;
  EXPECT(is_safe_relative("a/b.txt") && is_safe_relative("MechWarrior 3/zbd/reader.zbd"));
  EXPECT(!is_safe_relative("") && !is_safe_relative("a\\b") && !is_safe_relative("./a") && !is_safe_relative("a//b"));
  EXPECT(!is_safe_relative("a/") && !is_safe_relative("/a") && !is_safe_relative("../a") && !is_safe_relative("a:b"));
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

// A folder filled in place (an all-users Setup's install\): staged inside it, the folder itself kept (its rights here:
// its mode, as a Setup's users-modify ACL on Windows), nothing written beside it (its parent read-only).
TEST(files_fill_puts_a_new_copy_inside_the_folder_and_keeps_it) {
  const fs::path t = fs::path(REKIT_TEST_TMP) / "fill", out = t / "app" / "install";
  auto put = [](const fs::path& p, const char* text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p) << text;
  };
  auto read = [](const fs::path& p) {
    std::ifstream in(p);
    std::string got;
    std::getline(in, got);
    return got;
  };
  std::error_code ec;
  fs::remove_all(t, ec);
  // Missing: the stage beside, the swap as before.
  fs::create_directories(t / "app");
  EXPECT(rekit::stage_folder(out.string()) == out.string() + ".new");
  put(out.string() + ".new/game.dat", "one");
  EXPECT(rekit::put_in_folder(out.string() + ".new", out.string(), "ours.txt", ec) && read(out / "game.dat") == "one");
  EXPECT(rekit::fill_lock(out.string()) == (out / rekit::kFillLock).string());
  // There, holding our older copy: filled inside it.
  put(out / "ours.txt", "marker");
  put(out / "old" / "gone.dat", "old");
  fs::permissions(out, fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec);  // 0750: the folder's own
  const std::string stage = rekit::stage_folder(out.string());
  EXPECT(stage == (out / rekit::kFillStage).string());
  put(fs::path(stage) / "game.dat", "two");
  put(fs::path(stage) / "zbd" / "reader.zbd", "z");
  put(fs::path(stage) / "ours.txt", "marker");
  put(out / rekit::kFillLock, "held");  // a caller's lock: never moved
#if !defined(_WIN32)
  fs::permissions(t / "app", fs::perms::owner_read | fs::perms::owner_exec);  // the parent: nothing may be made there
#endif
  EXPECT(rekit::put_in_folder(stage, out.string(), "ours.txt", ec));
#if !defined(_WIN32)
  fs::permissions(t / "app", fs::perms::owner_all);
#endif
  EXPECT(read(out / "game.dat") == "two" && read(out / "zbd" / "reader.zbd") == "z" && !fs::exists(out / "old"));
  EXPECT(!fs::exists(out / rekit::kFillStage) && !fs::exists(out / rekit::kFillOld) && !fs::exists(out / rekit::kFillMark));
  EXPECT(read(out / rekit::kFillLock) == "held" && !rekit::filling(out.string()));
#if !defined(_WIN32)  // the folder kept: its mode (Windows has only the read-only bit here; its ACL is the PC check)
  EXPECT((fs::status(out).permissions() & fs::perms::all) == (fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec));
#endif
  EXPECT(!fs::exists(out.string() + ".new") && !fs::exists(out.string() + ".old"));
  fs::remove(out / rekit::kFillLock, ec);
  // Someone else's folder: refused, nothing moved, the stage left for the caller.
  const fs::path theirs = t / "theirs";
  put(theirs / "photo.jpg", "keep me");
  const std::string s2 = rekit::stage_folder(theirs.string());
  put(fs::path(s2) / "game.dat", "three");
  EXPECT(!rekit::put_in_folder(s2, theirs.string(), "ours.txt", ec) && ec == std::errc::directory_not_empty);
  EXPECT(read(theirs / "photo.jpg") == "keep me" && fs::exists(fs::path(s2) / "game.dat"));
  // An empty folder (a Setup's, just made): filled.
  const fs::path empty = t / "empty";
  fs::create_directories(empty);
  const std::string s3 = rekit::stage_folder(empty.string());
  put(fs::path(s3) / "game.dat", "four");
  EXPECT(rekit::put_in_folder(s3, empty.string(), "ours.txt", ec) && read(empty / "game.dat") == "four");
}

// A run stopped part way: while staging (no mark: the copy there is whole, the stage cleared), and after its mark in
// either phase (finished forward: the stage was whole when the mark was written).
TEST(files_fill_stopped_part_way_is_cleared_or_finished) {
  const fs::path t = fs::path(REKIT_TEST_TMP) / "fill_stop", out = t / "install";
  auto put = [](const fs::path& p, const char* text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p) << text;
  };
  auto read = [](const fs::path& p) {
    std::ifstream in(p);
    std::string got;
    std::getline(in, got);
    return got;
  };
  auto mark = [&](const char* phase) { put(out / rekit::kFillMark, (std::string("x\nphase=") + phase).c_str()); };
  std::error_code ec;
  fs::remove_all(t, ec);
  // Stopped while staging: the old copy whole, the half stage cleared by the next stage_folder.
  put(out / "ours.txt", "marker"), put(out / "game.dat", "old");
  put(out / rekit::kFillStage / "game.dat", "half");
  EXPECT(!rekit::filling(out.string()) && !rekit::finish_fill(out.string()));
  EXPECT(rekit::stage_folder(out.string()) == (out / rekit::kFillStage).string() && !fs::exists(out / rekit::kFillStage));
  EXPECT(read(out / "game.dat") == "old");
  // Stopped while clearing (phase=clear): one old entry moved aside, one not; the stage whole.
  fs::remove_all(out, ec);
  put(out / "ours.txt", "marker"), put(out / rekit::kFillOld / "game.dat", "old"), put(out / "extra.dat", "old");
  put(out / rekit::kFillStage / "game.dat", "new"), put(out / rekit::kFillStage / "ours.txt", "marker");
  mark("clear");
  EXPECT(rekit::filling(out.string()) && rekit::finish_fill(out.string()) && !rekit::filling(out.string()));
  EXPECT(read(out / "game.dat") == "new" && !fs::exists(out / "extra.dat") && read(out / "ours.txt") == "marker");
  EXPECT(!fs::exists(out / rekit::kFillStage) && !fs::exists(out / rekit::kFillOld));
  // Stopped while putting up (phase=up): one new entry up, one still in the stage, the old aside.
  fs::remove_all(out, ec);
  put(out / "game.dat", "new"), put(out / rekit::kFillOld / "game.dat", "old"), put(out / rekit::kFillOld / "ours.txt", "marker");
  put(out / rekit::kFillStage / "ours.txt", "marker"), put(out / rekit::kFillStage / "zbd" / "reader.zbd", "z");
  mark("up");
  EXPECT(rekit::finish_fill(out.string()) && !rekit::filling(out.string()));
  EXPECT(read(out / "game.dat") == "new" && read(out / "zbd" / "reader.zbd") == "z" && read(out / "ours.txt") == "marker");
  EXPECT(!fs::exists(out / rekit::kFillStage) && !fs::exists(out / rekit::kFillOld));
  // And through stage_folder, as the next install's start finds it.
  put(out / rekit::kFillStage / "late.dat", "late");
  mark("up");
  EXPECT(rekit::stage_folder(out.string()) == (out / rekit::kFillStage).string() && read(out / "late.dat") == "late" && !rekit::filling(out.string()));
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
