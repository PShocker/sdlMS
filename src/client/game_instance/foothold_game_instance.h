#pragma once

#include "src/client/game/game_foothold.h"

#include <wz/Node.h>

#include <cstdint>
#include <flat_map>
#include <vector>

namespace sdlms {

class FootholdGameInstance {
 public:
  // [param group_order]：WZ 存储序里 foothold group 的首次出现顺序
  // （maplegd PhysicalSpace.group_order，飞行怪巡游用），可为 null。
  static std::flat_map<int32_t, GameFoothold> Load(
      uint32_t map_id, std::vector<int32_t>* group_order = nullptr);
  static std::flat_map<int32_t, GameFoothold> Load(
      wz::Node* node, std::vector<int32_t>* group_order = nullptr);
  static inline std::flat_map<int32_t, GameFoothold> data_;
};

}  // namespace sdlms
