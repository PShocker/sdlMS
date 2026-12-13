#include "src/client/system/render/backgrnd_render_system.h"

#include "src/client/game/frame_anim.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/window/window.h"
#include "src/common/wz/wz_resource.h"
#include "src/common/wz/wz_value.h"

#include <SDL3/SDL_render.h>
#include <wz/Property.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace sdlms {

namespace {

// 滚动背景的移动速度：每个周期 100px，周期 = 20000 / |speed| ms
// （maplegd MapBackground.SCROLL_PERIOD_MS / SCROLL_DISTANCE）。
constexpr int32_t kScrollPeriodMs = 20000;
constexpr int32_t kScrollDistance = 100;

int32_t ScrollOffset(int32_t speed, uint64_t start_ms) {
  if (speed == 0) {
    return 0;
  }
  int32_t period_ms = kScrollPeriodMs / std::abs(speed);
  if (period_ms <= 0) {
    return 0;
  }
  uint64_t now = Window::dt_time_;
  uint64_t elapsed = now >= start_ms ? now - start_ms : 0;
  int32_t periods = static_cast<int32_t>(elapsed / period_ms);
  int32_t step = (speed > 0 ? 1 : -1) * kScrollDistance;
  int32_t remainder =
      static_cast<int32_t>(elapsed - static_cast<uint64_t>(periods * period_ms));
  return -step + periods * step + step * remainder / period_ms;
}

bool TilesHorizontally(BackgrndType type) {
  return type == BackgrndType::kTiledHorizontal ||
         type == BackgrndType::kTiledBoth ||
         type == BackgrndType::kScrollingHorizontal ||
         type == BackgrndType::kScrollingVerticalTiledHorizontal ||
         type == BackgrndType::kScrollingHorizontalTiledVertical;
}

bool TilesVertically(BackgrndType type) {
  return type == BackgrndType::kTiledVertical ||
         type == BackgrndType::kTiledBoth ||
         type == BackgrndType::kScrollingVertical ||
         type == BackgrndType::kScrollingHorizontalTiledVertical ||
         type == BackgrndType::kScrollingVerticalTiledHorizontal;
}

bool ScrollsHorizontally(BackgrndType type) {
  return type == BackgrndType::kScrollingHorizontal ||
         type == BackgrndType::kScrollingHorizontalTiledVertical;
}

bool ScrollsVertically(BackgrndType type) {
  return type == BackgrndType::kScrollingVertical ||
         type == BackgrndType::kScrollingVerticalTiledHorizontal;
}

// 一条轴上背景左上角的坐标（maplegd MapBackground._axis_position）：
// 滚动轴固定在世界的 base 上并按速度移动；另一轴在滚动时按 (ratio+100)%
// 跟随中心；静止轴相对屏幕中心并叠加 ratio% 的视差。
int32_t AxisPosition(int32_t base, int32_t center, int32_t ratio,
                     bool scrolling, bool other_scrolling, uint64_t start_ms) {
  if (scrolling) {
    return base + ScrollOffset(ratio, start_ms);
  }
  if (other_scrolling) {
    return base + (ratio + 100) * center / 100;
  }
  return center + base + ratio * center / 100;
}

// 一条轴上要画的平铺坐标（maplegd _tile_positions）：从视图起点向前对齐
// period 网格，铺满整屏。
std::vector<int32_t> TilePositions(int32_t start, int32_t period,
                                   int32_t view_start, int32_t view_size,
                                   bool tiled) {
  std::vector<int32_t> positions;
  if (!tiled || period <= 0) {
    positions.push_back(start);
    return positions;
  }
  int32_t offset = (view_start - start) % period;
  if (offset < 0) {
    offset += period;
  }
  int32_t first = view_start - offset;
  for (int32_t at = first; at < view_start + view_size; at += period) {
    positions.push_back(at);
  }
  return positions;
}

}  // namespace

