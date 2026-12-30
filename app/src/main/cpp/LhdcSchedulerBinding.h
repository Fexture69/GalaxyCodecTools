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

  // lhdc_enc_freq_shift (sub_3ba348) band-energy & total_energy saturation patch:
  // 1) NEON band-bin accumulation (0x3ba470/0x3ba474/0x3ba47c) uses wrapping 32-bit `add`,
  //    then 0x3ba4ac `sxtw x16, w17` + 0x3ba4b4 `smull` + 0x3ba4b8 `asr` sign-extends w17 >= 2^31
  //    to a negative band sum. Patch to `uqadd` + `mov w16, w17` + `umull` + `lsr`.
  // 2) Weighted band energy `x16 = (w17 * weight[b]) >> shift` exceeds INT32_MAX on loud
  //    high-frequency 48 kHz content (e.g. 20/23 kHz -> 3.08e9..3.64e9). Truncating to `w16`
  //    stored a negative band_energy[b] and subtracted from `w8` without setting V (bypassing
  //    the old b.vs hook). Redirect 0x3ba4bc..0x3ba4c4 into the unreachable overflow-panic cave
  //    at 0x3bb038..0x3bb048 (only targeted by 0x3bad98/0x3badd4, both NOPped by LHDCV5_OVF)
  //    to clamp each band energy to [0, INT32_MAX] before storing and saturate w8 at INT32_MAX.
  static constexpr Address freqShiftVecAdd0 = 0x3ba470;
  static constexpr Address freqShiftVecAdd1 = 0x3ba474;
  static constexpr Address freqShiftVecAdd2 = 0x3ba47c;
  static constexpr Address freqShiftSxtw = 0x3ba4ac;
  static constexpr Address freqShiftSmull = 0x3ba4b4;
  static constexpr Address freqShiftAsr = 0x3ba4b8;
  static constexpr Address freqShiftAdd = 0x3ba4bc;
  static constexpr Address freqShiftStr = 0x3ba4c0;
  static constexpr Address freqShiftBranch = 0x3ba4c4;
  static constexpr Address freqShiftCaveGuardA = 0x3bad98; // b.vs 0x3bb038 -> NOPped by LHDCV5_OVF
  static constexpr Address freqShiftCaveGuardB = 0x3badd4; // b.vs 0x3bb044 -> NOPped by LHDCV5_OVF
  static constexpr Address freqShiftCave = 0x3bb038;

  static constexpr uint32_t freqShiftNop = 0xd503201fu;          // nop
  static constexpr uint32_t freqShiftVecAdd0Orig = 0x4ea48400u;  // add v0.4s, v0.4s, v4.4s
  static constexpr uint32_t freqShiftVecAdd0Patch = 0x6ea40c00u; // uqadd v0.4s, v0.4s, v4.4s
  static constexpr uint32_t freqShiftVecAdd1Orig = 0x4ea58421u;  // add v1.4s, v1.4s, v5.4s
  static constexpr uint32_t freqShiftVecAdd1Patch = 0x6ea50c21u; // uqadd v1.4s, v1.4s, v5.4s
  static constexpr uint32_t freqShiftVecAdd2Orig = 0x4ea08420u;  // add v0.4s, v1.4s, v0.4s
  static constexpr uint32_t freqShiftVecAdd2Patch = 0x6ea00c20u; // uqadd v0.4s, v1.4s, v0.4s
  static constexpr uint32_t freqShiftSxtwOrig = 0x93407e30u;     // sxtw x16, w17
  static constexpr uint32_t freqShiftSxtwPatch = 0x2a1103f0u;    // mov w16, w17
  static constexpr uint32_t freqShiftSmullOrig = 0x9b317e10u;    // smull x16, w16, w17
  static constexpr uint32_t freqShiftSmullPatch = 0x9bb17e10u;   // umull x16, w16, w17
  static constexpr uint32_t freqShiftAsrOrig = 0x9ac92a10u;      // asr x16, x16, x9
  static constexpr uint32_t freqShiftAsrPatch = 0x9ac92610u;     // lsr x16, x16, x9
  static constexpr uint32_t freqShiftAddOrig = 0x2b100108u;      // adds w8, w8, w16
  static constexpr uint32_t freqShiftAddPatch = 0x12b00011u;     // mov w17, #0x7fffffff
  static constexpr uint32_t freqShiftStrOrig = 0xb90001f0u;      // str w16, [x15]
  static constexpr uint32_t freqShiftStrPatch = 0xeb11021fu;     // cmp x16, x17
  static constexpr uint32_t freqShiftBranchOrig = 0x54003ac6u;   // b.vs 0x3bac1c
  static constexpr uint32_t freqShiftBranchPatch = 0x140002ddu;  // b 0x3bb038
  static constexpr uint32_t freqShiftCaveOrig0 = 0x90005540u;    // adrp x0, 0xe63000
  static constexpr uint32_t freqShiftCaveOrig1 = 0x911cc000u;    // add x0, x0, #0x730
  static constexpr uint32_t freqShiftCaveOrig2 = 0x97ffd4a0u;    // bl 0x3b02c0
  static constexpr uint32_t freqShiftCaveOrig3 = 0x90005540u;    // adrp x0, 0xe63000
  static constexpr uint32_t freqShiftCaveOrig4 = 0x911c6000u;    // add x0, x0, #0x718
  static constexpr uint32_t freqShiftCavePatch0 = 0x9a908230u;   // csel x16, x17, x16, hi
  static constexpr uint32_t freqShiftCavePatch1 = 0xb90001f0u;   // str w16, [x15]
  static constexpr uint32_t freqShiftCavePatch2 = 0x2b100108u;   // adds w8, w8, w16
  static constexpr uint32_t freqShiftCavePatch3 = 0x1a886228u;   // csel w8, w17, w8, vs
  static constexpr uint32_t freqShiftCavePatch4 = 0x17fffd20u;   // b 0x3ba4c8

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
  bool rolledBack = true;
  if (swap(slotA, B::l2capOrigA, B::l2capPatchA)) {
    if (swap(slotB, B::l2capOrigB, B::l2capPatchB)) {
      flush();
      if (protect(reinterpret_cast<void *>(page), span, rx) == 0)
        return {true, "none"};
      error = "restore_rx";
      if (!swap(slotB, B::l2capPatchB, B::l2capOrigB)) rolledBack = false;
    }
    if (!swap(slotA, B::l2capPatchA, B::l2capOrigA)) rolledBack = false;
    flush();
  }
  if (!rolledBack) error = "rollback_failed";
  if (protect(reinterpret_cast<void *>(page), span, rx) != 0 && rolledBack)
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
  bool rolledBack = true;
  if (swap(slot, B::reconfigOrig, B::reconfigPatch)) {
    flush();
    if (protect(reinterpret_cast<void *>(page), static_cast<size_t>(pageSize), rx) == 0)
      return {true, "none"};
    error = "restore_rx";
    if (!swap(slot, B::reconfigPatch, B::reconfigOrig)) rolledBack = false;
    flush();
  }
  if (!rolledBack) error = "rollback_failed";
  if (protect(reinterpret_cast<void *>(page), static_cast<size_t>(pageSize), rx) != 0 && rolledBack)
    error = "restore_rx";
  return {false, error};
}

