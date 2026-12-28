#pragma once

#include "src/client/system/ui/component/ui_component.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>

#include <array>
#include <flat_set>
#include <optional>
#include <string>

namespace sdlms {

// The quest list window (maplegd src/ui/quest_window.gd + quest_info_window.gd;
// UI/Quest.img/Quest/list + quest_info): three tabs, area headers with the
// QuestCategory group order/color, quest/chain rows with the state icons, the
// quest-helper checkboxes and the detail panel on the right.
class QuestUiSystem : public UiComponentHost<QuestUiSystem> {
  friend class WindowPositionMemory;
 private:
  static SDL_FPoint LoadWh();
  static void RenderBackgrnd();
  static void RenderRows();
  static void RenderQuestDetail();
  static void RenderHeader(int area, int count, int y);
  static void RenderQuestRow(int row_index, int y);

  static void BuildDetail();

  static void EventFold(int area);
  static void EventButtonClose();
  static void EventButtonDetail();
  static void EventButtonHide();
  static void EventButtonGiveup();
  static void EventButtonAlarm();
  static bool EventCheckbox(int row_index, float y);

  static bool EventUI(SDL_Event* event);
  static void EventTop();
  static void EventDragStart(SDL_Event* event);
  static void EventDragEnd();
  static void EventDragMove(SDL_Event* event);
  static void EventWheel(SDL_Event* event);
  static void EventMotionBtAudio(SDL_Event* event);
  static bool EventMotion(SDL_Event* event);

  static inline std::optional<SDL_FPoint> drag_;

 public:
  // Ordinal of each Scroll inside the component list, -1 when absent.
  static inline int list_scroll_ord_ = -1;
  static inline int detail_scroll_ord_ = -1;

  static UIComponents& GetComponent();

  // Opens [param id]'s detail (the quest helper's double-click and the
  // quest window itself use it).
  static void ShowQuestDetail(const std::u16string& id);
  // 任务状态变了（接/交/放弃/进度）：下一次 EnsureRows 立即重建列表。
  static void InvalidateRows();
  static void AcceptQuest(const std::u16string& id);
  static void CompleteQuest(const std::u16string& id);

  static inline SDL_FPoint pos_;
  static inline bool detail_;
  static inline uint8_t active_tab_;
  static inline std::flat_set<int> disable_fold_;
  static inline std::array<int, 2> pages_;
  static inline std::u16string detail_quest_;  // selected quest
  static inline std::flat_set<std::u16string> read_quests_;  // viewed icons

  static void Open();
  static void Close();
  static void Reset();

  static bool Render();
  static bool Event(SDL_Event* event);
  static bool CursorIn();
  static void Toggle();
};

}  // namespace sdlms
