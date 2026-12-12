#pragma once

#include "src/client/game/game_character.h"
#include "src/client/system/ui/component/text_input.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/common/flatbuffers/common.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <vector>

namespace sdlms {

class TradeUiSystem : public UiComponentHost<TradeUiSystem> {
 private:
  static void RenderBackgrnd();
  static void RenderGrids();
  static void RenderInventoryStrip();
  static void RenderAvatars();
  static void RenderNames();
  static void RenderMeso();
  static void RenderWarning();
  static void RenderChatScroll();
  static void EventMesoInput();

  static void EventButtonClose();
  static void EventButtonTrade();
  static void EventButtonReset();
  static void EventButtonCoin();
  static void EventButtonNoop();
  static void EventButtonSay();
  static bool EventUI(SDL_Event* event);

 public:
  struct TradeOffer {
    uint8_t tab = 0;
    uint32_t index = 0;
    // 交易数量（可堆叠物品用，装备恒为 1）
    uint32_t count = 1;
  };

  static UIComponents& GetComponent();
  static inline SDL_FPoint pos_;
  static inline GameCharacter other_;
  // 交易窗口里展示的自己（拷贝一份，避免改到真实角色坐标）
  static inline GameCharacter self_preview_;
  static inline uint64_t other_id_ = 0;
  // 自己是否已点 TRADE 确认（确认后不能再改报价）
  // 发起方已开窗、等待对方接受
  static inline bool waiting_ = false;
  // 对方已取消/离开：不再渲染对方角色（窗口可能还开着等玩家点提示）
  static inline bool partner_left_ = false;
  static inline bool my_locked_ = false;
  // 对方已确认（显示白色遮罩）
  static inline bool other_locked_ = false;
  static inline uint64_t my_meso_ = 0;
  static inline uint64_t other_meso_ = 0;
  // 自己放入交易的物品（包裹 tab + 槽位）
  static inline std::vector<TradeOffer> my_offers_;
  // 对方放入交易的物品（服务端转发过来的 ItemUnion 列表）
  static inline std::vector<fbs::ItemUnionUnion> other_payload_;

  // 放入/取出一件自己的物品到交易（由底部背包条点击调用）。
  // 交易留言（右半面板）：对方发来的消息 + 本机发出去的消息。
  static inline std::vector<std::u16string> messages_;
  // 留言列表滚动位置（顶部行号）与拖动状态
  static inline int chat_scroll_ = 0;
  static inline bool chat_drag_ = false;
  static inline int chat_drag_scroll0_ = 0;
  static inline float chat_drag_y0_ = 0.0f;
  // 交易留言输入框。
  static inline TextInput chat_input_;
  static void SendSay();

  static void OfferItem(uint8_t tab, uint32_t index);
  // 背包双击：交易窗口打开时把该格放进自己的交易栏（maplegd 双击报价）。
  static bool OfferPackageItem(uint8_t tab, uint32_t index);
  // 可堆叠物品：先弹输入框确认交易数量
  static void OpenTradeCount(uint8_t tab, uint32_t index, int max_num);
  // 成交结算：移除自己放出的物品，加入对方给出的物品。
  static void ApplyTrade();

  static bool CursorIn();

  static void Toggle();
  static SDL_FPoint LoadWh();

  static void Open();
  static void Close();
  // 交易窗口是否打开（打开时角色不接受键盘操作）
  static bool IsOpen();
  // 留言输入框是否处于聚焦状态（聚焦时屏蔽其它 UI 热键）
  static bool ChatFocused();
  static bool Render();
  static bool Event(SDL_Event* event);
};

}  // namespace sdlms