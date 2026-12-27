#pragma once

#include "src/client/game/game_save.h"
#include "src/client/game/game_storage.h"

#include <cstddef>

namespace sdlms {

// 账号级仓库数据。整个账号共用一个仓库，切换角色后仍然保留。
class StorageGameInstance {
 public:
  static inline GameStorage storage_;

  // 载入存档里的仓库内容，并按容量补齐空格子。
  static void Load(const GameSaveData& gs);

  // 把空格子补齐到当前仓库容量，保证窗口有可放入的槽位。
  static void EnsureSlots();

  // 增加仓库栏格数（仓库栏5格扩充券），最多到 kMaxSlotCount。
  static bool ExpandSlotCount(int amount = GameStorage::kExpandSlotStep);

  // 修正历史数据里残留成 Etc 类型的可叠加道具（按 id 前缀判断真实类型）。
  static void NormalizeTypes();
};

}  // namespace sdlms
