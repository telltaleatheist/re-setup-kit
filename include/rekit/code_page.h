#pragma once
// The program's code page on Windows (2026-11-29). SDL gives every path as UTF-8 (SDL_GetPrefPath, SDL_GetBasePath,
// a picked file), and the kit and the games hand those bytes to std::filesystem and the C file calls, which read them
// in the process's ANSI code page. Each game's program carries a manifest naming UTF-8 as that code page, so the two
// are the same; Windows before 10 version 1903 ignores it, and then a folder or file name outside the system's code
// page (a user name like "José" on some systems, any CJK name on most) is read wrong. Nothing is fixed here: the
// game logs the line once at its start, so a player's report on such a system explains itself.
#include <string>

namespace rekit {

// The log line for `code_page` ("" when it is 65001, UTF-8). For the tests; code_page_note() passes this program's.
std::string code_page_note(unsigned code_page);
// This program's: on Windows its ANSI code page (GetACP); "" elsewhere (paths are bytes there).
std::string code_page_note();

}  // namespace rekit
