#pragma once

#include "ElfScanner.h"
#include <array>
#include <cstddef>
#include <cstdint>

namespace codec {

struct Lhdcv5OverflowSite {
  Address pc{};
  uint32_t original{};
};

struct Lhdcv5OverflowPlan {
  static constexpr size_t maxSites = 256;
  std::array<Lhdcv5OverflowSite, maxSites> sites{};
  size_t count{};
  bool overflowed{};
  Address crateStart{}, crateEnd{};
  Address addPanic{}, subPanic{}, mulPanic{}, negPanic{};
};

struct Lhdcv5PatchResult {
  size_t patched{};
  bool ok{};
  const char *error{"none"};
};

struct Lhdcv5SehSetupPatch {
  Address pc{};
  std::array<uint32_t, 5> original{};
  std::array<uint32_t, 5> replacement{};
  bool valid() const { return pc != 0; }
};

struct Lhdcv5EnqueuePatch {
  Address pc{};
  uint32_t original{};
  uint32_t replacement{};
  bool valid() const { return pc != 0; }
};

using PageProtect = int (*)(void *, size_t, int);

Lhdcv5OverflowPlan findLhdcv5OverflowChecks(const Image &image) noexcept;
Lhdcv5PatchResult applyLhdcv5OverflowPatch(const Image &image, const Lhdcv5OverflowPlan &plan,
                                           PageProtect protect = nullptr) noexcept;
Lhdcv5SehSetupPatch findLhdcv5SehSetupCodecPatch(const Image &image) noexcept;
Lhdcv5PatchResult applyLhdcv5SehSetupCodecPatch(const Image &image,
                                                const Lhdcv5SehSetupPatch &patch,
                                                PageProtect protect = nullptr) noexcept;
Lhdcv5EnqueuePatch findLhdcv5EnqueueDualAudioPatch(const Image &image) noexcept;
Lhdcv5PatchResult applyLhdcv5EnqueueDualAudioPatch(const Image &image,
                                                   const Lhdcv5EnqueuePatch &patch,
                                                   PageProtect protect = nullptr) noexcept;

}
