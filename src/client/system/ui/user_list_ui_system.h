#pragma once

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

// 好友/组队列表窗口（UI/UserList.img，maplegd 的 UserListWindow）：
// 「MAPLE SOCIAL」标题、Buddy / Party / Blacklist 三个页签，每页自带底部面板和按钮。
// 版式常量全部照 maplegd（src/ui/user_list_window.gd、src/ui/buddy_tab.gd）。
class UserListUiSystem {
  friend class WindowPositionMemory;
 private:
  static void RenderBackgrnd(float x, float y, float w, float h);

  static void EventTop();
  static void EventDragStart(SDL_Event* event);
  static void EventDragEnd();
  static void EventDragMove(SDL_Event* event);

  static void EventButtonLeave();

  static SDL_FPoint LoadWh();

  static inline std::optional<SDL_FPoint> drag_;

 public:
  static inline SDL_FPoint pos_;
  // 是否已经按 maplegd 的 USER_LIST_POSITION 摆过位置（之后保持在玩家拖到
  // 的地方，和 maplegd MapleWindow.placed 一样）。
  static inline bool placed_ = false;
  // 组队系统消息（095 CHATLOG_ADD 的组队提示）。
  static inline std::vector<std::u16string> chat_log_;

  // Display HP：勾选时显示队友头顶血条（maplegd 只在队伍里可见）
  static inline bool show_hp_ = true;
  // 捡取模式：true=All，false=Party Leader（maplegd Parties.LOOT_ALL / LOOT_LEADER）
  static inline bool pickup_all_ = true;
  // 0=Buddy 1=Party 2=Blacklist（页签槽位 0 / 1 / 3）
  static inline int active_tab_ = 1;
  // 正在按下的按钮名（用于 pressed 帧），空 = 没有
  static inline std::u16string pressed_;
  // 按下按钮时所在的页签：松开时按同一页的按钮命中判断，按下后切页不会误触发
  static inline int pressed_tab_ = 1;
  // 关闭按钮是否处于按下状态（用于 pressed 帧）
  static inline bool close_pressed_ = false;
  // Display HP 复选框按下后要在松开时（仍在框上）才切换（maplegd UiCheckBox）。
  static inline bool show_hp_pressed_ = false;
  // 当前选中的队伍成员行（-1 = 没选）
  static inline int selected_ = -1;
  // 当前选中的好友行（-1 = 没选）
  static inline int buddy_selected_ = -1;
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
