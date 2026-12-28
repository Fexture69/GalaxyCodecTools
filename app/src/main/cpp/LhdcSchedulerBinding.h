#pragma once

#include "ElfScanner.h"
#include "LhdcScheduler.h"
#include <cstdint>
#include <cstring>
#include <sys/mman.h>
#include <unistd.h>

namespace codec {

// S926BXXSJEZK1 only, after matchesE2sStack.
// Verified addresses in libbluetooth_jni.so (build ID e3ea020fc78ad1fdd87ca24a21ff07c1):
// - lhdcv5BT_init_encoder (0x983494): sets Rust encoder interval_ms and pairs with g_f37c94
// - btif_a2dp_source_enqueue_callback (0x68f17c): TX queue limit (g_e9f1c8) & full-purge loop
// - bta_av_data_path (0x6431f0 / 0x643254): L2CAP in-flight pipeline threshold (4/5 -> 7/8)
// - BtaAvCo::SetCodecUserConfig (0x648d70): bl A2DP_CodecTypeEquals -> bl A2DP_CodecEquals
//   so in-place sample-rate / bit-depth / LL changes trigger BTA_AvReconfig instead of no-oping
struct LhdcSchedulerBinding {
  static constexpr Address initEncoder = 0x983494;
  static constexpr Address enqueueCallback = 0x68f17c;
  static constexpr Address fixedQueueLength = 0xde83e8;
  static constexpr Address fixedQueueTryDequeue = 0xde8348;

  // Data/BSS globals
  static constexpr Address lhdcEncoderInterface = 0xe94738;
  static constexpr Address maxTxQueueLen = 0xe9f1c8;     // uint8_t
  static constexpr Address txAudioQueue = 0xf13218;      // fixed_queue_t *
  static constexpr Address txFlush = 0xf13228;           // uint8_t
  static constexpr Address encoderInterface = 0xf132a8;  // const tA2DP_ENCODER_INTERFACE *
  static constexpr Address droppedTotal = 0xf133a8;      // uint64_t
  static constexpr Address droppedMax = 0xf133b0;        // uint64_t
  static constexpr Address dropouts = 0xf133b8;          // uint64_t
  static constexpr Address sscTenMsFlag = 0xf135be;      // uint8_t

  static constexpr Address lhdcHandle = 0xf37c68;        // void *
  static constexpr Address lhdcInitialized = 0xf37c70;   // uint8_t
  static constexpr Address lhdcLowLatencyFlag = 0xf37c94; // uint8_t
  static constexpr Address handleFramesPerPacketOff = 0x17c0; // uint32_t inside Rust encoder handle

  // bta_av_data_path L2CAP in-flight check sites (cmp w8, #4 -> #7; cmp w8, #5 -> #8)
  static constexpr Address l2capCheckA = 0x6431f0;
  static constexpr Address l2capCheckB = 0x643254;
  static constexpr uint32_t l2capOrigA = 0x7100111fu;  // cmp w8, #0x4
  static constexpr uint32_t l2capPatchA = 0x71001d1fu; // cmp w8, #0x7
  static constexpr uint32_t l2capOrigB = 0x7100151fu;  // cmp w8, #0x5
  static constexpr uint32_t l2capPatchB = 0x7100211fu; // cmp w8, #0x8

  // BtaAvCo::SetCodecUserConfig same-codec guard (bl A2DP_CodecTypeEquals -> bl A2DP_CodecEquals)
  static constexpr Address reconfigCheck = 0x648d70;
  static constexpr Address a2dpCodecEquals = 0x951608;
  static constexpr uint32_t reconfigOrig = 0x940c2410u;  // bl 0x951db0 (A2DP_CodecTypeEquals)
  static constexpr uint32_t reconfigPatch = 0x940c2226u; // bl 0x951608 (A2DP_CodecEquals)

