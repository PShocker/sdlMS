#pragma once

#include "src/client/game/game_party.h"

#include <cstdint>
#include <optional>

namespace sdlms {

class PartyGameInstance {
 public:
  static inline std::optional<GameParty> data_;
  // 已应用的可靠全量队伍快照序号（ServerCharacterParty.seq）。服务端全局
  // 单调递增，用来丢弃 UDP 迟到/重复的旧快照；退回登录页时归零。
  static inline uint64_t sync_seq_ = 0;
};

}  // namespace sdlms
