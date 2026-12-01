// The update engine's logic (rekit/update.h): the catalog's homes, a releases list judged for a game, the sums, the
// swap, the unpack, the Windows helper scripts, the choices file, the note and the count's address. No network.
#if !defined(_WIN32)
#include <chrono>
#include <unistd.h>
#endif
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "check.h"
#include "rekit/manifest.h"
#include "rekit/update.h"
#if REKIT_HAVE_LIBARCHIVE
#include "archive_maker.h"
#endif

namespace fs = std::filesystem;
using rekit::UpdateCheck;
using rekit::UpdateRecipe;

namespace {
void put(const fs::path& p, const std::string& text) {
  fs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary) << text;
}
std::string read(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}
// A release in GitHub's JSON with these files (each at https://h.example/<tag>/<name>).
std::string release(const std::string& tag, const std::vector<std::string>& files, const std::string& notes = "",
                    bool draft = false, bool pre = false) {
  std::string assets;
  for (const std::string& f : files)
    assets += std::string(assets.empty() ? "" : ",") + "{\"name\": \"" + f + "\", \"size\": 12, \"browser_download_url\": \"https://h.example/" +
              tag + "/" + f + "\"}";
  return "{\"tag_name\": \"" + tag + "\", \"body\": \"" + notes + "\", \"html_url\": \"https://h.example/r/" + tag +
         "\", \"draft\": " + (draft ? "true" : "false") + ", \"prerelease\": " + (pre ? "true" : "false") + ", \"assets\": [" + assets + "]}";
}
std::vector<std::string> signed_files(const std::string& tag) {
  return {"Demo-" + tag + "-mac.dmg", "SHA256SUMS", "SHA256SUMS.sig"};
}
UpdateRecipe recipe(const std::string& tag = "v1.2.0") {
  UpdateRecipe r;
  r.key = "demo", r.repo = "demo-re", r.tag_prefix = "v", r.tag = tag, r.file = "Demo-{tag}-mac.dmg";
  return r;
}
}  // namespace

TEST(update_catalog_homes_and_counts) {
  const std::string cat = R"({"catalog": 1, "revision": 9, "counts": "https://site.example/count",
    "homes": [{"key": "github", "releases": "https://api.example/repos/o/{repo}/releases?per_page={count}", "order": 2},
              {"key": "mirror", "releases": "https://git.example/api/v1/repos/o/{repo}/releases?limit={count}", "order": 1},
              {"key": "plain", "releases": "http://bad.example/{repo}", "order": 0},
              {"key": "norepo", "releases": "https://x.example/releases", "order": 0},
              {"key": "local", "releases": "file:///tmp/{repo}.json", "order": 3}],
    "games": []})";
  rekit::UpdateCatalog c;
  std::string why;
  EXPECT(rekit::read_update_catalog(cat, false, &c, &why) && c.homes.size() == 2 && c.counts == "https://site.example/count");
  EXPECT(c.homes[0].key == "mirror" && c.homes[1].key == "github");  // by order
  EXPECT(rekit::github_home("gh") && rekit::github_home("github") && !rekit::github_home("om") && !rekit::github_home("mirror"));
  EXPECT(rekit::releases_address(c.homes[1], "demo-re", 20) == "https://api.example/repos/o/demo-re/releases?per_page=20");
  EXPECT(rekit::read_update_catalog(cat, true, &c, &why) && c.homes.size() == 3 && c.homes[2].key == "local");  // checks only
  EXPECT(!rekit::read_update_catalog("{\"games\": []}", false, &c, &why) && why == "the catalog lists no homes");
  EXPECT(!rekit::read_update_catalog("not json", false, &c, &why));
}

TEST(update_release_tags_and_names) {
  EXPECT(rekit::release_tag("v", "v1.2.3") && rekit::release_tag("pm-v", "pm-v1.10.0"));
  EXPECT(!rekit::release_tag("v", "pm-v1.2.3") && !rekit::release_tag("v", "v1.2.3-rc1") && !rekit::release_tag("v", "v1.2"));
  EXPECT(!rekit::release_tag("v", "v1.2.3.4") && !rekit::release_tag("v", "v1..3") && !rekit::release_tag("v", "v"));
  EXPECT(rekit::release_file_name("MW3-alone-{tag}-mac.dmg", "v1.7.0") == "MW3-alone-v1.7.0-mac.dmg");
}

