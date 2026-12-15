#pragma once

#include "src/client/system/ui/component/check_box.h"
#include "src/client/system/ui/component/ui_component.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>

#include <string>

namespace sdlms {

// 扩音器（507xxxx）：使用道具后弹出文本输入框，确认后发送全服/同图广播。
// 扩音器(itemId%10==0)→同图广播；超级扩音器(==1)→全服广播；道具扩音器(==6)→带道具链接。
class MegaphoneDlgUiSystem : public UiComponentHost<MegaphoneDlgUiSystem> {
 private:
  static void RenderBackgrnd();
  static void RenderText();
  static void RenderInput();

  static void RestoreKeyboard();

  static void EventButtonOk();
  static void EventButtonCancel();

  static bool EventUI(SDL_Event* event);

  static inline std::u16string item_id_;
  static inline TextInput input_{};
  static inline SDL_FPoint pos_;
  // 超级扩音器的 "DISPLAY WHISPER ICON" 勾选框（maplegd 默认勾选）。
  static inline CheckBox whisper_{};

 public:
  static UIComponents& GetComponent();
  static void Open(const std::u16string& item_id);
  static void Close();
  static bool IsOpen();

  static bool Render();
  static bool Event(SDL_Event* event);

  static bool CursorIn();
};

}  // namespace sdlms
