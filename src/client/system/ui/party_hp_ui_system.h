#pragma once

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <optional>

namespace sdlms {

// 组队 HP 窗口（095 CUIPartyHP，maplegd 的 PartyHpWindow）。
// 版式照 maplegd（src/ui/party_hp_window.gd）：
//   宽 = max(150, 最宽名字 + 100)，高 = 成员数 × 17 + 5，首次出现在右下角 (W-174, H-218)；
//   行内：名字 (22,5)、队长图标 (4,4)、队员图标 (8,8)、
//   血条 (W-72,8) 63x7、填充同位置最多 64 宽、外框 (W-75,5) 69x13；
//   九宫格：左边 5、右边 144、上下各 7。
// 和 UserList.img 的组队管理界面（UserListUiSystem）是两套不同的 UI：
//   - PartyHpUiSystem：看血量
//   - UserListUiSystem  ：管理（邀请/踢人/创建队伍）
class PartyHpUiSystem {
  friend class WindowPositionMemory;
 public:
  static bool Render();
  static bool Event(SDL_Event* event);

  // 点击窗口时置顶（放到光标渲染之前）
  static void EventTop();
  static void Open();
  static void Close();
  static void Toggle();

  // 窗口内容区尺寸（按成员数和最长名字算）
  static SDL_FPoint LoadWh();

  static inline SDL_FPoint pos_;
  // 是否已经按 maplegd 的右下角规则摆过位置（之后保持不动，只跟着拖拽）
  static inline bool placed_ = false;
  static inline std::optional<SDL_FPoint> drag_;
};

}  // namespace sdlms
