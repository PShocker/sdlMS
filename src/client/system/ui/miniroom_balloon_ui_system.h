#pragma once

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace sdlms {

// 小游戏房间气泡（095 CChatBalloon::MakeMiniRoomBalloon）：
// 房间存在时，房主头顶挂一个 UI/MiniRoomBalloon.img 气泡，
// 同地图的其他客户端也能看到（服务端用 step 20 广播房间列表）。
class MiniRoomBalloonUiSystem {
 public:
  struct Balloon {
    int type = 0;   // 0=五子棋 1=配对卡
    int cur = 1;    // 当前人数
    int max = 2;    // 最大人数
    bool priv = false;
    std::u16string title;  // 房间名（建房时输入，气泡顶部显示）
  };

  // client_id -> 房间信息
  static inline std::map<uint64_t, Balloon> balloons_;

  // 服务端广播（step 20）解析：每 5 个 uint16 一条（4 个 id 分片 + 1 个元数据）。
  static void ApplyPacket(const std::vector<uint16_t>& chat);

  // 地图层渲染：每个房间气泡画在房主头顶。
  static bool Render();

  // 点击别人房主头顶的气泡 = 请求进房（发 step 0，服务端会按“同图同类型”安排进房）。
  static bool Event(SDL_Event* event);

  // 气泡屏幕矩形（渲染与点击共用）。
  static SDL_FRect BalloonRect(const Balloon& info, const SDL_FPoint& screen_pos);
};

}  // namespace sdlms
