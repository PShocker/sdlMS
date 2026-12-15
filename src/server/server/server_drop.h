#pragma once

#include "src/client/game/game_drop.h"
#include "src/common/flatbuffers/common.h"

#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <optional>

namespace sdlms {

struct ServerDrop {
  fbs::DropT dt;
  uint64_t available;
  uint64_t destroy;
  // 095 掉落归属（dwSourceID/nOwnType）：掉落落地 15 秒内只有归属者
  //（party_share = true 时含同队，对应 ownType=1 的怪掉落）可拾取。
  uint64_t owner = 0;
  bool party_share = false;
  // 人物主动丢出的物品（玩家丢物），宠物不主动拾取。
  bool from_character = false;
};

}  // namespace sdlms
