#pragma once

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

// 组队信息窗口（095 CUIPartyHP）：左上常驻，成员名 + 等级 + HP 条。
class UserListUiSystem {
 private:
  static void RenderBackgrnd(float x, float y, float w, float h);
  static void RenderMembers();
  static void RenderButtons();

  static void EventTop();
  static void EventDragStart(SDL_Event* event);
  static void EventDragEnd();
  static void EventDragMove(SDL_Event* event);

  static void EventButtonLeave();

  static SDL_FPoint LoadWh();

  static inline std::optional<SDL_FPoint> drag_;

 public:
  static inline SDL_FPoint pos_;
  // 组队系统消息（095 CHATLOG_ADD 的组队提示）。
  static inline std::vector<std::u16string> chat_log_;

  // Display HP：勾选时显示队友头顶血条
  static inline bool show_hp_ = true;
  // 捡取模式：true=All，false=Leader
  static inline bool pickup_all_ = true;
  // 0=Buddy 1=Party 2=Blacklist
  static inline int active_tab_ = 1;
  // 正在按下的按钮名（用于 pressed 帧）
  static inline const char16_t* pressed_ = nullptr;
  // 关闭按钮是否处于按下状态（用于 pressed 帧）
  static inline bool close_pressed_ = false;
  // 当前选中的成员行（-1 = 没选）
  static inline int selected_ = -1;
  // 列表滚动位置（顶部行号）
  static inline int scroll_ = 0;
  static void Open();
  static void Close();

  static bool Render();
  static bool Event(SDL_Event* event);

  static bool CursorIn();

  static void Toggle();
  // 按 tab 打开（0=Buddy 1=Party 2=Blacklist）；已打开时切页不关闭
  static void ToggleTab(int tab);
  // 快捷键：Buddy 键默认切到页签 0，Party 键切到页签 1
  static void BuddyKey() { ToggleTab(0); }
  static void PartyKey() { ToggleTab(1); }
};

}  // namespace sdlms