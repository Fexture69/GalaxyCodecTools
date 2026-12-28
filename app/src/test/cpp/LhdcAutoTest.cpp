#include "LhdcAuto.h"
#include <cassert>
#include <cstdio>

using namespace codec;

int main() {
  LhdcAuto policy;
  // A queue that grows by two packets per 20 ms tick must trigger before
  // Samsung's purge at 19. The first three ticks are normal scheduling jitter.
  assert(policy.sample(1000000, 0, 400, 0) == 0);
  assert(policy.sample(1020000, 2, 400, 0) == 0);
  assert(policy.sample(1040000, 4, 400, 0) == 0);
  assert(policy.sample(1060000, 6, 400, 0) == 0);
  assert(policy.sample(1080000, 8, 400, 0) == 4);
  assert(policy.sample(1100000, 12, 320, 0) == 3);
  assert(policy.sample(1120000, 16, 256, 0) == 0);
  // Repeated pressure must not oscillate. A clean link recovers gradually.
  for (unsigned i = 1; i <= 1000; ++i)
    assert(policy.sample(1120000 + i * 20000, i == 650 ? 5 : 0, 256, 0) == 0);
  unsigned up = 0;
  for (unsigned i = 1001; i < 1800; ++i) {
    auto next = policy.sample(1120000 + i * 20000, 1, 256, 0);
    if (next) { assert(next == 4); ++up; }
  }
  assert(up == 1);
  // A pause, a new stream, or a clock rollback invalidates the calm window.
  assert(policy.sample(65000000, 0, 320, 0) == 0);
  assert(policy.sample(1, 0, 320, 0) == 0);
  assert(policy.sample(20001, 14, 400, 4) == 4);
  assert(policy.sample(40001, 14, 320, 4) == 0);
  assert(policy.sample(60001, 14, 400, 5) == 0);
  assert(policy.sample(80001, 14, 900, 0) == 0);
  assert(policy.sample(100001, 14, 0, 0) == 0);
  // A failed request cannot turn into a setter call on every frame.
  policy = {};
  assert(policy.sample(1, 11, 400, 0) == 3);
  assert(policy.sample(20001, 11, 400, 0) == 0);
  assert(policy.sample(40001, 11, 400, 0) == 0);
  // Simulate a 240 ms transport stall with a 663-byte MTU. At 400 kbps
  // two 5 ms frames fit per packet. At 256 kbps four fit.
  LhdcAuto stalled;
  unsigned queue = 0, rate = 400;
  for (unsigned tick = 0; tick < 12; ++tick) {
    unsigned next = stalled.sample(1 + tick * 20000, queue, rate, 0);
    if (next == 4) rate = 320;
    if (next == 3) rate = 256;
    queue += rate == 256 ? 1 : 2; // conservative for 320
  }
  assert(queue < 19);
  assert(rate == 256);
  // Exercise the sender's decision with a live-rate readback and both
  // manual and automatic codec configurations.
  LhdcAutoStream stream;
  uint32_t first = 400, second = 400;
  auto readRate = +[](void *handle, uint32_t *out) {
    *out = *static_cast<uint32_t *>(handle);
    return 0;
  };
  auto set = +[](void *handle, unsigned index, bool overwriteMode) {
    assert(!overwriteMode);
    assert(index >= 3 && index <= 5);
    *static_cast<uint32_t *>(handle) = index == 3 ? 256 : index == 4 ? 320 : 400;
    return 0;
  };
  for (unsigned mode : {5u, 6u, 7u, 8u, 12u})
    assert(!stream.update(1, &first, mode, 0, 16, readRate, set));
  assert(!stream.update(1, nullptr, 13, 0, 16, readRate, set));
  assert(!stream.update(1, &first, 13, 0, 16,
      +[](void *, uint32_t *) { return -1; }, set));
  assert(first == 400);
  assert(stream.update(20001, &first, 13, 0, 16, readRate, set));
  assert(first == 256);
  assert(!stream.update(40001, &first, 13, 0, 16, readRate, set));
  assert(stream.update(60001, &second, 13, 4, 16, readRate, set));
  assert(second == 320);
  first = 400;
  assert(!stream.update(80001, &first, 13, 0, 16, readRate,
      +[](void *, unsigned, bool) { return -1; }));
  // A setter can report success while clamping to the existing rate.
  stream = {};
  assert(!stream.update(1, &first, 13, 0, 12, readRate,
      +[](void *, unsigned, bool) { return 0; }));
  assert(!stream.update(20001, &first, 13, 0, 12, readRate, set));
  assert(first == 400);

  // Simulate a full congestion and recovery cycle with rate readback.
  stream = {};
  assert(stream.update(1, &first, 13, 0, 12, readRate, set));
  assert(first == 256);
  unsigned changes = 0;
  for (unsigned tick = 1; tick <= 2200; ++tick) {
    if (stream.update(1 + tick * 20000, &first, 13, 0, 0, readRate, set))
      ++changes;
    if (tick == 900) assert(first == 256);
    if (tick == 1500) assert(first == 320);
  }
  assert(first == 400 && changes == 2);

  // At 10 ms pacing cadence, depth >= 5 must persist for >= 20 ms (3 ticks)
  // rather than tripping on a single 10 ms jitter hiccup.
  LhdcAuto tenMs;
  assert(tenMs.sample(1000000, 0, 400, 0) == 0);
  assert(tenMs.sample(1010000, 6, 400, 0) == 0);
  assert(tenMs.sample(1020000, 6, 400, 0) == 0); // only 10 ms elapsed at depth >= 5
  assert(tenMs.sample(1030000, 6, 400, 0) == 4); // 20 ms sustained -> step down to 320
  std::puts("LHDC Auto policy passed");
}
