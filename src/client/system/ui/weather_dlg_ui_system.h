#pragma once

#include "src/client/system/ui/component/ui_component.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>

#include <string>
#include <vector>

namespace sdlms {

// 天气现金道具（0512xxxx，如 5120001 鲜花飘落）：使用后要输入附加信息，
// 最长 35 字。版面与宠物命名框一致：PopupWindow.img/Notice2 的 t/c/s 拼出
// 宽 266 的框，单行高 119，多行提示按 18px 向下延展；提示在 (20,20)，
// 输入框在 (21,h-75) 222x20（白色输入框由 Notice2 底板自带），
// Basic BtOK2 / BtCancel2 贴右下角。确认后由服务器 broadcast 到同图。
class WeatherDlgUiSystem : public UiComponentHost<WeatherDlgUiSystem> {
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
  static inline std::vector<std::u16string> prompt_lines_;
  static inline float win_h_ = 119.0f;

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
