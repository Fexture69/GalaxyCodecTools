#pragma once

#include "AvdtSignals.h"
#include <cstdint>
#include <mutex>
#include <utility>

namespace codec {
// 種別の上位にベンダー番号とコーデック番号を送信順に詰める。
constexpr uint64_t codecIdFromA2dpInfo(const uint8_t *info) {
  if (!info || info[0] < 2 || (info[1] >> 4)) return UINT64_MAX;
  uint64_t id = info[2];
  if (id != 0xff) return id;
  if (info[0] < 8) return UINT64_MAX;
  for (unsigned i = 0; i < 6; ++i) id |= uint64_t(info[3 + i]) << (8 * (i + 1));
  return id;
}

constexpr bool isGenericTransientAvdtRej(uint8_t errCode, uint8_t errParam, uint8_t sigId, uint8_t label) {
  if (errCode < 0x10 || (!sigId && !label)) return false;
  if (!isAvdtConfigSignal(sigId) || errParam == 0x07) return false;
  if (errCode == 0x12 || errCode == 0x13 || errCode == 0x14 || errCode == 0x31) return true;
  // AAC などのコーデック固有エラーも含め、0xc1 以降はすべて除外する。
  return !isA2dpCodecError(errCode) && errCode < 0xc1 && errParam != 0;
}

class GenericAvdtTransientRetry {
public:
  static constexpr unsigned maxRetries = 3;
  static constexpr uint64_t retryWindowMs = 2000, rejectionLifetimeMs = 500;

  struct ConsumedRetry {
    unsigned count{};
    uint8_t errCode{}, errParam{}, sigId{};
  };

  bool noteRejection(uint64_t codecId, uint8_t errCode, uint8_t errParam, uint8_t sigId,
                     uint8_t label, uint64_t nowMs) {
    std::lock_guard lock(mutex);
    if (codecId == UINT64_MAX || !isGenericTransientAvdtRej(errCode, errParam, sigId, label)) {
      pending = {};
      return false;
    }
    pending = {codecId, errCode, errParam, sigId, nowMs};
    return true;
  }

  void noteResponse() {
    std::lock_guard lock(mutex);
    // 成功応答を挟むループも制限するため、再試行回数は維持する。
    pending = {};
  }

  void reset() {
    std::lock_guard lock(mutex);
    pending = {};
    retryCount = 0;
    lastRetryMs = 0;
    lastCodecId = UINT64_MAX;
  }

  bool consume(uint64_t codecId, uint64_t nowMs, ConsumedRetry *out = nullptr) {
    std::lock_guard lock(mutex);
    // 拒否は直後の無効化処理で一度だけ参照し、不一致や上限到達時にも持ち越さない。
    const auto rejection = std::exchange(pending, {});
    if (rejection.codecId == UINT64_MAX || rejection.codecId != codecId) return false;
    if (nowMs < rejection.atMs || nowMs - rejection.atMs > rejectionLifetimeMs) return false;
    if (codecId != lastCodecId || nowMs < lastRetryMs || nowMs - lastRetryMs > retryWindowMs)
      retryCount = 0;
    if (retryCount >= maxRetries) return false;
    ++retryCount;
    lastRetryMs = nowMs;
    lastCodecId = codecId;
    if (out) *out = {retryCount, rejection.errCode, rejection.errParam, rejection.sigId};
    return true;
  }

private:
  struct Rejection {
    uint64_t codecId{UINT64_MAX};
    uint8_t errCode{}, errParam{}, sigId{};
    uint64_t atMs{};
  };

  std::mutex mutex;
  Rejection pending{};
  unsigned retryCount{};
  uint64_t lastRetryMs{}, lastCodecId{UINT64_MAX};
};
}
