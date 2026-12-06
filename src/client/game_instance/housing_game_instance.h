#pragma once

#include <cstdint>

namespace sdlms {

// 房屋系统状态（参考 Maple.GD server_housing.gd）。
// 本地数据只有弓箭手村的房屋地图 088000000；废弃都市的房屋地图缺失。
struct HousingGameInstance {
  // 拥有房屋的城镇：0 = 没有，1 = 弓箭手村。
  static inline uint32_t house_town_ = 0;
};

}  // namespace sdlms
