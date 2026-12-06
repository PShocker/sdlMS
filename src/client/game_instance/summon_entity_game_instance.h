#pragma once

// 召唤物实体（客户端展示）。
//
// 银鹰/金鹰/神龙/傀儡在服务端目前仍是"技能效果"而非可被攻击的实体，
// 这里先补上客户端可见的实体：有独立位置、朝向和存活时间，渲染时复用
// 玩家角色的外观并按兵种改色。服务端仇恨（怪物转而攻击召唤物）是下一步。

#include "src/client/window/window.h"

#include <SDL3/SDL_rect.h>

#include <algorithm>
#include <cstdint>
#include <vector>

namespace sdlms {

struct GameSummon {
  uint32_t skill_id = 0;
  SDL_FPoint pos{};
  uint64_t expire = 0;
  bool flip = false;
};

struct SummonEntityGameInstance {
  static inline std::vector<GameSummon> summons_;

  static void Spawn(uint32_t skill_id, SDL_FPoint pos, int seconds,
                    bool flip) {
    GameSummon summon;
    summon.skill_id = skill_id;
    summon.pos = pos;
    summon.expire =
        Window::dt_now_ + static_cast<uint64_t>(std::max(1, seconds)) * 1000;
    summon.flip = flip;
    summons_.push_back(summon);
  }

  static void Clear() { summons_.clear(); }

  // 技能结束/提前消失时移除对应召唤物。
  static void Remove(uint32_t skill_id) {
    std::erase_if(summons_, [skill_id](const GameSummon& s) {
      return s.skill_id == skill_id;
    });
  }

  static bool Run() {
    const auto now = Window::dt_now_;
    std::erase_if(summons_,
                  [now](const GameSummon& s) { return now >= s.expire; });
    return true;
  }
};

}  // namespace sdlms
