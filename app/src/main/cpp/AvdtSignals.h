#pragma once

#include <cstdint>

namespace codec {
constexpr bool isAvdtConfigSignal(uint8_t sig) {
  return sig == 3 || sig == 9;  // SETCONFIG または RECONFIGURE
}

constexpr bool isA2dpCodecError(uint8_t err) {
  return err >= 0xc1 && err <= 0xce;
}
}
