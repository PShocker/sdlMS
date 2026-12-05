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

  static void RunAnimate(std::vector<GameEffect>& v);

 public:
  static bool RunEffect(GameEffect& g_effect);
  static bool RunSkillUse(GameEffect& g_effect);

  static bool Run();
};

}  // namespace sdlms
