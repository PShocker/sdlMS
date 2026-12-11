#pragma once

#include "src/client/game/game_effect.h"

#include <vector>

namespace sdlms {

class EffectLogicSystem {
 private:
  static bool RunDamage(GameEffect& g_effect);
  static bool RunSkillAffected(GameEffect& g_effect);
  static bool RunMobSkillAffected(GameEffect& g_effect);
  static bool RunSkillHit(GameEffect& g_effect);
  static bool RunSkillRegion(GameEffect& g_effect);

 public:
  // 推进一组特效的帧，返回需要删除的那些（调用方负责 erase）。
  // Run() 里用它推角色/怪物/宠物/独立特效；商城预览台里 Run() 不在
  // 系统列表里，宠物那条要自己调（见 PetLogicSystem::RunFollowOne）。
  static void RunAnimate(std::vector<GameEffect>& v);

  static bool RunEffect(GameEffect& g_effect);
  static bool RunSkillUse(GameEffect& g_effect);

  static bool Run();
};

}  // namespace sdlms
