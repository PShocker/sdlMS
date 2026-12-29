#pragma once

#include "src/client/game/game_character.h"
#include "src/client/game/game_item.h"
#include "src/client/system/ui/component/text_input.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/common.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace sdlms {

class TradeUiSystem : public UiComponentHost<TradeUiSystem> {
 private:
  static void RenderBackgrnd();
  static void RenderGrids();
  static void RenderAvatars();
  static void RenderNames();
  static void RenderMeso();
  static void RenderWarning();
  static void RenderChatScroll();
  // 鼠标压在交易格里的道具上时，在光标右下显示道具 tooltip（自己的和对方的都显示）。
  static void RenderTooltip();

  static void EventMesoInput();
  static void EventButtonClose();
  static void EventButtonTrade();
  static void EventButtonReset();
  static void EventButtonNoop();
  static void EventButtonSay();
  static bool EventUI(SDL_Event* event);

  // 窗口拖动：按窗口顶部 kDragHeight 那条窄边拖（maplegd TradeWindow.DRAG_HEIGHT）。
  static void EventTop();
  static void EventDragStart(SDL_Event* event);
  static void EventDragEnd();
  static void EventDragMove(SDL_Event* event);
  // 留言输入框的命中矩形跟着窗口位置走（拖动后重算，否则聚焦/光标位置会错位）。
  static void UpdateChatInputRect();

  // 每帧守卫：死亡 / 换图 / 对方离开 / 锁定超时 → 直接取消并关窗。
  static void RunGuards();
  // 只关窗口、不动押金（取消后留一个宽限期，见 pending_return_）。
  static void CloseVisual();

 public:
  // 交易格里的一件物品：**离身**持有（maplegd ServerTrades.Trade.items）。
  // 放进交易的那一刻就从背包里摘走，取消/失败/关窗时原样返还。
  // 这样成交结算不再去读背包格子，杜绝"报价指向活格子"造成的复制/误扣。
  struct TradeOffer {
    std::polymorphic<GameItem> item;
    // 摘走前的背包页与槽位：返还时优先放回原位（背包满也不会丢件）
    uint8_t src_tab = 0;
    uint32_t src_index = 0;
  };

  static UIComponents& GetComponent();
  static inline SDL_FPoint pos_;
  static inline GameCharacter other_;
  // 交易窗口里展示的自己（拷贝一份，避免改到真实角色坐标）
  static inline GameCharacter self_preview_;
  static inline uint64_t other_id_ = 0;
  // 交易单号（服务端下发，接受/确认/取消/成交都按它认单）
  static inline uint64_t trade_id_ = 0;
  // 本单内客户端消息序号（服务端只认严格递增，挡 UDP 乱序）
  static inline uint32_t seq_ = 0;
  // 发起方已开窗、等待对方接受
  static inline bool waiting_ = false;
  // 等对方接受的死线：服务端的邀请 30 秒就过期了（server_trade_instance 的
  // kInviteTimeoutMs），客户端到点还没等到 OPENED/REFUSED 就把窗口收掉，
  // 别让它一直悬着（发出去的邀请包丢了就永远等不到回执）。
  static inline uint64_t waiting_until_ = 0;
  // 对方已进入房间。只有为真时才允许报价/确认（maplegd TradeWindow.can_offer）
  static inline bool partner_joined_ = false;
  // 对方已取消/离开：不再渲染对方角色（窗口可能还开着等玩家点提示）
  static inline bool partner_left_ = false;
  // 自己已点 TRADE 确认（确认后不能再改报价）
  static inline bool my_locked_ = false;
  // 对方已确认（显示白色遮罩）
  static inline bool other_locked_ = false;
  // 自己按下确认的时刻（锁定超时兜底用）
  static inline uint64_t lock_time_ = 0;
  // 已经扣离钱包、押在交易里的金币
  static inline uint64_t my_meso_ = 0;
  static inline uint64_t other_meso_ = 0;
  // 自己放入交易的物品（离身持有）
  static inline std::vector<TradeOffer> my_offers_;
  // 对方放入交易的物品（服务端转发过来的 ItemUnion 列表）
  static inline std::vector<fbs::ItemUnionUnion> other_payload_;
  // other_payload_ 解成道具对象后的缓存，按件惰性解（tooltip 悬停的那一件、
  // 成交落地时各解一次）。不要在这里预解整份列表：对方每改一次报价都会刷新
  // 一次 payload，整份解码是白花的 WZ 查询。
  using OfferItemPtr = std::polymorphic<GameItem>*;
  static inline std::vector<std::optional<std::polymorphic<GameItem>>>
      other_items_;
  // 取对方第 i 件（没解过就解一次并缓存）；空位返回 nullptr。
  static OfferItemPtr OtherItem(size_t index);
  // 服务端下了新的对方报价：存下来（解码留给 OtherItem 按需做）。
  static void SetOtherPayload(std::vector<fbs::ItemUnionUnion>&& payload);
  // 开窗时所在地图（换图即取消）
  static inline uint32_t open_map_id_ = 0;
  // 本次成交是否已经结算过（防重复 step 4）
  static inline bool settled_ = false;
  // 自己点了取消、但还没确认服务端也取消了：这几秒里押金先不退回，
  // 否则"取消"与"成交"两个包交叉时会变成「我东西回来了、对方也收到了」的复制。
  static inline bool pending_return_ = false;
  static inline uint64_t pending_until_ = 0;
  // 自己点了取消、正在等服务端的撤单回执（step 5）。收到后立刻退押金；
  // 回执一直没来就由 pending_until_ 的兜底宽限期收尾。
  static inline bool self_cancel_ = false;

