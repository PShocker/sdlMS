#pragma once

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>

#include <optional>

namespace sdlms {

// 095 CUIPartyHP：组队时列出所有队员的 HP 条窗口。
// 素材全部来自 UI/PartyHP.img（九宫格背景 + GaugeBar/bar,gauge,graduation）。
// 和 UserList.img 的组队管理界面（UserListUiSystem）是两套不同的 UI：
//   - PartyHpUiSystem：看血量
//   - UserListUiSystem  ：管理（邀请/踢人/创建队伍）
class PartyHpUiSystem {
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

  static inline SDL_FPoint pos_ = {10.0f, 130.0f};
  static inline std::optional<SDL_FPoint> drag_;
};

}  // namespace sdlms