// The newest release with the recipe's tag and file across the homes, its sources (signed sums only) in the homes'
// order, and the notes of every newer release, newest first.
TEST(update_judges_the_homes) {
  const std::string github = "[" + release("v1.4.0", signed_files("v1.4.0"), "Four \\u2014 \\ud83d\\ude80") + "," +
                             release("v1.5.0", signed_files("v1.5.0"), "", true) + "," +          // a draft
                             release("v1.6.0", signed_files("v1.6.0"), "", false, true) + "," +   // a prerelease
                             release("pm-v9.0.0", {"Demo-pm-v9.0.0-mac.dmg"}) + "," +            // another game
                             release("v1.3.0", signed_files("v1.3.0"), "Three") + "," +
                             release("v1.1.0", signed_files("v1.1.0"), "One") + "]";
  const std::string mirror = "[" + release("v1.4.0", {"Demo-v1.4.0-mac.dmg", "SHA256SUMS"}) + "," +  // no signature
                             release("v1.3.5", signed_files("v1.3.5"), "Three and a half") + "]";
  UpdateCheck c = rekit::judge_update(recipe(), {{"mirror", mirror, ""}, {"github", github, ""}});
  EXPECT(c.kind == UpdateCheck::kNewer && c.tag == "v1.4.0" && c.page == "https://h.example/r/v1.4.0");
  EXPECT(c.sources.size() == 1 && c.sources[0].home == "github" && c.sources[0].file.name == "Demo-v1.4.0-mac.dmg" &&
         c.sources[0].sig.url == "https://h.example/v1.4.0/SHA256SUMS.sig");
  EXPECT(c.notes.size() == 3 && c.notes[0].first == "v1.4.0" && c.notes[1].first == "v1.3.5" && c.notes[2].first == "v1.3.0");
  EXPECT(c.notes[0].second == "Four \xE2\x80\x94 \xF0\x9F\x9A\x80");  // \u escapes and a surrogate pair as UTF-8
  EXPECT(c.words == "Version 1.4.0 is available (this copy is 1.2.0).");
  // A build after a release counts as that release; the newest is up to date.
  c = rekit::judge_update(recipe("v1.4.0-3-gabc-dirty"), {{"github", github, ""}});
  EXPECT(c.kind == UpdateCheck::kUpToDate && c.notes.empty());
  // Only an unsigned copy anywhere: newer, but nothing to install from.
  c = rekit::judge_update(recipe(), {{"mirror", mirror, ""}});
  EXPECT(c.kind == UpdateCheck::kNewer && c.tag == "v1.4.0" && c.sources.empty() && c.words.find("no signed checksums") != std::string::npos);
  // One home failing is no failure; all failing is, with the first reason.
  c = rekit::judge_update(recipe(), {{"mirror", "", "timed out"}, {"github", github, ""}});
  EXPECT(c.kind == UpdateCheck::kNewer);
  c = rekit::judge_update(recipe(), {{"mirror", "", "timed out"}, {"github", "<html>", ""}});
  EXPECT(c.kind == UpdateCheck::kFailed && c.words == "No update could be checked for: timed out.");
  // This copy's version unknown, or another game's tag: no verdict.
  EXPECT(rekit::judge_update(recipe(""), {{"github", github, ""}}).kind == UpdateCheck::kFailed);
  EXPECT(rekit::judge_update(recipe("pm-v1.0.0"), {{"github", github, ""}}).kind == UpdateCheck::kFailed);
  // A list with no release of the game.
  EXPECT(rekit::judge_update(recipe(), {{"github", "[]", ""}}).kind == UpdateCheck::kUpToDate);
}

TEST(update_sums_line) {
  const std::string h(64, 'A'), g(64, 'b');
  const std::string sums = h + "  Demo-v1.4.0-mac.dmg\r\n" + g + " *Demo-v1.4.0-win64.zip\nnot a line\n";
  EXPECT(rekit::sums_line(sums, "Demo-v1.4.0-mac.dmg") == std::string(64, 'a'));
  EXPECT(rekit::sums_line(sums, "Demo-v1.4.0-win64.zip") == g && rekit::sums_line(sums, "Demo").empty());
}

// The swap: a file and a folder replaced; an earlier try's leftovers cleared when they are the game's, and a
// stranger's left alone (the swap refused, nothing changed).
TEST(update_swap_in) {
  const fs::path dir = fs::path(REKIT_TEST_TMP) / "update-swap";
  std::string error;
  put(dir / "Demo.AppImage", "old"), put(dir / "fresh.AppImage", "new");
  put(dir / "Demo.AppImage.old", "an earlier try's");
  EXPECT(rekit::swap_in((dir / "fresh.AppImage").string(), (dir / "Demo.AppImage").string(), "", &error));
  EXPECT(read(dir / "Demo.AppImage") == "new" && !fs::exists(dir / "Demo.AppImage.old") && !fs::exists(dir / "Demo.AppImage.new"));
  put(dir / "Game" / "demo.exe", "old"), put(dir / "Game" / "data" / "a.txt", "a");
  put(dir / "fresh" / "demo.exe", "new"), put(dir / "fresh" / "data" / "b.txt", "b");
  put(dir / "Game.new" / "demo.exe", "a broken earlier try");
  EXPECT(rekit::swap_in((dir / "fresh").string(), (dir / "Game").string(), "demo.exe", &error));
  EXPECT(read(dir / "Game" / "demo.exe") == "new" && fs::exists(dir / "Game" / "data" / "b.txt") && !fs::exists(dir / "Game" / "data" / "a.txt"));
  put(dir / "Game.old" / "photo.jpg", "the player's");
  EXPECT(!rekit::swap_in((dir / "fresh").string(), (dir / "Game").string(), "demo.exe", &error) && error.find("is not this game's") != std::string::npos);
  EXPECT(read(dir / "Game.old" / "photo.jpg") == "the player's" && read(dir / "Game" / "demo.exe") == "new");
  EXPECT(!rekit::swap_in((dir / "gone").string(), (dir / "Game").string(), "demo.exe", &error));
}

