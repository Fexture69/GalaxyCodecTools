#include "Lhdcv5OverflowPatch.h"
#include <algorithm>
#include <cstring>
#include <string_view>
#include <vector>
#include <sys/mman.h>
#include <unistd.h>

namespace codec {
namespace {
constexpr uint32_t nop = 0xd503201fu;
constexpr uint32_t paciasp = 0xd503233fu;

uint32_t word(Address p) {
  uint32_t value;
  std::memcpy(&value, reinterpret_cast<const void *>(p), sizeof(value));
  return value;
}

int64_t signedValue(uint32_t value, unsigned bits) {
  const auto sign = 1u << (bits - 1);
  return static_cast<int64_t>(value ^ sign) - sign;
}

int64_t adrOffset(uint32_t op) {
  return signedValue(((op >> 3) & 0x1ffffc) | ((op >> 29) & 3), 21);
}

bool isBti(uint32_t op) { return op == 0xd503245f || op == 0xd50324df; }

bool isStpFrame(uint32_t op) {
  return (op & 0xffc07fffu) == 0xa9807bfdu || (op & 0xffc07fffu) == 0xa9007bfdu;
}

bool isThunkPrologue(uint32_t op) {
  return op == paciasp || isBti(op) || isStpFrame(op);
}

bool isAdrpX0(uint32_t op) { return (op & 0x9f00001fu) == 0x90000000u; }

bool isAddX0X0(uint32_t op, uint32_t &offset) {
  if ((op & 0xff8003ffu) != 0x91000000u)
    return false;
  uint32_t value = (op >> 10) & 0xfffu;
  if (op & (1u << 22))
    value <<= 12;
  offset = value;
  return true;
}

bool isFlagSetter(uint32_t op) {
  const auto group = op & 0x1f000000u;
  const bool setsFlags = (op & (1u << 29)) != 0;
  if ((group == 0x0b000000u || group == 0x11000000u) && setsFlags)
    return true;
  // ANDS (shifted register) と BICS を含む論理演算のフラグ設定形。
  if (group == 0x0a000000u && (op & 0x60000000u) == 0x60000000u)
    return true;
  // ANDS (immediate) の 32/64 ビット形。
  if ((op & 0x7f800000u) == 0x72000000u)
    return true;
  return false;
}

bool is32BitAddsOrSubs(uint32_t op) {
  if (op & 0x80000000u)
    return false;
  if ((op & 0xff200000u) == 0x2b000000u || (op & 0xffe00000u) == 0x2b200000u ||
      (op & 0xff800000u) == 0x31000000u)
    return true;
  if ((op & 0xff200000u) == 0x6b000000u || (op & 0xffe00000u) == 0x6b200000u ||
      (op & 0xff800000u) == 0x71000000u)
    return true;
  return false;
}

bool hasAddSubFlags(Range segment, Address pc) {
  for (unsigned i = 1; i <= 6; ++i) {
    const Address back = static_cast<Address>(i) * 4;
    if (pc - segment.start < back)
      break;
    const auto p = pc - back;
    if (!segment.contains(p, 4))
      break;
    const auto op = word(p);
    if (!isFlagSetter(op))
      continue;
    return is32BitAddsOrSubs(op);
  }
  return false;
}

bool hasMulCmp(Range segment, Address pc) {
  for (unsigned i = 1; i <= 6; ++i) {
    const Address back = static_cast<Address>(i) * 4;
    if (pc - segment.start < back)
      break;
    const auto p = pc - back;
    if (!segment.contains(p, 4))
      break;
    const auto op = word(p);
    if ((op & 0xffe0fc1fu) == 0xeb20c01fu)
      return true;
    if (isFlagSetter(op))
      return false;
  }
  return false;
}

bool hasNegCmp(Range segment, Address pc) {
  for (unsigned i = 1; i <= 6; ++i) {
    const Address back = static_cast<Address>(i) * 4;
    if (pc - segment.start < back)
      break;
    const auto p = pc - back;
    if (!segment.contains(p, 4))
      break;
    const auto op = word(p);
    if ((op & 0xff20001fu) == 0x6b00001fu)
      return true;
    if (isFlagSetter(op))
      return false;
  }
  return false;
}

bool insideRanges(const std::array<Range, 16> &ranges, Address p, size_t size) {
  for (auto r : ranges) {
    if (!r.start)
      break;
    if (r.contains(p, size))
      return true;
  }
  return false;
}

bool canReadConstant(const Image &image, Address p, size_t size) {
  return image.canRead(p, size) || insideRanges(image.constants, p, size);
}

struct UniqueAddress {
  Address value{};
  bool conflict{};
  void record(Address p) {
    if (value && value != p)
      conflict = true;
    value = p;
  }
  Address unique() const { return conflict ? 0 : value; }
};

enum class PanicKind : uint8_t { Add, Sub, Mul, Neg };

struct PanicBlock {
  Address pc{};
  PanicKind kind{PanicKind::Add};
  bool accum{};
};

struct Location {
  uint64_t ptr{};
  uint64_t len{};
  uint32_t line{};
  uint32_t col{};
};

bool panicKind(Address target, const Lhdcv5OverflowPlan &plan, PanicKind &kind) {
  if (!target)
    return false;
  if (target == plan.addPanic) {
    kind = PanicKind::Add;
    return true;
  }
  if (target == plan.subPanic) {
    kind = PanicKind::Sub;
    return true;
  }
  if (target == plan.mulPanic) {
    kind = PanicKind::Mul;
    return true;
  }
  if (target == plan.negPanic) {
    kind = PanicKind::Neg;
    return true;
  }
  return false;
}
}

Lhdcv5OverflowPlan findLhdcv5OverflowChecks(const Image &image) noexcept {
  constexpr std::array<std::string_view, 4> messages{
      "attempt to add with overflow", "attempt to subtract with overflow",
      "attempt to multiply with overflow", "attempt to negate with overflow"};
  std::array<UniqueAddress, 4> thunks{};

  for (auto segment : image.executable) {
    if (!segment.start)
      break;
    for (Address pc = segment.start; segment.contains(pc, 12); pc += 4) {
      const auto adrp = word(pc);
      if (!isAdrpX0(adrp))
        continue;
      for (unsigned addDistance = 1; addDistance <= 3; ++addDistance) {
        const Address addPc = pc + addDistance * 4;
        if (!segment.contains(addPc, 4))
          break;
        uint32_t addOffset = 0;
        if (!isAddX0X0(word(addPc), addOffset))
          continue;
        const Address locAddr =
            (pc & ~Address{4095}) + adrOffset(adrp) * 4096 + addOffset;
        for (size_t i = 0; i < messages.size(); ++i) {
          const auto message = messages[i];
          if (!canReadConstant(image, locAddr, message.size()))
            continue;
          if (std::memcmp(reinterpret_cast<const void *>(locAddr), message.data(),
                          message.size()) != 0)
            continue;
          bool hasCall = false;
          for (unsigned callDistance = 1; callDistance <= 3; ++callDistance) {
            const Address callPc = addPc + callDistance * 4;
            if (!segment.contains(callPc, 4))
              break;
            if ((word(callPc) & 0xfc000000u) == 0x94000000u) {
              hasCall = true;
              break;
            }
          }
          if (!hasCall)
            continue;
          Address thunkStart = 0;
          for (unsigned back = 1; back <= 4; ++back) {
            const Address distance = static_cast<Address>(back) * 4;
            if (pc - segment.start < distance)
              break;
            const auto p = pc - distance;
            if (!segment.contains(p, 4))
              break;
            if (isThunkPrologue(word(p)))
              thunkStart = p;
          }
          if (!thunkStart)
            continue;
          thunks[i].record(thunkStart);
          break;
        }
      }
    }
  }

  Lhdcv5OverflowPlan plan{};
  plan.addPanic = thunks[0].unique();
  plan.subPanic = thunks[1].unique();
  plan.mulPanic = thunks[2].unique();
  plan.negPanic = thunks[3].unique();
  if (!plan.addPanic || !plan.subPanic || !plan.mulPanic || !plan.negPanic)
    return {};
  if (plan.addPanic == plan.subPanic || plan.addPanic == plan.mulPanic ||
      plan.addPanic == plan.negPanic || plan.subPanic == plan.mulPanic ||
      plan.subPanic == plan.negPanic || plan.mulPanic == plan.negPanic)
    return {};

  std::vector<PanicBlock> raw;
  for (auto segment : image.executable) {
    if (!segment.start)
      break;
    for (Address pc = segment.start; segment.contains(pc, 4); pc += 4) {
      const auto op = word(pc);
      if ((op & 0xfc000000u) != 0x94000000u)
        continue;
      const Address target = pc + signedValue(op & 0x3ffffffu, 26) * 4;
      PanicKind kind{};
      if (!panicKind(target, plan, kind))
        continue;
      Address locAddr = 0;
      Address adrpPc = 0;
      bool located = false;
      for (unsigned addDistance = 1; addDistance <= 3 && !located; ++addDistance) {
        const Address distance = static_cast<Address>(addDistance) * 4;
        if (pc - segment.start < distance)
          break;
        const Address addPc = pc - distance;
        uint32_t addOffset = 0;
        if (!isAddX0X0(word(addPc), addOffset))
          continue;
        for (unsigned adrpDistance = addDistance + 1; adrpDistance <= 3;
             ++adrpDistance) {
          const Address pageDistance = static_cast<Address>(adrpDistance) * 4;
          if (pc - segment.start < pageDistance)
            break;
          const Address candidatePc = pc - pageDistance;
          const auto adrp = word(candidatePc);
          if (!isAdrpX0(adrp))
            continue;
          locAddr = (candidatePc & ~Address{4095}) + adrOffset(adrp) * 4096 + addOffset;
          adrpPc = candidatePc;
          located = true;
          break;
        }
      }
      if (!located || !canReadConstant(image, locAddr, sizeof(Location)))
        continue;
      Location location{};
      std::memcpy(&location, reinterpret_cast<const void *>(locAddr), sizeof(location));
      if (location.len < 8 || location.len > 256 || location.line < 1 ||
          location.line > 20000)
        continue;
      Address fileAddress = 0;
      if (location.ptr <= static_cast<uint64_t>(UINTPTR_MAX)) {
        const auto candidate = static_cast<Address>(location.ptr);
        const auto length = static_cast<size_t>(location.len);
        if (canReadConstant(image, candidate, length)) {
          fileAddress = candidate;
        } else if (candidate <= UINTPTR_MAX - image.baseAddress &&
                   canReadConstant(image, image.baseAddress + candidate, length)) {
          fileAddress = image.baseAddress + candidate;
        }
      }
      if (!fileAddress)
        continue;
      const std::string_view path(reinterpret_cast<const char *>(fileAddress),
                                  static_cast<size_t>(location.len));
      if (path.find("audio/codecs/lhdcv5/") == std::string_view::npos)
        continue;
      if (path.find("cirbuf.rs") != std::string_view::npos ||
          path.find("lhdc_api") != std::string_view::npos ||
          path.find("lhdc_enc_workspace.rs") != std::string_view::npos ||
          path.find("lhdc_enc_header.rs") != std::string_view::npos ||
          path.find("output.rs") != std::string_view::npos)
        continue;
      const auto slash = path.rfind('/');
      const auto file = slash == std::string_view::npos ? path : path.substr(slash + 1);
      const bool allowed = file == "process.rs" || file == "kiss_fft.rs" ||
          file == "lhdc_enc_freq_process.rs" || file == "arith.rs" ||
          file == "math.rs" || file == "lhdc_level.rs";
      const bool accum = file == "accum.rs";
      if (!allowed && !accum)
        continue;
      raw.push_back({adrpPc, kind, accum});
    }
  }

  Address minPc = 0;
  Address maxPc = 0;
  bool haveBounds = false;
  for (const auto &block : raw) {
    if (block.accum)
      continue;
    if (!haveBounds || block.pc < minPc)
      minPc = block.pc;
    if (!haveBounds || block.pc > maxPc)
      maxPc = block.pc;
    haveBounds = true;
  }

  std::vector<PanicBlock> blocks;
  blocks.reserve(raw.size());
  for (const auto &block : raw) {
    if (block.accum && (!haveBounds || block.pc < minPc || block.pc > maxPc))
      continue;
    blocks.push_back(block);
  }
  if (blocks.empty())
    return plan;

  std::sort(blocks.begin(), blocks.end(),
            [](const PanicBlock &a, const PanicBlock &b) { return a.pc < b.pc; });
  size_t uniqueBlocks = 0;
  for (size_t i = 0; i < blocks.size(); ++i) {
    if (uniqueBlocks && blocks[uniqueBlocks - 1].pc == blocks[i].pc)
      continue;
    blocks[uniqueBlocks++] = blocks[i];
  }
  blocks.resize(uniqueBlocks);

  plan.crateStart = blocks.front().pc;
  plan.crateEnd = blocks.back().pc;
  const auto kindAt = [&](Address target, PanicKind &kind) {
    const auto it = std::lower_bound(
        blocks.begin(), blocks.end(), target,
        [](const PanicBlock &block, Address value) { return block.pc < value; });
    if (it == blocks.end() || it->pc != target)
      return false;
    kind = it->kind;
    return true;
  };

  const Address windowStart =
      plan.crateStart >= 0x4000 ? plan.crateStart - 0x4000 : 0;
  const Address windowEnd = plan.crateEnd <= UINTPTR_MAX - 0x400
      ? plan.crateEnd + 0x400
      : UINTPTR_MAX;
  for (auto segment : image.executable) {
    if (!segment.start)
      break;
    const Address begin = std::max(segment.start, windowStart);
    const Address end = std::min(segment.end, windowEnd);
    if (begin >= end)
      continue;
    for (Address pc = begin; pc < end && segment.contains(pc, 4); pc += 4) {
      const auto op = word(pc);
      if ((op & 0xff000010u) != 0x54000000u)
        continue;
      const unsigned condition = op & 15u;
      const Address destination =
          pc + signedValue((op >> 5) & 0x7ffffu, 19) * 4;
      PanicKind kind{};
      if (!kindAt(destination, kind))
        continue;
      bool accepted = false;
      if ((kind == PanicKind::Add || kind == PanicKind::Sub) && condition == 6)
        accepted = hasAddSubFlags(segment, pc);
      else if (kind == PanicKind::Mul && condition == 1)
        accepted = hasMulCmp(segment, pc);
      else if (kind == PanicKind::Neg && condition == 0)
        accepted = hasNegCmp(segment, pc);
      if (!accepted)
        continue;
      if (plan.count >= Lhdcv5OverflowPlan::maxSites) {
        plan.overflowed = true;
        continue;
      }
      plan.sites[plan.count++] = {pc, op};
    }
  }

  std::sort(plan.sites.begin(), plan.sites.begin() + static_cast<std::ptrdiff_t>(plan.count),
            [](const Lhdcv5OverflowSite &a, const Lhdcv5OverflowSite &b) {
              return a.pc < b.pc;
            });
  size_t uniqueSites = 0;
  for (size_t i = 0; i < plan.count; ++i) {
    if (uniqueSites && plan.sites[uniqueSites - 1].pc == plan.sites[i].pc)
      continue;
    plan.sites[uniqueSites++] = plan.sites[i];
  }
  plan.count = uniqueSites;
  return plan;
}

Lhdcv5PatchResult applyLhdcv5OverflowPatch(const Image &image,
                                           const Lhdcv5OverflowPlan &plan,
                                           PageProtect protect) noexcept {
  if (plan.count == 0 || plan.overflowed)
    return {0, false, plan.overflowed ? "too_many" : "empty"};
  if (plan.count > Lhdcv5OverflowPlan::maxSites)
    return {0, false, "too_many"};
  for (size_t i = 0; i < plan.count; ++i) {
    const auto &site = plan.sites[i];
    if ((site.pc & 3) != 0 || (site.original & 0xff000010u) != 0x54000000u ||
        !image.isCode(site.pc))
      return {0, false, "invalid_site"};
  }
  const auto pageSize = sysconf(_SC_PAGESIZE);
  if (pageSize <= 0)
    return {0, false, "page_size"};
  const auto pageBytes = static_cast<size_t>(pageSize);
  const PageProtect change = protect ? protect : &mprotect;
  constexpr int rx = PROT_READ | PROT_EXEC;
  constexpr int rwx = PROT_READ | PROT_WRITE | PROT_EXEC;

  std::array<Address, Lhdcv5OverflowPlan::maxSites> pages{};
  size_t pageCount = 0;
  for (size_t i = 0; i < plan.count; ++i) {
    const Address page = plan.sites[i].pc - plan.sites[i].pc % pageBytes;
    bool seen = false;
    for (size_t j = 0; j < pageCount; ++j) {
      if (pages[j] == page) {
        seen = true;
        break;
      }
    }
    if (!seen)
      pages[pageCount++] = page;
  }
  std::sort(pages.begin(), pages.begin() + static_cast<std::ptrdiff_t>(pageCount));

  std::array<Lhdcv5OverflowSite, Lhdcv5OverflowPlan::maxSites> patched{};
  std::array<bool, Lhdcv5OverflowPlan::maxSites> writable{};
  size_t patchedCount = 0;
  const auto rollback = [&]() {
    for (size_t pi = 0; pi < pageCount; ++pi) {
      const Address page = pages[pi];
      bool touched = false;
      for (size_t i = 0; i < patchedCount; ++i) {
        if (patched[i].pc - patched[i].pc % pageBytes == page) {
          touched = true;
          break;
        }
      }
      if (!touched && !writable[pi])
        continue;
      if (!writable[pi] &&
          change(reinterpret_cast<void *>(page), pageBytes, rwx) != 0)
        continue;
      for (size_t i = 0; i < patchedCount; ++i) {
        if (patched[i].pc - patched[i].pc % pageBytes != page)
          continue;
        auto *slot = reinterpret_cast<uint32_t *>(patched[i].pc);
        uint32_t expected = nop;
        __atomic_compare_exchange_n(slot, &expected, patched[i].original, false,
                                    __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
      }
      __builtin___clear_cache(reinterpret_cast<char *>(page),
                              reinterpret_cast<char *>(page + pageBytes));
      if (change(reinterpret_cast<void *>(page), pageBytes, rx) == 0)
        writable[pi] = false;
    }
    patchedCount = 0;
  };

  for (size_t pi = 0; pi < pageCount; ++pi) {
    const Address page = pages[pi];
    if (change(reinterpret_cast<void *>(page), pageBytes, rwx) != 0) {
      rollback();
      return {0, false, "protect_write"};
    }
    writable[pi] = true;
    for (size_t i = 0; i < plan.count; ++i) {
      const auto &site = plan.sites[i];
      if (site.pc - site.pc % pageBytes != page)
        continue;
      auto *slot = reinterpret_cast<uint32_t *>(site.pc);
      uint32_t expected = site.original;
      if (!__atomic_compare_exchange_n(slot, &expected, nop, false, __ATOMIC_SEQ_CST,
                                       __ATOMIC_SEQ_CST)) {
        rollback();
        return {0, false, "changed"};
      }
      patched[patchedCount++] = site;
    }
    __builtin___clear_cache(reinterpret_cast<char *>(page),
                            reinterpret_cast<char *>(page + pageBytes));
    if (change(reinterpret_cast<void *>(page), pageBytes, rx) != 0) {
      rollback();
      return {0, false, "restore_rx"};
    }
    writable[pi] = false;
  }
  return {plan.count, true, "none"};
}

namespace {
bool isAdrpAny(uint32_t op, uint32_t &reg) {
  if ((op & 0x9f000000u) != 0x90000000u)
    return false;
  reg = op & 31u;
  return true;
}

bool isAddRegImm(uint32_t op, uint32_t expectedReg, uint32_t &offset) {
  if ((op & 0xff800000u) != 0x91000000u)
    return false;
  if ((op & 31u) != expectedReg || ((op >> 5) & 31u) != expectedReg)
    return false;
  uint32_t value = (op >> 10) & 0xfffu;
  if (op & (1u << 22))
    value <<= 12;
  offset = value;
  return true;
}

bool encodeAdrp(Address pc, Address target, uint32_t reg, uint32_t &out) {
  const int64_t deltaPages =
      static_cast<int64_t>(target >> 12) - static_cast<int64_t>(pc >> 12);
  if (deltaPages < -(1LL << 20) || deltaPages >= (1LL << 20))
    return false;
  const uint32_t imm = static_cast<uint32_t>(deltaPages) & 0x1fffffu;
  out = 0x90000000u | (reg & 31u) | ((imm & 3u) << 29) | (((imm >> 2) & 0x7ffffu) << 5);
  return true;
}

bool readCStringAt(const Image &image, Address addr, std::string_view needle) {
  if (!canReadConstant(image, addr, needle.size()))
    return false;
  return std::memcmp(reinterpret_cast<const void *>(addr), needle.data(), needle.size()) == 0;
}

bool findAdrpAddString(const Image &image, Range segment, Address begin, Address end,
                       std::string_view needle, Address &adrpPcOut, Address &strAddrOut,
                       uint32_t *regOut = nullptr) {
  const Address lo = std::max(segment.start, begin);
  const Address hi = std::min(segment.end, end);
  for (Address pc = lo; pc + 8 <= hi; pc += 4) {
    uint32_t reg = 0;
    const auto adrp = word(pc);
    if (!isAdrpAny(adrp, reg))
      continue;
    for (unsigned step = 1; step <= 4; ++step) {
      const Address addPc = pc + step * 4;
      if (addPc + 4 > hi)
        break;
      uint32_t off = 0;
      if (!isAddRegImm(word(addPc), reg, off))
        continue;
      const Address addr = (pc & ~Address{4095}) + adrOffset(adrp) * 4096 + off;
      if (!readCStringAt(image, addr, needle))
        continue;
      adrpPcOut = pc;
      strAddrOut = addr;
      if (regOut)
        *regOut = reg;
      return true;
    }
  }
  return false;
}
} // namespace

Lhdcv5SehSetupPatch findLhdcv5SehSetupCodecPatch(const Image &image) noexcept {
  constexpr std::string_view kSehFile = "packages/modules/Bluetooth/system/audio_hal_interface/seh_aidl/a2dp/a2dp_encoding_aidl.cc";
  constexpr std::string_view kUnknownCodec = "Unknown codec_type={}";
  constexpr std::string_view kFailedConfig = "Failed to get SehCodecConfiguration";
  constexpr std::string_view kSwitchSoft = "Switching BluetoothAudio HAL to Software";

  Lhdcv5SehSetupPatch found{};
  bool conflict = false;

  for (auto segment : image.executable) {
    if (!segment.start)
      break;
    for (Address pc = segment.start; segment.contains(pc, 16); pc += 4) {
      // Match the end of a2dp_get_selected_hal_codec_config switch inside setup_codec:
      // cmp w8, #6; b.eq ...; cmp w8, #8; b.ne <unknownPc>
      if (word(pc) != 0x7100191fu) // cmp w8, #6
        continue;
      const auto beq = word(pc + 4);
      if ((beq & 0xff00001fu) != 0x54000000u) // b.eq
        continue;
      if (word(pc + 8) != 0x7100211fu) // cmp w8, #8
        continue;
      const auto bne = word(pc + 12);
      if ((bne & 0xff00001fu) != 0x54000001u) // b.ne
        continue;
      const Address unknownPc = (pc + 12) + signedValue((bne >> 5) & 0x7ffffu, 19) * 4;
      if (!segment.contains(unknownPc, 0x68))
        continue;

      // Verify unknownPc starts with movz w8, #imm; adrp x9, ...; add x9, x9, ... -> seh_aidl file
      if ((word(unknownPc) & 0xff80001fu) != 0x52800008u)
        continue;
      uint32_t fileReg = 0;
      const auto fileAdrp = word(unknownPc + 4);
      uint32_t fileOff = 0;
      if (!isAdrpAny(fileAdrp, fileReg) || fileReg != 9 ||
          !isAddRegImm(word(unknownPc + 8), 9, fileOff))
        continue;
      const Address fileAddr = ((unknownPc + 4) & ~Address{4095}) + adrOffset(fileAdrp) * 4096 + fileOff;
      if (!readCStringAt(image, fileAddr, kSehFile))
        continue;

      // Verify "Unknown codec_type={}" in [unknownPc, unknownPc + 0x68] and trailing B <logThenFail>
      Address unkStrPc = 0, unkStrAddr = 0;
      if (!findAdrpAddString(image, segment, unknownPc, unknownPc + 0x68, kUnknownCodec, unkStrPc, unkStrAddr))
        continue;
      Address failPc = 0;
      for (Address p = unkStrPc; p < unknownPc + 0x68; p += 4) {
        const auto op = word(p);
        if ((op & 0xfc000000u) == 0x14000000u) { // unconditional B
          const Address logPc = p + signedValue(op & 0x3ffffffu, 26) * 4;
          if (segment.contains(logPc, 8) && (word(logPc) & 0xfc000000u) == 0x94000000u) {
            const Address candFail = logPc + 4;
            Address cfgStrPc = 0, cfgStrAddr = 0;
            if (findAdrpAddString(image, segment, candFail, candFail + 0x40, kFailedConfig, cfgStrPc, cfgStrAddr)) {
              failPc = candFail;
              break;
            }
          }
        }
      }
      if (!failPc)
        continue;

      // Find "Switching BluetoothAudio HAL to Software" within setup_codec after unknownPc
      Address swStrPc = 0, swStrAddr = 0;
      if (!findAdrpAddString(image, segment, unknownPc + 0x60, unknownPc + 0x600, kSwitchSoft, swStrPc, swStrAddr))
        continue;
      Address swPc = 0;
      for (unsigned back = 1; back <= 10; ++back) {
        const Address cand = swStrPc - back * 4;
        if (!segment.contains(cand, 4))
          break;
        if ((word(cand) & 0xff80001fu) == 0x52800008u) { // movz w8, #line
          swPc = cand;
          break;
        }
      }
      if (!swPc)
        continue;

      // Ensure no branch inside [fnStart, swPc + 0x300] targets unknownPc + 4 .. unknownPc + 16
      const Address scanLo = pc > segment.start + 0x300 ? pc - 0x300 : segment.start;
      const Address scanHi = std::min(segment.end, swPc + 0x300);
      bool internalTarget = false;
      for (Address p = scanLo; p + 4 <= scanHi; p += 4) {
        const auto op = word(p);
        Address dst = 0;
        if ((op & 0xff000010u) == 0x54000000u) {
          dst = p + signedValue((op >> 5) & 0x7ffffu, 19) * 4;
        } else if ((op & 0x7c000000u) == 0x14000000u) {
          dst = p + signedValue(op & 0x3ffffffu, 26) * 4;
        } else if ((op & 0x7e000000u) == 0x34000000u) {
          dst = p + signedValue((op >> 5) & 0x7ffffu, 19) * 4;
        } else if ((op & 0x7e000000u) == 0x36000000u) {
          dst = p + signedValue((op >> 5) & 0x3fffu, 14) * 4;
        }
        if (dst >= unknownPc + 4 && dst <= unknownPc + 16) {
          internalTarget = true;
          break;
        }
      }
      if (internalTarget)
        continue;

      // Build the 5-instruction LHDCv5 software-HAL redirect
      const int64_t failDelta = static_cast<int64_t>(failPc) - static_cast<int64_t>(unknownPc + 4);
      const int64_t swDelta = static_cast<int64_t>(swPc) - static_cast<int64_t>(unknownPc + 16);
      if (failDelta < -(1LL << 20) || failDelta >= (1LL << 20) || (failDelta & 3) != 0)
        continue;
      if (swDelta < -(1LL << 27) || swDelta >= (1LL << 27) || (swDelta & 3) != 0)
        continue;
      uint32_t adrpX24 = 0;
      if (!encodeAdrp(unknownPc + 8, fileAddr, 24, adrpX24))
        continue;

      Lhdcv5SehSetupPatch candidate{};
      candidate.pc = unknownPc;
      for (size_t i = 0; i < 5; ++i)
        candidate.original[i] = word(unknownPc + i * 4);
      candidate.replacement[0] = 0x71001d1fu; // cmp w8, #7 (LHDCv5)
      candidate.replacement[1] =
          0x54000001u | (static_cast<uint32_t>((failDelta >> 2) & 0x7ffff) << 5); // b.ne failPc
      candidate.replacement[2] = adrpX24; // adrp x24, filePage
      candidate.replacement[3] =
          0x91000318u | (static_cast<uint32_t>(fileAddr & 0xfffu) << 10); // add x24, x24, #fileOff
      candidate.replacement[4] =
          0x14000000u | static_cast<uint32_t>((swDelta >> 2) & 0x3ffffff); // b swPc

      if (found.valid() && found.pc != candidate.pc) {
        conflict = true;
        break;
      }
      found = candidate;
    }
    if (conflict)
      break;
  }
  return conflict ? Lhdcv5SehSetupPatch{} : found;
}

Lhdcv5PatchResult applyLhdcv5SehSetupCodecPatch(const Image &image,
                                                const Lhdcv5SehSetupPatch &patch,
                                                PageProtect protect) noexcept {
  if (!patch.valid())
    return {0, false, "empty"};
  if ((patch.pc & 3) != 0 || !image.isCode(patch.pc) || !image.isCode(patch.pc + 16))
    return {0, false, "invalid_site"};
  const auto pageSize = sysconf(_SC_PAGESIZE);
  if (pageSize <= 0)
    return {0, false, "page_size"};
  const auto pageBytes = static_cast<size_t>(pageSize);
  const Address firstPage = patch.pc - patch.pc % pageBytes;
  const Address lastPage = (patch.pc + 16) - (patch.pc + 16) % pageBytes;
  const size_t length = (lastPage - firstPage) + pageBytes;
  const PageProtect change = protect ? protect : &mprotect;
  constexpr int rx = PROT_READ | PROT_EXEC;
  constexpr int rwx = PROT_READ | PROT_WRITE | PROT_EXEC;

  if (change(reinterpret_cast<void *>(firstPage), length, rwx) != 0)
    return {0, false, "protect_write"};

  size_t written = 0;
  for (size_t i = 0; i < patch.replacement.size(); ++i) {
    auto *slot = reinterpret_cast<uint32_t *>(patch.pc + i * 4);
    uint32_t expected = patch.original[i];
    if (!__atomic_compare_exchange_n(slot, &expected, patch.replacement[i], false,
                                     __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {
      for (size_t j = 0; j < written; ++j) {
        auto *back = reinterpret_cast<uint32_t *>(patch.pc + j * 4);
        uint32_t cur = patch.replacement[j];
        __atomic_compare_exchange_n(back, &cur, patch.original[j], false,
                                    __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
      }
      __builtin___clear_cache(reinterpret_cast<char *>(patch.pc),
                              reinterpret_cast<char *>(patch.pc + 20));
      change(reinterpret_cast<void *>(firstPage), length, rx);
      return {0, false, "changed"};
    }
    ++written;
  }
  __builtin___clear_cache(reinterpret_cast<char *>(patch.pc),
                          reinterpret_cast<char *>(patch.pc + 20));
  if (change(reinterpret_cast<void *>(firstPage), length, rx) != 0) {
    for (size_t j = 0; j < written; ++j) {
      auto *back = reinterpret_cast<uint32_t *>(patch.pc + j * 4);
      uint32_t cur = patch.replacement[j];
      __atomic_compare_exchange_n(back, &cur, patch.original[j], false,
                                  __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    }
    __builtin___clear_cache(reinterpret_cast<char *>(patch.pc),
                            reinterpret_cast<char *>(patch.pc + 20));
    change(reinterpret_cast<void *>(firstPage), length, rx);
    return {0, false, "restore_rx"};
  }
  return {written, true, "none"};
}

Lhdcv5EnqueuePatch findLhdcv5EnqueueDualAudioPatch(const Image &image) noexcept {
  constexpr std::string_view kEnqueue = "btif_a2dp_source_enqueue_callback";
  constexpr std::string_view kEnqueue2nd = "btif_a2dp_source_enqueue_callback_2nd";

  Lhdcv5EnqueuePatch found{};
  bool conflict = false;

  for (auto segment : image.executable) {
    if (!segment.start)
      break;
    for (Address pc = segment.start; segment.contains(pc, 8); pc += 4) {
      // ldrh w8, [x0, #6] (0x79400c08); tbnz w8, #8, <target>
      if (word(pc) != 0x79400c08u)
        continue;
      const auto tbnz = word(pc + 4);
      if ((tbnz & 0xfff8001fu) != 0x37400008u)
        continue;
      const Address target = (pc + 4) + signedValue((tbnz >> 5) & 0x3fffu, 14) * 4;
      if (!segment.contains(target, 0x50))
        continue;

      const Address fnLo = pc > segment.start + 0x40 ? pc - 0x40 : segment.start;
      Address strPc = 0, strAddr = 0;
      if (!findAdrpAddString(image, segment, fnLo, pc + 4, kEnqueue, strPc, strAddr))
        continue;
      if (!findAdrpAddString(image, segment, target, target + 0x40, kEnqueue2nd, strPc, strAddr))
        continue;

      // Confirm target clears bit 8 of layer_specific (and w8, w8, #0xfffffeff -> 0x12177908)
      bool clearsBit8 = false;
      for (Address p = target; p + 4 <= target + 0x50; p += 4) {
        if (word(p) == 0x12177908u) {
          clearsBit8 = true;
          break;
        }
      }
      if (!clearsBit8)
        continue;

      const Lhdcv5EnqueuePatch candidate{pc + 4, tbnz, nop};
      if (found.valid() && found.pc != candidate.pc) {
        conflict = true;
        break;
      }
      found = candidate;
    }
    if (conflict)
      break;
  }
  return conflict ? Lhdcv5EnqueuePatch{} : found;
}

Lhdcv5PatchResult applyLhdcv5EnqueueDualAudioPatch(const Image &image,
                                                   const Lhdcv5EnqueuePatch &patch,
                                                   PageProtect protect) noexcept {
  if (!patch.valid())
    return {0, false, "empty"};
  if ((patch.pc & 3) != 0 || !image.isCode(patch.pc))
    return {0, false, "invalid_site"};
  const auto pageSize = sysconf(_SC_PAGESIZE);
  if (pageSize <= 0)
    return {0, false, "page_size"};
  const auto pageBytes = static_cast<size_t>(pageSize);
  const Address page = patch.pc - patch.pc % pageBytes;
  const PageProtect change = protect ? protect : &mprotect;
  constexpr int rx = PROT_READ | PROT_EXEC;
  constexpr int rwx = PROT_READ | PROT_WRITE | PROT_EXEC;

  if (change(reinterpret_cast<void *>(page), pageBytes, rwx) != 0)
    return {0, false, "protect_write"};

  auto *slot = reinterpret_cast<uint32_t *>(patch.pc);
  uint32_t expected = patch.original;
  if (!__atomic_compare_exchange_n(slot, &expected, patch.replacement, false,
                                   __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {
    change(reinterpret_cast<void *>(page), pageBytes, rx);
    return {0, false, "changed"};
  }
  __builtin___clear_cache(reinterpret_cast<char *>(patch.pc),
                          reinterpret_cast<char *>(patch.pc + 4));
  if (change(reinterpret_cast<void *>(page), pageBytes, rx) != 0) {
    uint32_t cur = patch.replacement;
    __atomic_compare_exchange_n(slot, &cur, patch.original, false,
                                __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    __builtin___clear_cache(reinterpret_cast<char *>(patch.pc),
                            reinterpret_cast<char *>(patch.pc + 4));
    change(reinterpret_cast<void *>(page), pageBytes, rx);
    return {0, false, "restore_rx"};
  }
  return {1, true, "none"};
}
}
