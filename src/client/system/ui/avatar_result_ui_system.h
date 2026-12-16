#pragma once

#include "src/client/game/game_character.h"
#include "src/client/system/ui/component/ui_component.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <string>

namespace sdlms {

// 095 CUtilDlgEx::SetUtilDlgEx_AvatarResult：换发型 / 换脸型后弹出的
// Before / After 结果框。素材 UI/UtilDlgEx.img/UtilDlgEx_AvatarResult。
//
// 布局全部取该节点下的 vector:*：
//   avatarBefore(108,227) avatarAfter(314,227)（脚底位置）
//   nameBefore(104,236)   nameAfter(311,236)（名字居中）
//   notice_lt(112,37)     notice_rb(389,107)（NPC 台词区域）
//   npc(54,108)（NPC 立绘脚底）
//   button:confirm origin(-344,-269)（右下 CONFIRM）
class AvatarResultUiSystem : public UiComponentHost<AvatarResultUiSystem> {
 private:
  static void RenderBackgrnd();
  static void RenderNpc();
  static void RenderAvatars();
  static void RenderText();

  static void EventButtonConfirm();

  static SDL_FPoint LoadWh();

 public:
  static inline SDL_FPoint pos_ = {};

  // 预览用的两个角色：before 是换之前的造型，after 是换之后的造型。
  static inline GameCharacter before_;
  static inline GameCharacter after_;
  static inline std::u16string name_before_;
  static inline std::u16string name_after_;
  // NPC 台词。
  static inline std::u16string text_;
  // NPC 立绘用的模板 id（8 位字符串，如 u"9010000"）。为空时用 9010000，
  // 与 maplegd 的 BeautyResultDialog.DEFAULT_NPC 一致。
  static inline std::u16string npc_id_;

  static inline bool dragging_ = false;
  static inline SDL_FPoint drag_offset_ = {};

  static void Open(const GameCharacter& before, const GameCharacter& after,
                   const std::u16string& name_before,
                   const std::u16string& name_after,
                   const std::u16string& npc_id, const std::u16string& text);

  static void Close();
  static void Toggle() { Close(); }

  static UIComponents& GetComponent();
  static bool Render();
  static bool Event(SDL_Event* event);
  static bool CursorIn();
};

}  // namespace sdlms
