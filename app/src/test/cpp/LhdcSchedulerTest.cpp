#include "LhdcAutoBinding.h"
#include "LhdcScheduler.h"
#include "LhdcSchedulerBinding.h"
#include "Lhdcv5RuntimePatch.h"
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <elf.h>
#include <fstream>
#include <limits>
#include <vector>

using namespace codec;

namespace {

int noopProtect(void *, size_t, int) { return 0; }
int failProtect(void *, size_t, int) { return -1; }
int g_protectCalls = 0;
int failOnSecondProtect(void *, size_t, int) { return ++g_protectCalls == 2 ? -1 : 0; }

void checkPolicy() {
  // Pacing interval normalization: 20 ms -> 10 ms, 10 ms stays 10 ms, unknown untouched.
  assert(lhdcPacingIntervalMs(20u) == 10u);
  assert(lhdcPacingIntervalMs(10u) == 10u);
  assert(lhdcPacingIntervalMs(15u) == 15u);
  assert(lhdcPacingIntervalMs(0u) == 0u);

  // Queue sizing targets ~250-280 ms regardless of bitrate / frames_per_packet.
  assert(lhdcTargetQueueLimit(0u) == 50u);
  assert(lhdcTargetQueueLimit(1u) == 50u); // 1000/900 kbps: 50 * 5 ms = 250 ms
  assert(lhdcTargetQueueLimit(2u) == 28u); // 500/400 kbps: 28 * 10 ms = 280 ms
  assert(lhdcTargetQueueLimit(3u) == 18u); // 15 ms/pkt: 18 * 15 ms = 270 ms
  assert(lhdcTargetQueueLimit(4u) == 18u); // 20 ms/pkt: 18 * 20 ms = 360 ms

  // Trim count drops only enough oldest packets so pushing the new packet stays <= limit.
  assert(lhdcTrimCount(0u, 50u) == 0u);
  assert(lhdcTrimCount(49u, 50u) == 0u);
  assert(lhdcTrimCount(50u, 50u) == 1u);
  assert(lhdcTrimCount(55u, 50u) == 6u);
  assert(lhdcTrimCount(10u, 0u) == 0u);

  // Stock restore for non-LHDC codecs preserves SSC 10 ms (40) vs default (18).
  assert(lhdcRestoreQueueLimit(false) == 18u);
  assert(lhdcRestoreQueueLimit(true) == 40u);
}

void checkSelectiveTrimSimulation() {
  // Simulate 1000 kbps (5 ms/pkt, limit=50): a 165 ms radio stall produces 33 packets
  // with zero drops (compared to Samsung's 18-packet cap which purged 19 packets at 95 ms).
  std::deque<int *> queue;
  std::vector<int> freed;
  LhdcEnqueueStats stats{};

  auto queueLen = [](void *q) -> size_t { return static_cast<std::deque<int *> *>(q)->size(); };
  auto dequeue = [](void *q) -> void * {
    auto *dq = static_cast<std::deque<int *> *>(q);
    if (dq->empty()) return nullptr;
    void *front = dq->front();
    dq->pop_front();
    return front;
  };
  auto freePacket = [&](void *p) {
    auto *val = static_cast<int *>(p);
    freed.push_back(*val);
    delete val;
  };

  const uint8_t limit = lhdcTargetQueueLimit(1u);
  assert(limit == 50u);
  for (int seq = 0; seq < 33; ++seq) {
    const size_t dropped = lhdcTrimQueueForLimit(&queue, limit, queueLen, dequeue, freePacket, stats);
    assert(dropped == 0u);
    queue.push_back(new int(seq));
  }
  assert(queue.size() == 33u && stats.totalDropped == 0u && stats.dropouts == 0u);

  // Continue stalling past 250 ms (total 54 packets = 270 ms): only 4 oldest packets
  // (seq 0..3) are trimmed one at a time, leaving 50 fresh packets (seq 4..53) intact!
  for (int seq = 33; seq < 54; ++seq) {
    const size_t dropped = lhdcTrimQueueForLimit(&queue, limit, queueLen, dequeue, freePacket, stats);
    if (seq < 50) assert(dropped == 0u);
    else assert(dropped == 1u);
    assert(queue.size() <= static_cast<size_t>(limit - 1u));
    queue.push_back(new int(seq));
    assert(queue.size() <= static_cast<size_t>(limit));
  }
  assert(queue.size() == 50u);
  assert(stats.totalDropped == 4u && stats.maxDropped == 1u && stats.dropouts == 4u);
  assert(freed.size() == 4u && freed[0] == 0 && freed[1] == 1 && freed[2] == 2 && freed[3] == 3);
  assert(*queue.front() == 4 && *queue.back() == 53);

  while (!queue.empty()) {
    delete queue.front();
    queue.pop_front();
  }
}

void checkL2capPatchAndRollback() {
  using B = LhdcSchedulerBinding;
  std::vector<uint8_t> buf(B::l2capCheckB + 0x100, 0);
  const auto base = reinterpret_cast<Address>(buf.data());
  auto put = [&](Address off, uint32_t w) {
    std::memcpy(buf.data() + off, &w, sizeof(w));
  };
  put(0x6431e8, 0x39532768u);
  put(B::l2capCheckA, B::l2capOrigA);
  put(0x6431f8, 0x54000329u);
  put(0x643250, 0x39532768u);
  put(B::l2capCheckB, B::l2capOrigB);
  put(0x643258, 0x54000c42u);

  Image img{};
  img.found = true;
  img.baseAddress = base;
  img.executable[0] = {base + 0x643000, base + B::l2capCheckB + 0x100};
  img.readable[0] = {base, base + buf.size()};

  assert(lhdcL2capPipelineLayoutMatches(img));

  // Protect-write failure leaves instructions untouched.
  auto res = applyLhdcL2capPipelinePatch(img, failProtect);
  assert(!res.ok && std::strcmp(res.error, "protect_write") == 0);
  assert(B{base}.read<uint32_t>(B::l2capCheckA) == B::l2capOrigA);
  assert(B{base}.read<uint32_t>(B::l2capCheckB) == B::l2capOrigB);

  // Restore-RX failure rolls both instructions back cleanly.
  g_protectCalls = 0;
  res = applyLhdcL2capPipelinePatch(img, failOnSecondProtect);
  assert(!res.ok && std::strcmp(res.error, "restore_rx") == 0);
  assert(B{base}.read<uint32_t>(B::l2capCheckA) == B::l2capOrigA);
  assert(B{base}.read<uint32_t>(B::l2capCheckB) == B::l2capOrigB);

  // Success patches both comparisons from 4/5 to 7/8.
  res = applyLhdcL2capPipelinePatch(img, noopProtect);
  assert(res.ok && std::strcmp(res.error, "none") == 0);
  assert(B{base}.read<uint32_t>(B::l2capCheckA) == B::l2capPatchA);
  assert(B{base}.read<uint32_t>(B::l2capCheckB) == B::l2capPatchB);
  // Layout matcher now rejects already-patched image (idempotency guard).
  assert(!lhdcL2capPipelineLayoutMatches(img));
}

void checkReconfigPatchAndRollback() {
  using B = LhdcSchedulerBinding;
  std::vector<uint8_t> buf(B::a2dpCodecEquals + 0x100, 0);
  const auto base = reinterpret_cast<Address>(buf.data());
  auto put = [&](Address off, uint32_t w) {
    std::memcpy(buf.data() + off, &w, sizeof(w));
  };
  put(0x648d5c, 0x940c2d10u);
  put(0x648d60, 0x36000ae0u);
  put(0x648d64, 0x37000d16u);
  put(0x648d68, 0x91100260u);
  put(0x648d6c, 0xd10163a1u);
  put(B::reconfigCheck, B::reconfigOrig);
  put(0x648d74, 0x36000c80u);
  put(B::a2dpCodecEquals, 0xd503233fu);
  put(B::a2dpCodecEquals + 4, 0xf800865eu);
  put(B::a2dpCodecEquals + 8, 0xd10143ffu);

  Image img{};
  img.found = true;
  img.baseAddress = base;
  img.executable[0] = {base + 0x648000, base + B::a2dpCodecEquals + 0x100};
  img.readable[0] = {base, base + buf.size()};

  assert(lhdcReconfigLayoutMatches(img));

  auto res = applyLhdcReconfigPatch(img, failProtect);
  assert(!res.ok && std::strcmp(res.error, "protect_write") == 0);
  assert(B{base}.read<uint32_t>(B::reconfigCheck) == B::reconfigOrig);

  g_protectCalls = 0;
  res = applyLhdcReconfigPatch(img, failOnSecondProtect);
  assert(!res.ok && std::strcmp(res.error, "restore_rx") == 0);
  assert(B{base}.read<uint32_t>(B::reconfigCheck) == B::reconfigOrig);

  res = applyLhdcReconfigPatch(img, noopProtect);
  assert(res.ok && std::strcmp(res.error, "none") == 0);
  assert(B{base}.read<uint32_t>(B::reconfigCheck) == B::reconfigPatch);
  assert(!lhdcReconfigLayoutMatches(img));
}

void checkFreqShiftSaturatePatchAndRollback() {
  using B = LhdcSchedulerBinding;
  std::vector<uint8_t> buf(B::freqShiftCave + 0x100, 0);
  const auto base = reinterpret_cast<Address>(buf.data());
  auto put = [&](Address off, uint32_t w) {
    std::memcpy(buf.data() + off, &w, sizeof(w));
  };
  put(B::freqShiftVecAdd0, B::freqShiftVecAdd0Orig);
  put(B::freqShiftVecAdd1, B::freqShiftVecAdd1Orig);
  put(B::freqShiftVecAdd2, B::freqShiftVecAdd2Orig);
  put(B::freqShiftSxtw, B::freqShiftSxtwOrig);
  put(B::freqShiftSmull, B::freqShiftSmullOrig);
  put(B::freqShiftAsr, B::freqShiftAsrOrig);
  put(B::freqShiftAdd, B::freqShiftAddOrig);
  put(B::freqShiftStr, B::freqShiftStrOrig);
  put(B::freqShiftBranch, B::freqShiftNop); // post-LHDCV5_OVF state
  put(B::freqShiftCaveGuardA, B::freqShiftNop);
  put(B::freqShiftCaveGuardB, B::freqShiftNop);
  put(B::freqShiftCave, B::freqShiftCaveOrig0);
  put(B::freqShiftCave + 4, B::freqShiftCaveOrig1);
  put(B::freqShiftCave + 8, B::freqShiftCaveOrig2);
  put(B::freqShiftCave + 12, B::freqShiftCaveOrig3);
  put(B::freqShiftCave + 16, B::freqShiftCaveOrig4);

  Image img{};
  img.found = true;
  img.baseAddress = base;
  img.executable[0] = {base + 0x3ba000, base + B::freqShiftCave + 0x100};
  img.readable[0] = {base, base + buf.size()};

  assert(lhdcFreqShiftSaturateLayoutMatches(img));

  // Must refuse to touch cave if LHDCV5_OVF has not NOPped both guards into 0x3bb038/0x3bb044.
  put(B::freqShiftCaveGuardA, 0x54001506u);
  assert(!lhdcFreqShiftSaturateLayoutMatches(img));
  put(B::freqShiftCaveGuardA, B::freqShiftNop);
  assert(lhdcFreqShiftSaturateLayoutMatches(img));

  auto res = applyLhdcFreqShiftSaturatePatch(img, failProtect);
  assert(!res.ok && std::strcmp(res.error, "protect_write") == 0);
  assert(B{base}.read<uint32_t>(B::freqShiftVecAdd0) == B::freqShiftVecAdd0Orig);
  assert(B{base}.read<uint32_t>(B::freqShiftCave) == B::freqShiftCaveOrig0);

  g_protectCalls = 0;
  res = applyLhdcFreqShiftSaturatePatch(img, failOnSecondProtect);
  assert(!res.ok && std::strcmp(res.error, "restore_rx") == 0);
  assert(B{base}.read<uint32_t>(B::freqShiftVecAdd0) == B::freqShiftVecAdd0Orig);
  assert(B{base}.read<uint32_t>(B::freqShiftSxtw) == B::freqShiftSxtwOrig);
  assert(B{base}.read<uint32_t>(B::freqShiftSmull) == B::freqShiftSmullOrig);
  assert(B{base}.read<uint32_t>(B::freqShiftAsr) == B::freqShiftAsrOrig);
  assert(B{base}.read<uint32_t>(B::freqShiftAdd) == B::freqShiftAddOrig);
  assert(B{base}.read<uint32_t>(B::freqShiftStr) == B::freqShiftStrOrig);
  assert(B{base}.read<uint32_t>(B::freqShiftBranch) == B::freqShiftNop);
  assert(B{base}.read<uint32_t>(B::freqShiftCave) == B::freqShiftCaveOrig0);
  assert(B{base}.read<uint32_t>(B::freqShiftCave + 16) == B::freqShiftCaveOrig4);

  res = applyLhdcFreqShiftSaturatePatch(img, noopProtect);
  assert(res.ok && std::strcmp(res.error, "none") == 0);
  assert(B{base}.read<uint32_t>(B::freqShiftVecAdd0) == B::freqShiftVecAdd0Patch);
  assert(B{base}.read<uint32_t>(B::freqShiftVecAdd1) == B::freqShiftVecAdd1Patch);
  assert(B{base}.read<uint32_t>(B::freqShiftVecAdd2) == B::freqShiftVecAdd2Patch);
  assert(B{base}.read<uint32_t>(B::freqShiftSxtw) == B::freqShiftSxtwPatch);
  assert(B{base}.read<uint32_t>(B::freqShiftSmull) == B::freqShiftSmullPatch);
  assert(B{base}.read<uint32_t>(B::freqShiftAsr) == B::freqShiftAsrPatch);
  assert(B{base}.read<uint32_t>(B::freqShiftAdd) == B::freqShiftAddPatch);
  assert(B{base}.read<uint32_t>(B::freqShiftStr) == B::freqShiftStrPatch);
  assert(B{base}.read<uint32_t>(B::freqShiftBranch) == B::freqShiftBranchPatch);
  assert(B{base}.read<uint32_t>(B::freqShiftCave) == B::freqShiftCavePatch0);
  assert(B{base}.read<uint32_t>(B::freqShiftCave + 4) == B::freqShiftCavePatch1);
  assert(B{base}.read<uint32_t>(B::freqShiftCave + 8) == B::freqShiftCavePatch2);
  assert(B{base}.read<uint32_t>(B::freqShiftCave + 12) == B::freqShiftCavePatch3);
  assert(B{base}.read<uint32_t>(B::freqShiftCave + 16) == B::freqShiftCavePatch4);
  assert(!lhdcFreqShiftSaturateLayoutMatches(img));

  // Behavioral model: verify loud 48 kHz high-band energy (w17 = 244M, weight = 2,003,249,672,
  // shift = 27 -> 3,642,362,712) wrapped negative before patching and saturates cleanly after.
  const uint32_t rawBandSum = 244140625u;
  const uint32_t highBandWeight = 2003249672u;
  const uint32_t shift48k = 27u;
  const int64_t stockWide = (static_cast<int64_t>(static_cast<int32_t>(rawBandSum)) *
                             static_cast<int64_t>(highBandWeight)) >> shift48k;
  const int32_t stockTruncated = static_cast<int32_t>(stockWide);
  assert(stockWide > INT32_MAX && stockTruncated < 0); // proves stock bug wraps negative

  const uint64_t patchedWide = (static_cast<uint64_t>(rawBandSum) *
                                static_cast<uint64_t>(highBandWeight)) >> shift48k;
  const uint32_t patchedBand = patchedWide > 0x7fffffffULL ? 0x7fffffffu : static_cast<uint32_t>(patchedWide);
  assert(patchedBand == 0x7fffffffu);
  // Also verify w17 >= 0x80000000 (unsigned band sum > INT32_MAX) no longer turns negative.
  const uint32_t hugeBandSum = 0x90000000u;
  const int64_t stockSignedHuge = (static_cast<int64_t>(static_cast<int32_t>(hugeBandSum)) *
                                   static_cast<int64_t>(highBandWeight)) >> 28u;
  assert(stockSignedHuge < 0);
  const uint64_t patchedHuge = (static_cast<uint64_t>(hugeBandSum) *
                                static_cast<uint64_t>(highBandWeight)) >> 28u;
  const uint32_t patchedHugeClamped = patchedHuge > 0x7fffffffULL ? 0x7fffffffu : static_cast<uint32_t>(patchedHuge);
  assert(patchedHugeClamped == 0x7fffffffu);
}

void checkRealFirmwareElf() {
  const char *path = std::getenv("E2S_BT_JNI_SO");
  if (!path || !*path) {
    std::puts("real ELF skipped (set E2S_BT_JNI_SO to verify against firmware)");
    return;
  }
  std::ifstream in(path, std::ios::binary | std::ios::ate);
  assert(in.is_open());
  const auto fileSize = static_cast<size_t>(in.tellg());
  in.seekg(0);
  std::vector<uint8_t> raw(fileSize);
  assert(in.read(reinterpret_cast<char *>(raw.data()), static_cast<std::streamsize>(fileSize)));

  Elf64_Ehdr ehdr{};
  assert(raw.size() >= sizeof(ehdr));
  std::memcpy(&ehdr, raw.data(), sizeof(ehdr));
  assert(ehdr.e_ident[0] == 0x7f && ehdr.e_ident[1] == 'E' &&
         ehdr.e_ident[2] == 'L' && ehdr.e_ident[3] == 'F');

  size_t maxVaddr = 0;
  uint64_t relrOff = 0, relrBytes = 0;
  for (uint16_t i = 0; i < ehdr.e_phnum; ++i) {
    Elf64_Phdr ph{};
    std::memcpy(&ph, raw.data() + ehdr.e_phoff + i * ehdr.e_phentsize, sizeof(ph));
    if (ph.p_type == PT_LOAD)
      maxVaddr = std::max<size_t>(maxVaddr, ph.p_vaddr + ph.p_memsz);
    if (ph.p_type == PT_DYNAMIC) {
      for (size_t d = ph.p_offset; d + 16 <= ph.p_offset + ph.p_filesz; d += 16) {
        uint64_t tag{}, val{};
        std::memcpy(&tag, raw.data() + d, 8);
        std::memcpy(&val, raw.data() + d + 8, 8);
        if (tag == 0x6fffe000ULL) relrOff = val;
        if (tag == 0x6fffe001ULL) relrBytes = val;
      }
    }
  }
  assert(maxVaddr > 0);
  std::vector<uint8_t> flat(maxVaddr + 4096, 0);
  const auto base = (reinterpret_cast<Address>(flat.data()) + 4095) & ~Address{4095};
  auto *mem = reinterpret_cast<uint8_t *>(base);

  Image img{};
  img.found = true;
  img.baseAddress = base;
  size_t execIdx = 0, readIdx = 0, writeIdx = 0, constIdx = 0;
  for (uint16_t i = 0; i < ehdr.e_phnum; ++i) {
    Elf64_Phdr ph{};
    std::memcpy(&ph, raw.data() + ehdr.e_phoff + i * ehdr.e_phentsize, sizeof(ph));
    if (ph.p_type != PT_LOAD) continue;
    if (ph.p_filesz > 0)
      std::memcpy(mem + ph.p_vaddr, raw.data() + ph.p_offset, ph.p_filesz);
    const Range r{base + ph.p_vaddr, base + ph.p_vaddr + ph.p_memsz};
    if ((ph.p_flags & PF_X) && execIdx < img.executable.size()) img.executable[execIdx++] = r;
    if ((ph.p_flags & PF_R) && readIdx < img.readable.size()) img.readable[readIdx++] = r;
    if ((ph.p_flags & PF_W) && writeIdx < img.writable.size()) img.writable[writeIdx++] = r;
    if (!(ph.p_flags & (PF_X | PF_W)) && constIdx < img.constants.size()) img.constants[constIdx++] = r;
  }

  // Apply RELR relocations so findLhdcv5OverflowChecks resolves all 179 Rust panic locations.
  if (relrOff && relrBytes) {
    auto relocate = [&](size_t offset) {
      uint64_t val{};
      std::memcpy(&val, mem + offset, 8);
      val += base;
      std::memcpy(mem + offset, &val, 8);
    };
    size_t cursor = 0;
    for (size_t pos = relrOff; pos < relrOff + relrBytes; pos += 8) {
      uint64_t entry{};
      std::memcpy(&entry, mem + pos, 8);
      if (!(entry & 1)) {
        relocate(entry);
        cursor = entry + 8;
      } else {
        for (unsigned bit = 0; bit < 63; ++bit)
          if (entry & (uint64_t{2} << bit)) relocate(cursor + 8 * bit);
        cursor += 63 * 8;
      }
    }
  }

  // Run the full EZK1 runtime patch pipeline in exact production order:
  // 1) LHDCV5_OVF (179 sites), 2) LHDCV5_HAL, 3) LHDCV5_ENQ, 4) Auto + Scheduler + L2CAP + Reconfig + FreqSat.
  const auto ovf = findLhdcv5OverflowChecks(img);
  assert(!ovf.overflowed && !ovf.conflict && ovf.count == 179);
  assert(applyLhdcv5OverflowPatch(img, ovf, noopProtect) == nullptr);

  const auto hal = findLhdcv5SehSetupCodecPatch(img);
  assert(!hal.conflict && hal.unknownPc);
  assert(applyLhdcv5SehSetupCodecPatch(img, hal, noopProtect) == nullptr);

  const auto enq = findLhdcv5EnqueueDualAudioPatch(img);
  assert(!enq.conflict && enq.instruction.pc);
  assert(applyLhdcv5EnqueueDualAudioPatch(img, enq, noopProtect) == nullptr);

  assert(lhdcAutoLayoutMatches(img));
  assert(lhdcSchedulerLayoutMatches(img));
  assert(lhdcL2capPipelineLayoutMatches(img));
  assert(lhdcReconfigLayoutMatches(img));
  assert(lhdcFreqShiftSaturateLayoutMatches(img));

  const auto res = applyLhdcL2capPipelinePatch(img, noopProtect);
  assert(res.ok);
  const auto reconfigRes = applyLhdcReconfigPatch(img, noopProtect);
  assert(reconfigRes.ok);
  const auto satRes = applyLhdcFreqShiftSaturatePatch(img, noopProtect);
  assert(satRes.ok);

  using B = LhdcSchedulerBinding;
  assert(B{base}.read<uint32_t>(B::l2capCheckA) == B::l2capPatchA);
  assert(B{base}.read<uint32_t>(B::l2capCheckB) == B::l2capPatchB);
  assert(B{base}.read<uint32_t>(B::reconfigCheck) == B::reconfigPatch);
  assert(B{base}.read<uint32_t>(B::freqShiftVecAdd0) == B::freqShiftVecAdd0Patch);
  assert(B{base}.read<uint32_t>(B::freqShiftSxtw) == B::freqShiftSxtwPatch);
  assert(B{base}.read<uint32_t>(B::freqShiftSmull) == B::freqShiftSmullPatch);
  assert(B{base}.read<uint32_t>(B::freqShiftAsr) == B::freqShiftAsrPatch);
  assert(B{base}.read<uint32_t>(B::freqShiftAdd) == B::freqShiftAddPatch);
  assert(B{base}.read<uint32_t>(B::freqShiftStr) == B::freqShiftStrPatch);
  assert(B{base}.read<uint32_t>(B::freqShiftBranch) == B::freqShiftBranchPatch);
  assert(B{base}.read<uint32_t>(B::freqShiftCave) == B::freqShiftCavePatch0);
  assert(B{base}.read<uint32_t>(B::freqShiftCave + 16) == B::freqShiftCavePatch4);
  std::puts("real ELF ok: OVF(179) + HAL + ENQ + Auto + Scheduler + L2CAP + reconfig + full freq-shift saturation");
}

} // namespace

int main() {
  checkPolicy();
  checkSelectiveTrimSimulation();
  checkL2capPatchAndRollback();
  checkReconfigPatchAndRollback();
  checkFreqShiftSaturatePatchAndRollback();
  checkRealFirmwareElf();
  std::puts("LHDC scheduler tests passed");
}
