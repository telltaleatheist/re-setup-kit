// The SDL layer (rekit/sdl): no picker in an unattended run; a helper's whole output read through its pipe; a child
// holds none of the program's files (Windows).
#include <cstdio>
#include <filesystem>
#include <string>

#include "check.h"
#include "rekit/sdl/child.h"
#include "rekit/sdl/pickers.h"

TEST(sdl_no_picker_opens_unattended) {
  int opened = 0, cancelled = 0;
  auto keep_open = rekit::sdl::picker_opener();
  auto keep_un = rekit::sdl::unattended();
  rekit::sdl::picker_opener() = [&](const rekit::sdl::PickerAsk&) { ++opened; };
  rekit::sdl::PickerAsk a;
  a.user = &cancelled;
  a.done = [](void* u, const char* const* files, int) {
    if (files && !files[0]) ++*static_cast<int*>(u);
  };
  rekit::sdl::unattended() = [] { return true; };
  EXPECT(!rekit::sdl::open_picker(a) && opened == 0 && cancelled == 1);
  rekit::sdl::unattended() = [] { return false; };
  EXPECT(rekit::sdl::open_picker(a) && opened == 1 && cancelled == 1);
  rekit::sdl::picker_opener() = keep_open;
  rekit::sdl::unattended() = keep_un;
}

#if defined(_WIN32)
// A child started while the program holds a file it opened the C runtime's way (inheritable, as fopen and
// std::ofstream open them) holds none of it: once the program closes the file, it can be moved while the child still
// runs. The child's own pipe still reaches it. (SDL alone hands the child every inheritable handle: the rename fails.)
TEST(sdl_child_holds_none_of_the_programs_files) {
  namespace fs = std::filesystem;
  const fs::path dir = fs::path(REKIT_TEST_TMP) / "sdl" / "no-inherit";
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir);
  const fs::path file = dir / "held.log", moved = dir / "moved.log";
  std::FILE* f = _wfopen(file.c_str(), L"wb");
  EXPECT(f != nullptr);
  if (!f) return;
  std::fputs("the program's log\n", f);
  const char* args[] = {"C:\\Windows\\System32\\cmd.exe", "/d", "/c", "echo started& ping -n 6 127.0.0.1 >nul", nullptr};
  SDL_Process* p = rekit::sdl::start_child(args);
  EXPECT(p != nullptr);
  if (!p) return (void)std::fclose(f);
  std::string out;
  char buf[64];
  for (size_t n; out.find("started") == std::string::npos &&
                 (n = rekit::sdl::read_child(SDL_GetProcessOutput(p), buf, sizeof buf)) > 0;)
    out.append(buf, n);
  std::fclose(f);
  int code = -1;
  const bool running = !SDL_WaitProcess(p, false, &code);
  fs::rename(file, moved, ec);
  EXPECT(out.find("started") != std::string::npos);
  EXPECT(running);
  EXPECT(!ec);  // the break: "The process cannot access the file because it is being used by another process."
  if (ec) std::printf("  rename while the child runs: %s\n", ec.message().c_str());
  SDL_KillProcess(p, true);
  SDL_WaitProcess(p, true, &code);
  SDL_DestroyProcess(p);
}
#endif

#if !defined(_WIN32)
// A child that writes slowly, in pieces, is read to its end (not to the first empty read).
TEST(sdl_child_output_read_to_the_end) {
  const char* args[] = {"/bin/sh", "-c", "for i in 1 2 3; do printf 'line %s\\n' $i; sleep 0.2; done", nullptr};
  SDL_Process* p = rekit::sdl::start_child(args);
  EXPECT(p != nullptr);
  if (!p) return;
  std::string out;
  char buf[64];
  for (size_t n; (n = rekit::sdl::read_child(SDL_GetProcessOutput(p), buf, sizeof buf)) > 0;) out.append(buf, n);
  int code = -1;
  SDL_WaitProcess(p, true, &code);
  SDL_DestroyProcess(p);
  EXPECT(out == "line 1\nline 2\nline 3\n" && code == 0);
}
#endif