// What stays with the installed copy (install/: the original game's files beside the program, 2026-11-28): carried
// into the new copy, never removed with the old; back where it was when the swap fails part way; a release holding it
// refused; a try that stopped between its steps mended (mend_stay) from <target>.new or .old, a stranger's left alone.
TEST(update_swap_in_keeps_what_stays) {
  const fs::path dir = fs::path(REKIT_TEST_TMP) / "update-stay";
  const auto clear = [&]() {  // a broken swap may leave a folder without write permission: given back, then removed
    std::error_code e;
    for (auto it = fs::recursive_directory_iterator(dir, e); !e && it != fs::recursive_directory_iterator(); it.increment(e))
      fs::permissions(it->path(), fs::perms::owner_all, e);
    fs::remove_all(dir, e);
  };
  clear();
  std::string error;
  const std::vector<std::string> stay = {"install", "saves"};
  put(dir / "Game" / "demo.exe", "old"), put(dir / "Game" / "install" / "a.dat", "original");
  put(dir / "fresh" / "demo.exe", "new");
  EXPECT(rekit::swap_in((dir / "fresh").string(), (dir / "Game").string(), "demo.exe", &error, stay));
  EXPECT(read(dir / "Game" / "demo.exe") == "new" && read(dir / "Game" / "install" / "a.dat") == "original");
  EXPECT(!fs::exists(dir / "Game.new") && !fs::exists(dir / "Game.old"));
  // A release that ships a stayed name: refused, nothing changed.
  put(dir / "bad" / "demo.exe", "newer"), put(dir / "bad" / "install" / "x", "x");
  EXPECT(!rekit::swap_in((dir / "bad").string(), (dir / "Game").string(), "demo.exe", &error, stay) &&
         error.find("no release ships it") != std::string::npos);
  EXPECT(read(dir / "Game" / "demo.exe") == "new" && read(dir / "Game" / "install" / "a.dat") == "original" && !fs::exists(dir / "Game.new"));
#if !defined(_WIN32)
  // Failing part way: install/ carried, then saves/ can't move (a folder without write permission can't change its
  // parent); install/ goes back, the old copy stays as it was.
  put(dir / "Game" / "saves" / "s1", "save");
  std::error_code pe;  // never throws: a broken swap may have taken the folder away
  fs::permissions(dir / "Game" / "saves", fs::perms::owner_read | fs::perms::owner_exec, pe);
  put(dir / "fresh2" / "demo.exe", "newest");
  const bool failed = !rekit::swap_in((dir / "fresh2").string(), (dir / "Game").string(), "demo.exe", &error, stay);
  fs::permissions(dir / "Game" / "saves", fs::perms::owner_all, pe);
  std::printf("  part way: failed %d (%s)\n", failed, error.c_str());
  EXPECT(failed && error.find("could not be carried") != std::string::npos);
  EXPECT(read(dir / "Game" / "demo.exe") == "new" && read(dir / "Game" / "install" / "a.dat") == "original" &&
         read(dir / "Game" / "saves" / "s1") == "save" && !fs::exists(dir / "Game.new") && !fs::exists(dir / "Game.old"));
#endif
  // Stopped between the steps: install/ left in Game.new (the carry done, the swap not), saves/ in Game.old.
  fs::remove_all(dir / "Game" / "install"), fs::remove_all(dir / "Game" / "saves");
  put(dir / "Game.new" / "demo.exe", "newest"), put(dir / "Game.new" / "install" / "a.dat", "original");
  put(dir / "Game.old" / "demo.exe", "old"), put(dir / "Game.old" / "saves" / "s1", "save");
  const std::vector<std::string> said = rekit::mend_stay((dir / "Game").string(), stay, "demo.exe");
  for (const std::string& line : said) std::printf("  mend: %s\n", line.c_str());
  EXPECT(said.size() == 2 && read(dir / "Game" / "install" / "a.dat") == "original" && read(dir / "Game" / "saves" / "s1") == "save");
  EXPECT(rekit::mend_stay((dir / "Game").string(), stay, "demo.exe").empty());  // once
  // The next swap then clears the leftovers (they are the game's) and keeps install/. Its source made here too: the
  // part-way case above is POSIX only (2026-11-28: on Windows this swapped from a folder never made).
  put(dir / "fresh2" / "demo.exe", "newest");
  EXPECT(rekit::swap_in((dir / "fresh2").string(), (dir / "Game").string(), "demo.exe", &error, stay));
  EXPECT(read(dir / "Game" / "demo.exe") == "newest" && read(dir / "Game" / "install" / "a.dat") == "original");
  // A stranger's Game.new (no demo.exe) is not taken from.
  fs::remove_all(dir / "Game" / "install");
  put(dir / "Game.new" / "install" / "theirs", "t");
  EXPECT(rekit::mend_stay((dir / "Game").string(), stay, "demo.exe").empty() && !fs::exists(dir / "Game" / "install"));
  clear();
}

#if REKIT_HAVE_LIBARCHIVE
TEST(update_unpacks_a_release) {
  const fs::path dir = fs::path(REKIT_TEST_TMP) / "update-unpack";
  fs::create_directories(dir);
  std::string error;
  put(dir / "one-top.zip", write_archive("zip", {{"Demo-v1.4.0/demo.exe", "new"}, {"Demo-v1.4.0/data/a.txt", "a"}}));
  EXPECT(rekit::unpack_release((dir / "one-top.zip").string(), (dir / "out1").string(), &error));
  EXPECT(read(dir / "out1" / "demo.exe") == "new" && read(dir / "out1" / "data" / "a.txt") == "a");
  put(dir / "flat.zip", write_archive("zip", {{"demo.exe", "new"}, {"readme.txt", "r"}}));
  EXPECT(rekit::unpack_release((dir / "flat.zip").string(), (dir / "out2").string(), &error) && read(dir / "out2" / "readme.txt") == "r");
  EXPECT(!rekit::unpack_release((dir / "flat.zip").string(), (dir / "out2").string(), &error));  // in the way
  put(dir / "evil.zip", write_archive("zip", {{"../escape.txt", "x"}}));
  EXPECT(!rekit::unpack_release((dir / "evil.zip").string(), (dir / "out3").string(), &error) && !fs::exists(dir / "out3") &&
         !fs::exists(dir / "escape.txt"));
  put(dir / "junk.zip", "not an archive");
  EXPECT(!rekit::unpack_release((dir / "junk.zip").string(), (dir / "out4").string(), &error) && !fs::exists(dir / "out4"));
}

