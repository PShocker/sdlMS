#pragma once

#include "src/common/wz/wz_value.h"

#include <wz/Node.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include "SDL3/SDL_rect.h"

namespace sdlms {

// maplegd SpriteAnimationPlayer 的帧推进 / 透明度计算，地图物件（obj）和
// 地图背景（back 的 ani）共用同一套规则：
//   * 帧 delay 缺省 120ms（OBJECT_DELAY_MS），WZ 里可能是 Int 也可能是
//     String（"150"）；
//   * repeat = -1 只播一次并停在最后一帧，>= 0 从该帧循环，其它值从 0 循环；
//   * zigzag 来回播；
//   * a0 → a1 在整帧时长里线性过渡，a1 缺省等于 a0，a0 缺省 255；背景的
//     "a" 会先把 a0/a1 一起压低（lowered = 255 - a）。

constexpr int32_t kDefaultFrameDelayMs = 120;

inline int32_t FrameDelayMs(wz::Node* art, uint32_t index,
                            int32_t fallback = kDefaultFrameDelayMs) {
  auto* frame = WzGetFrame(art, index);
  int32_t delay =
      frame == nullptr ? fallback : WzGetInt(frame->get_child(u"delay"), fallback);
  return std::max<int32_t>(delay, 1);
}

// 推进 [index] / [time]。[step] 是 zigzag 的方向（调用方保存）。
inline void AdvanceFrame(wz::Node* art, uint32_t& index, uint32_t& time,
                         uint8_t count, bool looping, uint8_t loop_from,
                         bool zigzag, int8_t& step, uint32_t delta_ms) {
  if (count <= 1) {
    return;
  }
  int32_t delay = FrameDelayMs(art, index);
  time += delta_ms;
  int guard = 0;
  while (time >= static_cast<uint32_t>(delay) && guard++ < 128) {
    time -= static_cast<uint32_t>(delay);
    int32_t next = static_cast<int32_t>(index) + step;
    if (next >= count || next < 0) {
      if (!looping) {
        time = 0;
        break;
      }
      if (zigzag) {
        step = static_cast<int8_t>(-step);
        next = static_cast<int32_t>(index) + step;
      } else {
        next = loop_from;
      }
    }
    index = static_cast<uint32_t>(
        std::clamp<int32_t>(next, 0, static_cast<int32_t>(count) - 1));
    delay = FrameDelayMs(art, index);
  }
}

// 单个帧节点的 0..255 透明度（已按 lowered 压低）。没有 a0/a1 的帧恒定
// 不透明（maplegd get_frame_alpha）。
inline int32_t FrameNodeAlpha(wz::Node* frame, float progress,
                              int32_t lowered = 0) {
  if (frame == nullptr) {
    return 255;
  }
  auto* a0_node = frame->get_child(u"a0");
  auto* a1_node = frame->get_child(u"a1");
  if (a0_node == nullptr && a1_node == nullptr) {
    return 255;
  }
  int32_t a0 = WzGetInt(a0_node, 255);
  int32_t a1 = WzGetInt(a1_node, a0);
  float t = std::clamp(progress, 0.0f, 1.0f);
  float start = static_cast<float>(std::max(a0 - lowered, 0));
  float end = static_cast<float>(std::max(a1 - lowered, 0));
  int32_t alpha = static_cast<int32_t>(
      std::lround((start + (end - start) * t)));
  return std::clamp(alpha, 0, 255);
}

// 当前帧的 0..255 透明度：帧内按 a0 → a1 线性过渡。
inline int32_t FrameAlpha(wz::Node* art, uint32_t index, uint32_t time,
                          int32_t lowered = 0,
                          int32_t fallback_delay = kDefaultFrameDelayMs) {
  auto* frame = WzGetFrame(art, index);
  if (frame == nullptr) {
    return 255;
  }
  int32_t delay = FrameDelayMs(art, index, fallback_delay);
  return FrameNodeAlpha(frame,
                        static_cast<float>(time) / static_cast<float>(delay),
                        lowered);
}

// 读取帧首的运动宏（moveType/moveW/moveH/moveP/moveR/centerStart）。
inline void ReadFrameMotion(wz::Node* art, int32_t& type, int32_t& w, int32_t& h,
                            int32_t& p, int32_t& r, int32_t& center_start) {
  auto* first = WzGetFrame(art, 0);
  // 资源节点本身是 canvas 时它就是一帧。
  if (first == nullptr && art != nullptr && art->type == wz::Type::Canvas) {
    first = art;
  }
  type = first == nullptr ? -1 : WzGetInt(first->get_child(u"moveType"), -1);
  if (type < 0) {
    return;
  }
  w = first == nullptr ? 100 : WzGetInt(first->get_child(u"moveW"), 100);
  h = first == nullptr ? 100 : WzGetInt(first->get_child(u"moveH"), 100);
  p = first == nullptr ? 5000 : WzGetInt(first->get_child(u"moveP"), 5000);
  r = first == nullptr ? 0 : WzGetInt(first->get_child(u"moveR"), 0);
  center_start =
      first == nullptr ? 0 : WzGetInt(first->get_child(u"centerStart"), 0);
}

// maplegd MapObject.get_motion_offset：θ = 360° × (elapsed mod P) / P，
// 横向 W·cosθ、纵向 H·cosθ，椭圆再按 W 换算纵向（整数除法）。
inline SDL_FPoint MotionOffset(int32_t type, int32_t w, int32_t h, int32_t p,
                               uint64_t elapsed_ms) {
  constexpr float kTau = 6.283185307179586f;
  SDL_FPoint offset{0.0f, 0.0f};
  if (type <= 0 || p == 0) {
    return offset;
  }
  const int64_t period = p;
  const int64_t elapsed = static_cast<int64_t>(elapsed_ms);
  const int64_t remainder = ((elapsed % period) + period) % period;
  const float angle =
      kTau * static_cast<float>(remainder) / static_cast<float>(period);
  switch (type) {
    case 1:
      offset.x = std::round(static_cast<float>(w) * std::cos(angle));
      break;
    case 2:
      offset.y = std::round(static_cast<float>(h) * std::cos(angle));
      break;
    case 3: {
      const float across = std::round(static_cast<float>(w) * std::sin(angle));
      offset.y = w != 0 ? static_cast<float>(static_cast<int32_t>(
                              static_cast<float>(h) * across / static_cast<float>(w)))
                        : 0.0f;
      offset.x = std::round(static_cast<float>(w) * std::cos(angle));
      break;
    }
    default:
      break;
  }
  return offset;
}

}  // namespace sdlms
