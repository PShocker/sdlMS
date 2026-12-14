#pragma once

#include "src/client/game/game_npc.h"

#include <SDL3/SDL_events.h>

#include <optional>
#include <string>

namespace sdlms {

class NpcLogicSystem {
 private:
  static bool RunAnimate(GameNpc& g_npc);
  static bool RunMove(GameNpc& g_npc);
  static void UpdateChat(GameNpc& g_npc);

  static void EnterStand(GameNpc& g_npc);
  static void EnterAction(GameNpc& g_npc, const std::u16string& action);
  static void EnterMove(GameNpc& g_npc);
  static void ChooseNext(GameNpc& g_npc);
  static void ChooseAfterMove(GameNpc& g_npc);
  // MapleTV（info/MapleTV）：机身/广告双路循环动画（不走状态机）。
  static void RunTvAnimate(GameNpc& g_npc);

 public:
  static bool Run();

  // 把动作帧复位到该动作的第一帧。地图里由 EnterStand / EnterAction 内部调用；
  // 商店这种把 NPC 静止画在窗口里的界面自己调一次就够（不播动画）。
  static void ResetAnimate(GameNpc& g_npc);
};

}  // namespace sdlms
