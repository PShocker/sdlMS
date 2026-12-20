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
  static void RenderChatTargetMenu();
  static void RenderBackChat();

  static SDL_FPoint LoadWh();

  static void EventChatSend();
  // maplegd ChatInput._remember / _browse_history：最多 8 条，Up/Down 翻阅。
  static void RememberChat(const std::u16string& line);
  static void BrowseChatHistory(int step);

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
  // 聊天目标下拉：点“All/Party”按钮打开；开着的菜单先吃输入。
  static bool EventChatTargetMenu(SDL_Event* event);
  static bool HitChatTargetButton(float x, float y);
  static void SetChatTarget(GameChatEnum target);
  // 往聊天记录里塞一条系统提示（不带发送者）。
  static void PushSystemChat(const std::u16string& text);

  static void EventMotionBtAudio(SDL_Event* event);

  static bool EventUI(SDL_Event* event);
  // 目标下拉开着时吃掉按键/点击。
  static inline bool chat_target_menu_ = false;
  // 上次选定的聊天目标：重新打开输入框时沿用（maplegd 的 target 跨开合保留）。
  static inline GameChatEnum chat_target_ = GameChatEnum::kMap;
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
  static inline std::vector<std::u16string> chat_history_;
  static inline size_t chat_history_idx_ = 0;

  static void Reset();
  // 切换角色时额外清掉聊天输入历史和聊天目标。
  static void ResetForCharacter();
  static bool Render();
  // 鼠标悬停在 EXP 槽上时显示 "EXP: 当前 / 升级所需"（maplegd StatusBar）。
  static void RenderExpTooltip();
  static bool Event(SDL_Event* event);

  static bool CursorIn();
};

}  // namespace sdlms