#if !defined(_WIN32)
// A release tarball's shape (2026-11-28: a dotted top folder left the program without its execute bit, so the restart
// after a Linux folder update did nothing): what the tar marks runnable is, by name too (no '.', a library); the rest not.
TEST(update_unpack_keeps_the_execute_bit) {
  const fs::path dir = fs::path(REKIT_TEST_TMP) / "update-unpack-exec";
  fs::remove_all(dir);
  fs::create_directories(dir);
  std::string error;
  const std::string top = "Game-Rebuild-chi-v1.1.3-linux-x86_64/";
  put(dir / "release.tar", write_archive("pax", {{top + "chi", "elf"}, {top + "tool.sh", "sh"}, {top + "libSDL3.so.0", "so"},
                                                 {top + "assets/badge.png", "png"}, {top + "readme.txt", "r"}},
                                         {top + "tool.sh"}));
  EXPECT(rekit::unpack_release((dir / "release.tar").string(), (dir / "out").string(), &error));
  const auto runs = [&](const char* name) { return access((dir / "out" / name).c_str(), X_OK) == 0; };
  std::printf("  runnable: chi %d, tool.sh %d, libSDL3.so.0 %d; not: badge.png %d, readme.txt %d\n", runs("chi"), runs("tool.sh"),
              runs("libSDL3.so.0"), runs("assets/badge.png"), runs("readme.txt"));
  EXPECT(runs("chi") && runs("tool.sh") && runs("libSDL3.so.0") && !runs("assets/badge.png") && !runs("readme.txt"));
  fs::remove_all(dir);
}
#endif
#endif

// A release with only an AppImage, for a folder copy (an unpacked AppImage; 2026-11-28 it failed "Unrecognized
// archive format"): known by its mark; unpacked by running it with only --appimage-extract, in a staging folder, with
// none of the game's environment, stopped when it hangs, kept only when it holds the program the player started.
// A script stands in for the AppImage's runtime (a real one needs a squashfs image; proven on an MW3 AppImage in WSL).
TEST(update_appimage_extract) {
  const fs::path dir = fs::path(REKIT_TEST_TMP) / "update-appimage";
  fs::remove_all(dir);
  put(dir / "real", std::string("\x7f" "ELF\x02\x01\x01\x00", 8) + std::string("AI\x02", 3) + std::string(32, '\0'));
  put(dir / "plain-elf", std::string("\x7f" "ELF\x02\x01\x01\x00", 8) + std::string(32, '\0'));
  put(dir / "text", "#!/bin/sh\n");
  EXPECT(rekit::is_appimage((dir / "real").string()) && !rekit::is_appimage((dir / "plain-elf").string()) &&
         !rekit::is_appimage((dir / "text").string()) && !rekit::is_appimage((dir / "gone").string()));
#if !defined(_WIN32)
  std::string error;
  put(dir / "Demo.AppImage",
      "#!/bin/sh\n"
      "[ \"$#\" = 1 ] && [ \"$1\" = --appimage-extract ] || exit 3\n"
      "[ -z \"$REKIT_GAME_ONLY\" ] || exit 4\n"
      "mkdir -p squashfs-root/usr/bin squashfs-root/usr/lib && echo new > squashfs-root/usr/bin/demo && chmod +x squashfs-root/usr/bin/demo\n"
      "echo lib > squashfs-root/usr/lib/data && pwd > squashfs-root/cwd.txt\n");
  setenv("REKIT_GAME_ONLY", "1", 1);  // the game's environment: never passed on
  const bool ok = rekit::extract_appimage((dir / "Demo.AppImage").string(), (dir / "out").string(), "usr/bin/demo", 20, &error);
  std::printf("  extract: %d (%s)\n", ok, error.c_str());
  EXPECT(ok && read(dir / "out" / "usr" / "bin" / "demo") == "new\n" && !fs::exists(dir / "out.appimage"));
  EXPECT(read(dir / "out" / "cwd.txt").find("out.appimage") != std::string::npos);
  EXPECT(!rekit::extract_appimage((dir / "Demo.AppImage").string(), (dir / "out").string(), "usr/bin/demo", 20, &error) &&
         error.find("in the way") != std::string::npos);
  // A program that is not a runnable file (a folder, a data file): refused.
  EXPECT(!rekit::extract_appimage((dir / "Demo.AppImage").string(), (dir / "out5").string(), "usr/lib", 20, &error) && !fs::exists(dir / "out5"));
  EXPECT(!rekit::extract_appimage((dir / "Demo.AppImage").string(), (dir / "out6").string(), "usr/lib/data", 20, &error) && !fs::exists(dir / "out6"));
  // Not the program the player started: nothing kept.
  EXPECT(!rekit::extract_appimage((dir / "Demo.AppImage").string(), (dir / "out2").string(), "usr/bin/other", 20, &error) &&
         error.find("usr/bin/other") != std::string::npos && !fs::exists(dir / "out2") && !fs::exists(dir / "out2.appimage"));
  unsetenv("REKIT_GAME_ONLY");
  // One that hangs: stopped.
  put(dir / "Hangs.AppImage", "#!/bin/sh\nexec sleep 30\n");
  const auto t0 = std::chrono::steady_clock::now();
  EXPECT(!rekit::extract_appimage((dir / "Hangs.AppImage").string(), (dir / "out3").string(), "usr/bin/demo", 1, &error) &&
         error.find("did not finish") != std::string::npos && !fs::exists(dir / "out3.appimage"));
  EXPECT(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(10));
  // One that fails.
  put(dir / "Fails.AppImage", "#!/bin/sh\nexit 1\n");
  EXPECT(!rekit::extract_appimage((dir / "Fails.AppImage").string(), (dir / "out4").string(), "usr/bin/demo", 20, &error) &&
         error.find("failed") != std::string::npos && !fs::exists(dir / "out4"));
#endif
  fs::remove_all(dir);
}

