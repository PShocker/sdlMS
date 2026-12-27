#pragma once

#include <SDL3/SDL_events.h>

namespace sdlms {

// GUI 子系统下的内存日志窗口：接管 SDL_Log 的输出，同时保留原来的
// OutputDebugString 输出。不写磁盘，PrtSc 显示/隐藏独立的 SDL 工具窗口。
class DebugLogWindow {
 public:
  static void Init();
  static void Render();
  // 返回 true 表示事件属于日志窗口或 PrtSc，已消费，不能再交给游戏 UI。
  static bool HandleEvent(const SDL_Event& event);
  static void Toggle();
};

}  // namespace sdlms
