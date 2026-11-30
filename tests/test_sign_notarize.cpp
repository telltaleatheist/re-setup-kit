// tools/macos/sign_notarize.sh's time limits (README.md, Mac signing): notarytool submit and wait within
// RE_NOTARY_LIMIT, spctl within RE_SPCTL_LIMIT. Past the limit, notarytool's history decides: a submission of the
// file made since is waited for, else it is submitted once more. Run with stand-ins for xcrun and spctl on PATH
// (nothing reaches Apple), the limits at 2 s. Mac only.
#if defined(__APPLE__)
#include <signal.h>
#include <sys/stat.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "check.h"

namespace {
std::string read_file(const std::string& f) {
  std::ifstream in(f, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}
bool has(const std::string& s, const std::string& what) { return s.find(what) != std::string::npos; }
int count_of(const std::string& s, const std::string& what) {
  int n = 0;
  for (size_t at = 0; (at = s.find(what, at)) != std::string::npos; at += what.size()) ++n;
  return n;
}

// xcrun's stand-in: each call logged; `notarytool submit` answers by STUB_SUBMIT's word for that try (accept, invalid,
// hang: no answer, listed: no answer but in the history); history lists what was listed plus STUB_OLD (a row from
// hours before); wait answers Accepted unless STUB_WAIT=hang. A hang waits on a long sleep of its own (as xcrun on
// notarytool), its pid recorded: the limit must stop the whole group.
const char* kXcrun = R"SH(#!/bin/bash
echo "$*" >> "$STUB_DIR/calls"
row() { echo "{\"name\": \"$1\", \"id\": \"$2\", \"createdDate\": \"$3\", \"status\": \"In Progress\"}"; }
case "$1 $2" in
  "notarytool submit")
    n=$(( $(cat "$STUB_DIR/submits" 2>/dev/null || echo 0) + 1 )); echo $n > "$STUB_DIR/submits"
    mode=$(echo "$STUB_SUBMIT" | cut -d, -f$n)
    case "$mode" in
      accept) echo "{\"status\": \"Accepted\", \"id\": \"id-$n\"}" ;;
      invalid) echo "{\"status\": \"Invalid\", \"id\": \"id-$n\"}" ;;
      listed) row "$(basename "$3")" "id-$n" "$(date -u +%Y-%m-%dT%H:%M:%S.000Z)" > "$STUB_DIR/listed"; sleep 1000 > /dev/null 2>&1 & echo $! >> "$STUB_DIR/hung"; wait ;;
      *) sleep 1000 > /dev/null 2>&1 & echo $! >> "$STUB_DIR/hung"; wait ;;
    esac ;;
  "notarytool history")
    rows=""
    [ -n "$STUB_OLD" ] && rows=$(row "$STUB_OLD" old-1 "$(date -u -v-3H +%Y-%m-%dT%H:%M:%S.000Z)")
    [ -f "$STUB_DIR/listed" ] && rows="${rows:+$rows, }$(cat "$STUB_DIR/listed")"
    echo "{\"history\": [$rows], \"message\": \"ok\"}" ;;
  "notarytool wait")
    [ "$STUB_WAIT" = hang ] && { sleep 1000 > /dev/null 2>&1 & echo $! >> "$STUB_DIR/hung"; wait; }
    echo "{\"status\": \"Accepted\", \"id\": \"$3\"}" ;;
  "notarytool log") echo "the log of $3" ;;
  "stapler staple" | "stapler validate") exit 0 ;;
  *) echo "xcrun stand-in: $*?" >&2; exit 1 ;;
esac
)SH";
const char* kSpctl = R"SH(#!/bin/bash
echo "spctl $*" >> "$STUB_DIR/calls"
[ "$STUB_SPCTL" = hang ] && { sleep 1000 > /dev/null 2>&1 & echo $! >> "$STUB_DIR/hung"; wait; }
exit 0
)SH";

struct Run {
  int rc = -1;
  std::string out, calls;
  double secs = 0;
  bool hung_left = false;  // a stand-in that hung still running afterwards
};

