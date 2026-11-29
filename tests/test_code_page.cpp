// The code-page line (rekit/code_page.h): said only when the program's ANSI code page is not UTF-8.
#include <cstdio>
#include <string>

#include "check.h"
#include "rekit/code_page.h"

TEST(code_page_note_only_without_utf8) {
  EXPECT(rekit::code_page_note(65001).empty());
  for (const unsigned cp : {1252u, 932u, 936u, 1251u, 437u}) {
    const std::string note = rekit::code_page_note(cp);
    EXPECT(note.find("code page " + std::to_string(cp) + ";") != std::string::npos && note.find("will not work") != std::string::npos);
  }
  // This program's: the tests carry no manifest, so on Windows the system's code page shows (not UTF-8 unless the
  // system's own setting is); elsewhere nothing is said.
  const std::string own = rekit::code_page_note();
  std::printf("  this program: %s\n", own.empty() ? "(nothing said)" : own.c_str());
#if !defined(_WIN32)
  EXPECT(own.empty());
#endif
}
