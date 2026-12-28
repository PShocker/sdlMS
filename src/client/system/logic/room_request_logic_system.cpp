#include "src/client/system/logic/room_request_logic_system.h"

#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/request/client_request.h"

#include <optional>

namespace sdlms {

namespace {

// 未被应答时重发同一份请求的间隔与次数上限。
constexpr uint64_t kRetryMs = 1500;
constexpr int kMaxRetries = 3;

// 一条「发出去等应答」的请求：号和重发节奏。请求号本身在 payload 里，
// 重发时原样再发一次，号不变（服务端据此认出是同一条）。
struct Pending {
  uint64_t id = 0;
  uint64_t next_retry = 0;
  int retries = 0;

  void Clear() {
    id = 0;
    next_retry = 0;
    retries = 0;
  }
};

Pending g_party;
Pending g_shop;
Pending g_messenger;
Pending g_trade;
std::optional<fbs::ClientCharacterPartyT> g_party_request;
std::optional<fbs::ClientCharacterShopT> g_shop_request;
std::optional<fbs::ClientCharacterMessengerT> g_messenger_request;
std::optional<fbs::ClientCharacterTradeT> g_trade_request;

// 记下一条要重发的请求，并给它一个新请求号。
template <typename RequestT>
uint64_t Track(Pending& pending, std::optional<RequestT>& stored,
               const RequestT& request, uint64_t now) {
  pending.id = request.request_id;
  pending.retries = 0;
  pending.next_retry = now + kRetryMs;
  stored = request;
  return pending.id;
}

// 到点就把同一份请求再发一次；超过次数就放弃（服务端那边也有自己的超时）。
template <typename RequestT>
bool Tick(Pending& pending, std::optional<RequestT>& stored, uint64_t now) {
  if (pending.id == 0 || !stored.has_value() || now < pending.next_retry) {
    return false;
  }
  if (pending.retries >= kMaxRetries) {
    pending.Clear();
    stored.reset();
    return false;
  }
  ++pending.retries;
  pending.next_retry = now + kRetryMs;
  ClientRequest::SendToHost(*stored);
  return true;
}

}  // namespace

void RoomRequestLogicSystem::SendParty(uint8_t step, uint64_t to_id) {
  fbs::ClientCharacterPartyT m;
  m.step = step;
  m.to_id = to_id;
  m.request_id = ClientRequest::NextRequestId();
  ClientRequest::SendToHost(m);
  // 新的组队请求把之前那条没被应答的邀请顶掉（玩家已经做了下一个动作）。
  // 只有邀请会被重发：接受/拒绝/退队/踢人/转让队长重发都是重复执行。
  g_party.Clear();
  g_party_request.reset();
  if (step == 0) {
    Track(g_party, g_party_request, m, Window::dt_now_);
  }
}

void RoomRequestLogicSystem::SendShop(uint8_t step, uint64_t to_id, uint8_t x,
                                      uint32_t y) {
  fbs::ClientCharacterShopT m;
  m.step = step;
  m.to_id = to_id;
  m.x = x;
  m.y = y;
  m.request_id = ClientRequest::NextRequestId();
  ClientRequest::SendToHost(m);
  // 进店（step 1）重发安全：服务端重复进店不重复登记，只把店内状态再发一遍。
  g_shop.Clear();
  g_shop_request.reset();
  if (step == 1) {
    Track(g_shop, g_shop_request, m, Window::dt_now_);
  }
}

void RoomRequestLogicSystem::SendMessenger(uint8_t step, uint64_t to_id,
                                           uint8_t x,
                                           const std::u16string& chat) {
  fbs::ClientCharacterMessengerT m;
  m.step = step;
  m.to_id = to_id;
  m.x = x;
  m.chat = {chat.begin(), chat.end()};
  m.request_id = ClientRequest::NextRequestId();
  ClientRequest::SendToHost(m);
  // 进「已有」的房间（to_id 是房间 SN）重发安全（服务端重复进同一间只回快照）；
  // to_id == 0 是新建房间，重发会造出第二间。
  g_messenger.Clear();
  g_messenger_request.reset();
  if (step == 0 && to_id != 0) {
    Track(g_messenger, g_messenger_request, m, Window::dt_now_);
  }
}

void RoomRequestLogicSystem::SendMinigame(uint8_t step, uint8_t x, uint8_t y,
                                          const std::u16string& chat) {
  fbs::ClientCharacterMinigameT m;
  m.step = step;
  m.x = x;
  m.y = y;
  m.chat = {chat.begin(), chat.end()};
  // 只回显请求号，不重发：step 0 也可能是「新建房间」。
  m.request_id = ClientRequest::NextRequestId();
  ClientRequest::SendToHost(m);
}

void RoomRequestLogicSystem::Ack(uint64_t request_id) {
  if (request_id == 0) {
    return;
  }
  if (g_party.id == request_id) {
    g_party.Clear();
    g_party_request.reset();
  }
  if (g_shop.id == request_id) {
    g_shop.Clear();
    g_shop_request.reset();
  }
  if (g_messenger.id == request_id) {
    g_messenger.Clear();
    g_messenger_request.reset();
  }
  if (g_trade.id == request_id) {
    g_trade.Clear();
    g_trade_request.reset();
  }
}

bool RoomRequestLogicSystem::Run() {
  const uint64_t now = Window::dt_now_;
  Tick(g_party, g_party_request, now);
  Tick(g_shop, g_shop_request, now);
  Tick(g_messenger, g_messenger_request, now);
  Tick(g_trade, g_trade_request, now);
  return true;
}

void RoomRequestLogicSystem::SendTrade(fbs::ClientCharacterTradeT& request) {
  request.request_id = ClientRequest::NextRequestId();
  ClientRequest::SendToHost(request);
  // 只有「确认」(step 2) 和「报价」(step 10) 重发：服务端都为它们回了带请求号
  // 的回执（step 2 / step 10 回显），而且处理是幂等的（已锁再确认只补回执、
  // 同号报价重新广播同一份）。取消(3)/留言(11) 重发会重复执行，不在此列。
  if (request.step == 2 || request.step == 10) {
    // 新的确认/报价顶掉上一条还没被应答的（玩家已经推进到下一步了）。
    g_trade.Clear();
    g_trade_request.reset();
    Track(g_trade, g_trade_request, request, Window::dt_now_);
  }
}

}  // namespace sdlms