  // lhdc_enc_freq_shift total_energy accumulator (adds w8, w8, w16; str w16, [x15]; b.vs 0x3bac1c):
  // NOPping b.vs lets total_energy wrap negative on loud frames, collapsing avg_energy to 1 and
  // corrupting the spectral envelope. Reuse the unreachable panic block at 0x3bac1c to saturate
  // w8 to INT32_MAX (0x7fffffff) and branch back to 0x3ba4c8.
  static constexpr Address freqShiftAdd = 0x3ba4bc;
  static constexpr Address freqShiftStr = 0x3ba4c0;
  static constexpr Address freqShiftBranch = 0x3ba4c4;
  static constexpr Address freqShiftPanic = 0x3bac1c;
  static constexpr uint32_t freqShiftAddWord = 0x2b100108u;      // adds w8, w8, w16
  static constexpr uint32_t freqShiftStrWord = 0xb90001f0u;      // str w16, [x15]
  static constexpr uint32_t freqShiftBranchOrig = 0x54003ac6u;   // b.vs 0x3bac1c
  static constexpr uint32_t freqShiftNop = 0xd503201fu;          // nop
  static constexpr uint32_t freqShiftPanicOrig0 = 0xb0005540u;   // adrp x0, 0xe63000
  static constexpr uint32_t freqShiftPanicOrig1 = 0x91226000u;   // add x0, x0, #0x898
  static constexpr uint32_t freqShiftPanicOrig2 = 0x97ffd5a7u;   // bl 0x3b02c0
  static constexpr uint32_t freqShiftPanicPatch0 = 0x32007be8u;  // mov w8, #0x7fffffff
  static constexpr uint32_t freqShiftPanicPatch1 = 0x17fffe2au;  // b 0x3ba4c8
  static constexpr uint32_t freqShiftPanicPatch2 = 0xd503201fu;  // nop

