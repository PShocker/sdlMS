#pragma once

#include <SDL3/SDL_rect.h>

#include <optional>

namespace sdlms {

// 窗口位置记录（只在内存里，不写本地存档）：窗口拖到某处后关掉再打开，
// 会回到上次的位置。key 用窗口的 Render 函数地址（每个窗口唯一，重开、
// 换图都不变）。不落盘：重启游戏后还是各窗口的默认位置。
// Drag 同时实现 maplegd WindowPlacement.drag 的吸附：先吸附到其他
// 可见窗口（外边贴合、边缘对齐），再吸附屏幕边缘；离抓取点超过 15px
// 就放弃该轴的吸附。
class WindowPositionMemory {
 public:
  using WindowKey = bool (*)();
  // 取这个窗口上次的位置，并夹进当前屏幕；没记录过返回空。
  static std::optional<SDL_FPoint> Load(WindowKey window, float w, float h);
  static void Save(WindowKey window, SDL_FPoint pos);
  // 拖动一步：target 是未吸附的光标目标位置，返回吸附并按屏幕夹紧后的位置。
  static SDL_FPoint Drag(WindowKey window, SDL_FPoint target, float w, float h);
  static void Clear();
};

}  // namespace sdlms
