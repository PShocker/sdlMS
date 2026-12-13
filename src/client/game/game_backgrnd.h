#pragma once

#include "src/client/game/game_obj.h"

#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <string>

namespace sdlms {

// 背景的重复 / 滚动方式（WZ "type"）。取值和 maplegd 的
// BackgroundData.Type 一一对应（decomp/spec/map-rendering.md 8-9）。
enum class BackgrndType : int32_t {
  kSingle = 0,
  kTiledHorizontal = 1,
  kTiledVertical = 2,
  kTiledBoth = 3,
  kScrollingHorizontal = 4,
  kScrollingVertical = 5,
  kScrollingHorizontalTiledVertical = 6,
  kScrollingVerticalTiledHorizontal = 7,
};

struct GameBackgrnd {
  std::u16string path;
  int32_t id = 0;

  // WZ 摆放与视差（x/y 是背景坐标，rx/ry 是相对屏幕中心的百分比）。
  int32_t x = 0;
  int32_t y = 0;
  int32_t rx = 0;
  int32_t ry = 0;
  // 平铺间隔；0 表示用 sprite 自身尺寸（渲染时解析）。
  int32_t cx = 0;
  int32_t cy = 0;

  BackgrndType type = BackgrndType::kSingle;
  // WZ "a"：0-255 的整体透明度。
  int32_t alpha = 255;
  // WZ "front"：画在地图前面。
  bool front = false;
  // WZ "f"：水平镜像（以 origin 为轴）。
  bool flipped = false;

  // WZ flowX / flowY：存在即 flow（即使是 0），保留 type 的视差并额外滚动。
  bool flow = false;
  int32_t flow_x = 0;
  int32_t flow_y = 0;

  // "ani" 背景的帧动画（规则同 maplegd SpriteAnimationPlayer）。
  bool animated = false;
  bool blending = false;
  bool looping = true;
  uint8_t loop_from = 0;
  bool zigzag = false;
  int8_t ani_step = 1;
  uint32_t ani_index = 0;
  uint32_t ani_time = 0;
  uint8_t ani_count = 0;

  // 首帧的运动宏（Florina 的海鸥、登录画面的鸟等会上下浮动）。
  GameObjMove move;
  // 进入地图的时刻：滚动与运动宏的相位起点（maplegd _start_ms）。
  uint64_t start_time = 0;
};

}  // namespace sdlms