  using InitEncoder = int (*)(void *, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
  using EnqueueCallback = bool (*)(void *, size_t, uint32_t);
  using QueueLength = size_t (*)(void *);
  using QueueTryDequeue = void *(*)(void *);

  Address base;

  template<class T> T read(Address offset) const noexcept {
    T value;
    std::memcpy(&value, reinterpret_cast<const void *>(base + offset), sizeof(value));
    return value;
  }

  template<class T> void write(Address offset, T value) const noexcept {
    std::memcpy(reinterpret_cast<void *>(base + offset), &value, sizeof(value));
  }
};

inline bool lhdcSchedulerLayoutMatches(const Image &image) noexcept {
  using B = LhdcSchedulerBinding;
  const B data{image.baseAddress};
  if (!data.base || data.base > UINTPTR_MAX - B::lhdcLowLatencyFlag - 4) return false;

  const struct { Address pc; uint32_t word; } checks[] = {
      // lhdcv5BT_init_encoder prologue & caller
      {B::initEncoder, 0xd503233fu}, {B::initEncoder + 4, 0xf800865eu},
      {B::initEncoder + 8, 0xa9be7bfdu}, {B::initEncoder + 12, 0xa9014ff4u},
      {0x981320, 0x9400085du}, // bl lhdcv5BT_init_encoder
      // a2dp_vendor_lhdcv5_get_encoder_interval_ms (10 ms / 20 ms via g_f37c94)
      {0x981914, 0x52800155u}, {0x981918, 0x52800296u},
      {0x981950, 0x39725289u}, {0x981984, 0x39725288u}, {0x981994, 0x9a9502c0u},
      // btif_a2dp_source_start_session_delayed max_tx_queue store to g_e9f1c8
      {0x6883f4, 0x52800509u}, {0x6883f8, 0x394c5ae8u},
      {0x688408, 0x52800248u}, {0x688414, 0x39072128u},
      // btif_a2dp_source_enqueue_callback prologue & purge check
      {B::enqueueCallback, 0xd503233fu}, {B::enqueueCallback + 4, 0xf800865eu},
      {B::enqueueCallback + 8, 0xd10743ffu}, {B::enqueueCallback + 12, 0xa9177bfdu},
      {0x68f5b0, 0x39472368u}, {0x68f5b4, 0xeb08001fu},
      {0x68f720, 0x941d6332u}, {0x68f738, 0x941d6304u},
      // Rust update_frame_info writes frames_per_packet at handle + 0x17c0
      {0x3befa0, 0x8b090009u},
  };
  for (const auto &check : checks) {
    const Address pc = data.base + check.pc;
    if (!image.isCode(pc) || !image.canRead(pc, 4) || data.read<uint32_t>(check.pc) != check.word)
      return false;
  }
  if (!image.isCode(data.base + B::fixedQueueLength) ||
      !image.isCode(data.base + B::fixedQueueTryDequeue))
    return false;

  const auto writableContains = [&](Address offset, size_t size) {
    for (auto range : image.writable)
      if (range.contains(data.base + offset, size)) return true;
    return false;
  };
  return writableContains(B::maxTxQueueLen, 1) &&
         writableContains(B::txAudioQueue, B::sscTenMsFlag + 1 - B::txAudioQueue) &&
         writableContains(B::lhdcHandle, B::lhdcLowLatencyFlag + 1 - B::lhdcHandle);
}

inline bool lhdcL2capPipelineLayoutMatches(const Image &image) noexcept {
  using B = LhdcSchedulerBinding;
  const B data{image.baseAddress};
  if (!data.base || data.base > UINTPTR_MAX - B::l2capCheckB - 8) return false;
  const struct { Address pc; uint32_t word; } checks[] = {
      {0x6431e8, 0x39532768u}, // ldrb w8, [x27, #0x4c9]
      {B::l2capCheckA, B::l2capOrigA},
      {0x6431f8, 0x54000329u}, // b.ls 0x64325c
      {0x643250, 0x39532768u}, // ldrb w8, [x27, #0x4c9]
      {B::l2capCheckB, B::l2capOrigB},
      {0x643258, 0x54000c42u}, // b.hs 0x6433e0
  };
  for (const auto &check : checks) {
    const Address pc = data.base + check.pc;
    if (!image.isCode(pc) || !image.canRead(pc, 4) || data.read<uint32_t>(check.pc) != check.word)
      return false;
  }
  return true;
}

struct LhdcL2capPatchResult {
  bool ok{};
  const char *error{"none"};
};

using LhdcProtectFn = int (*)(void *, size_t, int);

inline LhdcL2capPatchResult applyLhdcL2capPipelinePatch(
    const Image &image, LhdcProtectFn protect = mprotect) noexcept {
  using B = LhdcSchedulerBinding;
  const auto pageSize = sysconf(_SC_PAGESIZE);
  if (pageSize <= 0 || !lhdcL2capPipelineLayoutMatches(image))
    return {false, "invalid_target"};
  const Address pcA = image.baseAddress + B::l2capCheckA;
  const Address pcB = image.baseAddress + B::l2capCheckB;
  const Address page = pcA - pcA % static_cast<Address>(pageSize);
  const size_t span = (1u + (pcB - page) / static_cast<size_t>(pageSize)) * static_cast<size_t>(pageSize);
  const auto rx = PROT_READ | PROT_EXEC;
  if (protect(reinterpret_cast<void *>(page), span, rx | PROT_WRITE) != 0)
    return {false, "protect_write"};

  auto *slotA = reinterpret_cast<uint32_t *>(pcA);
  auto *slotB = reinterpret_cast<uint32_t *>(pcB);
  const auto swap = [](uint32_t *p, uint32_t before, uint32_t after) {
    return __atomic_compare_exchange_n(p, &before, after, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
  };
  const auto flush = [&] {
    __builtin___clear_cache(reinterpret_cast<char *>(pcA), reinterpret_cast<char *>(pcB + 4));
  };

  const char *error = "changed";
  if (swap(slotA, B::l2capOrigA, B::l2capPatchA)) {
    if (swap(slotB, B::l2capOrigB, B::l2capPatchB)) {
      flush();
      if (protect(reinterpret_cast<void *>(page), span, rx) == 0)
        return {true, "none"};
      error = "restore_rx";
      swap(slotB, B::l2capPatchB, B::l2capOrigB);
    }
    swap(slotA, B::l2capPatchA, B::l2capOrigA);
    flush();
  }
  if (protect(reinterpret_cast<void *>(page), span, rx) != 0)
    error = "restore_rx";
  return {false, error};
}

inline bool lhdcReconfigLayoutMatches(const Image &image) noexcept {
  using B = LhdcSchedulerBinding;
  const B data{image.baseAddress};
  if (!data.base || data.base > UINTPTR_MAX - B::a2dpCodecEquals - 16) return false;
  const struct { Address pc; uint32_t word; } checks[] = {
      {0x648d5c, 0x940c2d10u},         // bl A2dpCodecs::setCodecUserConfig
      {0x648d60, 0x36000ae0u},         // tbz w0, #0, 0x648ebc
      {0x648d64, 0x37000d16u},         // tbnz w22, #0, 0x648f04
      {0x648d68, 0x91100260u},         // add x0, x19, #0x400
      {0x648d6c, 0xd10163a1u},         // sub x1, x29, #0x58
      {B::reconfigCheck, B::reconfigOrig},
      {0x648d74, 0x36000c80u},         // tbz w0, #0, 0x648f04
      {B::a2dpCodecEquals, 0xd503233fu},     // paciasp
      {B::a2dpCodecEquals + 4, 0xf800865eu}, // str x30, [x18], #8
      {B::a2dpCodecEquals + 8, 0xd10143ffu}, // sub sp, sp, #0x50
  };
  for (const auto &check : checks) {
    const Address pc = data.base + check.pc;
    if (!image.isCode(pc) || !image.canRead(pc, 4) || data.read<uint32_t>(check.pc) != check.word)
      return false;
  }
  return true;
}

inline LhdcL2capPatchResult applyLhdcReconfigPatch(
    const Image &image, LhdcProtectFn protect = mprotect) noexcept {
  using B = LhdcSchedulerBinding;
  const auto pageSize = sysconf(_SC_PAGESIZE);
  if (pageSize <= 0 || !lhdcReconfigLayoutMatches(image))
    return {false, "invalid_target"};
  const Address pc = image.baseAddress + B::reconfigCheck;
  const Address page = pc - pc % static_cast<Address>(pageSize);
  const auto rx = PROT_READ | PROT_EXEC;
  if (protect(reinterpret_cast<void *>(page), static_cast<size_t>(pageSize), rx | PROT_WRITE) != 0)
    return {false, "protect_write"};

  auto *slot = reinterpret_cast<uint32_t *>(pc);
  const auto swap = [](uint32_t *p, uint32_t before, uint32_t after) {
    return __atomic_compare_exchange_n(p, &before, after, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
  };
  const auto flush = [&] {
    __builtin___clear_cache(reinterpret_cast<char *>(pc), reinterpret_cast<char *>(pc + 4));
  };

  const char *error = "changed";
  if (swap(slot, B::reconfigOrig, B::reconfigPatch)) {
    flush();
    if (protect(reinterpret_cast<void *>(page), static_cast<size_t>(pageSize), rx) == 0)
      return {true, "none"};
    error = "restore_rx";
    swap(slot, B::reconfigPatch, B::reconfigOrig);
    flush();
  }
  if (protect(reinterpret_cast<void *>(page), static_cast<size_t>(pageSize), rx) != 0)
    error = "restore_rx";
  return {false, error};
}

inline bool lhdcFreqShiftSaturateLayoutMatches(const Image &image) noexcept {
  using B = LhdcSchedulerBinding;
  const B data{image.baseAddress};
  if (!data.base || data.base > UINTPTR_MAX - B::freqShiftPanic - 16) return false;
  const Address branchPc = data.base + B::freqShiftBranch;
  if (!image.isCode(branchPc) || !image.canRead(branchPc, 4)) return false;
  const uint32_t branchWord = data.read<uint32_t>(B::freqShiftBranch);
  if (branchWord != B::freqShiftNop && branchWord != B::freqShiftBranchOrig) return false;
  const struct { Address pc; uint32_t word; } checks[] = {
      {B::freqShiftAdd, B::freqShiftAddWord},
      {B::freqShiftStr, B::freqShiftStrWord},
      {B::freqShiftPanic, B::freqShiftPanicOrig0},
      {B::freqShiftPanic + 4, B::freqShiftPanicOrig1},
      {B::freqShiftPanic + 8, B::freqShiftPanicOrig2},
  };
  for (const auto &check : checks) {
    const Address pc = data.base + check.pc;
    if (!image.isCode(pc) || !image.canRead(pc, 4) || data.read<uint32_t>(check.pc) != check.word)
      return false;
  }
  return true;
}

inline LhdcL2capPatchResult applyLhdcFreqShiftSaturatePatch(
    const Image &image, LhdcProtectFn protect = mprotect) noexcept {
  using B = LhdcSchedulerBinding;
  const auto pageSize = sysconf(_SC_PAGESIZE);
  if (pageSize <= 0 || !lhdcFreqShiftSaturateLayoutMatches(image))
    return {false, "invalid_target"};
  const Address branchPc = image.baseAddress + B::freqShiftBranch;
  const Address panicPc = image.baseAddress + B::freqShiftPanic;
  const Address page = branchPc - branchPc % static_cast<Address>(pageSize);
  const size_t span = (1u + (panicPc + 8 - page) / static_cast<size_t>(pageSize)) *
      static_cast<size_t>(pageSize);
  const auto rx = PROT_READ | PROT_EXEC;
  if (protect(reinterpret_cast<void *>(page), span, rx | PROT_WRITE) != 0)
    return {false, "protect_write"};

  auto *p0 = reinterpret_cast<uint32_t *>(panicPc);
  auto *p1 = reinterpret_cast<uint32_t *>(panicPc + 4);
  auto *p2 = reinterpret_cast<uint32_t *>(panicPc + 8);
  auto *br = reinterpret_cast<uint32_t *>(branchPc);
  const uint32_t origBr = B{image.baseAddress}.read<uint32_t>(B::freqShiftBranch);
  const auto swap = [](uint32_t *p, uint32_t before, uint32_t after) {
    return __atomic_compare_exchange_n(p, &before, after, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
  };
  const auto flushAll = [&] {
    __builtin___clear_cache(reinterpret_cast<char *>(branchPc), reinterpret_cast<char *>(panicPc + 12));
  };

  // Write the unreachable panic block first, flush icache, then enable b.vs -> panicPc.
  const char *error = "changed";
  if (swap(p0, B::freqShiftPanicOrig0, B::freqShiftPanicPatch0)) {
    if (swap(p1, B::freqShiftPanicOrig1, B::freqShiftPanicPatch1)) {
      if (swap(p2, B::freqShiftPanicOrig2, B::freqShiftPanicPatch2)) {
        __builtin___clear_cache(reinterpret_cast<char *>(panicPc), reinterpret_cast<char *>(panicPc + 12));
        const bool branchOk = origBr == B::freqShiftBranchOrig ||
            swap(br, B::freqShiftNop, B::freqShiftBranchOrig);
        if (branchOk) {
          flushAll();
          if (protect(reinterpret_cast<void *>(page), span, rx) == 0)
            return {true, "none"};
          error = "restore_rx";
          if (origBr != B::freqShiftBranchOrig) swap(br, B::freqShiftBranchOrig, origBr);
        }
        swap(p2, B::freqShiftPanicPatch2, B::freqShiftPanicOrig2);
      }
      swap(p1, B::freqShiftPanicPatch1, B::freqShiftPanicOrig1);
    }
    swap(p0, B::freqShiftPanicPatch0, B::freqShiftPanicOrig0);
    flushAll();
  }
  if (protect(reinterpret_cast<void *>(page), span, rx) != 0)
    error = "restore_rx";
  return {false, error};
}

} // namespace codec
