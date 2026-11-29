#pragma once
// When a download is left for the next source (2026-11-29, DESIGN.md, Original files): a source that is too slow, or
// would take too long, while a later one is listed (the Internet Archive's copy, then the compact one). Header only,
// no SDL: the kit's fetch_original and the launcher's own fetch of a game's original files use the same rule.
//
// Fed (ms since the source's first request, bytes so far) as the download goes. After `after_ms` (the grace: the
// connection and its redirects), the speed is the bytes of the last `window_ms` (capped at the grace) over that time:
//   - under `min_bytes_per_second`: too slow (0: no speed rule);
//   - at it, the rest would end after `max_ms` from the first request: too long (0: no time rule; needs the size).
// Never for the last source: it is only ever given up by the stall rule (curl's --speed-limit and --speed-time).
#include <cstdint>
#include <deque>
#include <string>
#include <utility>

namespace rekit {

struct SlowRule {
  int64_t after_ms = 60 * 1000;              // download_switch_after_seconds
  int64_t window_ms = 30 * 1000;             // download_switch_window_seconds
  int64_t min_bytes_per_second = 256 * 1024; // download_switch_bytes_per_second
  int64_t max_ms = 1200 * 1000;              // download_switch_max_seconds
};

class SlowWatch {
 public:
  // `size`: the source's bytes (0 unknown: no time rule). `last`: no source after it (never left).
  SlowWatch(const SlowRule& rule, uint64_t size, bool last) : rule_(rule), size_(size), last_(last) {
    if (rule_.window_ms > rule_.after_ms) rule_.window_ms = rule_.after_ms;
    if (rule_.window_ms < 1) rule_.window_ms = 1;
  }

  // True once the source should be left (and from then on); why() says why, for the log.
  bool sample(int64_t ms, uint64_t bytes) {
    if (leave_) return true;
    if (last_ || (rule_.min_bytes_per_second <= 0 && rule_.max_ms <= 0)) return false;
    // Kept every 100 ms at most (the window's start is one of them); the speed runs from it to this sample.
    if (samples_.empty() || ms - samples_.back().first >= 100 || ms < samples_.back().first) samples_.emplace_back(ms, bytes);
    while (samples_.size() >= 2 && samples_[1].first <= ms - rule_.window_ms) samples_.pop_front();
    if (ms < rule_.after_ms || samples_.front().first > ms - rule_.window_ms) return false;
    const int64_t span = ms - samples_.front().first;
    const uint64_t got = bytes >= samples_.front().second ? bytes - samples_.front().second : 0;
    const double speed = span > 0 ? static_cast<double>(got) * 1000.0 / static_cast<double>(span) : 0;
    const std::string window = "over the last " + seconds(rule_.window_ms);
    if (speed <= 0) return leave("nothing came " + window);
    if (rule_.min_bytes_per_second > 0 && speed < static_cast<double>(rule_.min_bytes_per_second))
      return leave("too slow (" + kb(speed) + " " + window + ", under " + kb(static_cast<double>(rule_.min_bytes_per_second)) +
                   " after " + seconds(rule_.after_ms) + ")");
    if (rule_.max_ms > 0 && size_ > bytes) {
      const double rest_ms = static_cast<double>(size_ - bytes) * 1000.0 / speed;
      if (static_cast<double>(ms) + rest_ms > static_cast<double>(rule_.max_ms))
        return leave("would take about " + std::to_string(static_cast<int64_t>(rest_ms / 60000.0 + 0.999)) + " min more (" + kb(speed) +
                     " " + window + "; more than " + minutes(rule_.max_ms) + " in all)");
    }
    return false;
  }
  const std::string& why() const { return why_; }

 private:
  bool leave(std::string why) { return why_ = std::move(why), leave_ = true; }
  static std::string kb(double bytes_per_second) { return std::to_string(static_cast<int64_t>(bytes_per_second / 1024.0 + 0.5)) + " KB/s"; }
  static std::string seconds(int64_t ms) { return ms % 1000 ? std::to_string(ms) + " ms" : std::to_string(ms / 1000) + " s"; }
  static std::string minutes(int64_t ms) { return ms % 60000 ? seconds(ms) : std::to_string(ms / 60000) + " min"; }

  SlowRule rule_;
  uint64_t size_;
  bool last_;
  bool leave_ = false;
  std::string why_;
  std::deque<std::pair<int64_t, uint64_t>> samples_;
};

}  // namespace rekit