// Which files a folder update would take that are not the game's (2026-11-28): the record's names, what stays, the kit's
// own files and the marks are the game's; anything else, at any depth, is not; links are never judged.
TEST(update_foreign_files) {
  const fs::path dir = fs::path(REKIT_TEST_TMP) / "update-foreign";
  fs::remove_all(dir);
  const fs::path g = dir / "Pirate's Moon";  // the apostrophe the family's names carry
  bool none = false, unseen = false;
  put(g / "demo", "p"), put(g / "lib" / "x.dll", "x");
  EXPECT(rekit::foreign_files(g.string(), {"install"}, 10, &none, &unseen).empty() && none);  // no record
  std::string error;
  EXPECT(rekit::write_manifest(g.string(), {}, nullptr, &error));
  EXPECT(rekit::foreign_files(g.string(), {"install"}, 10, &none, &unseen).empty() && !none);
  put(g / "install" / "deep" / "a.zbd", "a"), put(g / "rekit-update-failed.txt", "r"), put(g / "rebuild-game-folder.txt", "m");
  put(g / "rebuild-game.txt", "l"), put(g / "rebuild-games.txt", "g"), put(g / "lib" / ".DS_Store", "d");
  put(g / "portable.txt", "p");  // portable mode's switch: the record never lists it (rekit/portable.h)
  EXPECT(rekit::foreign_files(g.string(), {"install"}, 10, &none, &unseen).empty());
#if !defined(_WIN32)
  std::error_code ec;
  fs::create_directory_symlink(dir, g / "AppRun", ec);  // a link, even to a folder holding strangers: not judged
  EXPECT(!ec && rekit::foreign_files(g.string(), {"install"}, 10, &none, &unseen).empty());
#endif
  put(g / "lib" / "notes.txt", "n"), put(g / "rekit-mine.dat", "n"), put(g / "deeper" / "rekit-x.txt", "n");
  put(g / "lib" / "portable.txt", "n");  // only beside the program is it the switch
  std::vector<std::string> got = rekit::foreign_files(g.string(), {"install"}, 10, &none, &unseen);
  std::sort(got.begin(), got.end());
  EXPECT(got == (std::vector<std::string>{"deeper/rekit-x.txt", "lib/notes.txt", "lib/portable.txt", "rekit-mine.dat"}));
  EXPECT(rekit::foreign_files(g.string(), {"install"}, 2, &none, &unseen).size() == 2);
  EXPECT(rekit::foreign_files(g.string(), {}, 10, &none, &unseen).size() == 5);  // install/ is judged when it doesn't stay
  EXPECT(!unseen);
#if !defined(_WIN32)
  // A subfolder this user can't open: what it holds is unseen, so the update must not go ahead.
  put(g / "locked" / "inside.txt", "?");
  fs::permissions(g / "locked", fs::perms::none, ec);
  rekit::foreign_files(g.string(), {"install"}, 10, &none, &unseen);
  fs::permissions(g / "locked", fs::perms::owner_all, ec);
  EXPECT(unseen);
#endif
  fs::remove_all(dir);
}

// An update's unpacked copy keeps what the old copy had for portable mode (2026-11-30: the usual zips are unmarked
// and the -portable zips marked, and portable.txt is no stay entry): a marked zip never turns a copy portable, and a
// portable copy stays portable from either zip, with its own portable.txt.
TEST(update_carries_the_portable_mark) {
  const fs::path dir = fs::path(REKIT_TEST_TMP) / "update-portable-mark";
  fs::remove_all(dir);
  struct Case { const char* name; bool copy_marked, zip_marked; };
  for (const Case& c : {Case{"marked zip, unmarked copy", false, true}, Case{"marked zip, marked copy", true, true},
                        Case{"usual zip, marked copy", true, false}, Case{"usual zip, unmarked copy", false, false}}) {
    const fs::path target = dir / c.name / "Game", fresh = dir / c.name / "Game.new";
    put(target / "game.exe", "old"), put(fresh / "game.exe", "new");
    if (c.copy_marked) put(target / "portable.txt", "the player's own words");
    if (c.zip_marked) put(fresh / "portable.txt", "the zip's");
    std::string error;
    const bool ok = rekit::carry_portable_mark(target.string(), fresh.string(), &error);
    const bool marked = fs::exists(fresh / "portable.txt");
    std::printf("  %s: %s\n", c.name, !ok ? error.c_str() : !marked ? "none" : read(fresh / "portable.txt").c_str());
    EXPECT(ok && marked == c.copy_marked);
    if (marked) EXPECT(read(fresh / "portable.txt") == "the player's own words");
    EXPECT(read(target / "game.exe") == "old" && fs::exists(target / "portable.txt") == c.copy_marked);  // the old copy untouched
  }
  fs::remove_all(dir);
}

