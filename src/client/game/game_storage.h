#pragma once

#include "src/client/game/game_item.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace sdlms {

struct GameStorage {
  std::vector<std::polymorphic<GameItem>> data;
  // 仓库金币（095 仓库可以存取金币）。存档 PlayerSave.storage_meso。
  uint64_t meso = 0;
};

}  // namespace sdlms