bool BackgrndRenderSystem::Render(GameBackgrnd& g_backgrnd) {
  auto* art = WzResource::LoadMapAsset(g_backgrnd.path);
  if (art == nullptr) {
    return false;
  }
  auto* frame = g_backgrnd.animated
                    ? WzGetFrame(art, g_backgrnd.ani_index)
                    : WzResolveFrame(art);
  if (frame == nullptr) {
    return false;
  }
  auto* texture = WzResource::LoadTexture(frame);
  if (texture == nullptr) {
    return false;
  }
  auto origin = SDL_FPoint{};
  if (auto* origin_node = frame->get_child(u"origin");
      origin_node != nullptr && origin_node->type == wz::Type::Vector2D) {
    auto v = static_cast<wz::Property<wz::WzVec2D>*>(origin_node)->get();
    origin = SDL_FPoint{static_cast<float>(v.x), static_cast<float>(v.y)};
  }

  const int32_t width = texture->w;
  const int32_t height = texture->h;
  const int32_t period_x = g_backgrnd.cx > 0 ? g_backgrnd.cx : width;
  const int32_t period_y = g_backgrnd.cy > 0 ? g_backgrnd.cy : height;

  auto& camera = CameraGameInstance::camera_;
  const int32_t view_left = static_cast<int32_t>(camera.x);
  const int32_t view_top = static_cast<int32_t>(camera.y);
  const int32_t view_width = static_cast<int32_t>(camera.w);
  const int32_t view_height = static_cast<int32_t>(camera.h);
  const int32_t center_x = view_left + view_width / 2;
  const int32_t center_y = view_top + view_height / 2;

  // 透明度和帧的 a0/a1 一起算：先按 255 - a 压低 a0/a1，再整体乘 a/255
  // （maplegd _draw 的 lowered + 节点 modulate.a）。
  const int32_t lowered = 255 - g_backgrnd.alpha;
  int32_t frame_alpha = 255;
  if (g_backgrnd.animated) {
    frame_alpha = FrameAlpha(art, g_backgrnd.ani_index, g_backgrnd.ani_time,
                             lowered);
  } else {
    // 静态背景的帧就是画布节点本身，进度固定 0（只取 a0）。
    frame_alpha = FrameNodeAlpha(frame, 0.0f, lowered);
  }
  const int32_t alpha_mod = std::clamp(
      static_cast<int32_t>(std::lround(static_cast<double>(frame_alpha) *
                                       g_backgrnd.alpha / 255.0)),
      0, 255);
  if (alpha_mod == 0) {
    return true;
  }

  // 镜像时以 origin 为轴：左边缘是 x + origin.x − width（map-rendering.md 9a）。
  int32_t base_x = g_backgrnd.x - static_cast<int32_t>(origin.x);
  if (g_backgrnd.flipped) {
    base_x = g_backgrnd.x + static_cast<int32_t>(origin.x) - width;
  }
  int32_t base_y = g_backgrnd.y - static_cast<int32_t>(origin.y);

  const bool scrolls_x = ScrollsHorizontally(g_backgrnd.type);
  const bool scrolls_y = ScrollsVertically(g_backgrnd.type);

  int32_t left = AxisPosition(base_x, center_x, g_backgrnd.rx, scrolls_x,
                              scrolls_y, g_backgrnd.start_time);
  int32_t top = AxisPosition(base_y, center_y, g_backgrnd.ry, scrolls_y,
                             scrolls_x, g_backgrnd.start_time);

  if (g_backgrnd.flow) {
    int32_t speed =
        g_backgrnd.flow_x != 0 ? g_backgrnd.flow_x : g_backgrnd.flow_y;
    if (g_backgrnd.flow_x != 0) {
      left += ScrollOffset(speed, g_backgrnd.start_time);
    }
    if (g_backgrnd.flow_y != 0) {
      top += ScrollOffset(speed, g_backgrnd.start_time);
    }
  }

  // 首帧的运动宏。
  const uint64_t elapsed = Window::dt_time_ >= g_backgrnd.start_time
                               ? Window::dt_time_ - g_backgrnd.start_time
                               : 0;
  auto motion = MotionOffset(g_backgrnd.move.type, g_backgrnd.move.w,
                             g_backgrnd.move.h, g_backgrnd.move.p, elapsed);
  left += static_cast<int32_t>(motion.x);
  top += static_cast<int32_t>(motion.y);

  SDL_FRect screen{0.0f, 0.0f, static_cast<float>(view_width),
                   static_cast<float>(view_height)};
  SDL_SetTextureAlphaMod(texture, static_cast<uint8_t>(alpha_mod));
  SDL_SetTextureBlendMode(
      texture,
      g_backgrnd.blending ? SDL_BLENDMODE_ADD : SDL_BLENDMODE_BLEND);

  const auto columns = TilePositions(left, period_x, view_left, view_width,
                                     TilesHorizontally(g_backgrnd.type));
  const auto rows = TilePositions(top, period_y, view_top, view_height,
                                  TilesVertically(g_backgrnd.type));
  for (int32_t row : rows) {
    for (int32_t column : columns) {
      SDL_FRect dst = {
          .x = static_cast<float>(column - view_left),
          .y = static_cast<float>(row - view_top),
          .w = static_cast<float>(width),
          .h = static_cast<float>(height),
      };
      if (!SDL_HasRectIntersectionFloat(&dst, &screen)) {
        continue;
      }
      Window::RenderRotated(texture, nullptr, &dst, 0, nullptr,
                            g_backgrnd.flipped ? SDL_FLIP_HORIZONTAL
                                               : SDL_FLIP_NONE);
    }
  }

  SDL_SetTextureAlphaMod(texture, 255);
  SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
  return true;
}

}  // namespace sdlms
