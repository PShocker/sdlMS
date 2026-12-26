#pragma once

#include "src/client/system/ui/component/ui_component.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace sdlms {

class CharacterStatUiSystem : public UiComponentHost<CharacterStatUiSystem> {
  friend class WindowPositionMemory;
 private:
  static void RenderBackgrnd();
  static void RenderText();
  static void RenderRemainAp();
  static void RenderDetail();
  // 悬停提示：每帧记一次鼠标压在哪个字段上，满 500ms 才把提示框画出来
  // （maplegd StatWindow._process / _get_hovered_tool_tip）。
  static void RenderToolTip();
  static SDL_FPoint LoadWh();

  static void EventButtonHpInc();
  static void EventButtonHpIncMax();
  static void EventButtonMpInc();
  static void EventButtonMpIncMax();
  static void EventButtonStrInc();
  static void EventButtonStrIncMax();
  static void EventButtonDexInc();
  static void EventButtonDexIncMax();
  static void EventButtonIntInc();
  static void EventButtonIntIncMax();
  static void EventButtonLukInc();
  static void EventButtonLukIncMax();

  // Main 的「详细」按钮与 Detail 自己的「收起」按钮都是切换（maplegd
  // StatWindow.toggle_detail：两个键共用一个切换）。
  static void EventButtonDetailToggle();

  static void EventTop();
  static void EventDragStart(SDL_Event* event);
  static void EventDragEnd();
  static void EventDragMove(SDL_Event* event);

  static bool EventUI(SDL_Event* event);

  static inline std::optional<SDL_FPoint> drag_;

  static inline bool detail_;

  // 正在悬停的提示字段（-1 = 没有）。提示没有延迟：压上字段的那一帧就弹。
  static inline int tool_tip_ = -1;


 public:
  static UIComponents& GetComponent();
  static inline SDL_FPoint pos_;
  static bool Render();

  static bool CursorIn();

  static void Open();
  static void Close();
  static bool Event(SDL_Event* event);

  static void Toggle();
};

}  // namespace sdlms
