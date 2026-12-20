#pragma once

#include "src/client/game/game_input.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_scancode.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace sdlms {

// 快捷栏（maplegd ui/quick_slot_window.gd + ui/key_slot.gd）：
// * 2 行 8 格 / 3 行 12 格（"Quick Slot Keys" 对话框里选），挂在状态栏左下角；
// * 显示/隐藏按 hideAnimDuration(200ms) 上下滑；
// * 每格：图标 / 道具数量(≤9999，用完显示 0 但图标不变灰) / 不可用技能的
//   SkillIcon/Disable 覆盖 / 快捷键字样 / 冷却遮罩 + 剩余时间；
// * 左键按住把格子里的快捷键项提起来（拖到别的格子=移动），右键解绑；
// * 鼠标悬浮显示技能/道具 tooltip（光标下方 20px）。
// 还没做的：手柄十字键布局（客户端还没有手柄输入层）、triggerEffect /
// skillCooldownEff（maplegd 自己也没做）。
class QuickSlotUiSystem {
 private:
  static void RenderQuickSlot();

  // 道具/技能自己的冷却：在图标格上压遮罩 + 剩余时间（maplegd KeySlot）。
  static void RenderCooldown(const GameInput& i, int x, int y);

  static bool RenderInfo();
  static void EventMotion(SDL_Event* event);

  // 右键点格子：解绑（maplegd KeySlot 的右键清绑定）。
  static void UnbindAtCursor();
  // 鼠标下的槽位（没有就 nullopt）。
  static std::optional<SDL_Scancode> SlotAtCursor();
  // 按下：把格子里的绑定提起来（maplegd KeyDrag）。
  static void BeginDragAtCursor();
  // 松手：落在格子上=放下/换位，落在窗口外=解绑。
  static void DropAtCursor();

  static SDL_FPoint LoadWindowPos();

  // 一个槽位：按键的 PC 扫描码、对应的 SDL scancode、图标格左上角。
  struct Slot {
    int pc;
    SDL_Scancode code;
    SDL_FPoint box;
  };
  static std::vector<Slot> LoadSlots();

  // 鼠标悬浮的快捷键
  static inline std::optional<SDL_Scancode> mouse_key_;

 public:
  enum class QuickSlot {
    kHide,
    kTwo,
    kThree,
  };
  static inline QuickSlot quick_slot_ = QuickSlot::kTwo;
  // 显示/隐藏：slide_ 0 = 完全显示，1 = 完全收起（maplegd QuickSlotWindow）。
  static inline bool shown_ = true;
  static inline float slide_ = 0.0f;
  // 12 个快捷栏按键，PC set-1 扫描码（和 maplegd KeySettings.quick_slot_keys
  // 以及 QuickSlot.img/key/<code> 的编号一致）。2 行只用前 8 个。
  static constexpr std::array<int, 12> kDefaultKeys = {
      42, 82, 71, 73, 29, 83, 79, 81, 2, 3, 4, 5};
  static inline std::array<int, 12> keys_ = kDefaultKeys;

  static const std::array<int, 12>& LoadKeys() { return keys_; }
  // 「Quick Slot Keys」对话框确认：写回按键与 2/3 行并落存档。
  static void ApplySettings(const std::array<int, 12>& keys, bool three_rows);
  // 进角色时从存档读快捷栏行数和按键（maplegd KeySettings 按角色存）。
  static void LoadSettings();

  // PC set-1 扫描码 → SDL scancode；SDL → PC（未知返回 0）。
  static SDL_Scancode PcToSdl(int pc);
  static int SdlToPc(SDL_Scancode scan);
  // 按键名（maplegd KEY_NAMES，英文，和 WZ 的英文 UI 一致）；未知返回空。
  static std::u16string KeyName(int pc);

  static void Open();
  static void Close();
  static void Toggle();

  static bool Render();
  static bool Event(SDL_Event* event);

  static bool CursorIn();

  static void RenderInputIcon(const GameInput& i, int x, int y,
                              uint8_t alpha = 255);
};

}  // namespace sdlms
