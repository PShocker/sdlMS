#pragma once

#include "src/client/game/game_item.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace sdlms {

struct GameStorage {
  // 仓库栏可用格数：账号级，初始 48 格，仓库栏5格扩充券每次 +5，最多 150。
  static constexpr uint16_t kDefaultSlotCount = 48;
  static constexpr uint16_t kMaxSlotCount = 150;
  static constexpr uint16_t kExpandSlotStep = 5;

  std::vector<std::polymorphic<GameItem>> data;
  // 仓库金币（095 仓库可以存取金币）。存档 PlayerSave.storage_meso。
  uint64_t meso = 0;
  // 存档 PlayerSave.storage_slots；旧存档缺省 0 时按初始 48 格处理。
  uint16_t slots = kDefaultSlotCount;
};

}  // namespace sdlms
