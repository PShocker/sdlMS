#pragma once

#include <cstdint>

namespace sdlms {

struct GameGauge {
  float hp_percent;
  float hp_percent_now;
  // 095 m_tLastHitted：普通怪血条在最后受击 5 秒后隐藏。
  uint64_t last_hit = 0;
};

}  // namespace sdlms
