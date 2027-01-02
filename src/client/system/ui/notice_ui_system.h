#pragma once

#include "src/client/game/game_item.h"
#include "src/client/system/ui/component/text_input.h"
#include "src/client/system/ui/component/ui_component.h"

#include <SDL3/SDL_events.h>

#include <any>
#include <functional>
#include <string>
#include <vector>

namespace sdlms {

class NoticeUiSystem : public UiComponentHost<NoticeUiSystem> {
 private:
  static void RenderBackgrnd();
  static void RenderText();
  static void RenderInput();
  static std::u16string PromptText();

  static void EventClose();
  static void EventButtonMinigameUndoAccept();
  static void EventButtonMinigameUndoReject();

  static void EventButtonShopbuy();
  static void EventButtonShopbuySell();
  static void EventButtonShopRecharge();

  static void EventButtonThrowMul();
  static void EventButtonThrowClose();

  static void EventButtonQuestGiveup();
#ifndef NDEBUG
  // 开发用：大地图 spot 确认框的"确认"——直接跳图。
  static void EventButtonWorldmapTeleport();
#endif
  static void EventButtonApInc();
  static void EventButtonEquipNoAp();

  static bool EventUI(SDL_Event* event);
  static void EventInput(SDL_Event* event);
  static void EventMotionBtAudio(SDL_Event* event);

  static SDL_FPoint LoadWh();

 public:
  static UIComponents& GetComponent();
  enum class NoticeEnum {
    kShopbuy,
    kShopbuySell,
    kShopbuySellMul,
    kShopbuySellNoNum,
    kShopbuyMul,
    kShopbuyNoMeso,

    kNoEquipSpace,
    kNoConsumeSpace,
    kNoInstallSpace,
    kNoEtcSpace,
    kNoCashSpace,
    kNoDecoSpace,

    kNoStorageSpace,

    kEquipNoAbility,
    kEquipNoSpace,

    kApInc,
    kWorldmapDisable,
    kWorldmapTeleport,  // 开发用，仅 Debug：#ifndef NDEBUG 才会被创建

    kThrowMul,
    kCannotThrow,
    kCannotChangeEquip,

    kQuestGiveup,

    kShopRecharge,
    kCraftState,

    kMinigameRoomFull,
    // 五子棋悔棋确认（OK=同意，Cancel=拒绝）
    kMinigameUndo,
    // 五子棋提示（只有一个确定按钮）
    kMinigameNotice,
    // 摆摊：上架定价（数字输入，确认走 on_confirm_）。
    kShopPrice,
    // 摆摊：通用文本提示（文本放 notice_text_）。
    kShopNotice,
    // 仓库：数字输入（提示文本放 notice_text_，默认值放 number_value_）。
    kStorageCount,
    // 通用 Yes/No 确认（提示文本放 notice_text_，OK 走 on_confirm_，Cancel
    // 丢弃）。
    kConfirm,
  };

  static inline NoticeEnum type_;
  static inline SDL_FPoint pos_;
  static inline TextInput text_;
  // 带输入框的提示复用 Notice2 底板：提示文字按宽度预折行，窗口随行数向下延展。
  static inline std::vector<std::u16string> prompt_lines_;
  static inline float win_h_ = 119.0f;
  static inline std::any data_;
  static inline std::function<void()> on_confirm_;
  // 通用 Yes/No 的 Cancel 回调（Selective 5-slot Coupon 的“No=下一页”）。
  static inline std::function<void()> on_cancel_;
  // kShopNotice 的提示文本。
  static inline std::u16string notice_text_;
  // kStorageCount 输入框的初始值。
  static inline uint64_t number_value_ = 0;
  // 丢弃确认链：OK 关窗时保留手持物，交给 on_confirm_ 继续发包。
  static inline bool preserve_hand_ = false;
  // 关这个提示时是否连带关掉交易栏。
  // 只有交易自己开的"结果类"提示会置真；早先按 type_ == kShopNotice 一刀切，
  // 导致"确认交易"的对话框一点确定就把交易窗一起收掉（窗口消失且无法取消）。
  static inline bool close_trade_with_notice_ = false;

  static bool Render();

  static void Open();
  static void Close();
  static void OpenNoSpace(ItemEnum type);
  // 读取当前输入框里的数字（无输入时返回 0）。
  static uint64_t LoadInputNumber();

  static bool Event(SDL_Event* event);
  static bool CursorIn();
  static void Toggle();
};

}  // namespace sdlms
