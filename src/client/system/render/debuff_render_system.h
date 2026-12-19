#pragma once

#include "src/client/game/game_character.h"
#include "src/client/game/game_debuff.h"
#include "src/client/game/game_mob.h"

#include <SDL3/SDL_rect.h>

namespace sdlms {

class DebuffRenderSystem {
 private:
  static void Render(GameDebuff::DebuffType type, SDL_FPoint pos,
                     bool flip = false);

 public:
  static void RenderCharacter(GameCharacter& character);
  static void RenderMob(GameMob& mob);
  // 怪物自身增益（ServerMobState BUFF_SKILL）：在怪物头顶绘制
  // MobSkill/<id>.img/level/<lv>/mob 的图标帧。
  static void RenderMobBuff(GameMob& mob);
};

}  // namespace sdlms
