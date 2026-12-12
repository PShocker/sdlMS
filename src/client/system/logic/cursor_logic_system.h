#pragma once

#include "src/client/game/game_npc.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>

#include <optional>
#include <string>

namespace sdlms {

class CursorLogicSystem {
 private:
  static std::optional<GameNpc> CursorNpc();

  static bool RunPackageMotion();
  static bool RunVscrollMotion();
  static bool RunAnimate();

  static void RunCursorUi();
  static void RunCursorAction(const std::u16string& action);

  static bool RunDefault();

  static bool EventCursorHand(SDL_Event* event);
  static bool EventCharacter(SDL_Event* event);
  static bool EventNpc(SDL_Event* event);
  static bool EventHiredShop(SDL_Event* event);

 public:
  static bool Run();

  static bool EventClickNpc(GameNpc npc);
  static bool Event(SDL_Event* event);
  // 丢弃确认链的下一条（NoticeUiSystem 的 OK 回调）；普通情况由
  // EventCursorHand 内部直接调用。
  static void ContinueHandDrop();
};

}  // namespace sdlms
