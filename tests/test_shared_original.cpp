// Original files two games share, fetched once (DESIGN.md, Original files two games share are fetched once): the
// game's own list, the record, where the kit looks, and the checked real copy into a .part folder.
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "check.h"
#include "rekit/family_root.h"
#include "rekit/files.h"
#include "rekit/game_folder.h"
#include "rekit/hash.h"
#include "rekit/manifest.h"
#include "rekit/shared_original.h"

namespace fs = std::filesystem;

namespace {

void put(const fs::path& p, const std::string& text) {
  fs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary) << text;
}
std::string read(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}
std::string sha(const std::string& s) { return rekit::sha256_hex(reinterpret_cast<const uint8_t*>(s.data()), s.size()); }

struct ProcessEnv {
  std::vector<std::pair<std::string, std::string>> was;
  std::vector<std::string> unset;
  static void raw(const std::string& n, const char* v) {
#if defined(_WIN32)
    _putenv_s(n.c_str(), v ? v : "");
#else
    if (v) setenv(n.c_str(), v, 1);
    else unsetenv(n.c_str());
#endif
  }
  void set(const char* name, const std::string& value) {
    if (const char* v = std::getenv(name)) was.push_back({name, v});
    else unset.push_back(name);
    raw(name, value.c_str());
  }
  ~ProcessEnv() {
    for (const auto& [n, v] : was) raw(n, v.c_str());
    for (const std::string& n : unset) raw(n, nullptr);
  }
};

const char* const kZipSha = "4a021357987a77b8d81f55b63a3f5bfc2719cf921803f499a83015884ab4e2c2";
const char* const kOtherSha = "1111111111111111111111111111111111111111111111111111111111111111";

// A home of the test's own, the family root's default in it, and another game ("mw1r") set up there from the source.
struct Family {
  ProcessEnv env;
  fs::path home, root, sibling, out, user;
  std::vector<rekit::SourceFiles> lists;
  explicit Family(const char* name) {
    home = fs::path(REKIT_TEST_TMP) / name;
    std::error_code ec;
    fs::remove_all(home, ec);
    fs::create_directories(home);
    env.set("HOME", home.string());
    env.set("XDG_DATA_HOME", (home / "share").string());
    env.set("APPDATA", (home / "Roaming").string());
    env.set("LOCALAPPDATA", (home / "Local").string());
    env.set("ProgramFiles", (home / "Program Files").string());
    env.set("REKIT_APPLICATIONS", (home / "Applications-shared").string());
    env.set("RE_KIT_TEST", "1");
    fs::create_directories(home / "Applications-shared");
    root = rekit::default_family_root(false);
    const fs::path g = root / "MechWarrior 1 Rebuild";
    put(g / rekit::kGameFolderMark, "game=mw1r\n");
    sibling = g / "install";
    put(sibling / "BTECH.EXE", "the program");
    put(sibling / "DATA/MAP.DAT", "a map");
    std::string why;
    rekit::write_source_record(sibling.string(), kZipSha, "MechWarrior_1989.zip", "", &why);
    rekit::write_manifest(sibling.string(), {}, nullptr, &why);
    out = (root / "MechWarrior 1 Remake" / "install").string();
    user = fs::path(rekit::family_settings_root()) / "MechWarrior 1 Remake";
    const std::string text = std::string("# a test\nsource ") + kZipSha + " MechWarrior_1989.zip\n" + sha("the program") +
                             " 11 BTECH.EXE\n" + sha("a map") + " 5 DATA/MAP.DAT\n";
    rekit::parse_source_files(text, &lists, &why);
  }
  rekit::SharedCopy copy(const std::function<bool(double, const std::string&)>& progress = nullptr,
                         const std::function<bool(const std::string&, std::string*)>& accept = nullptr) {
    return rekit::copy_shared_original(lists, "mw1", out.string(), {user.string()}, accept, progress);
  }
};

}  // namespace

