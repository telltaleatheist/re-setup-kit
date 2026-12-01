#pragma once
// Helper programs (a movie converter, a format helper) started with their stdin and stdout piped to the game (from
// mw3-re's sdl_child and movie_import). On Windows, when the game has no console of its own (a GUI build), a console
// child would open a console window beside it; SDL starts it without one only as a "background" process
// (CREATE_NO_WINDOW), whose exit code then always reads 0 (callers judge the result by its output).
#include <cstddef>
#include <string>

#include <SDL3/SDL.h>

namespace rekit::sdl {

// Every child process the kit (and a program using it) starts, in place of SDL_CreateProcessWithProperties. On Windows
// SDL starts each child inheriting every inheritable handle the program has open (bInheritHandles, no handle list), and
// a file opened the C runtime's way (fopen, std::ofstream) is inheritable: the child then holds that file (a log, a
// file being written) for its whole life, so it can't be moved or deleted while the child runs. Here the inherit flag
// is first cleared on every handle the program holds; the pipes and redirects SDL makes for the child are made inside
// the start, so the child still gets those and nothing else. A start that takes SDL's default stdio still writes to
// the program's own (its log too): SDL hands the child fresh copies of the std handles, also made inside the start.
// Starts are one at a time. Elsewhere: SDL's start as is.
SDL_Process* create_process(SDL_PropertiesID props);

// On Windows: clears the inherit flag on every handle this program holds; how many were cleared (-1: the handles
// could not be listed). create_process does this before each start. Elsewhere 0.
int stop_inheriting();

SDL_Process* start_child(const char* const* args);

// A child's output, read as it comes: SDL's process pipes are non-blocking, so a read with nothing there yet returns
// 0 with SDL_IO_STATUS_NOT_READY. This waits instead and returns 0 only at the end (or an error). Taking that first 0
// for the end once froze an importer's progress bar until it was done, and its CANCEL did nothing.
size_t read_child(SDL_IOStream* io, void* buf, size_t n);

// This process's id, as wait_for_process_end takes it.
unsigned long this_process_id();

// Waits until process `pid` has ended, at most `timeout_ms`: true when it has (or no such process runs), false when it
// still runs after the wait. (On POSIX, a child of this process that ended but was not waited for still counts as
// running.)
bool wait_for_process_end(unsigned long pid, unsigned timeout_ms);

// The variable relaunch_for_setup hands its setup: the id of the game that started it, which closes only afterwards.
inline constexpr const char* kSetupAfterVariable = "REKIT_SETUP_AFTER";

// CHANGE's setup (run_setup calls it first): when kSetupAfterVariable names the game that started this process, the
// variable is cleared (so nothing this setup starts inherits a stale id) and that game is waited for, `timeout_ms` at
// most. Its log line, "" when there was nothing to wait for.
std::string wait_for_starting_game(unsigned timeout_ms);

}  // namespace rekit::sdl
