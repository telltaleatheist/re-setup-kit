#include "rekit/sdl/child.h"

#include <cstdlib>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <unistd.h>
#endif

namespace rekit::sdl {

SDL_Process* start_child(const char* const* args) {
#if defined(_WIN32)
  if (!GetConsoleWindow()) {
    const SDL_PropertiesID p = SDL_CreateProperties();
    SDL_SetPointerProperty(p, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, const_cast<char**>(args));
    SDL_SetNumberProperty(p, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetNumberProperty(p, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetBooleanProperty(p, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
    SDL_Process* proc = SDL_CreateProcessWithProperties(p);
    SDL_DestroyProperties(p);
    return proc;
  }
#endif
  return SDL_CreateProcess(args, true);
}

size_t read_child(SDL_IOStream* io, void* buf, size_t n) {
  for (;;) {
    const size_t got = io ? SDL_ReadIO(io, buf, n) : 0;
    if (got > 0 || !io || SDL_GetIOStatus(io) != SDL_IO_STATUS_NOT_READY) return got;
    SDL_Delay(10);
  }
}

unsigned long this_process_id() {
#if defined(_WIN32)
  return GetCurrentProcessId();
#else
  return static_cast<unsigned long>(getpid());
#endif
}

bool wait_for_process_end(unsigned long pid, unsigned timeout_ms) {
#if defined(_WIN32)
  HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
  if (!h) return true;  // gone already
  const DWORD r = WaitForSingleObject(h, timeout_ms);
  CloseHandle(h);
  return r == WAIT_OBJECT_0;
#else
  // An exited game its own parent hasn't reaped yet still answers kill(pid, 0), so the wait can run its full time:
  // harmless, the setup then goes on.
  const Uint64 until = SDL_GetTicks() + timeout_ms;
  for (;;) {
    if (kill(static_cast<pid_t>(pid), 0) != 0 && errno == ESRCH) return true;
    if (SDL_GetTicks() >= until) return false;
    SDL_Delay(20);
  }
#endif
}

std::string wait_for_starting_game(unsigned timeout_ms) {
  SDL_Environment* env = SDL_GetEnvironment();
  const char* after = env ? SDL_GetEnvironmentVariable(env, kSetupAfterVariable) : nullptr;
  if (!after || !*after) return {};
  const unsigned long pid = std::strtoul(after, nullptr, 10);  // read before the clear frees it
  // Cleared in SDL's environment, the one SDL_getenv reads and SDL's child processes inherit, and in the process's own.
  SDL_UnsetEnvironmentVariable(env, kSetupAfterVariable);
  SDL_unsetenv_unsafe(kSetupAfterVariable);
  if (pid == 0 || pid == this_process_id()) return {};
  const Uint64 from = SDL_GetTicks();
  if (!wait_for_process_end(pid, timeout_ms))
    return "the game that started it still runs after " + std::to_string(timeout_ms / 1000) + " s: going on";
  return "the game that started it closed (" + std::to_string(SDL_GetTicks() - from) + " ms)";
}

}  // namespace rekit::sdl