  // 交易留言（右半面板）：对方发来的消息 + 本机发出去的消息。
  // 每条 = 显示的一行（长留言已经被 PushChatMessage 按栏宽折过行），所以
  // 可见行数 kChatMaxLines 和滚动位置都直接按这个列表的长度算。
  static inline std::vector<std::u16string> messages_;
  // 追加一条留言：按聊天栏宽度折成若干显示行写进 messages_。不折行的话
  // 长留言会直接冲出 240px 的栏（输入框上限 kChatMaxChars = 70 个半角字符）。
  static void PushChatMessage(const std::u16string& name,
                              const std::u16string& text);
  // 留言列表滚动位置（顶部行号）与拖动状态
  static inline int chat_scroll_ = 0;
  static inline bool chat_drag_ = false;
  // 交易留言输入框。
  static inline TextInput chat_input_;
  // 拖动中的光标偏移（nullopt = 没在拖）：点和窗口左上角的差。
  static inline std::optional<SDL_FPoint> drag_;
  static void SendSay();
  // 留言编解码（u16 <-> UTF-8，非 ASCII 不能逐字节截断）
  static std::u16string DecodeChat(const std::string& utf8);
  static std::string EncodeChat(const std::u16string& text);
  // step 9 的拒绝文案（按 reason 选）
  static std::u16string RefusalText(uint8_t reason, const fbs::PlayerT* player);

  // 现在能不能往交易里加东西（对方在场且自己没按 TRADE）。
  static bool CanOffer();
  // 发出交易邀请后进入等待态（Open() 之后调用：Open 会复位这些标记）。
  // 等服务端的回答（OPENED / REFUSED），邀请 30 秒过期，客户端多留 5 秒，
  // 到点还没回执就由 RunGuards 把窗口收掉。
  static void BeginInviteWait() {
    waiting_ = true;
    waiting_until_ = Window::dt_now_ + 35 * 1000;
  }
  // 背包双击：交易窗口打开时把该格放进自己的交易栏（maplegd 双击报价）。
  static bool OfferPackageItem(uint8_t tab, uint32_t index);
  // 真正把物品从背包摘进交易格（离身）。
  static bool TakeOffer(uint8_t tab, uint32_t index, uint32_t count);
  // 可堆叠物品：先弹输入框确认交易数量
  static void OpenTradeCount(uint8_t tab, uint32_t index, int max_num);
  // 改金币报价（离身：先把旧报价还回去，再按新数额扣）。
  static void SetMesoOffer(uint64_t want);
  // 把押在交易里的全部物品与金币还给玩家（取消/关窗/失败时整单退回）。
  // 注意：单件取回是**不允许**的——放进去就只能靠取消整笔交易拿回来。
  static void ReturnOffers();
  // 成交结算（幂等）：校验收货方空间后落地，失败整单回滚。
  static void ApplyTrade(uint64_t trade_id);
  // 报价变化时发给对方（step 10）。
  static void SendOffer();

  static bool CursorIn();

  static void Toggle();
  static SDL_FPoint LoadWh();

  static void Open();
  static void Close();
  // 通知对方取消并关窗（换图/死亡/自己点 CANCEL 都走这里）。
  static void CancelAndClose();
  // 对方取消了交易：**立刻**关窗（不等提示点确定），押在里面的东西按取消的
  // 宽限期退回（见 pending_return_）——「取消」与「成交」两个包在 UDP 上可能
  // 交叉，宽限期里真收到 step 4 就照常结算。
  static void CloseOnPartnerCancel();
  // 每帧守卫（注册在 logic_systems_ 里）：死亡/换图/对方离开/锁定超时 → 取消并关窗。
  // 不做在 Render() 里是因为 AppIterate 直接遍历 render_systems_，渲染中途 erase 自己
  // 会让迭代器失效。
  static bool Run();
  // 交易窗口是否打开（打开时角色不接受键盘操作）
  static bool IsOpen();
  // 留言输入框是否处于聚焦状态（聚焦时屏蔽其它 UI 热键）
  static bool ChatFocused();
  static bool Render();
  static bool Event(SDL_Event* event);

  friend class WindowPositionMemory;
};

}  // namespace sdlms
