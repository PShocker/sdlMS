#pragma once

#include "src/client/game/game_npc.h"
#include "src/common/flatbuffers/client.h"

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
  // 丢地回执的重发与等待死线（见 CursorGameInstance::cursor_hand_net_）。
  static bool RunHandDropRetry();

  static bool EventCursorHand(SDL_Event* event);
  static bool EventCharacter(SDL_Event* event);
  static bool EventNpc(SDL_Event* event);
  static bool EventHiredShop(SDL_Event* event);

 public:
  static bool Run();

  // 登记一次「等丢地回执」：服务端收到并处理过之后回 ServerCharacterDrop，
  // 客户端在回执到达前一直占着 cursor_hand_net_（不许再做别的背包操作）。
  static void BeginHandDropWait(const fbs::ClientCharacterDropT& request);

  static bool EventClickNpc(GameNpc npc);
  static bool Event(SDL_Event* event);
  // 丢弃确认链的下一条（NoticeUiSystem 的 OK 回调）；普通情况由
  // EventCursorHand 内部直接调用。
  static void ContinueHandDrop();
};

}  // namespace sdlms
