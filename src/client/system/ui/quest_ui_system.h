#pragma once

#include "src/client/system/ui/component/ui_component.h"
#include "src/client/game/game_quest.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>

#include <array>
#include <flat_set>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

class QuestUiSystem : public UiComponentHost<QuestUiSystem> {
 private:
  static int LoadVscrNum0();
  static int LoadVscrNum1();
  static int LoadDetailSummaryBackgrndH();
  static std::u16string LoadDetailStr();

  static void RenderBackgrnd();
  static void RenderQuests();
  static void RenderQuestDetail();
  static void RenderAreaName(int i, int y, int count);
  static void RenderQuest(GameQuest& q, int y);
  static void RenderDetailAvaliable();
  static void RenderDetailComplete();
  static void RenderDetailProgress();
  static void RenderDetailSummary();
  static void RenderDetailSummaryBackgrnd();
  static bool RenderInfo();

  static void EventFold();
  static void EventQuest();

  static void EventButtonClose();
  static void EventButtonDetail();
  static void EventButtonGiveup();
  static void EventButtonAlarm();
  static void TrySelectTopQuest();
  static bool IsWorthlessQuest(const GameQuest& q);

  static bool EventCheckbox();
  static bool EventUI(SDL_Event* event);
  static void EventTop();
  static void EventDragStart(SDL_Event* event);
  static void EventDragEnd();
  static void EventDragMove(SDL_Event* event);

  static void EventWheel(SDL_Event* event);


  static void EventMotionBtAudio(SDL_Event* event);
  static void EventMotion(SDL_Event* event);

  static SDL_FPoint LoadWh();

  static inline std::optional<SDL_FPoint> drag_;



 public:
  // Ordinal of each Scroll inside the component list, -1 when absent. The list
  // scroll is only added when the current tab has rows, so a positional
  // mapping would let the detail scroll write pages_[0].
  static inline int list_scroll_ord_ = -1;
  static inline int detail_scroll_ord_ = -1;
  static UIComponents& GetComponent();
  static void AcceptQuest(const std::u16string& id);
  static void CompleteQuest(const std::u16string& id);
  static inline SDL_FPoint pos_;
  static inline bool detail_;
  static inline uint8_t active_tab_;
  static inline std::flat_set<int> disable_fold_;
  static inline std::array<int, 2> pages_;
  static inline std::u16string detail_quest_;  // quest

  static inline std::flat_set<std::u16string> read_quests_;  // 已读任务

  static void Open();
  static void Close();
  // 登录/换角色时清掉上一角色的窗口、页签和详情状态。
  static void Reset();

  static bool Render();
  static bool Event(SDL_Event* event);

  static bool CursorIn();

  static void Toggle();
};

}  // namespace sdlms