// A <folder>.old an earlier update left (2026-11-28: the Windows helper then skipped every later swap and the restart
// said all was well): the game's (holding its marker) removed; anyone else's left, and the update stopped while it is.
TEST(update_clears_a_stale_old) {
  const fs::path dir = fs::path(REKIT_TEST_TMP) / "update-stale-old";
  fs::remove_all(dir);
  bool in_way = true;
  put(dir / "Game" / "demo.exe", "new");
  EXPECT(rekit::clear_stale_old((dir / "Game").string(), "demo.exe", &in_way).empty() && !in_way);  // none
  put(dir / "Game.old" / "demo.exe", "old"), put(dir / "Game.old" / "data" / "a", "a");
  std::vector<std::string> said = rekit::clear_stale_old((dir / "Game").string(), "demo.exe", &in_way);
  for (const std::string& line : said) std::printf("  %s\n", line.c_str());
  EXPECT(said.size() == 1 && !in_way && !fs::exists(dir / "Game.old") && read(dir / "Game" / "demo.exe") == "new");
  put(dir / "Game.old" / "photo.jpg", "the player's");
  said = rekit::clear_stale_old((dir / "Game").string(), "demo.exe", &in_way);
  EXPECT(said.size() == 1 && in_way && said[0].find("not this game's") != std::string::npos && read(dir / "Game.old" / "photo.jpg") == "the player's");
  fs::remove_all(dir / "Game.old");
  put(dir / "Game.old", "a file");
  EXPECT(rekit::clear_stale_old((dir / "Game").string(), "demo.exe", &in_way).size() == 1 && in_way && fs::exists(dir / "Game.old"));
  EXPECT(rekit::clear_stale_old((dir / "Game").string(), "", &in_way).size() == 1 && in_way);  // no marker: never the game's
  fs::remove_all(dir);
}

TEST(update_windows_scripts) {
  const std::string s = rekit::windows_setup_script("C:\\Temp\\Demo-Setup-v1.4.0.exe", false, 4321, "C:\\Games\\Demo\\demo.exe");
  EXPECT(s.find("tasklist /FI \"PID eq 4321\" /NH 2>nul | find \" 4321 \"") != std::string::npos);
  EXPECT(s.find("start \"\" /wait \"C:\\Temp\\Demo-Setup-v1.4.0.exe\" /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /CURRENTUSER\r\n") != std::string::npos);
  EXPECT(s.find("start \"\" /d \"C:\\Games\\Demo\" \"C:\\Games\\Demo\\demo.exe\"\r\n") != std::string::npos && s.find("timeout") == std::string::npos);
  EXPECT(rekit::windows_setup_script("C:\\s.exe", true, 1, "").find("/ALLUSERS") != std::string::npos);
  // G3: a Setup that does not end with 0 leaves its code and scope for the launcher (--status's update_failed).
  EXPECT(s.find("if not \"%errorlevel%\"==\"0\" echo setup %errorlevel% user> \"%~dp0rekit-update-failed.txt\"\r\n") != std::string::npos);
  EXPECT(rekit::windows_setup_script("C:\\s.exe", true, 1, "").find("echo setup %errorlevel% all>") != std::string::npos);
  // UTF-8 with cmd's code page set first: paths outside ASCII (and outside the OEM code page) read as written.
  EXPECT(s.rfind("@echo off\r\nchcp 65001 >nul\r\n", 0) == 0);
  const std::string jose = "C:\\Users\\Jos\xC3\xA9\\\xE4\xB8\x8B\xE8\xBD\xBD\\Demo-Setup.exe";
  EXPECT(rekit::windows_setup_script(jose, false, 1, "").find("start \"\" /wait \"" + jose + "\" /VERYSILENT") != std::string::npos);
  const std::string f = rekit::windows_folder_script("C:\\Games\\Demo.new", "C:\\Games\\Demo", 7, "C:\\Games\\Demo\\demo.exe");
  EXPECT(f.find("call :mv \"C:\\Games\\Demo\" \"C:\\Games\\Demo.old\" || goto back") != std::string::npos);
  EXPECT(f.find("|| (call :mv \"C:\\Games\\Demo.old\" \"C:\\Games\\Demo\" & goto back)") != std::string::npos);
  // Each move waits out a held file (2026-12-01): tried 7 times over about 11 s, each failed try noted for the next
  // start; the routine sits after the script's last line, reached only by call.
  const size_t mv = f.find("\r\n:mv\r\n");
  EXPECT(mv != std::string::npos && mv > f.find("del \"%~f0\"") && f.find("move \"") == std::string::npos);
  EXPECT(f.find("move %1 %2 >nul 2>nul && exit /b 0\r\n", mv) != std::string::npos &&
         f.find("echo move %~nx1: try %n% failed>> \"rekit-update-retries.txt\"\r\nif %n% GEQ 7 exit /b 1\r\n", mv) != std::string::npos &&
         f.find("ping -n %w% 127.0.0.1 >nul\r\ngoto mvtry\r\n", mv) != std::string::npos);
  // A .old still there is the failure path, never a silent skip; the failure path leaves its reason for the next start.
  EXPECT(f.find("if exist \"C:\\Games\\Demo.old\" goto back\r\n") != std::string::npos && f.find("goto keep\r\n:back") != std::string::npos);
  EXPECT(f.find("> \"%~dp0rekit-update-failed.txt\"") > f.find(":back") && f.find("> \"%~dp0rekit-update-failed.txt\"") < f.find(":keep"));
  EXPECT(f.find(".old\" goto keep") == std::string::npos);
  // Out of the game's folder before the move (Windows won't move a process's current folder), and started again in it.
  EXPECT(f.find("setlocal\r\ncd /d \"%~dp0\"\r\n") != std::string::npos && f.find("cd /d \"%~dp0\"") < f.find("move "));
  EXPECT(f.find("start \"\" /d \"C:\\Games\\Demo\" \"C:\\Games\\Demo\\demo.exe\"") != std::string::npos);
  EXPECT(s.find("cd /d \"%~dp0\"") != std::string::npos);
  EXPECT(rekit::windows_setup_script("C:\\s.exe", false, 1, "C:\\demo.exe").find("start \"\" /d \"C:\\\" \"C:\\demo.exe\"") != std::string::npos);
  EXPECT(rekit::windows_setup_script("C:\\100%\\s.exe", false, 1, "").empty() && rekit::windows_folder_script("a\"b", "c", 1, "").empty());
  // What stays: moved into the new copy before the old moves aside (and before the old is removed), back on a failure.
  const std::string k = rekit::windows_folder_script("C:\\Games\\Demo.new", "C:\\Games\\Demo", 7, "", {"install"});
  const size_t carry = k.find("if exist \"C:\\Games\\Demo\\install\" call :mv \"C:\\Games\\Demo\\install\" \"C:\\Games\\Demo.new\\install\" || goto back");
  EXPECT(carry != std::string::npos && carry < k.find("call :mv \"C:\\Games\\Demo\" \"C:\\Games\\Demo.old\" || goto back") &&
         carry < k.find("rd /s /q"));
  EXPECT(k.find("& goto back)") != std::string::npos && k.find(":back\r\nif exist \"C:\\Games\\Demo.new\\install\" if not exist \"C:\\Games\\Demo\\install\" call :mv ") != std::string::npos);
  EXPECT(k.find("rd /s /q") < k.find(":back") && k.find("goto keep\r\n:back") != std::string::npos);
  EXPECT(rekit::windows_folder_script("a", "b", 1, "", {"in%stall"}).empty());
}

