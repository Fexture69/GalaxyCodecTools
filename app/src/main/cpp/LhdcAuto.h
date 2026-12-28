#pragma once

#include <algorithm>
#include <cstdint>

namespace codec {

// Only used for the EZK1 LHDCv5 encoder's Auto mode. Values returned are
// encoder quality indices, not Android's tagged codecSpecific1 values.
class LhdcAuto {
  uint64_t previousUs{}, quietUs{}, busyUs{}, retryUs{};
  unsigned previousDepth{}, previousRate{};

public:
  unsigned sample(uint64_t nowUs, unsigned depth, unsigned kbps, unsigned minimum) noexcept {
    const unsigned current = kbps == 400 ? 5 : kbps == 320 ? 4 : kbps == 256 ? 3 : 0;
    if (!current || current < minimum) {
      *this = {};
      return 0;
    }
    if (nowUs <= previousUs || nowUs - previousUs > 250000) *this = {};
    const auto elapsed = previousUs ? nowUs - previousUs : 0;
    previousUs = nowUs;
    if (kbps != previousRate) {
      previousRate = kbps;
      quietUs = busyUs = retryUs = 0;
    }
    busyUs = depth >= 5 ? (previousDepth >= 5 ? busyUs + elapsed : 0) : 0;
    const bool building = depth >= 5 && busyUs >= 20000;
    previousDepth = depth;
    quietUs = depth <= 2 ? quietUs + elapsed : 0;
    if (nowUs < retryUs) return 0;

    // One deep backlog or >= 20 ms sustained busy window (cadence-independent
    // across 10 ms and 20 ms encoder intervals).
    unsigned next = current;
    if (depth >= 10 || building) {
      const unsigned floor = std::max(minimum, 3u);
      next = depth >= 10 ? floor : std::max(floor, current - 1);
    } else if (quietUs >= 20000000 && current < 5) {
      next = current + 1;
    }
    if (next == current) return 0;
    quietUs = busyUs = 0;
    retryUs = nowUs + 2000000; // Re-check the actual rate before retrying a rejected request.
    return next;
  }
};

struct LhdcAutoStream {
  void *encoder{};
  LhdcAuto policy{};

  template<class Get, class Set>
  bool update(uint64_t nowUs, void *handle, unsigned mode, unsigned minimum, unsigned depth,
              Get getRate, Set setRate) noexcept {
    if (!handle || mode != 13 || minimum > 5) {
      *this = {};
      return false;
    }
    if (encoder != handle) {
      encoder = handle;
      policy = {};
    }
    uint32_t kbps{};
    if (getRate(handle, &kbps) != 0) return false;
    const unsigned target = policy.sample(nowUs, depth, kbps, minimum);
    // The third argument is false to keep the encoder in Auto. The encoder
    // also enforces its negotiated min/max. Never assume it accepted a rate.
    if (!target || setRate(handle, target, false) != 0) return false;
    uint32_t actual{};
    return getRate(handle, &actual) == 0 && actual != kbps;
  }
};

} // namespace codec