inline bool lhdcFreqShiftSaturateLayoutMatches(const Image &image) noexcept {
  using B = LhdcSchedulerBinding;
  const B data{image.baseAddress};
  if (!data.base || data.base > UINTPTR_MAX - B::freqShiftCave - 24) return false;
  const Address branchPc = data.base + B::freqShiftBranch;
  if (!image.isCode(branchPc) || !image.canRead(branchPc, 4)) return false;
  const uint32_t branchWord = data.read<uint32_t>(B::freqShiftBranch);
  if (branchWord != B::freqShiftNop && branchWord != B::freqShiftBranchOrig) return false;
  const struct { Address pc; uint32_t word; } checks[] = {
      {B::freqShiftVecAdd0, B::freqShiftVecAdd0Orig},
      {B::freqShiftVecAdd1, B::freqShiftVecAdd1Orig},
      {B::freqShiftVecAdd2, B::freqShiftVecAdd2Orig},
      {B::freqShiftSxtw, B::freqShiftSxtwOrig},
      {B::freqShiftSmull, B::freqShiftSmullOrig},
      {B::freqShiftAsr, B::freqShiftAsrOrig},
      {B::freqShiftAdd, B::freqShiftAddOrig},
      {B::freqShiftStr, B::freqShiftStrOrig},
      // Both branches into 0x3bb038 / 0x3bb044 must already be NOPped by LHDCV5_OVF.
      {B::freqShiftCaveGuardA, B::freqShiftNop},
      {B::freqShiftCaveGuardB, B::freqShiftNop},
      {B::freqShiftCave, B::freqShiftCaveOrig0},
      {B::freqShiftCave + 4, B::freqShiftCaveOrig1},
      {B::freqShiftCave + 8, B::freqShiftCaveOrig2},
      {B::freqShiftCave + 12, B::freqShiftCaveOrig3},
      {B::freqShiftCave + 16, B::freqShiftCaveOrig4},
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
  const Address firstPc = image.baseAddress + B::freqShiftVecAdd0;
  const Address cavePc = image.baseAddress + B::freqShiftCave;
  const Address lastEndPc = cavePc + 20;
  const Address page = firstPc - firstPc % static_cast<Address>(pageSize);
  const size_t span = (1u + (lastEndPc - 1u - page) / static_cast<size_t>(pageSize)) *
      static_cast<size_t>(pageSize);
  const auto rx = PROT_READ | PROT_EXEC;
  if (protect(reinterpret_cast<void *>(page), span, rx | PROT_WRITE) != 0)
    return {false, "protect_write"};

  const uint32_t origBr = B{image.baseAddress}.read<uint32_t>(B::freqShiftBranch);
  if (origBr != B::freqShiftNop && origBr != B::freqShiftBranchOrig) {
    (void)protect(reinterpret_cast<void *>(page), span, rx);
    return {false, "changed"};
  }
  struct Slot { Address off; uint32_t before; uint32_t after; };
  // Populate unreachable cave first (indices 0..4), then patch hot loop (indices 5..13).
  const Slot slots[] = {
      {B::freqShiftCave, B::freqShiftCaveOrig0, B::freqShiftCavePatch0},
      {B::freqShiftCave + 4, B::freqShiftCaveOrig1, B::freqShiftCavePatch1},
      {B::freqShiftCave + 8, B::freqShiftCaveOrig2, B::freqShiftCavePatch2},
      {B::freqShiftCave + 12, B::freqShiftCaveOrig3, B::freqShiftCavePatch3},
      {B::freqShiftCave + 16, B::freqShiftCaveOrig4, B::freqShiftCavePatch4},
      {B::freqShiftVecAdd0, B::freqShiftVecAdd0Orig, B::freqShiftVecAdd0Patch},
      {B::freqShiftVecAdd1, B::freqShiftVecAdd1Orig, B::freqShiftVecAdd1Patch},
      {B::freqShiftVecAdd2, B::freqShiftVecAdd2Orig, B::freqShiftVecAdd2Patch},
      {B::freqShiftSxtw, B::freqShiftSxtwOrig, B::freqShiftSxtwPatch},
      {B::freqShiftSmull, B::freqShiftSmullOrig, B::freqShiftSmullPatch},
      {B::freqShiftAsr, B::freqShiftAsrOrig, B::freqShiftAsrPatch},
      {B::freqShiftAdd, B::freqShiftAddOrig, B::freqShiftAddPatch},
      {B::freqShiftStr, B::freqShiftStrOrig, B::freqShiftStrPatch},
      {B::freqShiftBranch, origBr, B::freqShiftBranchPatch},
  };
  constexpr size_t caveCount = 5;
  constexpr size_t totalCount = sizeof(slots) / sizeof(slots[0]);

  const auto swap = [](uint32_t *p, uint32_t before, uint32_t after) {
    return __atomic_compare_exchange_n(p, &before, after, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
  };
  const auto flushAll = [&] {
    __builtin___clear_cache(reinterpret_cast<char *>(firstPc), reinterpret_cast<char *>(lastEndPc));
  };

  size_t applied = 0;
  const char *error = "changed";
  for (; applied < totalCount; ++applied) {
    if (applied == caveCount) {
      __builtin___clear_cache(reinterpret_cast<char *>(cavePc), reinterpret_cast<char *>(lastEndPc));
    }
    auto *ptr = reinterpret_cast<uint32_t *>(image.baseAddress + slots[applied].off);
    if (!swap(ptr, slots[applied].before, slots[applied].after)) break;
  }

  if (applied == totalCount) {
    flushAll();
    if (protect(reinterpret_cast<void *>(page), span, rx) == 0)
      return {true, "none"};
    error = "restore_rx";
  }

  bool rolledBack = true;
  while (applied > 0) {
    --applied;
    auto *ptr = reinterpret_cast<uint32_t *>(image.baseAddress + slots[applied].off);
    if (!swap(ptr, slots[applied].after, slots[applied].before)) rolledBack = false;
  }
  flushAll();
  if (!rolledBack) error = "rollback_failed";
  if (protect(reinterpret_cast<void *>(page), span, rx) != 0 && rolledBack)
    error = "restore_rx";
  return {false, error};
}

} // namespace codec
