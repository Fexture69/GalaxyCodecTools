#pragma once

#include <algorithm>
#include <cstdint>

namespace codec {

// Maps EZK1 LHDCv5 encoder bitrates (both 44.1 kHz [240/480] and 48/96/192 kHz [256/500]
// tables at 0x12e0b4..0x12e168) to encoder quality indices (3..8).
inline unsigned lhdcBitrateToIndex(unsigned kbps) noexcept {
  switch (kbps) {
    case 240:
    case 256: return 3;
    case 320: return 4;
    case 400: return 5;
    case 480:
    case 500: return 6;
    case 900: return 7;
    case 1000: return 8;
    default: return 0;
  }
}

// Computes the highest Auto-mode quality index permitted for the active sample rate
// and negotiated peer max_bitrate (g_f37c8c). 44.1/48 kHz caps at 900 kbps (7);
// 96/192 kHz allows up to 1000 kbps (8), matching A2dpCodecConfigLhdcV5Base::setCodecConfig.
inline unsigned lhdcAutoCeiling(unsigned maxRate, unsigned sampleRate) noexcept {
  const unsigned srCap = sampleRate >= 96000u ? 8u : 7u;
  if (!maxRate) return 5u;
  return std::min(maxRate, srCap);
}

// Only used for the EZK1 LHDCv5 encoder's Auto mode. Values returned are
// encoder quality indices, not Android's tagged codecSpecific1 values.
class LhdcAuto {
  uint64_t previousUs{}, quietUs{}, busyUs{}, retryUs{};
  unsigned previousDepth{}, previousRate{};

public:
  unsigned sample(uint64_t nowUs, unsigned depth, unsigned kbps,
                  unsigned minimum, unsigned maximum = 5u) noexcept {
    const unsigned current = lhdcBitrateToIndex(kbps);
    if (!current || minimum > 8u) {
      *this = {};
      return 0;
    }
    const unsigned floor = std::max(minimum, 3u);
    const unsigned ceiling = std::clamp(maximum, floor, 8u);
    if (current < minimum || current > ceiling) {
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

    // High-bitrate packets carry fewer ms per L2CAP packet (5 ms at 900/1000 kbps with
    // a 50-pkt queue, 10 ms at 480/500 kbps with a 28-pkt queue), so scale queue-depth
    // triggers by packet duration rather than collapsing to 240/256 kbps on minor jitter.
    const unsigned busyDepth = current >= 7u ? 12u : current == 6u ? 6u : 5u;
    const unsigned deepDepth = current >= 7u ? 24u : current == 6u ? 14u : 10u;
    const uint64_t busyWindowUs = current >= 7u ? 40000u : current == 6u ? 30000u : 20000u;
    const unsigned quietDepth = current >= 7u ? 4u : 2u;
    const uint64_t stepUpUs = current >= 5u ? 10000000u : 20000000u;

    busyUs = depth >= busyDepth ? (previousDepth >= busyDepth ? busyUs + elapsed : 0) : 0;
    const bool building = depth >= busyDepth && busyUs >= busyWindowUs;
    previousDepth = depth;
    quietUs = depth <= quietDepth ? quietUs + elapsed : 0;
    if (nowUs < retryUs) return 0;

    unsigned next = current;
    if (depth >= deepDepth) {
      next = current >= 6u ? std::max(floor, current - 2u) : floor;
    } else if (building) {
      next = std::max(floor, current - 1u);
    } else if (quietUs >= stepUpUs && current < ceiling) {
      next = current + 1u;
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
              Get getRate, Set setRate,
              unsigned maxRate = 5u, unsigned sampleRate = 48000u) noexcept {
    if (!handle || mode != 13 || minimum > 8u) {
      *this = {};
      return false;
    }
    if (encoder != handle) {
      encoder = handle;
      policy = {};
    }
    uint32_t kbps{};
    if (getRate(handle, &kbps) != 0) return false;
    const unsigned ceiling = lhdcAutoCeiling(maxRate, sampleRate);
    const unsigned target = policy.sample(nowUs, depth, kbps, minimum, ceiling);
    // The third argument is false to keep the encoder in Auto. The encoder
    // also enforces its negotiated min/max. Never assume it accepted a rate.
    if (!target || setRate(handle, target, false) != 0) return false;
    uint32_t actual{};
    return getRate(handle, &actual) == 0 && actual != kbps;
  }
};

} // namespace codec
