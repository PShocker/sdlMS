#pragma once

#include "src/client/game/game_debuff.h"

#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <flat_map>
#include <optional>
#include <string>

namespace sdlms {

struct ServerDebuff {
  uint64_t client_id;
  GameDebuff db;
  // 来源（maplegd 的 reason = skill id | level << 16）；0 表示基础攻击/被动。
  uint32_t src_skill = 0;
  uint8_t src_lv = 0;
};

}  // namespace sdlms
