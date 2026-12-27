#pragma once

#include <SDL3/SDL.h>
#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <limits>

namespace sdlms {

class Window {
 public:
  static inline SDL_Window* win_;
  static inline SDL_Renderer* renderer_;

  // 画面（逻辑）分辨率：渲染和 UI 坐标都以它为准。窗口比它小时由 SDL 缩放，
  // 鼠标坐标经 SDL_RenderCoordinatesFromWindow / SDL_ConvertEventToRenderCoordinates
  // 换算回这个坐标系。
  static inline int32_t logic_w_ = 0;
  static inline int32_t logic_h_ = 0;

  static inline SDL_FPoint mouse_pos_;
  // 鼠标在别的窗口（例如调试日志窗口）时，把游戏侧坐标设为有限浮点数
  // 范围之外，所有按 mouse_pos_ 做的命中测试都会自然失效。
  static inline constexpr SDL_FPoint kOutsideMousePos{
      -std::numeric_limits<float>::max(),
      -std::numeric_limits<float>::max()};

  static inline SDL_MouseButtonFlags pre_mouse_state_;
  static inline SDL_MouseButtonFlags mouse_state_;
  static inline const bool* keyboard_state_ = SDL_GetKeyboardState(nullptr);

  // 窗口是否获得键盘焦点；失焦静音（Options 的 Sound 页）读取它。
  static inline bool focused_ = true;
  // 画面模式（maplegd MENU_PICTURE_MODE / pid 48）：隐藏 HUD 便于截图。
  static inline bool picture_mode_ = false;

  static inline uint64_t dt_now_ = 0;
  static inline uint64_t dt_last_ = 0;
  static inline int32_t delta_time_ = 0;

  static inline uint64_t dt_time_ = 0;
  static inline uint64_t dt_time_base_ = 0;
  static inline uint64_t dt_time_start_ = 0;
  static inline uint64_t dt_time_end_ = 0;

  static void Create(const char* title, uint32_t logic_w, uint32_t logic_h,
                     uint32_t window_w, uint32_t window_h);

  // 切换画面分辨率（Options 的 Resolution）：窗口按屏幕可用区域夹紧并居中，
  // 画面仍按 w x h 渲染；和当前逻辑分辨率相同则什么都不做。
  static void SetResolution(int32_t w, int32_t h);

  // maplegd apply_display：垂直同步与全屏（桌面全屏）。全屏时窗口大小不再
  // 跟着逻辑分辨率走，交给 SDL 的逻辑呈现拉伸。
  static void SetVSync(bool on);
  static void SetFullscreen(bool on);
  static inline bool vsync_ = true;
  static inline bool fullscreen_ = false;

  // ---- 素材绘制 ----
  // 所有贴图 / 矩形 / 线段的绘制都走这里：目标位置取整到像素（向下取整），
  // 避免亚像素采样让像素图和文字发虚。参数和对应的 SDL 函数一一对应。
  static void Render(SDL_Texture* texture, const SDL_FRect* src,
                     const SDL_FRect* dst);
  static void RenderTiled(SDL_Texture* texture, const SDL_FRect* src,
                          float scale, const SDL_FRect* dst);
  static void RenderRotated(SDL_Texture* texture, const SDL_FRect* src,
                            const SDL_FRect* dst, double angle,
                            const SDL_FPoint* center, SDL_FlipMode flip);
  static void FillRect(const SDL_FRect* rect);
  static void FillRects(const SDL_FRect* rects, int count);
  static void DrawRect(const SDL_FRect* rect);
  static void DrawLine(float x1, float y1, float x2, float y2);

  static void Tick();

  static void Clear();
  static void Update();
};

}  // namespace sdlms
