#pragma once

#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <string>

namespace sdlms {

struct GamePortal {
  int32_t tm = 0;
  int32_t pt = 0;
  std::u16string pn;  // portal_name
  std::u16string tn;  // portal_goal
  // 095 pt7/pt8 脚本门（tm=999999999）：WZ 的 script 字段指定脚本名，
  // 按上键触发（HandleUpKeyDown → 服务端按 script 找脚本）。
  std::u16string script;
  // WZ 的 hideTooltip：小地图上悬停这个传送门时不显示目标地图名的提示。
  bool hide_tooltip = false;

  std::u16string path;
  std::u16string path2;

  SDL_FPoint pos;
  int64_t z;
  // 传送门
  uint32_t ani_index = 0;
  uint32_t ani_time;
};

}  // namespace sdlms
