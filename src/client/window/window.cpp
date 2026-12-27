#include "src/client/window/window.h"

#include "src/server/server_main.h"

#include <SDL3/SDL_render.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace sdlms {

namespace {

// 绘制位置取整到像素：亚像素位置会让 NEAREST 采样下的像素图忽宽忽窄、文字发虚。
SDL_FRect SnapPos(const SDL_FRect& rect) {
  SDL_FRect out = rect;
  out.x = std::floor(out.x);
  out.y = std::floor(out.y);
  return out;
}

}  // namespace

void Window::Create(const char* title, uint32_t logic_w, uint32_t logic_h,
                    uint32_t window_w, uint32_t window_h) {
  // hint
  SDL_SetHint(SDL_HINT_IME_IMPLEMENTED_UI, "composition");
  SDL_SetHint(SDL_HINT_MAIN_CALLBACK_RATE, "60");

  auto result = SDL_Init(SDL_INIT_AUDIO | SDL_INIT_VIDEO);
  if (result == false) {
    std::abort();
  }
  // 设置窗口分辨率
  win_ = SDL_CreateWindow(title, window_w, window_h, 0);
  if (!win_) {
    std::abort();
  }
  renderer_ = SDL_CreateRenderer(win_, SDL_GPU_RENDERER);
  SDL_SetDefaultTextureScaleMode(renderer_, SDL_SCALEMODE_NEAREST);
  // 选项默认 V-Sync 开（maplegd GameOptions.VSYNC 默认 1）。
  SDL_SetRenderVSync(renderer_, 1);
  // 设置缩放,实际分辨率最好是窗口分辨率的整数倍
  auto logical_mode = SDL_LOGICAL_PRESENTATION_STRETCH;
  SDL_SetRenderLogicalPresentation(renderer_, logic_w, logic_h, logical_mode);
  logic_w_ = static_cast<int32_t>(logic_w);
  logic_h_ = static_cast<int32_t>(logic_h);
}

void Window::SetVSync(bool on) {
  if (renderer_ == nullptr || vsync_ == on) {
    return;
  }
  vsync_ = on;
  SDL_SetRenderVSync(renderer_, on ? 1 : 0);
}