TEST(shared_original_list_reads_and_refuses) {
  std::vector<rekit::SourceFiles> l;
  std::string why;
  const std::string a(64, 'a');
  EXPECT(rekit::parse_source_files("source " + a + " X.zip\n" + a + " 3 A/B.DAT\n", &l, &why) && l.size() == 1 &&
         l[0].name == "X.zip" && l[0].files.size() == 1 && l[0].files[0].size == 3 && l[0].files[0].path == "A/B.DAT");
  for (const std::string bad : {a + " 3 A.DAT\n",                                  // a file before any source
                                "source " + a + " X.zip\n",                        // a source with no files
                                "source " + a + " X.zip\n" + a + " 3 ../A.DAT\n",  // out of the install
                                "source " + a + " X.zip\n" + a + " 3 /A.DAT\n", "source " + a + " X.zip\n" + a + " 3 C:A\n",
                                "source " + a + " X.zip\n" + a + " x A.DAT\n", "source " + a + " X.zip\nzz 3 A.DAT\n",
                                "source abc X.zip\n" + a + " 3 A.DAT\n"})
    EXPECT(!rekit::parse_source_files(bad, &l, &why) && !why.empty());
}

TEST(shared_original_without_a_list_never_copies) {
  Family f("shared_nolist");
  const rekit::SharedCopy r = rekit::copy_shared_original({}, "mw1", f.out.string(), {}, nullptr, nullptr);
  EXPECT(!r.ok && r.why.empty() && !fs::exists(f.out));
}

TEST(shared_original_a_match_copies) {
  Family f("shared_match");
  put(f.sibling / "SAVES/GAME1.SAV", "the other game's own");  // not on the list: never copied
  const std::string record_was = read(f.sibling / rekit::kSourceRecord), manifest_was = read(f.sibling / rekit::kFilesManifest);
  double last = 0;
  bool marked_at_accept = false;  // the mark kept until the rename: a kill at any point leaves a folder known as the kit's
  const rekit::SharedCopy r = f.copy([&](double x, const std::string&) { return last = x, true; },
                                     [&](const std::string& dir, std::string*) {
                                       return marked_at_accept = fs::exists(fs::path(dir) / rekit::kSharedCopyMark), true;
                                     });
  EXPECT(marked_at_accept);
  EXPECT(r.ok && r.sha256 == kZipSha && fs::equivalent(r.from, f.sibling) && last == 1.0);
  EXPECT(read(f.out / "BTECH.EXE") == "the program" && read(f.out / "DATA/MAP.DAT") == "a map");
  EXPECT(!fs::exists(f.out / "SAVES") && !fs::exists(f.out.string() + ".part") && !fs::exists(f.out / rekit::kSharedCopyMark));
  // Real copies: no link, no shared file.
  EXPECT(!fs::is_symlink(fs::symlink_status(f.out / "BTECH.EXE")) && fs::hard_link_count(f.out / "BTECH.EXE") == 1 &&
         fs::hard_link_count(f.sibling / "BTECH.EXE") == 1);
  // Its own records; the source's untouched.
  EXPECT(rekit::read_source_record(f.out.string()) == kZipSha && read(f.out / rekit::kSourceRecord).find("copied_from=") != std::string::npos);
  EXPECT(rekit::check_files(f.out.string(), {}, nullptr).ok());
  EXPECT(read(f.sibling / rekit::kSourceRecord) == record_was && read(f.sibling / rekit::kFilesManifest) == manifest_was);
  // The copy stays whole with the other game gone.
  fs::remove_all(f.sibling.parent_path());
  EXPECT(read(f.out / "BTECH.EXE") == "the program");
}

TEST(shared_original_from_a_user_folder) {
  Family f("shared_user");
  const fs::path other = fs::path(rekit::family_settings_root()) / "MechWarrior 1 Rebuild" / "install";
  fs::create_directories(other.parent_path());
  fs::rename(f.sibling, other);  // an install from before the family folder
  const rekit::SharedCopy r = f.copy();
  EXPECT(r.ok && fs::equivalent(r.from, other) && read(f.out / "BTECH.EXE") == "the program");
}

TEST(shared_original_another_source_downloads) {
  Family f("shared_other");
  std::string why;
  rekit::write_source_record(f.sibling.string(), kOtherSha, "Other.zip", "", &why);
  const rekit::SharedCopy r = f.copy();
  EXPECT(!r.ok && r.why.empty() && !fs::exists(f.out));  // nothing to copy from: the setup downloads
}