TEST(update_choices_note_and_count) {
  const fs::path user = fs::path(REKIT_TEST_TMP) / "update-user";
  rekit::UpdatePrefs p = rekit::read_update_prefs(user.string());
  EXPECT(p.ask_at_start && p.last_check == 0 && rekit::start_check_due(p, 1764000000));
  p.ask_at_start = false, p.last_check = 5000;
  EXPECT(rekit::write_update_prefs(user.string(), p));
  p = rekit::read_update_prefs(user.string());
  EXPECT(!p.ask_at_start && p.last_check == 5000 && !rekit::start_check_due(p, 999999));  // unticked: never
  p.ask_at_start = true;
  EXPECT(!rekit::start_check_due(p, 5000 + 3600) && rekit::start_check_due(p, 5000 + 86400) && rekit::start_check_due(p, 4000));
  rekit::UpdateNote n;
  EXPECT(!rekit::take_update_note(user.string(), &n));
  EXPECT(rekit::write_update_note(user.string(), {"1.2.0", "1.4.0", "https://s.example/c", true}));
  EXPECT(rekit::take_update_note(user.string(), &n) && n.from == "1.2.0" && n.to == "1.4.0" && n.github && n.counts == "https://s.example/c");
  EXPECT(!rekit::take_update_note(user.string(), &n));  // taken once
  EXPECT(rekit::write_update_note(user.string(), {"1.2.0", "1.4.0", "http://s.example/c", false}));
  EXPECT(rekit::take_update_note(user.string(), &n) && !n.github && n.counts.empty());  // https only
  EXPECT(rekit::update_count_url("https://s.example/c", "demo", "1.2.0", "1.4.0", false, "game") ==
         "https://s.example/c?kind=update&game=demo&from=1.2.0&to=1.4.0&launcher=game&via=game&src=mirror");
  EXPECT(rekit::update_count_url("https://s.example/c?x=1", "de mo", "", "1.4", true, "game") ==
         "https://s.example/c?x=1&kind=update&game=de_mo&from=unknown&to=1.4&launcher=game&via=game&src=github");
}

