#pragma once

#include <SDL3/SDL_rect.h>

#include <any>
#include <cstdint>
#include <string>

namespace sdlms {

struct ServerRegionSkill {
  uint64_t client_id;
  uint64_t map_id;
  std::u16string id;
  uint8_t lv;

  SDL_FPoint pos;
  uint8_t page;
  bool flip;

  uint64_t start;
  uint64_t end;
  int64_t val;

  // 传送门目标（RSkillPortal）。
  uint64_t goal_map = 0;
  SDL_FPoint goal_pos = {0.0f, 0.0f};

  std::any data;
};

}  // namespace sdlms
