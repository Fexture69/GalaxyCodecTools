// Synthetic and real-ELF checks for the LHDCv5 Rust signed-overflow patch.
#include "Lhdcv5OverflowPatch.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>

using namespace codec;

namespace {
constexpr uint32_t nop = 0xd503201f;
constexpr uint32_t paciasp = 0xd503233f;
constexpr uint32_t ret = 0xd65f03c0;

constexpr char processPath[] =
    "packages/modules/Bluetooth/system/audio/codecs/lhdcv5/src/enc/process.rs";
constexpr char kissPath[] =
    "packages/modules/Bluetooth/system/audio/codecs/lhdcv5/src/kiss_fft.rs";
constexpr char cirbufPath[] =
    "packages/modules/Bluetooth/system/audio/codecs/lhdcv5/src/lhdc_api/cirbuf.rs";
constexpr char otherPath[] = "external/other/foo.rs";

constexpr char addMessage[] = "attempt to add with overflow";
constexpr char subMessage[] = "attempt to subtract with overflow";
constexpr char mulMessage[] = "attempt to multiply with overflow";
constexpr char negMessage[] = "attempt to negate with overflow";

// Rust's core::panic::Location<'static> on a 64-bit little-endian target.
struct RustLocation {
  const char *file{};
  size_t length{};
  uint32_t line{};
  uint32_t col{};
};
static_assert(sizeof(RustLocation) == 24);

struct Fixture {
  alignas(4096) char rodata[4096]{};
  size_t rodataUsed{};
  alignas(8) RustLocation locations[16]{};
  size_t locationCount{};
  alignas(4096) uint32_t code[2048]{};
  size_t used{};
  Address addPanic{}, subPanic{}, mulPanic{}, negPanic{};

  Address next() const { return reinterpret_cast<Address>(code + used); }

  void emit(uint32_t op) {
    assert(used < std::size(code));
    code[used++] = op;
  }

  Address addString(const char *text) {
    const auto length = std::strlen(text);
    assert(rodataUsed + length <= sizeof(rodata));
    const auto address = reinterpret_cast<Address>(rodata + rodataUsed);
    std::memcpy(rodata + rodataUsed, text, length);
    rodataUsed += length;
    return address;
  }

  Address addLocation(Address path, size_t length, uint32_t line, uint32_t col) {
    assert(locationCount < std::size(locations));
    locations[locationCount] = {reinterpret_cast<const char *>(path), length, line, col};
    return reinterpret_cast<Address>(&locations[locationCount++]);
  }

  void addressPair(Address address, unsigned reg) {
    const auto pages = static_cast<uint32_t>((address >> 12) - (next() >> 12));
    emit(0x90000000 | reg | ((pages & 3) << 29) | (((pages >> 2) & 0x7ffff) << 5));
    emit(0x91000000 | (reg << 5) | reg | static_cast<uint32_t>((address & 4095) << 10));
  }

  void call(Address target) {
    const auto pc = next();
    const auto delta = (static_cast<int64_t>(target) - static_cast<int64_t>(pc)) / 4;
    emit(0x94000000 | (static_cast<uint32_t>(delta) & 0x3ffffff));
  }

  uint32_t branchWord(Address pc, Address target, unsigned cond) const {
    const auto delta = (static_cast<int64_t>(target) - static_cast<int64_t>(pc)) / 4;
    return 0x54000000 | ((static_cast<uint32_t>(delta) & 0x7ffff) << 5) | cond;
  }

  Address emitPanicFunction(Address message, size_t length, Address panic) {
    const auto entry = next();
    emit(paciasp);
    addressPair(message, 0);
    emit(0xd2800002 | ((static_cast<uint32_t>(length) & 0xffff) << 5)); // movz x2, #len
    call(panic);
    emit(ret);
    // Keep the next thunk's prologue outside the four-instruction back-scan window.
    emit(nop);
    emit(nop);
    emit(nop);
    return entry;
  }

  Address emitPanicBlock(Address location, Address thunk) {
    const auto entry = next();
    addressPair(location, 0);
    call(thunk);
    emit(0xd4200020); // brk #1
    return entry;
  }

