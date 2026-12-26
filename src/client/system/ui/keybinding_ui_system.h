#pragma once

#include "src/client/system/ui/component/ui_component.h"
#include "src/client/game/game_input.h"

#include <SDL3/SDL_events.h>

#include <cstdint>
#include <array>
#include <optional>
#include <vector>

namespace sdlms {

class KeybindingUiSystem : public UiComponentHost<KeybindingUiSystem> {
  friend class WindowPositionMemory;
 private:
  static bool RenderInfo();

  static void RenderBackgrnd();
  static void RenderBackgrnd2();
  // 当前键位预设的按钮画 checked 状态。
  static void RenderPresetChecked();
  static void RenderBackgrndKey();
  static void RenderRemainKey();
  static SDL_FPoint LoadWh();
  static void EventTop();
  static void EventDragStart(SDL_Event* event);
  static void EventDragEnd();
  static void EventDragMove(SDL_Event* event);

  static void EventMotionBtAudio(SDL_Event* event);

  static void EventMotion(SDL_Event* event);

  static void EventButtonClose();
  static void EventButtonDefault();
  static void EventButtonDelete();
  static void EventButtonQuickSlot();
  static void EventButtonPrePage1();
  static void EventButtonPrePage2();
  static void EventButtonPrePage3();
  static void EventButtonSave();
  static void EventButtonUndo();

  // 当前编辑内容和打开时比有没有改动。
  static bool IsChanged();
  // 切换键位预设（1/2/3 按钮）：有改动先问要不要保存当前预设。
  static void SwitchPreset(int preset);
  // 切换后给一条系统提示（切到空预设时另外说明）。
  static void AnnouncePreset();
  // 关闭并保留改动（顺手落盘），/ 关闭并回滚。
  static void CloseKeep();
  static void CloseRevert();

  static void EventBackgrndKey();
  static void EventRemainKey();
  static bool EventCancelHand();

  static bool EventUI(SDL_Event* event);

  static inline std::optional<SDL_FPoint> drag_;
  static inline uint8_t active_tab_;

  // 打开窗口时的快捷栏设置：Default 对话框会连快捷栏按键一起换，
  // CANCEL / 回滚时要还原（maplegd 的改动随 CONFIRM 生效）。
  static inline std::array<int, 12> quick_slots_bak_{};
  static inline bool quick_three_rows_bak_ = false;


 public:
  static UIComponents& GetComponent();
  static inline SDL_FPoint pos_;

  static void Open();
  static void Close();
  // 登录界面选择角色后清空上一角色残留的界面状态。
  static void Reset();

  static bool Render();
  static bool Event(SDL_Event* event);

  static bool CursorIn();

  static void Toggle();
};

}  // namespace sdlms