void Window::SetFullscreen(bool on) {
  if (win_ == nullptr || renderer_ == nullptr || fullscreen_ == on) {
    return;
  }
  fullscreen_ = on;
  if (on) {
    // 桌面全屏：不切换显示模式，分辨率仍由逻辑呈现缩放。
    SDL_SetWindowFullscreenMode(win_, nullptr);
    SDL_SetWindowFullscreen(win_, true);
  } else {
    SDL_SetWindowFullscreen(win_, false);
    SDL_SetWindowSize(win_, logic_w_, logic_h_);
    SDL_SetWindowPosition(win_, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
  }
  SDL_SetRenderLogicalPresentation(renderer_, logic_w_, logic_h_,
                                   SDL_LOGICAL_PRESENTATION_STRETCH);
}

// 切换画面分辨率：窗口客户区就是 w x h（画面 1:1，不缩放）。窗口（含边框）
// 放得下就居中，放不下就把客户区贴到屏幕左上角（标题栏落到屏幕外），
// 1920x1080 在 1920x1080 屏上因此正好铺满整屏。
// SDL 的窗口坐标指客户区，这里的位置就是客户区左上角。
void Window::SetResolution(int32_t w, int32_t h) {
  if (win_ == nullptr || renderer_ == nullptr || w <= 0 || h <= 0) {
    return;
  }
  if (w == logic_w_ && h == logic_h_) {
    return;
  }
  logic_w_ = w;
  logic_h_ = h;

  // 全屏时窗口大小由显示器决定，只换逻辑呈现的分辨率。
  if (!fullscreen_) {
    SDL_SetWindowSize(win_, w, h);

    const auto display = SDL_GetDisplayForWindow(win_);
    SDL_Rect bounds{0, 0, w, h};
    if (display == 0 || !SDL_GetDisplayBounds(display, &bounds)) {
      bounds = {0, 0, w, h};
    }
    int top = 0;
    int left = 0;
    int bottom = 0;
    int right = 0;
    SDL_GetWindowBordersSize(win_, &top, &left, &bottom, &right);
    const int outer_w = w + left + right;
    const int outer_h = h + top + bottom;
    const int pos_x = outer_w <= bounds.w
                          ? bounds.x + (bounds.w - outer_w) / 2 + left
                          : bounds.x;
    const int pos_y = outer_h <= bounds.h
                          ? bounds.y + (bounds.h - outer_h) / 2 + top
                          : bounds.y;
    SDL_SetWindowPosition(win_, pos_x, pos_y);
  }

  SDL_SetRenderLogicalPresentation(renderer_, w, h,
                                   SDL_LOGICAL_PRESENTATION_STRETCH);
}

void Window::Render(SDL_Texture* texture, const SDL_FRect* src,
                    const SDL_FRect* dst) {
  if (texture == nullptr) {
    return;
  }
  if (dst == nullptr) {
    SDL_RenderTexture(renderer_, texture, src, nullptr);
    return;
  }
  const SDL_FRect snapped = SnapPos(*dst);
  SDL_RenderTexture(renderer_, texture, src, &snapped);
}

void Window::RenderTiled(SDL_Texture* texture, const SDL_FRect* src,
                         float scale, const SDL_FRect* dst) {
  if (texture == nullptr) {
    return;
  }
  if (dst == nullptr) {
    SDL_RenderTextureTiled(renderer_, texture, src, scale, nullptr);
    return;
  }
  const SDL_FRect snapped = SnapPos(*dst);
  SDL_RenderTextureTiled(renderer_, texture, src, scale, &snapped);
}

void Window::RenderRotated(SDL_Texture* texture, const SDL_FRect* src,
                           const SDL_FRect* dst, double angle,
                           const SDL_FPoint* center, SDL_FlipMode flip) {
  if (texture == nullptr) {
    return;
  }
  if (dst == nullptr) {
    SDL_RenderTextureRotated(renderer_, texture, src, nullptr, angle, center,
                             flip);
    return;
  }
  const SDL_FRect snapped = SnapPos(*dst);
  SDL_RenderTextureRotated(renderer_, texture, src, &snapped, angle, center,
                           flip);
}

void Window::FillRect(const SDL_FRect* rect) {
  if (rect == nullptr) {
    return;
  }
  const SDL_FRect snapped = SnapPos(*rect);
  SDL_RenderFillRect(renderer_, &snapped);
}

void Window::FillRects(const SDL_FRect* rects, int count) {
  if (rects == nullptr || count <= 0) {
    return;
  }
  std::vector<SDL_FRect> snapped;
  snapped.reserve(static_cast<size_t>(count));
  for (int i = 0; i < count; ++i) {
    snapped.push_back(SnapPos(rects[i]));
  }
  SDL_RenderFillRects(renderer_, snapped.data(), count);
}

void Window::DrawRect(const SDL_FRect* rect) {
  if (rect == nullptr) {
    return;
  }
  const SDL_FRect snapped = SnapPos(*rect);
  SDL_RenderRect(renderer_, &snapped);
}

void Window::DrawLine(float x1, float y1, float x2, float y2) {
  SDL_RenderLine(renderer_, std::floor(x1), std::floor(y1), std::floor(x2),
                 std::floor(y2));
}

void Window::Tick() {
  dt_last_ = dt_now_;
  dt_now_ = SDL_GetTicks();
  delta_time_ = dt_now_ - dt_last_;
  focused_ = (SDL_GetWindowFlags(win_) & SDL_WINDOW_INPUT_FOCUS) != 0;
  if (ServerMain::host_) {
    dt_time_ = std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::system_clock::now().time_since_epoch())
                   .count();
  } else {
    dt_time_ = dt_time_base_ + (dt_now_ - dt_time_end_);
  }
}

void Window::Clear() {
  // SDL 的绘制颜色是全局状态：清屏前先恢复默认黑色，避免上一帧留下的
  // 自定义颜色（武器/特效/地图等）泄到下一帧的底色上。
  SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
  SDL_RenderClear(renderer_);
}

void Window::Update() {
  pre_mouse_state_ = mouse_state_;
  float mouse_x = 0.0f;
  float mouse_y = 0.0f;
  // SDL_GetMouseState 的坐标是相对于“当前鼠标焦点窗口”的。日志窗口在
  // 主窗口上方时不能让同一套坐标落到游戏里，否则悬停/点击会错误命中
  // 主窗口底下同位置的 UI 或人物。鼠标不在主窗口时把游戏鼠标状态设为
  // 屏幕外，并显式显示系统指针供操作日志窗口。
  if (SDL_GetMouseFocus() == win_) {
    mouse_state_ = SDL_GetMouseState(&mouse_x, &mouse_y);
    if (SDL_CursorVisible()) {
      SDL_HideCursor();
    }
    // 窗口大小和画面分辨率不同时，光标也要换算到画面坐标，UI 命中测试才对得上。
    if (!SDL_RenderCoordinatesFromWindow(renderer_, mouse_x, mouse_y,
                                         &mouse_pos_.x, &mouse_pos_.y)) {
      mouse_pos_ = {mouse_x, mouse_y};
    }
  } else {
    mouse_state_ = 0;
    mouse_pos_ = kOutsideMousePos;
    if (!SDL_CursorVisible()) {
      SDL_ShowCursor();
    }
  }
  SDL_RenderPresent(renderer_);
}

}  // namespace sdlms