Run notarize(const std::string& name, const std::string& submit, const std::string& more = "") {
  namespace fs = std::filesystem;
  const std::string dir = std::string(REKIT_TEST_TMP) + "/sign_notarize/" + name, stub = dir + "/bin";
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(stub, ec);
  fs::create_directories(dir + "/Game.app/Contents/MacOS", ec);
  std::ofstream(dir + "/Game.app/Contents/Info.plist") << "<plist><dict></dict></plist>\n";
  std::ofstream(dir + "/Game.app/Contents/MacOS/game") << "x";
  std::ofstream(stub + "/xcrun") << kXcrun;
  std::ofstream(stub + "/spctl") << kSpctl;
  ::chmod((stub + "/xcrun").c_str(), 0755);
  ::chmod((stub + "/spctl").c_str(), 0755);
  const std::string cmd = "cd '" + dir + "' && env PATH='" + stub + ":/usr/bin:/bin:/usr/sbin:/sbin' STUB_DIR='" + dir +
                          "' STUB_SUBMIT='" + submit + "' " + more +
                          " RE_SIGN_IDENTITY=stand-in RE_NOTARY_PROFILE=stand-in RE_NOTARY_LIMIT=2 RE_SPCTL_LIMIT=2 RE_ALLOW_UNSIGNED= "
                          "MW3_SIGN_IDENTITY= MW3_NOTARY_PROFILE= /bin/bash '" REKIT_SOURCE_DIR "/tools/macos/sign_notarize.sh' notarize Game.app > out.txt 2>&1";
  const auto t0 = std::chrono::steady_clock::now();
  const int st = std::system(cmd.c_str());
  Run r;
  r.secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  r.rc = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
  r.out = read_file(dir + "/out.txt");
  r.calls = read_file(dir + "/calls");
  std::ifstream hung(dir + "/hung");
  for (long pid; hung >> pid;) r.hung_left = r.hung_left || ::kill(static_cast<pid_t>(pid), 0) == 0;
  std::printf("  %s: exit %d in %.1f s\n", name.c_str(), r.rc, r.secs);
  for (size_t a = 0, b; a < r.out.size(); a = b + 1) {
    b = r.out.find('\n', a);
    if (b == std::string::npos) b = r.out.size();
    std::printf("    %s\n", r.out.substr(a, b - a).c_str());
  }
  return r;
}
}  // namespace

TEST(sign_notarize_limits_a_hung_notarization) {
  // Answered at once: one submit, its ticket stapled, Gatekeeper asked; the app's zip named after it.
  Run a = notarize("accepted", "accept");
  EXPECT(a.rc == 0 && has(a.out, "notarization: Accepted (id-1)") && count_of(a.calls, "notarytool submit") == 1);
  EXPECT(has(a.calls, "notarytool submit ") && has(a.calls, "/Game.zip ") && has(a.calls, "spctl --assess --type execute"));
  EXPECT(!has(a.calls, "notarytool wait") && a.secs < 30);
  // Refused: Apple's log, exit 1, nothing tried again.
  Run v = notarize("invalid", "invalid");
  EXPECT(v.rc == 1 && has(v.out, "notarization: Invalid id-1") && has(v.out, "the log of id-1") && count_of(v.calls, "notarytool submit") == 1);
  // The upload hung and nothing reached Apple (an older submission of the same name doesn't count): submitted again.
  Run h = notarize("hung_then_accepted", "hang,accept", "STUB_OLD=Game.zip");
  EXPECT(h.rc == 0 && count_of(h.calls, "notarytool submit") == 2 && !has(h.calls, "notarytool wait") && !h.hung_left);
  EXPECT(has(h.out, "no answer in 2 s (try 1 of 2)") && has(h.out, "submitted again") && has(h.out, "notarization: Accepted (id-2)"));
  // It reached Apple before the limit: waited for, never sent twice.
  Run l = notarize("listed", "listed,accept");
  EXPECT(l.rc == 0 && count_of(l.calls, "notarytool submit") == 1 && has(l.calls, "notarytool wait id-1 ") && !l.hung_left);
  EXPECT(has(l.out, "id-1 was submitted; waiting for it") && has(l.out, "notarization: Accepted (id-1)"));
  // Listed, and its wait hangs too: fails, still sent once.
  Run lw = notarize("listed_wait_hangs", "listed,accept", "STUB_WAIT=hang");
  EXPECT(lw.rc == 1 && count_of(lw.calls, "notarytool submit") == 1 && has(lw.out, "id-1 still unanswered after another 2 s") && !lw.hung_left);
  // Hung twice, nothing in the history: fails after two tries, within the limits (not the 1000 s the stand-in sleeps).
  Run hh = notarize("hung_twice", "hang,hang");
  EXPECT(hh.rc == 1 && count_of(hh.calls, "notarytool submit") == 2 && has(hh.out, "timed out twice") && !hh.hung_left && hh.secs < 60);
  EXPECT(!has(hh.calls, "stapler staple") && !has(hh.calls, "spctl"));
  // Gatekeeper's verdict never comes: fails within its limit.
  Run s = notarize("spctl_hangs", "accept", "STUB_SPCTL=hang");
  EXPECT(s.rc == 1 && has(s.out, "spctl: no verdict in 2 s for Game.app") && !s.hung_left && s.secs < 30);
}
#endif
