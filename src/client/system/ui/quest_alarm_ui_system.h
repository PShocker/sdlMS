#pragma once

#include "src/client/system/ui/component/ui_component.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <flat_map>
#include <flat_set>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

// The in-game quest helper (maplegd src/ui/quest_helper.gd; UI/Quest.img/QuestAlarm):
// up to 5 tracked quests in the order they were added, AUTO auto-registers started
// quests that still need items/mobs, BtDelete excludes one for the session, added
// quests expire after 10 minutes unless clicked. The list is saved with the
// character (order preserved, AUTO/closed flags in CharacterSaveData).
class QuestAlarmUiSystem : public UiComponentHost<QuestAlarmUiSystem> {
  friend class WindowPositionMemory;
 private:
  struct RowRect {
    std::u16string id;
    SDL_FRect name;
    SDL_FRect remove;
  };

  static void RenderBackgrnd();
  static void RenderQuests();
  static void RenderTitle();
  static SDL_FPoint LoadWh();
  static int ContentHeight();
  static int QuestLines(const std::u16string& id);

  static void EventButtonAuto();
  static void EventButtonMax();
  static void EventButtonMin();
  static void EventButtonClose();

  static bool EventUI(SDL_Event* event);
  static void EventTop();
  static void EventDragStart(SDL_Event* event);
  static void EventDragEnd();
  static void EventDragMove(SDL_Event* event);

  static void Expire();
  static bool IsDone(const std::u16string& id);
  static bool HasRequirements(const std::u16string& id);
  static bool Refused(const std::u16string& id, bool automatic);
  static float LineY(int index);

  static inline std::optional<SDL_FPoint> drag_;
  static inline std::vector<RowRect> row_rects_;
  // The last click, for the 500 ms double-click that opens the quest detail.
  static inline std::u16string last_click_id_;
  static inline uint64_t last_click_ms_ = 0;
  static constexpr int kMaxQuests = 5;
  static constexpr uint64_t kExpireMs = 600000;

 public:
  static UIComponents& GetComponent();

  // The tracked quests in display order (maplegd `listed`).
  static inline std::vector<std::u16string> quests_;
  // Auto-added quests -> the time they were added (manual ones never expire).
  static inline std::flat_map<std::u16string, uint64_t> added_ms_;
  // BtDelete exclusions for this session (maplegd `excluded`).
  static inline std::flat_set<std::u16string> excluded_;
  // AUTO (maplegd `auto`, default on).
  static inline bool auto_ = true;
  // Whether the window is shown (`opened`/visible in maplegd).
  static inline bool visible_ = true;
  // The X was pressed (saved; a restored character starts hidden).
  static inline bool closed_ = false;
  // Expanded (maplegd `collapsed` inverted; the collapsed state is saved as a
  // window option in maplegd, here only for the session). The flag is not
  // tied to the list: an empty helper still draws the compact background.
  static inline bool max_ = true;
  static inline SDL_FPoint pos_ = {300, 0};
  // Set while a character's save is being restored: record changes must not
  // auto-register (maplegd restores the saved list as manual entries).
  static inline bool restoring_ = false;

  static bool Contains(const std::u16string& id);
  static size_t Count();
  static bool CanAdd(const std::u16string& id);
  static bool AddQuest(const std::u16string& id, bool automatic);
  static void RemoveQuest(const std::u16string& id);
  static void Clear();

  // A quest record changed (accepted/progressed/completed/forfeited).
  static void OnRecordChanged(const std::u16string& id);
  // A quest gained progress (a record update or a demanded item count changed).
  // `may_add` is false for an absent quest when the item count fell: only an
  // increase may auto-register it (maplegd QuestHelper.on_progress).
  static void OnProgress(const std::u16string& id, bool may_add);
  static void AcceptQuest(const std::u16string& id);
  static void CompleteQuest(const std::u16string& id);
  // A quest record reached COMPLETED (maplegd linked_alarm): besides removing
  // it, auto-register started quests whose complete check names it.
  static void OnQuestCompleted(const std::u16string& id);
  // At logout maplegd saves without its unfinished automatically added
  // entries; they become manual entries if kept.
  static void PruneUnfinishedAutoForLogout();

  static void Open();
  static void Close();
  static void Reset();

  static bool CursorIn();

  static bool Render();
  static bool Event(SDL_Event* event);
};

}  // namespace sdlms
