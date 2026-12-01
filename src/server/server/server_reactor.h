#pragma once

#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <string>
#include <vector>

namespace sdlms {

struct ServerReactorState {
  std::u16string id;
  uint32_t index;

  SDL_FPoint pos;

  uint8_t state;
  uint64_t hit_cd;
  uint64_t hit_time = 0;

  uint64_t revive = 0;    // 破碎后的复活时间戳（UINT64_MAX = 永不复活）
  uint64_t respawn = 0;  // 刷新间隔 ms（地图数据 reactorTime，0 表示不复活）
};

}  // namespace sdlms
