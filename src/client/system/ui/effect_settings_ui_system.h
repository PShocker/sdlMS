#pragma once

#include "src/client/system/ui/component/ui_component.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>

#include <optional>

namespace sdlms {

// 装备窗装饰页底部的 EFFECTS 按钮打开的“Effects Settings”窗口
// （maplegd EffectSettingsWindow / UI Equipment.img/effects，229x255）。
// 五个勾选框编辑 Effects Settings 的 5 个开关位（EffectOptions）：
// 0 武器普通 / 1 跳跃 / 2 特殊 / 3 披风 / 4 帽子。
class EffectSettingsUiSystem : public UiComponentHost<EffectSettingsUiSystem> {
 private:
  static void RenderBackgrnd();
  static void RenderTexts();
  // 第 index 个勾选框的矩形（数据里的 check:*/lt、rb；窗口坐标）。
  static SDL_FRect RowBox(int index);
  static void EventTop();
  static void EventButtonOk();
  static void EventButtonCancel();
  static void EventButtonClose();
  static void EventDragStart(SDL_Event* event);
  static void EventDragEnd();
  static void EventDragMove(SDL_Event* event);

 public:
  static inline SDL_FPoint pos_{};
  // 编辑中的开关位副本；OK 时写回角色。
  static inline int options_ = 0x1F;
  static inline std::optional<SDL_FPoint> drag_;

  static UIComponents& GetComponent();

  static void Open();
  static void Close();

  static bool Render();
  static bool Event(SDL_Event* event);

  static bool CursorIn();
  static void Toggle();
};

}  // namespace sdlms
