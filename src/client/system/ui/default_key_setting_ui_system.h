#pragma once

#include "src/client/system/ui/component/ui_component.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>

namespace sdlms {

// 「Default」键位设置对话框（maplegd ui/default_key_dialog.gd；
// UI/KeyBindings.img/defaultKeySettingDlg，333x300）：三套默认键位
// （Classic / Modern / Compact）+ 说明文字 + CONFIRM / CANCEL。
class DefaultKeySettingUiSystem : public UiComponentHost<DefaultKeySettingUiSystem> {
 private:
  static void RenderBackgrnd();
  static void RenderTexts();
  static void EventButtonConfirm();
  static void EventButtonCancel();
  static void EventButtonClose();
  static void EventTop();
  static SDL_FRect WindowRect();
  // 第 index 个单选框的矩形（12x12，maplegd RADIO_AT/pitch）。
  static SDL_FRect RadioRect(int index);

 public:
  static inline SDL_FPoint pos_{};
  // 0 = Classic，1 = Modern，2 = Compact（maplegd DefaultSet）。
  static inline int selected_ = 0;

  static UIComponents& GetComponent();

  static void Open();
  static void Close();

  static bool Render();
  static bool Event(SDL_Event* event);

  static bool CursorIn();
};

}  // namespace sdlms
