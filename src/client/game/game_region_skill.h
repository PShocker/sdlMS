#pragma once

#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <string>

namespace sdlms {

// 区域技能（RSkill）：门（2311001）、毒雾（2111002）等“留在场上的技能实体”。
struct GameRegionSkill {
  std::u16string id;
  uint8_t lv;
  SDL_FPoint pos;
  bool flip;

  uint64_t client_id;
  uint64_t start;
  uint64_t end;
  uint8_t page;
  int64_t val;

  // 传送门（RSkillPortal）；goal_map 为 0 表示不是传送门。
  uint64_t goal_map = 0;
  SDL_FPoint goal_pos = {0.0f, 0.0f};

  // 毒雾等持续区域的下一次结算时刻。
  uint64_t next_tick = 0;
};

}  // namespace sdlms
