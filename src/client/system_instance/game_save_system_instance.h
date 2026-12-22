#pragma once

#include "src/client/game/game_save.h"

#include <optional>
#include <string>

namespace sdlms {

class GameSaveSystemInstance {
 public:
  // 读档结果。kIncompatible = 存档文件在，但读不出来或者格式版本不对（那份
  // 文件会被改名成「<文件名>.corrupt」留底）。调用方据此拒绝这次登录。
  enum class LoadResult {
    kOk,
    kNoSave,
    kIncompatible,
  };

  static inline GameSaveData save_;

  // 读档。只有 kOk / kNoSave 才会填 save_.username —— kIncompatible 时用户名
  // 留空，于是 SaveGame() 一律直接返回 false：读不出来的那份存档已经改名留底，
  // 不会被一份空存档盖掉。
  static LoadResult LoadSave(const std::string& login);

  static bool SaveGame();
  // 游戏内的调用点用这个：存盘失败时弹一条提示（不然玩家根本不知道没存上）。
  static bool SaveGameAndNotify();
};

}  // namespace sdlms