TEST(shared_original_a_changed_file_downloads) {
  Family f("shared_changed");
  put(f.sibling / "DATA/MAP.DAT", "A map");  // the same size, changed since (its game's own or damage)
  rekit::SharedCopy r = f.copy();
  EXPECT(!r.ok && !r.cancelled && r.why.find("DATA/MAP.DAT does not match its SHA-256") != std::string::npos);
  EXPECT(!fs::exists(f.out) && !fs::exists(f.out.string() + ".part"));
  put(f.sibling / "DATA/MAP.DAT", "a map, longer");  // grown
  r = f.copy();
  EXPECT(!r.ok && r.why.find("larger than listed") != std::string::npos && !fs::exists(f.out.string() + ".part"));
  fs::remove(f.sibling / "DATA/MAP.DAT");  // gone
  r = f.copy();
  EXPECT(!r.ok && r.why.find("DATA/MAP.DAT is missing") != std::string::npos && !fs::exists(f.out));
}

// Uninstalled part way. Windows removes no file a program holds open (the copy's own: remove_all stops there, and
// its throwing form ended the whole run, 2026-11-28), so there everything else goes, as an uninstaller leaves it.
static void vanish(const fs::path& p) {
  std::error_code ec;
  fs::remove_all(p, ec);
  if (!ec) return;
  std::vector<fs::path> all;
  for (fs::recursive_directory_iterator it(p, ec), end; !ec && it != end; it.increment(ec)) all.push_back(it->path());
  for (auto i = all.rbegin(); i != all.rend(); ++i) fs::remove(*i, ec);
}

TEST(shared_original_the_source_vanishing_downloads) {
  Family f("shared_vanish");
  bool gone = false;
  const rekit::SharedCopy r = f.copy([&](double, const std::string&) {
    if (!gone) gone = true, vanish(f.sibling.parent_path());  // uninstalled part way
    return true;
  });
  EXPECT(gone && !r.ok && !r.cancelled && !r.why.empty() && !fs::exists(f.out) && !fs::exists(f.out.string() + ".part"));
}

TEST(shared_original_never_a_players_copy_or_a_link) {
  Family f("shared_player");
  // A player's own copy (no family mark, outside the family's folders), even with a record: read in place by each
  // game's own find, never a source to copy.
  const fs::path mine = f.home / "Games" / "MW1";
  fs::create_directories(mine.parent_path());
  fs::rename(f.sibling, mine);
  EXPECT(rekit::shared_original_candidates("mw1", {kZipSha}, {}).empty());
  rekit::SharedCopy r = f.copy();
  EXPECT(!r.ok && r.why.empty() && !fs::exists(f.out));
  EXPECT(read(mine / "BTECH.EXE") == "the program");  // untouched
#if !defined(_WIN32)
  // A marked folder whose install/ is a link, or a link to a marked folder: never one.
  fs::create_directory_symlink(mine, f.sibling);
  EXPECT(rekit::shared_original_candidates("mw1", {kZipSha}, {}).empty());
  fs::remove(f.sibling);
  const fs::path g2 = f.root / "Linked";
  fs::create_directory_symlink(f.sibling.parent_path(), g2);
  fs::rename(mine, f.sibling);
  const std::vector<std::string> c = rekit::shared_original_candidates("mw1", {kZipSha}, {});
  EXPECT(c.size() == 1 && fs::path(c[0]).parent_path().filename() == "MechWarrior 1 Rebuild");
#endif
  // This game's own folders are never a source: its own key's mark, its user folder.
  const fs::path own = f.root / "MechWarrior 1 Remake (old)" / "install";
  fs::create_directories(own);
  put(own.parent_path() / rekit::kGameFolderMark, "game=mw1\n");
  std::string why;
  rekit::write_source_record(own.string(), kZipSha, "MechWarrior_1989.zip", "", &why);
  fs::create_directories(f.user / "install");
  rekit::write_source_record((f.user / "install").string(), kZipSha, "MechWarrior_1989.zip", "", &why);
  for (const std::string& c2 : rekit::shared_original_candidates("mw1", {kZipSha}, {f.user.string() + "/install"}))
    EXPECT(!fs::equivalent(c2, own) && !fs::equivalent(c2, f.user / "install"));
}

