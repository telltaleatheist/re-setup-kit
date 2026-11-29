#include "rekit/code_page.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace rekit {

std::string code_page_note(unsigned code_page) {
  if (code_page == 65001) return {};
  return "Windows is not using UTF-8 for this program (code page " + std::to_string(code_page) +
         "; Windows 10 version 1903 or later reads the program's own setting): a folder or file name outside that code "
         "page, such as the user's own name, will not work";
}

std::string code_page_note() {
#if defined(_WIN32)
  return code_page_note(GetACP());
#else
  return {};
#endif
}

}  // namespace rekit
