#pragma once

#include "src/client/game/game_input.h"

namespace sdlms {

class InputSystem {
 public:
  static void HandleUiInput(GameInput& g_input);
  static void HandleItemInput(GameInput& g_input, bool press);
  static void HandleActionInput(GameInput& g_input, bool press);
  static void HandleSkillInput(GameInput& g_input, bool press);
  static void HandleFaceInput(GameInput& g_input, bool press);
  static void Reset();

  // ---- 人物输入锁 ----
  //
  // 「有个界面开着，但不该是模态的」那种情况（交易窗口）用它：窗口本身照常是个
  // 普通窗口（其它界面/热键都能用、不设 modal_overlay_），只是人物的键盘/鼠标
  // 指令被锁住——方向、攻击、技能、道具键、表情都不进人物输入集合。
  // 用计数是因为将来可能有两处同时要求锁住，各自解锁不会互相掀掉。
  static void LockCharacterInput();
  static void UnlockCharacterInput();
  static bool CharacterInputLocked();

 private:
  static inline int character_input_lock_ = 0;
};

}  // namespace sdlms
