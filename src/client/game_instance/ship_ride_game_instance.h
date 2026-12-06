#pragma once

// 天空之城航班（船内航行）。
//
// 本地数据有船内地图：
//   20000022  "During the Ride | To Orbis"（从魔法密林出发去天空之城）
//   20000023  "Cabin <To Orbis>"            （从天空之城出发去魔法密林）
// 但没有服务端的航班计时器。这里用一个客户端航行状态机实现：
// 买票/检票后进入船内地图，等待固定秒数后自动到达对岸车站。
// 中途被其它方式传送走时，航行状态会在到达检查时自动清除。

#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"

#include <cstdint>

namespace sdlms {

struct ShipRideGameInstance {
  static inline bool riding_ = false;
  static inline uint32_t ship_map_ = 0;
  static inline uint32_t dest_map_ = 0;
  static inline uint64_t arrive_ = 0;

  // 登船：传送到船内地图并开始计时。
  static void Board(uint32_t ship_map, uint32_t dest_map, int seconds) {
    ship_map_ = ship_map;
    dest_map_ = dest_map;
    arrive_ = Window::dt_now_ +
              static_cast<uint64_t>(std::max(1, seconds)) * 1000;
    riding_ = true;
    SceneSystemInstance::EnterPrepare(ship_map, u"sp", 0);
  }

  static void Clear() {
    riding_ = false;
    ship_map_ = 0;
    dest_map_ = 0;
    arrive_ = 0;
  }

  static bool Run() {
    if (!riding_) {
      return true;
    }
    // 玩家已经不在船内（换图/掉线重进等）：放弃本次航行。
    if (SceneSystemInstance::map_id_ != ship_map_) {
      Clear();
      return true;
    }
    if (Window::dt_now_ >= arrive_) {
      const uint32_t dest = dest_map_;
      Clear();
      SceneSystemInstance::EnterPrepare(dest, u"sp", 0);
    }
    return true;
  }
};

}  // namespace sdlms
