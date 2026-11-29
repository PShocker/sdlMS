#pragma once

#include "src/client/system/ui/component/ui_component.h"
#include "src/client/game/game_chat.h"
#include "src/client/game/game_popup_tip.h"
#include "src/client/system/ui/component/text_input.h"
#include "src/common/flatbuffers/server.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <flat_map>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

class StatusbarUiSystem : public UiComponentHost<StatusbarUiSystem> {
 private:
  static void RenderHmAlert();
  static void RenderGaugeText();
  static void RenderBackgrnd();
  static void RenderCharacterStat();
  static void RenderChat();
  static void RenderBackChat();

  static SDL_FPoint LoadWh();

  static void EventChatSend();

  // 开发用：依次释放各职业的组队增益（跳过前置条件），用于验证 buff 同步。
  static void DebugCastNextPartyBuff();

  // 开发用（gdb 可调用）：按 id 释放任意技能，跳过 can_use / MP。
  static void DebugCastSkill(uint32_t id);
  // 开发用：把身上的武器换成指定装备 id（满足技能的武器要求）。
  static void DebugSetWeapon(uint32_t equip_id);
  // 开发用：在身边生成一只怪物（走正常的 ClientCreateMob 流程）。
  static void DebugSpawnMob(uint32_t mob_id);
  // 开发用：按顺序遍历各职业的主动技能（自动换对应武器），用于冒烟测试。
  static void DebugCastNextSkill();
  static std::u16string LoadChatType();

  static void EventMotionBtAudio(SDL_Event* event);

  static bool EventUI(SDL_Event* event);
  // button_func
  static void EventButtonCashshop();
  static void EventButtonMenu();
  static void EventButtonShortcut();
  static void EventButtonMailbox();
  static void EventButtonEquip();
  static void EventButtonInven();
  static void EventButtonStat();
  static void EventButtonSkill();
  static void EventButtonKeybind();
  static void EventButtonQuickslot();
  static void EventButtonChatlog();


 public:
  static UIComponents& GetComponent();
  static inline std::optional<GameChatEnum> chat_type_;
  static inline TextInput chat_;

  static void Reset();
  static bool Render();
  static bool Event(SDL_Event* event);

  static bool CursorIn();
};

}  // namespace sdlms
