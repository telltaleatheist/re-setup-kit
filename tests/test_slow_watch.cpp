// When a download is left for the next source (rekit/slow_watch.h; 2026-11-29): too slow after the grace, or too
// long at its speed, never for the last source. Times are given, so nothing here waits.
#include <cstdio>
#include <string>

#include "check.h"
#include "rekit/slow_watch.h"

namespace {
constexpr uint64_t kKB = 1024, kMB = 1024 * 1024;
// A steady download of `per_second` bytes, sampled every 50 ms until `until_ms` or until it is left: when (ms), or -1.
int64_t left_at(rekit::SlowWatch& w, uint64_t per_second, int64_t until_ms, uint64_t start_bytes = 0) {
  for (int64_t ms = 0; ms <= until_ms; ms += 50)
    if (w.sample(ms, start_bytes + per_second * static_cast<uint64_t>(ms) / 1000)) return ms;
  return -1;
}
}  // namespace

// The speed rule: under 256 KB/s after the 60 s grace, over the last 30 s; never before the grace; never at speed.
TEST(slow_watch_too_slow_after_the_grace) {
  const rekit::SlowRule rule;  // the kit's defaults: 60 s, 30 s, 256 KB/s, 20 min
  rekit::SlowWatch slow(rule, 600 * kMB, false);
  const int64_t at = left_at(slow, 100 * kKB, 600 * 1000);
  std::printf("  100 KB/s: left at %lld ms: %s\n", static_cast<long long>(at), slow.why().c_str());
  EXPECT(at == 60 * 1000 && slow.why().find("too slow (100 KB/s over the last 30 s, under 256 KB/s after 60 s)") == 0);
  EXPECT(slow.sample(at + 50, 0));  // once left, left
  // Fast enough, and done well inside the time: never.
  rekit::SlowWatch fast(rule, 100 * kMB, false);
  EXPECT(left_at(fast, 2 * kMB, 50 * 1000) == -1 && fast.why().empty());
  // Slow for the first minute, then fast: the window, not the whole average, decides; within the grace nothing does.
  rekit::SlowWatch burst(rule, 2000 * kMB, false);
  bool left = false;
  uint64_t bytes = 0;
  for (int64_t ms = 0; ms <= 120 * 1000 && !left; ms += 50) {
    bytes += (ms < 30 * 1000 ? 10 * kKB : 4 * kMB) / 20;
    left = burst.sample(ms, bytes);
  }
  EXPECT(!left);
}

// The time rule (2026-11-29, "after a certain amount of time spent on" one source): above the floor, but at the
// window's speed the rest would end after 20 min from the first request: left. A nearly done one stays.
TEST(slow_watch_too_long_at_its_speed) {
  const rekit::SlowRule rule;
  rekit::SlowWatch big(rule, 600 * kMB, false);  // 400 KB/s: about 25 min in all
  const int64_t at = left_at(big, 400 * kKB, 600 * 1000);
  std::printf("  600 MB at 400 KB/s: left at %lld ms: %s\n", static_cast<long long>(at), big.why().c_str());
  EXPECT(at == 60 * 1000 && big.why().find("would take about 25 min more (400 KB/s over the last 30 s; more than 20 min in all)") == 0);
  // The same speed with little left (the first 590 MB already in): ends well inside 20 min, so it stays.
  rekit::SlowWatch nearly(rule, 600 * kMB, false);
  EXPECT(left_at(nearly, 400 * kKB, 60 * 1000, 590 * kMB) == -1);
  // The time rule off (0): only the floor, which 400 KB/s is above.
  rekit::SlowRule no_time = rule;
  no_time.max_ms = 0;
  rekit::SlowWatch untimed(no_time, 600 * kMB, false);
  EXPECT(left_at(untimed, 400 * kKB, 600 * 1000) == -1);
  // No size known: no time rule either.
  rekit::SlowWatch unsized(rule, 0, false);
  EXPECT(left_at(unsized, 400 * kKB, 600 * 1000) == -1);
  // Past the time with the rest still to come: left, whatever the floor.
  rekit::SlowRule no_floor = rule;
  no_floor.min_bytes_per_second = 0;
  rekit::SlowWatch late(no_floor, 600 * kMB, false);
  EXPECT(left_at(late, 300 * kKB, 600 * 1000) == 60 * 1000 && late.why().find("would take about") == 0);
}

// Never the last source; both rules off: never; nothing at all in the window: left (a stall the retries sit through).
TEST(slow_watch_last_source_and_off) {
  const rekit::SlowRule rule;
  rekit::SlowWatch last(rule, 600 * kMB, true);
  EXPECT(left_at(last, 10 * kKB, 3600 * 1000) == -1 && left_at(last, 0, 3600 * 1000) == -1);
  rekit::SlowRule off = rule;
  off.min_bytes_per_second = 0, off.max_ms = 0;
  rekit::SlowWatch never(off, 600 * kMB, false);
  EXPECT(left_at(never, 1, 3600 * 1000) == -1);
  rekit::SlowWatch stalled(rule, 600 * kMB, false);
  bool left = false;
  for (int64_t ms = 0; ms <= 120 * 1000 && !left; ms += 50) left = stalled.sample(ms, 5 * kMB);  // 5 MB at once, then nothing
  std::printf("  stalled: %s\n", stalled.why().c_str());
  EXPECT(left && stalled.why() == "nothing came over the last 30 s");
}

// The window is never longer than the grace: 60 s of window under a 20 s grace measures 20 s, so a fast first second
// then a stall is seen at 21 s (the window past the burst), not hidden by the burst for a minute.
TEST(slow_watch_window_capped_at_the_grace) {
  rekit::SlowRule rule;
  rule.after_ms = 20 * 1000, rule.window_ms = 60 * 1000, rule.max_ms = 0, rule.min_bytes_per_second = 1;  // the stall alone
  rekit::SlowWatch w(rule, 600 * kMB, false);
  bool left = false;
  int64_t at = -1;
  for (int64_t ms = 0; ms <= 60 * 1000 && !left; ms += 50) {
    left = w.sample(ms, ms < 1000 ? static_cast<uint64_t>(ms) * 50 * kKB : 50 * kMB);  // 50 MB in the first second, then nothing
    if (left) at = ms;
  }
  std::printf("  capped: left at %lld ms: %s\n", static_cast<long long>(at), w.why().c_str());
  EXPECT(at == 21 * 1000 && w.why() == "nothing came over the last 20 s");
}
