#pragma once

#include "src/client/game/game_debuff.h"
#include "src/client/game/game_effect.h"
#include "src/client/game/game_gauge.h"

#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <flat_map>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

struct GameMob {
  uint32_t index = 0;
  std::u16string id;

  SDL_FPoint pos = {0.0f, 0.0f};

  std::u16string action;

  // 2311004 末日：临时替换外观的怪物 id（本地可用的 0000003）与结束时刻。
  // 只影响渲染，逻辑/数值仍按原 id 结算。
  std::u16string morph_id;
  uint64_t morph_end = 0;

  uint8_t alpha = 255;
  // 复活开始时刻；非 0 时 alpha 在 1 秒内由 0 渐显到 255。
  uint64_t revive_time = 0;

  uint32_t ani_index = 0;
  uint32_t ani_time = 0;
  bool ani_animate = true;

  int64_t hp = 0;
  int64_t mp = 0;

  int64_t max_hp = 0;

  uint8_t page = 0;
  bool flip = false;
  // A thief's Steal already landed on this mob (reference: ServerMob.stolen).
  // Kept on the instance, so a map change or an index reused by a respawn
  // cannot make an old flag apply to a different mob.
  bool stolen = false;

  std::vector<GameEffect> effect;

  std::optional<GameGauge> gauge;

  std::flat_map<GameDebuff::DebuffType, GameDebuff> debuffs;

  // 武器免疫（MobSkill 140 PImmune）到期时刻：期间物理伤害固定为 1。
  uint64_t pimmune_end = 0;
};

}  // namespace sdlms
