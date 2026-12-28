#pragma once

#include "ElfScanner.h"
#include "LhdcAuto.h"
#include <cstring>

namespace codec {

// S926BXXSJEZK1 only, after matchesE2sStack. The sender runs under the
// encoder lock, right after set_transmit_queue_length (0x68fc30..0x68fc68).
struct LhdcAutoBinding {
  static constexpr Address send = 0x981a6c;
  static constexpr Address getRate = 0x3c1f18, setRate = 0x3c208c;
  static constexpr Address depth = 0xf37c54, handle = 0xf37c68;
  static constexpr Address initialized = 0xf37c70, sampleRate = 0xf37c7c;
  static constexpr Address mode = 0xf37c84, maxRate = 0xf37c8c, minimum = 0xf37c90;
  using Send = void (*)(uint64_t, void *);
  using GetRate = int (*)(void *, uint32_t *);
  using SetRate = int (*)(void *, uint32_t, bool);

  Address base;
  template<class T> T read(Address offset) const noexcept {
    T value;
    std::memcpy(&value, reinterpret_cast<const void *>(base + offset), sizeof(value));
    return value;
  }
};

inline bool lhdcAutoLayoutMatches(const Image &image) noexcept {
  using B = LhdcAutoBinding;
  const B data{image.baseAddress};
  if (!data.base || data.base > UINTPTR_MAX - B::minimum - 4) return false;
  const struct { Address pc; uint32_t word; } checks[] = {
      {B::send, 0xd503233f}, {B::send + 4, 0xf800865e}, {B::send + 8, 0xfc190fe8},
      {0x981b4c, 0xf94636a0}, {0x981e60, 0x394022a8}, // encoder and ready flag
      {0x982708, 0xb90c5500}, {0x981258, 0xb90c8500}, {0x9813bc, 0xb9402b61},
      // maxRate (0xf37c8c) store and sampleRate (0xf37c7c) load in encoder_update
      {0x981270, 0xd0002db5u}, {0x981274, 0x913212b5u}, {0x981294, 0xb9000aa8u},
      {0x9812ec, 0xd0002dbbu}, {0x9812f0, 0x9131a37bu}, {0x9812fc, 0xb9401775u},
      {B::getRate, 0xd503233f}, {0x3c1f2c, 0xb957a008},
      {B::setRate, 0xd503233f}, {0x3c20a4, 0x97ffc963}, {0x3b4850, 0x34000042},
  };
  for (const auto &check : checks) {
    const Address pc = data.base + check.pc;
    if (!image.isCode(pc) || !image.canRead(pc, 4) || data.read<uint32_t>(check.pc) != check.word)
      return false;
  }
  for (auto range : image.writable)
    if (range.contains(data.base + B::depth, B::minimum + 4 - B::depth)) return true;
  return false;
}

} // namespace codec
