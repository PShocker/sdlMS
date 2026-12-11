#pragma once

#include "src/client/game/game_scroll.h"

#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <string>
#include <vector>

namespace sdlms {

enum class ItemEnum { kEquip, kConsume, kInstall, kEtc, kCash, kDeco };

struct GameItem {
  ItemEnum type = ItemEnum::kEtc;
  std::u16string id;
  uint64_t expire = 0;
};

struct GameEquipItem : public GameItem {
 public:
  GameEquipItem() {
    type = ItemEnum::kEquip;
  }
  std::vector<GameScroll> scroll;
};

struct GameConsumeItem : public GameItem {
 public:
  GameConsumeItem() {
    type = ItemEnum::kConsume;
  }
  uint32_t num = 0;
};

struct GameEtcItem : public GameItem {
 public:
  GameEtcItem() {
    type = ItemEnum::kEtc;
  }
  uint32_t num = 0;
};

class GameInstallItem : public GameItem {
 public:
  GameInstallItem() {
    type = ItemEnum::kInstall;
  }
};

class GameCashItem : public GameItem {
 public:
  GameCashItem() {
    type = ItemEnum::kCash;
  }
  // 堆叠数量（现金道具在商城里可以一次买多件；商城暂存区/背包格子上要显示）。
  uint32_t num = 1;
};

class GameDecoItem : public GameItem {
 public:
  GameDecoItem() {
    type = ItemEnum::kDeco;
  }
};

}  // namespace sdlms
