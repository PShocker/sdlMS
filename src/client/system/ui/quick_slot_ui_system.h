#pragma once

#include "src/client/game/game_input.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_scancode.h>

#include <cstdint>
#include <optional>

namespace sdlms {

class QuickSlotUiSystem {
 private:
  static void RenderQuickSlot();

  // 绑定项自己的冷却：道具按 info/useCooldown 的分组冷却，技能按 cooltime
  // （只显示 ≥1 秒的，避免 120~600ms 的 reuse 间隔闪一下）；画遮罩 + 剩余
  // 时间，对齐 maplegd ui/key_slot.gd 的 KeySlot。
  static void RenderCooldown(const GameInput& i, int x, int y);

  static bool RenderInfo();
  static void EventMotion(SDL_Event* event);

  static bool EventClickQuickslot(SDL_Event* event);

  static SDL_FPoint LoadWh();

  // 鼠标悬浮的快捷键
  static inline std::optional<SDL_Scancode> mouse_key_;

 public:
  enum class QuickSlot {
    kHide,
    kTwo,
    kThree,
  };
  static inline QuickSlot quick_slot_ = QuickSlot::kTwo;

  static void Open();
  static void Close();

  static bool Render();
  static bool Event(SDL_Event* event);

  static bool CursorIn();

  static void Toggle();

  static void RenderInputIcon(const GameInput& i, int x, int y,
                              uint8_t alpha = 255);
};

}  // namespace sdlms
