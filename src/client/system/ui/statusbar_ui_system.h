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

  static std::u16string LoadChatType();
  // 聊天目标下拉：点“All/Party”按钮打开；开着的菜单先吃输入。
  static bool EventChatTargetMenu(SDL_Event* event);
  static bool HitChatTargetButton(float x, float y);
  static void SetChatTarget(GameChatEnum target);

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
  // 聊天输入框的矩形缓存在 chat_.r：分辨率变化后按新的逻辑屏幕重算，
  // 否则已经输入的文字和光标还会画在旧位置。
  static void UpdateChatInputRect();
  static bool Render();
  // 鼠标悬停在 EXP 槽上时显示 "EXP: 当前 / 升级所需"（maplegd StatusBar）。
  static void RenderExpTooltip();
  static bool Event(SDL_Event* event);
  // 往主聊天栏的聊天记录里塞一条系统提示（不带发送者）。
  static void PushSystemChat(const std::u16string& text);

  static bool CursorIn();
  // maplegd UiSounds：鼠标进入状态栏按钮时播放 BtMouseOver。
  static void EventMotionBtAudio(SDL_Event* event);
  // 右下角 Menu / Shortcut 两个打开状态栏子菜单的按钮。
  static bool IsMenuOpenerAt(SDL_FPoint point);
};

}  // namespace sdlms
