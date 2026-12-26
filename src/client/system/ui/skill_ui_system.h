#pragma once

#include "src/client/system/ui/component/ui_component.h"

#include <SDL3/SDL_events.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace sdlms {

class SkillUiSystem : public UiComponentHost<SkillUiSystem> {
  friend class WindowPositionMemory;
 private:
  static void RenderBackgrnd();
  static void RenderSkillEntry();
  static bool RenderInfo();
  static void RenderBook();
  static void RenderPoint();

  static SDL_FPoint LoadWh();

  static bool EventClickSki(SDL_Event* event);

  static void EventMotion(SDL_Event* event);
  static void EventButtonSkiUp();
  static bool EventUI(SDL_Event* event);
  static void EventClose();
  static void EventTop();
  static void EventDragStart(SDL_Event* event);
  static void EventDragEnd();
  static void EventDragMove(SDL_Event* event);

  static void EventWheel(SDL_Event* event);

  static void EventMotionBtAudio(SDL_Event* event);



  static inline std::optional<SDL_FPoint> drag_;

  static inline uint8_t active_tab_;
  static inline uint8_t page_;


 public:
  static UIComponents& GetComponent();
  static inline SDL_FPoint pos_;

  static bool CursorIn();

  static void Toggle();

  static void Open();
  static void Close();
  // 登录界面选择角色后调用，清掉上一角色留下的技能页签。
  static void Reset();
  // 一转完成后切到新职业的技能页。
  static void SelectFirstJobTab();
  // 二转完成后切到新职业的技能页（技能树里最后一个职业页）。
  static void SelectSecondJobTab();
  // /job 转职后把技能页签重置到新职业树的职业页（最后一个页签）。
  static void ResetJobTab();
  static bool Render();
  static bool Event(SDL_Event* event);
};

}  // namespace sdlms
