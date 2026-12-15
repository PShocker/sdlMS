#pragma once

#include "src/client/system/ui/component/ui_component.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>

#include <functional>
#include <string>
#include <vector>

namespace sdlms {

// 宠物命名牌 05170000 的名字输入框与确认流程，照 maplegd
// PetClient._use_name_tag（SP 1115/1116/1120/1118）：
//   1. 宠物已经有自定义名字时先问是否更改（NoticeDialog）；
//   2. 名字输入框用 maplegd NamePromptDialog 的版面（PopupWindow Notice1
//      t/c/s，宽 266，高 = 提示行数*18 + 97，提示在 (18,21)，输入框在
//      (21,h-63) 222x18，Basic BtOK2/BtCancel2 贴右下角）；
//   3. 校验不通过弹 SP 1118 提示；
//   4. 校验通过后再确认一次名字（SP 1120），确认后才改名并扣命名牌。
class PetNameDlgUiSystem : public UiComponentHost<PetNameDlgUiSystem> {
 private:
  static void RenderBackgrnd();
  static void RenderText();
  static void RenderInput();

  static void RestoreKeyboard();
  static void CloseDialog();
  static void EndFlow();

  static void EventButtonOk();
  static void EventButtonCancel();

  static bool EventUI(SDL_Event* event);

  // 去掉首尾空白后把名字交付给下一阶段。
  static void SubmitName(const std::u16string& name);
  // 在名字输入框关闭后显示名字确认窗。
  static void ConfirmName(const std::u16string& name);
  // 玩家在确认窗点了 OK：真正改名并扣道具。
  static void CommitName(const std::u16string& name);
  // 打开名字输入窗（第一阶段的更改确认通过后也走这里）。
  static void OpenPrompt();

  static inline std::u16string item_id_;
  static inline std::u16string prompt_;
  static inline std::vector<std::u16string> prompt_lines_;
  static inline std::u16string pending_name_;
  static inline bool flow_active_ = false;
  static inline float win_h_ = 115.0f;
  static inline TextInput input_{};
  static inline SDL_FPoint pos_;

 public:
  static UIComponents& GetComponent();
  // 打开命名牌流程；item_id 是命名牌的道具 id（成功改名后扣除）。
  static void Open(const std::u16string& item_id);
  static void Close();
  static bool IsOpen();

  static bool Render();
  static bool Event(SDL_Event* event);

  static bool CursorIn();
};

}  // namespace sdlms
