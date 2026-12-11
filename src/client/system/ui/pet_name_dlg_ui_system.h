#pragma once

#include "src/client/system/ui/component/ui_component.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>

#include <string>

namespace sdlms {

// 095 CUtilDlgEx 的文本输入框（双宠/命名用）：宠物命名牌 05170000 使用后
// 弹出输入框，确认后按 maplegd Pets.is_valid_name（1~12 字、最多 1 个空格）
// 校验，通过就改名并扣掉命名牌。
//
// 参考 maplegd `PetClient._use_name_tag`（SP 1115/1116/1120 三步）。这里只做
// 输入 + 校验那一步：sdlMS 没有通用的 yes/no 对话框，所以省掉了
// "The pet already has a name. Will you change it?" 的追问。
class PetNameDlgUiSystem : public UiComponentHost<PetNameDlgUiSystem> {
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

 public:
  static UIComponents& GetComponent();
  // 打开输入框；item_id 是命名牌的道具 id（确认后扣除）。
  static void Open(const std::u16string& item_id);
  static void Close();
  static bool IsOpen();

  static bool Render();
  static bool Event(SDL_Event* event);

  static bool CursorIn();
};

}  // namespace sdlms
