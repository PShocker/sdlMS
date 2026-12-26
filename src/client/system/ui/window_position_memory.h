#pragma once

#include <SDL3/SDL_rect.h>

#include <optional>

namespace sdlms {

// 窗口位置记录（只在内存里，不写本地存档）：窗口拖到某处后关掉再打开，
// 会回到上次的位置。key 用窗口的 Render 函数地址（每个窗口唯一，重开、
// 换图都不变）。不落盘：重启游戏后还是各窗口的默认位置。
class WindowPositionMemory {
 public:
  using WindowKey = bool (*)();
  // 取这个窗口上次的位置，并夹进当前屏幕；没记录过返回空。
  static std::optional<SDL_FPoint> Load(WindowKey window, float w, float h);
  static void Save(WindowKey window, SDL_FPoint pos);
  static void Clear();
};

}  // namespace sdlms
