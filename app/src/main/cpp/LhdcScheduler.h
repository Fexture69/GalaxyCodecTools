#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace codec {

// Pure scheduling policy for EZK1 LHDC v5 software A2DP TX.
// Normalizes 20 ms bursty encoding to 10 ms smooth pacing, sizes the TX audio
// queue by packet duration (~250-280 ms) instead of Samsung's fixed 18 packets,
// and trims only the oldest excess packet(s) instead of purging the full queue.
constexpr uint32_t lhdcPacingIntervalMs(uint32_t requestedIntervalMs) noexcept {
  return requestedIntervalMs == 20u ? 10u : requestedIntervalMs;
}

constexpr uint8_t lhdcTargetQueueLimit(uint32_t framesPerPacket) noexcept {
  if (framesPerPacket <= 1u) return 50u; // 5 ms/pkt -> 250 ms buffer
  if (framesPerPacket == 2u) return 28u; // 10 ms/pkt -> 280 ms buffer
  return 18u;                            // >=15 ms/pkt -> >=270 ms buffer
}

constexpr size_t lhdcTrimCount(size_t currentLen, uint8_t limit) noexcept {
  if (limit == 0u || currentLen < limit) return 0u;
  return currentLen - limit + 1u;
}

constexpr uint8_t lhdcRestoreQueueLimit(bool sscTenMsActive) noexcept {
  return sscTenMsActive ? 40u : 18u;
}

struct LhdcEnqueueStats {
  uint64_t totalDropped{};
  uint64_t maxDropped{};
  uint64_t dropouts{};
};

template<class QueueLen, class Dequeue, class FreePacket>
size_t lhdcTrimQueueForLimit(void *queue, uint8_t limit, QueueLen queueLen, Dequeue dequeue,
                             FreePacket freePacket, LhdcEnqueueStats &stats) noexcept {
  if (!queue || limit == 0u) return 0u;
  const size_t current = queueLen(queue);
  const size_t toDrop = lhdcTrimCount(current, limit);
  if (!toDrop) return 0u;
  size_t dropped = 0u;
  while (dropped < toDrop) {
    void *packet = dequeue(queue);
    if (!packet) break;
    freePacket(packet);
    ++dropped;
  }
  if (dropped) {
    stats.totalDropped += dropped;
    stats.maxDropped = std::max<uint64_t>(stats.maxDropped, dropped);
    ++stats.dropouts;
  }
  return dropped;
}

} // namespace codec
