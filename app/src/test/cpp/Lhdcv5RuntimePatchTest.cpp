#include "Lhdcv5RuntimePatch.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <unistd.h>
#include <vector>

using namespace codec;

namespace {
constexpr uint32_t nop = 0xd503201f;
constexpr uint32_t adds = 0x2b090108;
constexpr uint32_t subs = 0x6b080108;
constexpr uint32_t cmpSxtw = 0xeb2ac15f;
constexpr uint32_t cmp = 0x6b14027f;

uint32_t cond(int delta, unsigned condition) {
  return 0x54000000 | ((uint32_t(delta) & 0x7ffff) << 5) | condition;
}

uint32_t branch(int delta) { return 0x14000000 | (uint32_t(delta) & 0x3ffffff); }

struct Fixture {
  uint32_t code[2048]{};
  char data[4096]{};
  size_t used{};

  Address pc(int i) const { return reinterpret_cast<Address>(code + i); }
  Image image() const {
    Image im{};
    im.executable[0] = im.readable[0] = {pc(0), pc(2048)};
    im.constants[0] = im.readable[1] = {reinterpret_cast<Address>(data), reinterpret_cast<Address>(data + used)};
    return im;
  }
  Address store(const void *bytes, size_t size) {
    assert(used + size <= sizeof(data));
    auto *dest = data + used;
    std::memcpy(dest, bytes, size);
    used += size;
    return reinterpret_cast<Address>(dest);
  }
  void pair(int i, unsigned reg, Address address) {
    const auto pages = uint32_t((address >> 12) - (pc(i) >> 12));
    code[i] = 0x90000000 | ((pages & 3) << 29) | (((pages >> 2) & 0x7ffff) << 5) | reg;
    code[i + 1] = 0x91000000 | ((address & 4095) << 10) | (reg << 5) | reg;
  }
  Address text(int i, const char *s, unsigned reg = 8) {
    const auto address = store(s, std::strlen(s) + 1);
    pair(i, reg, address);
    return address;
  }
  void thunk(int i, int kind) {
    constexpr const char *names[]{"add", "subtract", "multiply", "negate"};
    const auto s = std::string("attempt to ") + names[kind] + " with overflow";
    code[i] = kind == 1 ? 0xd503245f : kind == 2 ? 0xa9bf7bfd : 0xd503233f;
    code[i + 1] = kind == 2 ? nop : 0xa9bf7bfd;
    text(i + 2, s.c_str(), 0);
    code[i + 4] = 0x52800001 | (s.size() << 5);
    code[i + 5] = 0x80000000 | branch(2000 - i - 5);
  }
  void thunks() {
    for (int i = 0; i < 4; ++i) thunk(i * 10, i);
  }
  void block(int i, int kind, std::string_view file, bool lhdc = true) {
    auto path = std::string(lhdc ? "audio/codecs/lhdcv5/src/" : "audio/codecs/other/").append(file);
    const uint64_t loc[]{store(path.data(), path.size()), path.size(), 0x100000078};
    pair(i, 0, store(loc, sizeof(loc)));
    code[i + 2] = 0x80000000 | branch(kind * 10 - i - 2);
  }
  void check(int i, int block, uint32_t flags = adds, unsigned condition = 6) {
    code[i - 1] = flags;
    code[i] = cond(block - i, condition);
  }
  Address setup(int i, unsigned fileReg) {
    code[i - 20] = 0x7100191f;
    code[i - 19] = cond(10, 0);
    code[i - 18] = 0x7100211f;
    code[i - 17] = cond(17, 1);
    code[i] = 0x52803088;
    const auto file = text(i + 1,
        "packages/modules/Bluetooth/system/audio_hal_interface/seh_aidl/a2dp/a2dp_encoding_aidl.cc", 9);
    text(i + 5, "Unknown codec_type={}", 3);
    code[i + 25] = branch(-65);
    code[i - 40] = 0x94000001;
    text(i - 35, "Failed to get SehCodecConfiguration", 3);
    code[i + 50] = 0x52805768;
    text(i + 51, "setup_codec", 12);
    text(i + 54, "Switching BluetoothAudio HAL to Software", 3);
    code[i + 58] = 0xa90783e0 | (12 << 10) | fileReg;
    return file;
  }
  void enqueue(int i) {
    text(i - 5, "btif_a2dp_source_enqueue_callback", 22);
    code[i - 1] = 0x79400c08;
    code[i] = 0x37400008 | (24 << 5);
    text(i + 26, "btif_a2dp_source_enqueue_callback_2nd", 9);
    code[i + 36] = 0x12177908;
  }
};

int allow(void *, size_t, int) { return 0; }

void checkOverflow() {
  Fixture f;
  f.thunks();
  f.block(90, 0, "accum.rs");
  f.block(100, 0, "enc/process.rs");
  f.block(110, 1, "kiss_fft.rs");
  f.block(120, 2, "lhdc_enc_freq_process.rs");
  f.block(130, 3, "arith.rs");
  f.block(140, 0, "math.rs");
  f.block(150, 0, "accum.rs");
  f.block(160, 0, "lhdc_level.rs");
  f.block(170, 0, "accum.rs");
  f.check(300, 100);
  f.check(310, 110, subs);
  f.check(320, 120, cmpSxtw, 1);
  f.check(330, 130, cmp, 0);
  f.check(340, 140);
  f.check(350, 150);
  f.check(360, 160, nop);
  f.code[354] = adds;
  f.check(370, 90);
  f.check(380, 170);
  f.check(390, 100, adds | 0x80000000);
  f.check(400, 100, adds, 2);
  f.check(410, 120, cmp, 1);
  f.check(420, 130, cmp | 0x80000000, 0);
  f.check(430, 100, 0x72001c1f);
  f.code[428] = adds;
  f.check(440, 100, nop);
  f.code[433] = adds;
  int i = 101;
  for (auto file : {"cirbuf.rs", "lhdc_api/process.rs", "lhdc_enc_workspace.rs",
                    "lhdc_enc_header.rs", "output.rs", "ring_buf.rs", "not_process.rs"}) {
    f.block(i + 2, 0, file);
    f.check(500 + i, i + 2);
    i += 10;
  }
  f.block(157, 0, "process.rs", false);
  f.check(700, 157);
  const auto im = f.image();
  auto checks = findLhdcv5OverflowChecks(im);
  assert(!checks.conflict && !checks.overflowed && checks.count == 7);
  for (int k = 0; k < 7; ++k) assert(checks.checks[k].pc == f.pc(300 + k * 10));
  f.code[330] = nop;
  assert(std::string_view(applyLhdcv5OverflowPatch(im, checks, allow)) == "changed");
  for (int k = 0; k < 7; ++k)
    assert(f.code[300 + k * 10] == (k == 3 ? nop : checks.checks[k].original));
  f.code[330] = checks.checks[3].original;
  assert(!applyLhdcv5OverflowPatch(im, checks, allow));
  for (int k = 0; k < 7; ++k) assert(f.code[300 + k * 10] == nop);
  f.thunk(50, 1);
  assert(findLhdcv5OverflowChecks(f.image()).conflict);

  Fixture many;
  many.thunks();
  many.block(1900, 0, "process.rs");
  for (int n = 0; n < 256; ++n) many.check(100 + n * 2, 1900);
  checks = findLhdcv5OverflowChecks(many.image());
  assert(checks.count == 256 && !checks.overflowed);
  many.check(612, 1900);
  checks = findLhdcv5OverflowChecks(many.image());
  assert(checks.count == 256 && checks.overflowed);
  assert(std::string_view(applyLhdcv5OverflowPatch(many.image(), checks, allow)) == "overflow");
  assert(many.code[100] != nop);
}

// 途中のページでの保護変更、命令の競合、RX 復帰のどこで失敗しても先頭ページまで戻す。
void checkRollback() {
  const auto size = size_t(sysconf(_SC_PAGESIZE));
  std::vector<uint32_t> memory(size * 3 / 4, adds);
  const auto start = reinterpret_cast<Address>(memory.data());
  Image im{};
  im.executable[0] = {start, start + size * 3};
  Lhdcv5OverflowChecks checks{.count = 3};
  for (size_t i = 0; i < 3; ++i) checks.checks[i] = {start + i * size, adds, nop};
  static unsigned calls, fail;
  static bool writable[3];
  static Address first, firstInstruction;
  first = start - start % size;
  firstInstruction = start;
  auto protect = +[](void *p, size_t bytes, int flags) {
    const auto page = (reinterpret_cast<Address>(p) - first) / bytes;
    assert(page < 3 && flags == (PROT_READ | PROT_EXEC | (writable[page] ? 0 : PROT_WRITE)));
    if (++calls <= 3) assert(*reinterpret_cast<uint32_t *>(firstInstruction) == adds);
    // 最終ページの RX 復帰に失敗した後、復元時の再オープンも一度だけ拒否する。
    if (calls == fail || (fail == 6 && calls == 8)) return -1;
    writable[page] = !writable[page];
    return 0;
  };
  for (fail = 1; fail <= 7; ++fail) {
    calls = 0;
    if (fail == 7) memory[size / 2] = subs;
    const auto error = applyLhdcv5OverflowPatch(im, checks, protect);
    assert(error && std::string_view(error) == (fail <= 3 ? "protect_write" : fail <= 6 ? "restore_rx" : "changed"));
    for (size_t i = 0; i < 3; ++i) {
      assert(!writable[i]);
      assert(memory[i * size / 4] == (fail == 7 && i == 2 ? subs : adds));
    }
  }
  memory[size / 2] = adds;
  calls = 0;
  assert(!applyLhdcv5OverflowPatch(im, checks, protect) && calls == 6);
  for (size_t i = 0; i < 3; ++i) assert(!writable[i] && memory[i * size / 4] == nop);
}

void checkHal() {
  Fixture f;
  const auto file = f.setup(400, 25);
  const auto im = f.image();
  const auto hal = findLhdcv5SehSetupCodecPatch(im);
  assert(hal.unknownPc == f.pc(400) && hal.fileReg == 25 && hal.failPc == f.pc(361) && hal.swPc == f.pc(450));
  const auto store = f.code[458];
  for (const auto op : {nop, store - 7, store + 4, store ^ 0x400, store ^ 0x20}) {
    f.code[458] = op;
    assert(!findLhdcv5SehSetupCodecPatch(im).unknownPc);
  }
  f.code[458] = store;
  f.code[459] = store + 1;
  assert(!findLhdcv5SehSetupCodecPatch(im).unknownPc);
  f.code[459] = nop;
  for (const auto op : {branch(101), cond(102, 1), 0xb4000000u | (103 << 5), 0x37000000u | (104 << 5)}) {
    f.code[300] = op;
    assert(!findLhdcv5SehSetupCodecPatch(im).unknownPc);
  }
  f.code[300] = branch(100);
  for (auto i : {360, 365, 380, 381, 382, 383, 400, 401, 405, 425, 450, 451, 454}) {
    const auto original = f.code[i];
    f.code[i] = nop;
    assert(!findLhdcv5SehSetupCodecPatch(im).unknownPc);
    f.code[i] = original;
  }
  f.setup(1100, 24);
  assert(findLhdcv5SehSetupCodecPatch(f.image()).conflict);
  f.code[404] = adds;
  assert(std::string_view(applyLhdcv5SehSetupCodecPatch(im, hal, allow)) == "changed");
  for (int i = 0; i < 4; ++i) assert(f.code[400 + i] == hal.instructions[i].original);
  assert(f.code[404] == adds);
  f.code[404] = hal.instructions[4].original;
  assert(!applyLhdcv5SehSetupCodecPatch(im, hal, allow));
  assert(f.code[400] == 0x71001d1f && f.code[401] == cond(-40, 1) && f.code[404] == branch(46));
  const auto page = f.code[402], add = f.code[403];
  f.pair(402, 25, file);
  assert(page == f.code[402] && add == f.code[403]);
}

void checkEnqueue() {
  Fixture f;
  f.enqueue(100);
  const auto im = f.image();
  const auto enq = findLhdcv5EnqueueDualAudioPatch(im);
  assert(!enq.conflict && enq.instruction.pc == f.pc(100));
  for (auto i : {95, 99, 100, 126, 136}) {
    const auto op = f.code[i];
    f.code[i] ^= 1;
    assert(!findLhdcv5EnqueueDualAudioPatch(im).instruction.pc);
    f.code[i] = op;
  }
  f.enqueue(300);
  const auto conflict = findLhdcv5EnqueueDualAudioPatch(f.image());
  assert(conflict.conflict && !conflict.instruction.pc);
  assert(std::string_view(applyLhdcv5EnqueueDualAudioPatch(im, conflict, allow)) == "conflict");
  assert(!applyLhdcv5EnqueueDualAudioPatch(im, enq, allow));
  assert(f.code[100] == nop && f.code[300] != nop);
  assert(std::string_view(applyLhdcv5EnqueueDualAudioPatch(im, enq, allow)) == "changed");
}

// 指定された S26 Ultra の ELF をホストのメモリ上にだけ展開する。端末の命令は実行しない。
void checkSnapdragonImage(const char *path) {
  std::ifstream input(path, std::ios::binary | std::ios::ate);
  assert(input && input.tellg() > 0);
  const size_t size = input.tellg();
  std::vector<uint8_t> copy(size + 4095);
  const auto base = (reinterpret_cast<Address>(copy.data()) + 4095) & ~Address{4095};
  input.seekg(0);
  assert(input.read(reinterpret_cast<char *>(base), size));
  auto read = [&](size_t offset, size_t length = 8) {
    uint64_t value = 0;
    assert(length <= 8 && offset < size && length <= size - offset);
    std::memcpy(&value, reinterpret_cast<const void *>(base + offset), length);
    return value;
  };
  assert(read(0, 6) == 0x0102464c457f && read(18, 2) == 183);
  Image im{.found = true, .baseAddress = base};
  size_t ranges = 0, codes = 0, constants = 0, writes = 0, relr = 0, bytes = 0;
  const auto ph = read(32), stride = read(54, 2), count = read(56, 2);
  for (size_t i = 0; i < count; ++i) {
    const auto p = ph + stride * i, type = read(p, 4), off = read(p + 8), length = read(p + 32);
    if (type != 1 && type != 2) continue;
    assert(off == read(p + 16) && off < size && length <= size - off);
    if (type == 1) {
      const Range range{base + off, base + off + length};
      assert(ranges < im.readable.size());
      im.readable[ranges++] = range;
      const auto flags = read(p + 4, 4);
      if (flags & 1) im.executable[codes++] = range;
      else if (flags & 2) im.writable[writes++] = range;
      else im.constants[constants++] = range;
    } else {
      for (auto d = off; d + 16 <= off + length; d += 16) {
        if (read(d) == 0x6fffe000) relr = read(d + 8);
        if (read(d) == 0x6fffe001) bytes = read(d + 8);
      }
    }
  }
  // Rust の Location に含まれるポインタを Android の RELR 表に従って再配置する。
  assert(relr && bytes && relr < size && bytes <= size - relr && !(bytes % 8));
  auto relocate = [&](size_t offset) {
    const auto ptr = base + read(offset);
    std::memcpy(reinterpret_cast<void *>(base + offset), &ptr, sizeof(ptr));
  };
  size_t cursor = 0;
  for (auto pos = relr; pos < relr + bytes; pos += 8) {
    const auto entry = read(pos);
    if (!(entry & 1)) {
      relocate(entry);
      cursor = entry + 8;
    } else {
      for (unsigned i = 0; i < 63; ++i)
        if (entry & (uint64_t{2} << i)) relocate(cursor + 8 * i);
      cursor += 63 * 8;
    }
  }
  const auto core = resolve(im);
  std::fprintf(stderr, "gate=%d avdt_bld=0x%zx avdt_prs=0x%zx\n", core.hasLhdcv5Gate,
               size_t(im.rva(core.avdtMsgBldCfg)), size_t(im.rva(core.avdtMsgPrsCfg)));
  assert(core.hasLhdcv5Gate && (core.avdtMsgBldCfg || core.avdtMsgPrsCfg));
  const auto checks = findLhdcv5OverflowChecks(im);
  const auto hal = findLhdcv5SehSetupCodecPatch(im);
  const auto enq = findLhdcv5EnqueueDualAudioPatch(im);
  std::fprintf(stderr, "LHDCV5_OVF=%zu LHDCV5_HAL=0x%zx fileReg=%u LHDCV5_ENQ=0x%zx\n",
               checks.count, size_t(im.rva(hal.unknownPc)), hal.fileReg, size_t(im.rva(enq.instruction.pc)));
  assert(!checks.overflowed && !checks.conflict && checks.count == 179);
  assert(!hal.conflict && im.rva(hal.unknownPc) == 0x856898 && hal.fileReg == 24);
  assert(im.rva(hal.swPc) == 0x856b28 && im.rva(hal.failPc) == 0x8564d4);
  assert(!enq.conflict && im.rva(enq.instruction.pc) == 0x6931d0);
}
}

int main(int argc, char **argv) {
  if (argc == 2) {
    checkSnapdragonImage(argv[1]);
    return 0;
  }
  checkOverflow();
  checkRollback();
  checkHal();
  checkEnqueue();
}