// The counts (docs/counts.md): every field in its place, an install's from= empty, who did it (via) from the agent;
// what a start counts (an install only after a fresh setup with no earlier start, in a copy the launcher did not
// install; an update by hand only from an older recorded version the launcher's mark does not name); the last
// version kept with the prefs; the fresh setup's note taken once.
TEST(counts_fields_rules_and_records) {
  EXPECT(rekit::count_url("https://s.example/hit", "install", "mw3", "", "1.8.6", "game", "game", "none") ==
         "https://s.example/hit?kind=install&game=mw3&from=&to=1.8.6&launcher=game&via=game&src=none");
  EXPECT(rekit::count_url("https://s.example/hit", "update", "mw3", "1.8.5", "1.8.6", "game", "hand", "none") ==
         "https://s.example/hit?kind=update&game=mw3&from=1.8.5&to=1.8.6&launcher=game&via=hand&src=none");
  EXPECT(rekit::update_count_url("https://s.example/c", "pm", "1.4.5", "1.4.6", true, "launcher") ==
         "https://s.example/c?kind=update&game=pm&from=1.4.5&to=1.4.6&launcher=launcher&via=launcher&src=github");
  using rekit::StartCount;
  EXPECT(rekit::start_count("", "1.8.6", true, "") == StartCount::kInstall);
  EXPECT(rekit::start_count("", "1.8.6", false, "") == StartCount::kNone);           // the first start after the counts came
  EXPECT(rekit::start_count("", "1.8.6", true, "v1.8.6") == StartCount::kNone);      // the launcher counted its install
  EXPECT(rekit::start_count("1.8.5", "1.8.6", false, "") == StartCount::kHand);
  EXPECT(rekit::start_count("1.8.5", "1.8.6", true, "") == StartCount::kHand);       // set up again: still one update
  EXPECT(rekit::start_count("1.8.5", "1.8.6", false, "v1.8.6") == StartCount::kNone);  // the launcher's update
  EXPECT(rekit::start_count("1.8.5", "1.8.6", false, "v1.8.5") == StartCount::kHand);  // by hand over its copy
  EXPECT(rekit::start_count("1.8.6", "1.8.6", true, "") == StartCount::kNone);       // set up again
  EXPECT(rekit::start_count("1.9.0", "1.8.6", false, "") == StartCount::kNone);      // an older one started
  EXPECT(rekit::start_count("", "", true, "") == StartCount::kNone);                 // a build with no version
  const fs::path user = fs::path(REKIT_TEST_TMP) / "counts-user";
  std::error_code ec;
  fs::remove_all(user, ec);
  rekit::UpdatePrefs p = rekit::read_update_prefs(user.string());
  EXPECT(p.last_version.empty());
  p.last_version = "1.8.5", p.last_check = 7;
  EXPECT(rekit::write_update_prefs(user.string(), p));
  p = rekit::read_update_prefs(user.string());
  EXPECT(p.last_version == "1.8.5" && p.last_check == 7 && p.ask_at_start);
  EXPECT(!rekit::take_first_setup(user.string()) && !rekit::note_first_setup(""));
  EXPECT(rekit::note_first_setup(user.string()) && rekit::take_first_setup(user.string()) && !rekit::take_first_setup(user.string()));
}

// The kit's update.log: kept to the last five updates (a line marked "== " after the time starts one) and 200 lines at
// most; each step one line; appending to what an earlier run left (the restart) keeps it.
TEST(update_log_trimmed_to_five_updates_and_200_lines) {
  const std::string at = "2026-11-28 14:12:26 ";
  std::vector<std::string> lines = {at + "a line before any update"};
  for (int u = 1; u <= 7; ++u)
    for (const char* step : {"== UPDATE NOW", "downloaded", "updated"}) lines.push_back(at + step + " " + std::to_string(u));
  const std::vector<std::string> kept = rekit::trim_update_log(lines, 5, 200);
  EXPECT(kept.size() == 15 && kept.front() == at + "== UPDATE NOW 3" && kept.back() == at + "updated 7");
  const std::vector<std::string> few = rekit::trim_update_log({lines.begin(), lines.begin() + 7}, 5, 200);  // two updates
  EXPECT(few.size() == 7 && few.front() == at + "a line before any update");
  std::vector<std::string> long_one = {at + "== UPDATE NOW 1"};
  for (int i = 0; i < 250; ++i) long_one.push_back(at + "step " + std::to_string(i));
  const std::vector<std::string> capped = rekit::trim_update_log(long_one, 5, 200);
  EXPECT(capped.size() == 200 && capped.back() == at + "step 249");
  EXPECT(rekit::trim_update_log({}, 5, 200).empty());

  const fs::path user = fs::path(REKIT_TEST_TMP) / "update-log" / "user";
  std::error_code ec;
  fs::remove_all(user, ec);
  EXPECT(!rekit::append_update_log("", "nowhere"));
  for (int u = 1; u <= 7; ++u) {
    EXPECT(rekit::append_update_log(user.string(), "UPDATE NOW: " + std::to_string(u), true));
    EXPECT(rekit::append_update_log(user.string(), "two\nlines"));
  }
  EXPECT(rekit::append_update_log(user.string(), "finished 6 to 7"));  // the next start, after the restart
  std::ifstream in(user / rekit::kUpdateLogName, std::ios::binary);
  std::vector<std::string> got;
  for (std::string l; std::getline(in, l);) got.push_back(l);
  size_t starts = 0;
  for (const std::string& l : got) starts += l.find(" == UPDATE NOW: ") == 19;
  EXPECT(got.size() == 11 && starts == 5);
  EXPECT(got.size() == 11 && got[0].substr(19) == " == UPDATE NOW: 3" && got[1].substr(20) == "two lines" && got[10].substr(20) == "finished 6 to 7");
  EXPECT(!fs::exists(user / (std::string(rekit::kUpdateLogName) + ".new")));
}
