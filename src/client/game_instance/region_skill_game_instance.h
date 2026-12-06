#pragma once

#include "src/client/game/game_region_skill.h"

#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <vector>

namespace sdlms {

// 客户端的区域技能实体表（RSkill）：2311001 神秘之门、2111002 毒雾等。
class RegionSkillGameInstance {
 public:
  static inline std::vector<GameRegionSkill> data_;

  static void Add(const GameRegionSkill& skill);
  static void Clear();
  // 每帧：过期清理、毒雾区域结算。
  static bool Run();
  // 绘制指定地图层（page）的区域技能实体。
  static void Render(uint8_t page);
  // 找到玩家附近、可交互的传送门；返回目标地图，没有则 0。
  static uint64_t FindDoor(SDL_FPoint pos);
};

}  // namespace sdlms
