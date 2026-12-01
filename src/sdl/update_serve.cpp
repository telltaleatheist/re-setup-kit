#include "rekit/sdl/update_serve.h"

#include <cstdio>
#include <filesystem>

#include "rekit/original.h"
#include "rekit/status.h"
#include "serve_cancel.h"

namespace fs = std::filesystem;

namespace rekit::sdl {
namespace {

void send(const UpdateMessage& m) {
  std::fputs((update_message_json(m) + "\n").c_str(), stdout);
  std::fflush(stdout);
}

void step(const std::string& name, const std::string& words, double fraction = 0, uint64_t got = 0) {
  UpdateMessage m;
  m.step = name, m.words = words, m.fraction = fraction, m.got = got;
  send(m);
}

}  // namespace

bool serves_update(const std::vector<std::string>& args) { return !args.empty() && args[0] == "--update"; }

int served_update(const UpdateSource& src) { return src.usable() ? kServedUpdate : 0; }

int serve_update(const UpdateSource& given, InstallKind kind, const std::string& user_folder, const std::vector<std::string>& args) {
  UpdateMessage last;
  last.done = true;
  const auto log = [&](const std::string& s, bool starts = false) {
    std::fprintf(stderr, "rekit: update: %s\n", s.c_str());  // the game's log; stdout carries only the messages
    append_update_log(user_folder, s, starts);
  };
  const auto fail = [&](const std::string& why) {
    last.ok = false, last.why = why;
    log("no update: " + why);
    send(last);
    return 2;
  };
  std::string tag;
  for (size_t i = 0; i + 1 < args.size(); ++i)
    if (args[i] == "--to") tag = args[i + 1];
  if (tag.empty()) return fail("The launcher asked for an update without naming one.");
  UpdateSource src = given;
  src.no_restart = true;  // the launcher starts the game
  src.count_agent = kCountAgentLauncher;
  log("--update: " + version_number(tag) + " (" + install_kind_name(kind) + "), this copy " + version_number(src.recipe.tag), true);
  std::error_code ec;
  std::string error;
  const std::string dir = update_dir(src.temp, src.recipe.key, &error);
  if (dir.empty()) return fail("The update can't be downloaded: " + error + ".");
  if (fs::remove(fs::path(dir) / kUpdateFailedName, ec)) log("an earlier update's failure note cleared");  // a new try
  fs::remove(fs::path(dir) / kUpdateRetriesName, ec);
  if (const std::string why = update_blocked(src, kind); !why.empty()) return fail(why);
  const auto stop = watch_cancel();
  const auto cancelled = [&]() {
    last.ok = false, last.cancelled = true;
    log("--update canceled");
    send(last);
    return 1;
  };
  step("check", "Checking for the update");
  std::string counts;
  const UpdateCheck check = check_update(src, &counts, [&] { return !stop->load(); });
  if (stop->load()) return cancelled();
  if (check.kind == UpdateCheck::kFailed) return fail(check.words.empty() ? "No update could be checked for." : check.words);
  if (check.kind != UpdateCheck::kNewer || check.tag != tag) {
    log("asked for " + tag + "; the check found " + (check.tag.empty() ? "nothing" : check.tag) + (check.kind == UpdateCheck::kNewer ? " newer" : ""));
    return fail(check.kind == UpdateCheck::kNewer ? "That update is not the newest one any more: check for updates again."
                                                  : "This copy is up to date: there is no newer version to install.");
  }
  if (check.sources.empty()) return fail("No signed copy of this update can be downloaded: get it from its release page.");
  const uint64_t size = check.sources.front().file.size;
  std::string file;
  bool github = false, stopped = false;
  const auto bar = [&](const Progress& p) {
    step("download", "Downloading the update", p.fraction, static_cast<uint64_t>(p.fraction * static_cast<double>(size)));
    return !stop->load();
  };
  if (!download_update(src, check, dir, bar, &file, &github, &error, &stopped)) {
    if (stopped || stop->load()) return cancelled();
    log("download failed: " + error);
    return fail("The update can't be downloaded right now (check the internet connection).");
  }
  log("downloaded " + fs::path(file).filename().string() + " from " + (github ? "github" : "the mirror") +
      "; SHA256SUMS signed with the game's key, its checksum matches");
  if (stop->load()) return fs::remove(file, ec), cancelled();
  step("backup", "Backing up your files");
  step("install", "Installing the update");
  const UpdateInstall r = install_update(src, kind, user_folder, file, github, tag, counts);
  if (!r.quit) return fail(r.words);
  const bool later = kind == InstallKind::kWindowsSetupUser || kind == InstallKind::kWindowsSetupMachine;
#if defined(_WIN32)
  const bool folder_later = kind == InstallKind::kFolder;
#else
  const bool folder_later = false;
#endif
  last.ok = true;
  if (later || folder_later) {
    last.pending = later ? "setup" : "folder";
    const std::u8string helper = (fs::path(dir) / kUpdateScriptName).generic_u8string();  // UTF-8, as JSON carries it
    last.helper.assign(helper.begin(), helper.end());
    log("handed over: the " + std::string(later ? "Setup" : "folder swap") + " runs once this process has ended (" + install_kind_name(kind) + ")" +
        (r.backup.empty() ? "" : "; backup: " + r.backup));
  } else {
    last.version = version_number(tag);
    log("swapped in (" + std::string(install_kind_name(kind)) + "), no restart (the launcher starts it)" + (r.backup.empty() ? "" : "; backup: " + r.backup));
  }
  send(last);
  return 0;
}

}  // namespace rekit::sdl