  Image image() const {
    Image result{};
    result.found = true;
    const auto rodataAddress = reinterpret_cast<Address>(rodata);
    result.constants[0] = {rodataAddress, rodataAddress + rodataUsed};
    result.readable[0] = {rodataAddress, rodataAddress + rodataUsed};
    const auto locationAddress = reinterpret_cast<Address>(locations);
    const auto locationBytes = locationCount * sizeof(RustLocation);
    result.constants[1] = {locationAddress, locationAddress + locationBytes};
    result.writable[0] = {locationAddress, locationAddress + locationBytes};
    result.readable[1] = {locationAddress, locationAddress + locationBytes};
    const auto codeAddress = reinterpret_cast<Address>(code);
    const auto codeBytes = used * sizeof(uint32_t);
    result.executable[0] = {codeAddress, codeAddress + codeBytes};
    result.readable[2] = {codeAddress, codeAddress + codeBytes};
    return result;
  }
};

bool hasSite(const Lhdcv5OverflowPlan &plan, Address pc, uint32_t original) {
  for (size_t i = 0; i < plan.count && i < plan.sites.size(); ++i)
    if (plan.sites[i].pc == pc && plan.sites[i].original == original) return true;
  return false;
}

void checkSyntheticScanner() {
  Fixture f;

  // Adjacent non-NUL-terminated Rust panic messages.
  const auto addMessageAddress = f.addString(addMessage);
  const auto subMessageAddress = f.addString(subMessage);
  const auto mulMessageAddress = f.addString(mulMessage);
  const auto negMessageAddress = f.addString(negMessage);

  const auto processAddress = f.addString(processPath);
  const auto kissAddress = f.addString(kissPath);
  const auto cirbufAddress = f.addString(cirbufPath);
  const auto otherAddress = f.addString(otherPath);

  const auto addLocation = f.addLocation(processAddress, sizeof(processPath) - 1, 383, 9);
  const auto subLocation = f.addLocation(processAddress, sizeof(processPath) - 1, 412, 13);
  const auto mulLocation = f.addLocation(kissAddress, sizeof(kissPath) - 1, 88, 9);
  const auto negLocation = f.addLocation(kissAddress, sizeof(kissPath) - 1, 121, 17);
  const auto cirbufLocation = f.addLocation(cirbufAddress, sizeof(cirbufPath) - 1, 55, 9);
  const auto otherLocation = f.addLocation(otherAddress, sizeof(otherPath) - 1, 10, 5);

  const auto panicTarget = f.next();
  f.emit(paciasp);
  f.emit(ret);
  f.emit(nop);
  f.emit(nop);
  f.emit(nop);

  f.addPanic = f.emitPanicFunction(addMessageAddress, sizeof(addMessage) - 1, panicTarget);
  f.subPanic = f.emitPanicFunction(subMessageAddress, sizeof(subMessage) - 1, panicTarget);
  f.mulPanic = f.emitPanicFunction(mulMessageAddress, sizeof(mulMessage) - 1, panicTarget);
  f.negPanic = f.emitPanicFunction(negMessageAddress, sizeof(negMessage) - 1, panicTarget);

  f.emit(paciasp);

  // Valid signed 32-bit overflow checks.
  f.emit(0x2b100108); // adds w8, w8, w16
  f.emit(0xb90001f0); // str w16, [x15]
  const auto addSite = f.next();
  const auto addBranchIndex = f.used;
  f.emit(0);

  f.emit(0x6b0a01ac); // subs w12, w13, w10
  const auto subSite = f.next();
  const auto subBranchIndex = f.used;
  f.emit(0);

  f.emit(0xeb29c13f); // cmp x9, w9, sxtw
  const auto mulSite = f.next();
  const auto mulBranchIndex = f.used;
  f.emit(0);

  f.emit(0x6b1402df); // cmp w22, w20
  const auto negSite = f.next();
  const auto negBranchIndex = f.used;
  f.emit(0);

  // Ignored: 64-bit overflow check.
  f.emit(0xab100108); // adds x8, x8, x16
  const auto wideSite = f.next();
  const auto wideBranchIndex = f.used;
  f.emit(0);

  // Ignored: unsigned carry check.
  f.emit(0x2b09016a); // adds w10, w11, w9
  const auto unsignedSite = f.next();
  const auto unsignedBranchIndex = f.used;
  f.emit(0);

  // Ignored: lhdcv5 crate but excluded cirbuf.rs.
  f.emit(0x2b100108); // adds w8, w8, w16
  const auto cirbufSite = f.next();
  const auto cirbufBranchIndex = f.used;
  f.emit(0);

  // Ignored: non-lhdcv5 crate.
  f.emit(0x2b100108); // adds w8, w8, w16
  const auto otherSite = f.next();
  const auto otherBranchIndex = f.used;
  f.emit(0);

  const auto addBlock = f.emitPanicBlock(addLocation, f.addPanic);
  const auto subBlock = f.emitPanicBlock(subLocation, f.subPanic);
  const auto mulBlock = f.emitPanicBlock(mulLocation, f.mulPanic);
  const auto negBlock = f.emitPanicBlock(negLocation, f.negPanic);
  const auto wideBlock = f.emitPanicBlock(addLocation, f.addPanic);
  const auto unsignedBlock = f.emitPanicBlock(addLocation, f.addPanic);
  const auto cirbufBlock = f.emitPanicBlock(cirbufLocation, f.addPanic);
  const auto otherBlock = f.emitPanicBlock(otherLocation, f.addPanic);
  f.emit(ret);

  // Function boundary sentinel.
  f.emit(paciasp);
  f.emit(ret);

  f.code[addBranchIndex] = f.branchWord(addSite, addBlock, 6);          // b.vs
  f.code[subBranchIndex] = f.branchWord(subSite, subBlock, 6);          // b.vs
  f.code[mulBranchIndex] = f.branchWord(mulSite, mulBlock, 1);          // b.ne
  f.code[negBranchIndex] = f.branchWord(negSite, negBlock, 0);          // b.eq
  f.code[wideBranchIndex] = f.branchWord(wideSite, wideBlock, 6);       // b.vs
  f.code[unsignedBranchIndex] = f.branchWord(unsignedSite, unsignedBlock, 2); // b.hs
  f.code[cirbufBranchIndex] = f.branchWord(cirbufSite, cirbufBlock, 6); // b.vs
  f.code[otherBranchIndex] = f.branchWord(otherSite, otherBlock, 6);    // b.vs

  const auto plan = findLhdcv5OverflowChecks(f.image());
  assert(plan.count == 4);
  assert(!plan.overflowed);
  for (auto site : {addSite, subSite, mulSite, negSite}) {
    const auto index = static_cast<size_t>(reinterpret_cast<const uint32_t *>(site) - f.code);
    assert((f.code[index] & 0xff000010u) == 0x54000000u);
    assert(hasSite(plan, site, f.code[index]));
  }
  assert(hasSite(plan, addSite, f.code[addBranchIndex]));
  assert(hasSite(plan, subSite, f.code[subBranchIndex]));
  assert(hasSite(plan, mulSite, f.code[mulBranchIndex]));
  assert(hasSite(plan, negSite, f.code[negBranchIndex]));
  assert(plan.addPanic == f.addPanic);
  assert(plan.subPanic == f.subPanic);
  assert(plan.mulPanic == f.mulPanic);
  assert(plan.negPanic == f.negPanic);
}

void checkNoRustLhdcv5() {
  Fixture f;
  const auto processAddress = f.addString(processPath);
  const auto location = f.addLocation(processAddress, sizeof(processPath) - 1, 383, 9);

  const auto helper = f.next();
  f.emit(paciasp);
  f.emit(ret);

  f.emit(paciasp);
  f.emit(0x2b100108); // adds w8, w8, w16
  const auto site = f.next();
  const auto branchIndex = f.used;
  f.emit(0);
  const auto block = f.next();
  f.addressPair(location, 0);
  f.call(helper);
  f.emit(0xd4200020);
  f.code[branchIndex] = f.branchWord(site, block, 6);
  f.emit(ret);
  f.emit(paciasp);
  f.emit(ret);

  const auto plan = findLhdcv5OverflowChecks(f.image());
  assert(plan.count == 0);
  assert(!plan.overflowed);
}

void checkApplyAndRollback() {
  alignas(4096) uint32_t code[64]{};
  constexpr uint32_t sentinel = 0xaa0003e0u; // non-NOP marker word
  constexpr std::array<size_t, 4> indices{4, 10, 16, 22};
  constexpr std::array<uint32_t, 4> originals{
      0x54000061u, 0x54000040u, 0x54000020u, 0x54000000u};
  const auto restore = [&] {
    std::fill(std::begin(code), std::end(code), sentinel);
    for (size_t i = 0; i < indices.size(); ++i) code[indices[i]] = originals[i];
  };
  restore();

  Image image{};
  image.found = true;
  const auto base = reinterpret_cast<Address>(code);
  image.executable[0] = {base, base + sizeof(code)};
  image.readable[0] = {base, base + sizeof(code)};

  Lhdcv5OverflowPlan plan{};
  plan.count = indices.size();
  for (size_t i = 0; i < indices.size(); ++i)
    plan.sites[i] = {base + indices[i] * sizeof(uint32_t), originals[i]};

  struct ProtectState {
    int calls{};
    int modes[32]{};
    int failMode{-1};
  };
  static ProtectState state;
  const auto protect = +[](void *, size_t length, int mode) -> int {
    assert(length >= 4);
    if (state.calls < static_cast<int>(std::size(state.modes)))
      state.modes[state.calls] = mode;
    ++state.calls;
    return mode == state.failMode ? -1 : 0;
  };
  constexpr int rwx = PROT_READ | PROT_WRITE | PROT_EXEC;
  constexpr int rx = PROT_READ | PROT_EXEC;

  // Success: every site becomes a NOP and surrounding words are untouched.
  state = ProtectState{};
  auto res = applyLhdcv5OverflowPatch(image, plan, protect);
  assert(res.ok && res.patched == 4);
  assert(std::strcmp(res.error, "none") == 0);
  for (size_t i = 0; i < indices.size(); ++i) assert(code[indices[i]] == nop);
  for (size_t i = 0; i < std::size(code); ++i) {
    bool site = false;
    for (auto index : indices) site = site || index == i;
    if (!site) assert(code[i] == sentinel);
  }
  assert(state.calls >= 2);
  assert(state.modes[0] == rwx);
  assert(state.modes[state.calls - 1] == rx);
  for (int i = 0; i < state.calls && i < static_cast<int>(std::size(state.modes)); ++i)
    assert(state.modes[i] == rwx || state.modes[i] == rx);

  // Failure to restore RX: all sites roll back to their original words.
  restore();
  state = ProtectState{};
  state.failMode = rx;
  res = applyLhdcv5OverflowPatch(image, plan, protect);
  assert(!res.ok);
  assert(std::strcmp(res.error, "restore_rx") == 0);
  for (size_t i = 0; i < indices.size(); ++i) assert(code[indices[i]] == originals[i]);

  // A modified instruction aborts with "changed" and rolls back earlier sites.
  restore();
  constexpr uint32_t changed = 0x14000000u; // b . (not a B.cond)
  code[indices[2]] = changed;
  state = ProtectState{};
  res = applyLhdcv5OverflowPatch(image, plan, protect);
  assert(!res.ok);
  assert(std::strcmp(res.error, "changed") == 0);
  for (size_t i = 0; i < indices.size(); ++i)
    assert(code[indices[i]] == (i == 2 ? changed : originals[i]));
}

void checkSyntheticSehSetupCodecPatch() {
  Fixture f;
  const auto fileAddr = f.addString(
      "packages/modules/Bluetooth/system/audio_hal_interface/seh_aidl/a2dp/a2dp_encoding_aidl.cc");
  const auto unkAddr = f.addString("Unknown codec_type={}");
  const auto failAddr = f.addString("Failed to get SehCodecConfiguration");
  const auto swAddr = f.addString("Switching BluetoothAudio HAL to Software");

  const auto branch = [](Address pc, Address target) {
    const auto delta = (static_cast<int64_t>(target) - static_cast<int64_t>(pc)) / 4;
    return 0x14000000u | (static_cast<uint32_t>(delta) & 0x3ffffffu);
  };

  f.emit(paciasp);
  const auto logTarget = f.next();
  f.emit(ret);

  // Switch tail: cmp w8, #6; b.eq ...; cmp w8, #8; b.ne unknownPc
  f.emit(0x7100191fu);
  const auto beqPc = f.next();
  const auto beqIdx = f.used;
  f.emit(0);
  f.emit(0x7100211fu);
  const auto bnePc = f.next();
  const auto bneIdx = f.used;
  f.emit(0);
  const auto okCase = f.next();
  f.emit(ret);

  // failPath: log call + "Failed to get SehCodecConfiguration"
  const auto logPc = f.next();
  f.call(logTarget);
  const auto failPc = f.next();
  f.addressPair(failAddr, 3);
  f.emit(ret);

  // unknownPc block: movz w8, #line; adrp/add x9, file; adrp/add x3, unk; b logPc
  const auto unknownPc = f.next();
  const auto unknownIdx = f.used;
  f.emit(0x52801208u); // movz w8, #0x90
  f.addressPair(fileAddr, 9);
  f.addressPair(unkAddr, 3);
  const auto toLogPc = f.next();
  f.emit(branch(toLogPc, logPc));

  // Pad > 0x60 bytes before software-HAL switch block.
  while (f.next() < unknownPc + 0x70) f.emit(nop);
  const auto swPc = f.next();
  f.emit(0x52802408u); // movz w8, #0x120
  f.addressPair(swAddr, 3);
  f.emit(ret);

  f.code[beqIdx] = f.branchWord(beqPc, okCase, 0);
  f.code[bneIdx] = f.branchWord(bnePc, unknownPc, 1);

  const auto img = f.image();
  const auto patch = findLhdcv5SehSetupCodecPatch(img);
  assert(patch.valid());
  assert(patch.pc == unknownPc);
  assert(patch.replacement[0] == 0x71001d1fu); // cmp w8, #7
  assert(patch.replacement[1] == f.branchWord(unknownPc + 4, failPc, 1)); // b.ne failPc
  assert((patch.replacement[2] & 0x9f00001fu) == 0x90000018u); // adrp x24
  assert((patch.replacement[3] & 0xffc003ffu) == 0x91000318u); // add x24, x24, #off
  assert(patch.replacement[4] == branch(unknownPc + 16, swPc)); // b swPc

  struct ProtectState {
    int failMode{-1};
  };
  static ProtectState state;
  const auto protect = +[](void *, size_t, int mode) -> int {
    return mode == state.failMode ? -1 : 0;
  };
  constexpr int rx = PROT_READ | PROT_EXEC;

  // Apply success.
  state = {};
  auto res = applyLhdcv5SehSetupCodecPatch(img, patch, protect);
  assert(res.ok && res.patched == 5 && std::strcmp(res.error, "none") == 0);
  for (size_t i = 0; i < 5; ++i) assert(f.code[unknownIdx + i] == patch.replacement[i]);

  // Restore originals, then test restore_rx rollback.
  for (size_t i = 0; i < 5; ++i) f.code[unknownIdx + i] = patch.original[i];
  state.failMode = rx;
  res = applyLhdcv5SehSetupCodecPatch(img, patch, protect);
  assert(!res.ok && std::strcmp(res.error, "restore_rx") == 0);
  for (size_t i = 0; i < 5; ++i) assert(f.code[unknownIdx + i] == patch.original[i]);

  // Test CAS mismatch ("changed") rollback on word 3.
  state = {};
  f.code[unknownIdx + 3] = nop;
  res = applyLhdcv5SehSetupCodecPatch(img, patch, protect);
  assert(!res.ok && std::strcmp(res.error, "changed") == 0);
  for (size_t i = 0; i < 5; ++i)
    assert(f.code[unknownIdx + i] == (i == 3 ? nop : patch.original[i]));
}

void checkSyntheticEnqueueDualAudioPatch() {
  Fixture f;
  const auto enqAddr = f.addString("btif_a2dp_source_enqueue_callback");
  const auto enq2Addr = f.addString("btif_a2dp_source_enqueue_callback_2nd");

  f.emit(paciasp);
  f.addressPair(enqAddr, 22);
  f.emit(0x79400c08u); // ldrh w8, [x0, #6]
  const auto tbnzPc = f.next();
  const auto tbnzIdx = f.used;
  f.emit(0);
  f.emit(ret);

  const auto targetPc = f.next();
  f.addressPair(enq2Addr, 3);
  f.emit(0x12177908u); // and w8, w8, #0xfffffeff
  for (int i = 0; i < 20; ++i) f.emit(nop);
  f.emit(ret);

  const auto delta = (static_cast<int64_t>(targetPc) - static_cast<int64_t>(tbnzPc)) / 4;
  const uint32_t tbnzWord = 0x37400008u | ((static_cast<uint32_t>(delta) & 0x3fffu) << 5);
  f.code[tbnzIdx] = tbnzWord;

  const auto img = f.image();
  const auto patch = findLhdcv5EnqueueDualAudioPatch(img);
  assert(patch.valid());
  assert(patch.pc == tbnzPc);
  assert(patch.original == tbnzWord);
  assert(patch.replacement == nop);

  struct ProtectState {
    int failMode{-1};
  };
  static ProtectState state;
  const auto protect = +[](void *, size_t, int mode) -> int {
    return mode == state.failMode ? -1 : 0;
  };
  constexpr int rx = PROT_READ | PROT_EXEC;

  // Apply success.
  state = {};
  auto res = applyLhdcv5EnqueueDualAudioPatch(img, patch, protect);
  assert(res.ok && res.patched == 1 && std::strcmp(res.error, "none") == 0);
  assert(f.code[tbnzIdx] == nop);

  // Rollback on restore_rx failure.
  f.code[tbnzIdx] = tbnzWord;
  state.failMode = rx;
  res = applyLhdcv5EnqueueDualAudioPatch(img, patch, protect);
  assert(!res.ok && std::strcmp(res.error, "restore_rx") == 0);
  assert(f.code[tbnzIdx] == tbnzWord);

  // Abort on CAS mismatch ("changed").
  state = {};
  f.code[tbnzIdx] = ret;
  res = applyLhdcv5EnqueueDualAudioPatch(img, patch, protect);
  assert(!res.ok && std::strcmp(res.error, "changed") == 0);
  assert(f.code[tbnzIdx] == ret);
}

struct Elf64Header {
  unsigned char ident[16]{};
  uint16_t type{};
  uint16_t machine{};
  uint32_t version{};
  uint64_t entry{};
  uint64_t phoff{};
  uint64_t shoff{};
  uint32_t flags{};
  uint16_t ehsize{};
  uint16_t phentsize{};
  uint16_t phnum{};
  uint16_t shentsize{};
  uint16_t shnum{};
  uint16_t shstrndx{};
};
struct Elf64ProgramHeader {
  uint32_t type{};
  uint32_t flags{};
  uint64_t offset{};
  uint64_t vaddr{};
  uint64_t paddr{};
  uint64_t filesz{};
  uint64_t memsz{};
  uint64_t align{};
};
static_assert(sizeof(Elf64Header) == 64);
static_assert(sizeof(Elf64ProgramHeader) == 56);

constexpr uint32_t ptLoad = 1;
constexpr uint32_t pfX = 1;
constexpr uint32_t pfW = 2;
constexpr uint32_t pfR = 4;
constexpr uint16_t emAarch64 = 183;

void checkRealFirmwareElf() {
  const char *path = std::getenv("E2S_BT_JNI_SO");
  if (!path || !*path) return;

  std::ifstream file(path, std::ios::binary | std::ios::ate);
  assert(file.good());
  const auto size = file.tellg();
  assert(size >= static_cast<std::streamsize>(sizeof(Elf64Header)));
  std::vector<uint8_t> bytes(static_cast<size_t>(size));
  file.seekg(0);
  file.read(reinterpret_cast<char *>(bytes.data()), size);
  assert(file.good());

  Elf64Header header{};
  std::memcpy(&header, bytes.data(), sizeof(header));
  assert(std::memcmp(header.ident, "\x7f" "ELF", 4) == 0);
  assert(header.ident[4] == 2 && header.ident[5] == 1);
  assert(header.machine == emAarch64);
  assert(header.phentsize >= sizeof(Elf64ProgramHeader));
  assert(header.phoff <= bytes.size());
  assert(header.phnum <= (bytes.size() - header.phoff) / header.phentsize);

  std::vector<Elf64ProgramHeader> headers(header.phnum);
  for (size_t i = 0; i < headers.size(); ++i) {
    const auto offset = static_cast<size_t>(header.phoff) + i * header.phentsize;
    std::memcpy(&headers[i], bytes.data() + offset, sizeof(Elf64ProgramHeader));
  }

  uint64_t minVaddr = UINT64_MAX, maxVaddr = 0;
  for (const auto &ph : headers) {
    if (ph.type != ptLoad) continue;
    assert(ph.filesz <= ph.memsz);
    minVaddr = std::min(minVaddr, ph.vaddr);
    maxVaddr = std::max(maxVaddr, ph.vaddr + ph.memsz);
  }
  assert(minVaddr < maxVaddr);
  const auto span = static_cast<size_t>(maxVaddr - minVaddr);
  std::vector<uint8_t> storage(span + 4096, 0);
  const auto rawBase = reinterpret_cast<Address>(storage.data());
  const auto alignedBase = (rawBase + 4095u) & ~Address{4095u};
  auto *buffer = reinterpret_cast<uint8_t *>(alignedBase);
  for (const auto &ph : headers) {
    if (ph.type != ptLoad) continue;
    assert(ph.offset <= bytes.size());
    assert(ph.filesz <= bytes.size() - ph.offset);
    assert(ph.vaddr >= minVaddr);
    assert(ph.vaddr - minVaddr <= span);
    assert(ph.filesz <= span - (ph.vaddr - minVaddr));
    if (ph.filesz)
      std::memcpy(buffer + (ph.vaddr - minVaddr), bytes.data() + ph.offset,
                  static_cast<size_t>(ph.filesz));
  }

  Image image{};
  image.found = true;
  image.baseAddress = alignedBase;
  size_t reads = 0, execs = 0, constants = 0, writes = 0;
  for (const auto &ph : headers) {
    if (ph.type != ptLoad || !(ph.flags & pfR)) continue;
    const auto start = image.baseAddress + static_cast<Address>(ph.vaddr - minVaddr);
    const Range memory{start, start + static_cast<Address>(ph.memsz)};
    assert(reads < image.readable.size());
    image.readable[reads++] = memory;
    if (ph.flags & pfW) {
      assert(writes < image.writable.size());
      image.writable[writes++] = memory;
    } else if (ph.flags & pfX) {
      assert(execs < image.executable.size());
      image.executable[execs++] = {start, start + static_cast<Address>(ph.filesz)};
    } else {
      assert(constants < image.constants.size());
      image.constants[constants++] = {start, start + static_cast<Address>(ph.filesz)};
    }
  }

  const auto plan = findLhdcv5OverflowChecks(image);
  assert(!plan.overflowed);
  assert(plan.count >= 175);
  assert(plan.addPanic != 0);
  assert(plan.subPanic != 0);
  assert(plan.mulPanic != 0);
  assert(plan.negPanic != 0);

  const auto freqShift = image.baseAddress + 0x3ba4c4;
  bool foundFreqShift = false;
  for (size_t i = 0; i < plan.count && i < plan.sites.size(); ++i) {
    const auto &site = plan.sites[i];
    assert((site.original & 0xff000010u) == 0x54000000u);
    if (site.pc == freqShift) foundFreqShift = true;
  }
  assert(foundFreqShift);

  const auto halPatch = findLhdcv5SehSetupCodecPatch(image);
  assert(halPatch.valid());
  assert(halPatch.pc == image.baseAddress + 0x8503f8);
  assert(halPatch.replacement[0] == 0x71001d1fu); // cmp w8, #7
  assert((halPatch.replacement[1] & 0xff00001fu) == 0x54000001u); // b.ne
  assert((halPatch.replacement[4] & 0xfc000000u) == 0x14000000u); // b

  const auto enqPatch = findLhdcv5EnqueueDualAudioPatch(image);
  assert(enqPatch.valid());
  assert(enqPatch.pc == image.baseAddress + 0x68f1d0);
  assert(enqPatch.original == 0x37400688u);
  assert(enqPatch.replacement == 0xd503201fu);
  std::printf("real ELF ok: count=%zu hal_rva=%#llx enq_rva=%#llx\n", plan.count,
              static_cast<unsigned long long>(halPatch.pc - image.baseAddress),
              static_cast<unsigned long long>(enqPatch.pc - image.baseAddress));
}
} // namespace

int main() {
  checkSyntheticScanner();
  checkNoRustLhdcv5();
  checkApplyAndRollback();
  checkSyntheticSehSetupCodecPatch();
  checkSyntheticEnqueueDualAudioPatch();
  checkRealFirmwareElf();
}
