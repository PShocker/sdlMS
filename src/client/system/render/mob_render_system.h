#pragma once

#include "src/client/game/game_mob.h"

namespace sdlms {

class MobRenderSystem {
 private:
  static void RenderNametag(const std::u16string& text, SDL_FPoint p);
  static bool RenderMob(GameMob& g_mob);
  static bool RenderGauge(GameMob& g_mob);
  static bool RenderNametag(GameMob& g_mob);
  static bool RenderEffectBack(GameMob& g_mob);
  static void RenderDebuff(GameMob& g_mob);
  static void RenderBuff(GameMob& g_mob);

 public:
  static bool Render(GameMob& g_mob);
  // 怪物攻击 / 技能特效帧
  static void RenderMobEffect(GameMob& g_mob);
};

}  // namespace sdlms
