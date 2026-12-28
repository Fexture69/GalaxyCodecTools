#include "SbcXqCodec.h"
#include <cassert>
#include <string_view>

using namespace codec;
using Mode = SbcXqMode;
using Info = std::array<uint8_t, 7>;

namespace {
constexpr Info peer{6, 0, 0, 0x3f, 0xff, 2, 64};
constexpr Info selected{6, 0, 0, 0x21, 0x15, 2, 35};

void checkModes() {
  for (auto mode : {Mode::Auto, Mode::Max3m, Mode::Xq551, Mode::Xq452}) {
    for (auto rate : {0x20, 0x10}) {
      auto input = selected;
      input[3] = rate | 1;
      const auto maxBp = mode == Mode::Xq452 ? 38 : mode == Mode::Xq551 ? 47 : rate == 0x20 ? 53 : 51;
      for (auto peerMax : {38, 41, 47, 51, 53, 64}) {
        auto caps = peer;
        caps[6] = peerMax;
        const auto result = computeSbcXqConfig(mode, caps.data(), input.data(), false);
        auto expected = input;
        expected[3] = rate | 4;
        expected[6] = std::min(maxBp, peerMax);
        assert(result.applied && result.outResult == expected && result.targetBp == expected[6]);
        assert(result.sampleRateHz == (rate == 0x20 ? 44100 : 48000));
      }
    }
  }
}

void checkFallbacks() {
  const auto reject = [](std::string_view reason, Info caps, Info input, Mode mode = Mode::Auto, bool fb = false) {
    const auto result = computeSbcXqConfig(mode, caps.data(), input.data(), fb);
    assert(!result.applied && reason == result.reason && !result.targetBp);
  };
  reject("off", peer, selected, Mode::Off);
  reject("auto_fallback", peer, selected, Mode::Max3m, true);
  for (size_t index : {0, 2}) {
    auto invalid = peer;
    invalid[index] = 5;
    reject("invalid_ie", invalid, selected);
    reject("invalid_ie", peer, invalid);
  }
  auto caps = peer;
  caps[6] = 37;
  reject("peer_bitpool_too_low", caps, selected);
  caps = peer;
  caps[3] &= ~4;
  reject("peer_no_dual", caps, selected);
  auto input = selected;
  input[5] = 39;
  reject("peer_bitpool_too_low", peer, input);
  input = selected;
  input[3] = 0x28;
  reject("mono_selected", peer, input);
  for (auto rate : {0x40, 0x80, 0x30}) {
    input[3] = rate | 1;
    reject("unsupported_rate", peer, input);
  }
  input = selected;
  for (auto frame : {0x19, 0x25, 0x35, 0x1d}) {
    input[4] = frame;
    reject("unsupported_frame", peer, input);
  }
}

void checkMtu() {
  for (int hz : {44100, 48000}) {
    const int cap = hz == 44100 ? 53 : 51;
    const auto limit = [=](Mode mode, int mtu, int minBp = 2) {
      return clampSbcXqBitpoolForMtu(mode, hz, minBp, cap, mtu);
    };
    for (auto mtu : {0, 768, 879, 895, 896, 999, 1005}) assert(limit(Mode::Auto, mtu) == cap);
    for (auto mtu : {328, 663, 767}) assert(limit(Mode::Auto, mtu) == 38);
    assert(limit(Mode::Auto, 663, 40) == 40);
    assert(limit(Mode::Max3m, 663) == cap);
    assert(limit(Mode::Max3m, 328) == 38);
    assert(limit(Mode::Max3m, 399) == 46);
    assert(limit(Mode::Xq551, 400) == 47);
    assert(clampSbcXqBitpoolForMtu(Mode::Xq452, hz, 2, 38, 1005) == 38);
  }
}

void checkHalAdjustment() {
  for (int hz : {44100, 48000}) {
    const int cap = hz == 44100 ? 53 : 51;
    for (int minBp : {2, 35, cap}) {
      for (int mtu : {663, 767}) {
        const auto result = computeSbcXqHalAdjustment(Mode::Auto, hz, minBp, cap, mtu);
        assert(result.changed && result.minBp == (minBp == cap ? 38 : minBp) && result.maxBp == 38);
        assert(result.bitrateKbps == (hz == 44100 ? 453 : 492));
        assert(result.bitrateBps() == (hz == 44100 ? 453000 : 492000));
      }
      for (int mtu : {0, 768, 879, 999, 1005}) {
        const auto result = computeSbcXqHalAdjustment(Mode::Auto, hz, minBp, cap, mtu);
        assert(!result.changed && result.minBp == minBp && result.maxBp == cap);
        assert(result.bitrateKbps == (hz == 44100 ? 618 : 648));
        assert(result.bitrateBps() == (hz == 44100 ? 618000 : 648000));
      }
    }
  }
  const auto limited = computeSbcXqHalAdjustment(Mode::Auto, 44100, 40, 53, 663);
  assert(limited.minBp == 40 && limited.maxBp == 40);
  const auto fixed = computeSbcXqHalAdjustment(Mode::Max3m, 44100, 53, 53, 663);
  assert(!fixed.changed && fixed.minBp == 53 && fixed.maxBp == 53);
}

void checkRejections() {
  assert(!shouldSbcXqFallbackOnAvdtRej(0x00));
  assert(!shouldSbcXqFallbackOnAvdtRej(0x31));
  for (int err : {0x29, 0xc1, 0xc6, 0xe0}) assert(shouldSbcXqFallbackOnAvdtRej(err));
}

void checkBitrates() {
  for (auto [hz, bp, kbps] : {std::array{44100, 38, 453}, {44100, 47, 552}, {44100, 53, 618},
                              {48000, 38, 492}, {48000, 47, 600}, {48000, 51, 648}}) {
    assert(sbcDualChannelBitrateKbps(hz, 8, 16, bp) == kbps);
    const auto hal = computeSbcXqHalAdjustment(Mode::Max3m, hz, 2, bp, 0);
    assert(hal.bitrateBps() == hal.bitrateKbps * 1000);
    const auto target = sbcDualChannelEncoderTargetKbps(hz, 8, 16, bp);
    assert(target == kbps && 4000 * target / hz - 3 == bp && 4000 * (target - 1) / hz - 3 < bp);
  }
  for (int subbands : {4, 8}) for (int blocks : {4, 8, 12, 16}) {
    const auto inverse = [=](int kbps) {
      return subbands * kbps * 1000 / (2 * 44100) - (16 + 4 * subbands) / blocks;
    };
    const auto target = sbcDualChannelEncoderTargetKbps(44100, subbands, blocks, 38);
    assert(inverse(target) == 38 && inverse(target - 1) < 38);
  }
}
}

int main() {
  checkModes();
  checkFallbacks();
  checkMtu();
  checkHalAdjustment();
  checkRejections();
  checkBitrates();
}
