#pragma once

#include "src/client/game/game_mob.h"

#include <optional>
#include <string>
#include <vector>

namespace sdlms {

class MobLogicSystem {
 private:
  static bool RunAnimate(GameMob& g_mob);
  static void RunCollision();
  static void RunMv();
  static void RunStateMachine(GameMob& g_mob);
  static void RunAlpha(GameMob& g_mob);
  static void RunDebuff(GameMob& g_mob);

 public:
  enum class ActionEnum {
    kStand,
    kJump,
    kMove,
    kSwim,
    kFly,
    kHit,
    kAttack,
    kDie,
    kRevive,
  };
  static ActionEnum LoadActionType(const std::u16string& action);
  // 攻击 / 受击 / 死亡动作只播放一次，播放完停在最后一帧
  static bool IsOneShotAction(ActionEnum action_type);

  static bool Run();
  static std::optional<SDL_FRect> LoadRect(const GameMob& g_mob);
  // 选怪用的身体矩形集合（maplegd Mob.get_hit_areas）：帧的 lt/rb 排在
  // [0]，后面是帧里 rect/<n> 的附加矩形（多部位怪，如 Tauromacis /
  // Taurospear / Jr. Balrog / Crimson Balrog）。都按朝向翻转并加上
  // g_mob.pos。空 = 这一帧没有身体矩形。命中点仍取 [0]（maplegd 的
  // get_hit_point 也只吃 get_body_area）。
  static std::vector<SDL_FRect> LoadHitRects(const GameMob& g_mob);
  static std::optional<SDL_FPoint> LoadHead(GameMob& g_mob);
};

}  // namespace sdlms
