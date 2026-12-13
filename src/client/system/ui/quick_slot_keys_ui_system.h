#pragma once

#include "src/client/system/ui/component/ui_component.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>

#include <array>
#include <cstdint>

namespace sdlms {

// 「Quick Slot Keys」对话框（maplegd ui/quick_slot_keys_dialog.gd；
// UI/KeyBindings.img/quickslot，418x157）：3 行开关 + 12 个按键按钮 +
// CONFIRM / CANCEL。由键盘设置窗口的「快捷键盘设置」按钮打开，
// 窗口居中盖在键盘设置窗口上面。
class QuickSlotKeysUiSystem : public UiComponentHost<QuickSlotKeysUiSystem> {
 private:
  static void RenderBackgrnd();
  // 勾选框标签 + 每个按键按钮上的键名（"Set Key" 灰色）。
  static void RenderTexts();
  static SDL_FRect WindowRect();
  static SDL_FRect CheckRect();
  // 第 index 个按键按钮的矩形（窗口坐标）。
  static SDL_FRect SlotRect(int index);
  static void EventTop();
  static void EventButtonConfirm();
  static void EventButtonCancel();
  static void EventButtonClose();
  // 等待按键时的键盘处理（maplegd _input）。
  static bool EventWaitKey(SDL_Event* event);
  // 有改动时问一句“要放弃修改吗”（SP 1092）。
  static void AskRevert();

 public:
  static inline SDL_FPoint pos_{};
  static inline std::array<int, 12> keys_{};
  static inline std::array<int, 12> original_{};
  static inline bool three_rows_ = false;
  static inline bool original_three_rows_ = false;
  // 正在等按键的槽位（-1 = 不在等）。
  static inline int waiting_ = -1;

  static UIComponents& GetComponent();

  static void Open();
  static void Close();

  static bool Render();
  static bool Event(SDL_Event* event);

  static bool CursorIn();
};

}  // namespace sdlms
