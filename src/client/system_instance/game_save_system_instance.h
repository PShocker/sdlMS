#pragma once

#include "src/client/game/game_save.h"

#include <optional>
#include <string>

namespace sdlms {

class GameSaveSystemInstance {
 public:
  // 读档结果。kIncompatible = 存档文件在，但读不出来或者格式版本不对；原存档
  // 文件保持原样，不修改/改名。调用方据此拒绝这次登录，下次登录仍会得到同样结果。
  enum class LoadResult {
    kOk,
    kNoSave,
    kIncompatible,
  };

  static inline GameSaveData save_;

  // 读档。只有 kOk / kNoSave 才会填 save_.username —— kIncompatible 时用户名
  // 留空，于是 SaveGame() 一律直接返回 false：原存档保持不动，也不会被一份
  // 空存档盖掉。
  static LoadResult LoadSave(const std::string& login);

  // logging_out mirrors maplegd QuestHelper.save(true): unfinished automatically
  // added quest-alarm entries are left out of this save.
  static bool SaveGame(bool logging_out = false);
  // 游戏内的调用点用这个：存盘失败时弹一条提示（不然玩家根本不知道没存上）。
  static bool SaveGameAndNotify();
};

}  // namespace sdlms