// An all-users Setup's install\ (there and empty, its own rights, its parent the administrators'): filled in place,
// the folder kept, nothing written beside it (rekit/files.h, A folder filled in place).
TEST(shared_original_fills_a_setups_install_folder_in_place) {
  Family f("shared_fill");
  fs::create_directories(f.out);
  fs::permissions(f.out, fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec);
#if !defined(_WIN32)
  fs::permissions(f.out.parent_path(), fs::perms::owner_read | fs::perms::owner_exec);
#endif
  const rekit::SharedCopy r = f.copy();
#if !defined(_WIN32)
  fs::permissions(f.out.parent_path(), fs::perms::owner_all);
#endif
  EXPECT(r.ok && read(f.out / "BTECH.EXE") == "the program" && read(f.out / "DATA/MAP.DAT") == "a map");
  EXPECT(!fs::exists(f.out / rekit::kSharedCopyMark) && !fs::exists(f.out / rekit::kFillStage) && !fs::exists(f.out.string() + ".part"));
#if !defined(_WIN32)  // the folder kept: its mode (Windows has only the read-only bit here; its ACL is the PC check)
  EXPECT((fs::status(f.out).permissions() & fs::perms::all) == (fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec));
#endif
  EXPECT(rekit::check_files(f.out.string(), {}, nullptr).ok());
  // Killed after the put in place, before the mark came out: emptied (never removed) and made again.
  put(f.out / rekit::kSharedCopyMark, "x");
  const rekit::SharedCopy again = f.copy();
  EXPECT(again.ok && !fs::exists(f.out / rekit::kSharedCopyMark) && read(f.out / "BTECH.EXE") == "the program");
#if !defined(_WIN32)  // the folder kept: its mode (Windows has only the read-only bit here; its ACL is the PC check)
  EXPECT((fs::status(f.out).permissions() & fs::perms::all) == (fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec));
#endif
}

TEST(shared_original_the_part_folder) {
  Family f("shared_part");
  const fs::path part = f.out.string() + ".part";
  // An interrupted copy of ours (its mark): cleared and made again.
  put(part / rekit::kSharedCopyMark, "x");
  put(part / "BTECH.EXE", "half");
  rekit::SharedCopy r = f.copy();
  EXPECT(r.ok && read(f.out / "BTECH.EXE") == "the program" && !fs::exists(part));
  // Killed after the whole copy, before the rename (every file there, the mark kept): cleared and made again.
  fs::remove_all(f.out);
  put(part / rekit::kSharedCopyMark, "x");
  put(part / "BTECH.EXE", "the program");
  put(part / "DATA/MAP.DAT", "a map");
  r = f.copy();
  EXPECT(r.ok && !fs::exists(part) && !fs::exists(f.out / rekit::kSharedCopyMark) && rekit::check_files(f.out.string(), {}, nullptr).ok());
  // Killed after the rename, before the mark came out: the install folder is the kit's, made again.
  fs::remove_all(f.out);
  put(f.out / rekit::kSharedCopyMark, "x");
  put(f.out / "BTECH.EXE", "the program");
  r = f.copy();
  EXPECT(r.ok && !fs::exists(f.out / rekit::kSharedCopyMark) && read(f.out / "DATA/MAP.DAT") == "a map");
  EXPECT(read(f.out / rekit::kFilesManifest).find(rekit::kSharedCopyMark) == std::string::npos);
  // Someone else's folder by that name: never written to.
  fs::remove_all(f.out);
  put(part / "NOTES.TXT", "mine");
  r = f.copy();
  EXPECT(!r.ok && r.why.find("someone else's") != std::string::npos && read(part / "NOTES.TXT") == "mine" && !fs::exists(f.out));
  fs::remove_all(part);
  // An install folder already holding files: not copied over.
  put(f.out / "OLD.DAT", "old");
  r = f.copy();
  EXPECT(!r.ok && r.why.find("already holds files") != std::string::npos && read(f.out / "OLD.DAT") == "old");
  fs::remove_all(f.out);
  // The game's own find rules refusing the copy: nothing left.
  r = f.copy(nullptr, [](const std::string&, std::string* why) { return *why = "not a copy of the game", false; });
  EXPECT(!r.ok && r.why.find("not a copy of the game") != std::string::npos && !fs::exists(f.out) && !fs::exists(part));
  // Cancelled: nothing left.
  r = f.copy([](double, const std::string&) { return false; });
  EXPECT(!r.ok && r.cancelled && !fs::exists(f.out) && !fs::exists(part));
}
