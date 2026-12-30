#pragma once

#include <cstdint>

namespace codec {
constexpr bool isAvdtConfigSignal(uint8_t sig) {
  return sig == 3 || sig == 5;  // AVDT_SIG_SETCONFIG または AVDT_SIG_RECONFIG
}

constexpr bool isA2dpCodecError(uint8_t err) {
  return (err >= 0xc1 && err <= 0xce) || err == 0xdd || err == 0xe2 || err == 0xe3;
}
}
