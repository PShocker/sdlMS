#pragma once

#include "src/client/system/ui/component/ui_component.h"
#include "src/client/game/game_item.h"

#include <SDL3/SDL_events.h>

#include <array>
#include <cstdint>
#include <flat_map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

class PackageUiSystem : public UiComponentHost<PackageUiSystem> {
  friend class WindowPositionMemory;
 private:
  static void RenderBackgrnd();
  static void RenderTab();
  static void RenderItems();
  static bool RenderItemsInfo();
  static void RenderMeso();

  static void EventClose();
  static void EventButtonCoin();
  static void EventButtonGather();
  static void EventButtonSort();
  // 当前页签：合并同 id 堆叠并压紧（Gather），或再按 id 排序（Sort）。
  static void ArrangeCurrentTab(bool sorted);

  static void EventMotion(SDL_Event* event);

  static bool EventClickItem(SDL_Event* event);

  static bool EventUI(SDL_Event* event);
  static void EventTop();
  static void EventDragStart(SDL_Event* event);
  static void EventDragEnd();
  static void EventDragMove(SDL_Event* event);


  static void EventWheel(SDL_Event* event);

  static void EventMotionBtAudio(SDL_Event* event);

  static SDL_FPoint LoadWh();


  static inline uint8_t page_;
  // 每个页签上次滚动到的行（maplegd ItemWindow.scroll_rows）：关窗再打开、
  // 切回页签都回到上次的位置。
  static inline std::array<uint8_t, 6> tab_rows_{};
  static inline uint8_t last_tab_ = 0;
  // 双击判定（maplegd DoubleClick：500ms / 4px）：拾起时记录按下位置，
  // 第二次点同一格只有落在窗口内才算“使用”，否则只是放回。
  static inline uint64_t pick_time_ = 0;
  static inline SDL_FPoint pick_pos_{};
  static inline uint8_t pick_tab_ = 0;
  static inline uint32_t pick_index_ = 0;

  static inline std::optional<SDL_FPoint> drag_;


 public:
  static UIComponents& GetComponent();
  static void RenderNumber(uint32_t num, int x, int y);

  static inline SDL_FPoint pos_;
  static inline uint64_t last_action_ms_ = 0;
  static inline std::optional<uint32_t> mouse_index_;
  static inline uint8_t active_tab_;

  static void Open();
  static void Close();
  // 登录界面选择角色后清空上一角色残留的界面状态。
  static void Reset();
  // Selective 5-slot Coupon（5680001）：照 maplegd 的流程弹页签菜单 →
  // Yes/No 确认 → +5 格并说新格数（选退出/No 不消耗）。
  static void BeginSlotCoupon();
  // 仓库栏5格扩充券（5680000）：NpcDlg 确认 → 仓库栏 +5 格（最多 150）。
  static void BeginStorageSlotCoupon();
  // maplegd 请求闸门：移动/丢弃请求间隔 500ms（使用走物品冷却，不在这里）。
  static bool CanInventoryAction();
  static void MarkInventoryAction();

  static bool Render();
  static bool Event(SDL_Event* event);

  static bool CursorIn();

  static void Toggle();

  static void CalMouseIndex();

  struct NewItem {
    ItemEnum type;
    uint16_t index;
  };
  static inline std::optional<NewItem> new_itm_;
};

}  // namespace sdlms
