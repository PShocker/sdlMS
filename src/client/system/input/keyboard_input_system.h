#pragma once

#include <SDL3/SDL_events.h>

namespace sdlms {

class KeyboardInputSystem {
 public:
  static bool Event(SDL_Event* event);
  static void Reset();
  // 模态框打开时用 std::erase 把 Event 从 System::event_systems_ 里摘掉，
  // 关窗时用这个恢复：插回场景基础表里的原位（CursorLogicSystem::Event 之后、
  // MiniRoomBalloonUiSystem::Event 之前）。不要用 push_back —— Event 对所有
  // 事件都返回 false，被挤到队尾后排在它后面的处理器就再也收不到事件了。
  // 已经在列表里时什么也不做。
  static void Restore();
};

}  // namespace sdlms
