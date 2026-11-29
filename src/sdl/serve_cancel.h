#pragma once
// A served verb's "cancel" (setup_serve.cpp, update_serve.cpp): a "cancel" line on the game's stdin.
#include <atomic>
#include <memory>
#include <string>
#include <thread>

#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

namespace rekit::sdl {

// A "cancel" line on stdin. Read by its descriptor on a thread of its own, left waiting at the exit (stdio's locks
// would hold the exit up); the flag outlives it.
inline std::shared_ptr<std::atomic<bool>> watch_cancel() {
  auto stop = std::make_shared<std::atomic<bool>>(false);
  std::thread([stop] {
    std::string line;
    char c;
    for (;;) {
#if defined(_WIN32)
      const int n = _read(0, &c, 1);
#else
      const ssize_t n = ::read(0, &c, 1);
#endif
      if (n <= 0) return;  // closed: whoever asked may be gone, the work goes on
      if (c != '\n' && c != '\r') {
        if (line.size() < 64) line += c;
        continue;
      }
      if (line == "cancel") return void(*stop = true);
      line.clear();
    }
  }).detach();
  return stop;
}

}  // namespace rekit::sdl
