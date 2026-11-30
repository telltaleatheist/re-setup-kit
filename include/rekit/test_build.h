#pragma once
// Test programs only: what stands in for the machine's shared folders. The hook is set by the rekit_test_build target
// (src/test_build.cpp, compiled with REKIT_TEST_BUILD), which a shipped program never links, so no variable can move
// a shipped program's /Applications. Each test target that reaches the kit's Mac paths links rekit_test_build.
namespace rekit::test_build {

// REKIT_APPLICATIONS, or a folder no one can write when it is unset; null in a shipped program.
extern const char* (*applications_stand_in)();

// Whether portable.txt is read off Windows too (REKIT_PORTABLE_ANY_SYSTEM=1): the Mac checks portable mode
// (rekit/portable.h); null in a shipped program, where only Windows reads it.
extern bool (*portable_anywhere)();

}  // namespace rekit::test_build

namespace rekit {

// The folder that stands for /Applications: the test build's stand-in, else /Applications. A check (RE_KIT_TEST set)
// in a program without rekit_test_build gets the folder no one can write, never the real one.
const char* applications_folder();

// That unwritable folder (a test program that forgot rekit_test_build fails there, touching nothing).
inline constexpr const char* kNoApplications = "/var/empty/rekit-test-applications";

}  // namespace rekit
