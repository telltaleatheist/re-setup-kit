// Linked into test programs only (the rekit_test_build target): /Applications becomes REKIT_APPLICATIONS.
#if !defined(REKIT_TEST_BUILD)
#error "src/test_build.cpp is for test programs: link the rekit_test_build target"
#endif
#include <cstdlib>

#include "rekit/test_build.h"

namespace {
const char* applications() {
  const char* s = std::getenv("REKIT_APPLICATIONS");
  return s && *s ? s : rekit::kNoApplications;
}
const struct Set {
  Set() { rekit::test_build::applications_stand_in = &applications; }
} set;
}  // namespace
