#include "src/server/server_instance/server_trade_instance.h"

#include "src/client/game/game_popup_tip.h"
#include "src/client/game_instance/popup_tip_game_instance.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system/ui/option_ui_system.h"
#include "src/client/system/ui/trade_ui_system.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/flatbuffers/server.h"
#include "src/common/request/client_request.h"
#include "src/common/response/server_response.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_character_instance.h"
#include "src/server/server_instance/server_client_instance.h"

#include <flat_map>
#include <memory>
#include <utility>
#include <vector>

namespace sdlms {

namespace {

// 服务端给的拒绝/取消原因（客户端 trade_ui_system 按 reason 选文案）。
// 取值与 maplegd TradePackets.REFUSED_* 同序，便于对照。
enum TradeReason : uint8_t {
  kReasonNone = 0,
  kReasonNotFound = 1,      // 找不到角色
  kReasonBusy = 2,          // 对方正在忙（交易中/被邀请中）
  kReasonDeclined = 3,      // 对方拒绝
  kReasonNotAccepting = 4,  // 对方关掉了交易请求 / 拉黑
  kReasonLater = 5,         // 请稍后再试（自己已在交易中）
};

// 095 PartyInvite 同款：交易邀请 30 秒有效。
constexpr uint64_t kInviteTimeoutMs = 30 * 1000;
// 整单寿命兜底。成交/取消靠 UDP 送达，丢了就没人再推进状态；
// 超过这个时间整单作废，避免 pair 永久占位让人再也开不了交易。
constexpr uint64_t kRoomTimeoutMs = 10 * 60 * 1000;

// 一单交易（maplegd ServerTrades.Trade）。
struct TradeRoom {
  uint64_t id = 0;
  uint64_t a = 0;  // 发起方 client_id
  uint64_t b = 0;  // 接受方 client_id
  bool locked_a = false;
  bool locked_b = false;
  std::vector<fbs::ItemUnionUnion> offers_a;
  std::vector<fbs::ItemUnionUnion> offers_b;
  uint64_t meso_a = 0;
  uint64_t meso_b = 0;
  // 客户端消息序号（UDP 无序/重复：只认严格递增）
  uint32_t seq_a = 0;
  uint32_t seq_b = 0;
  uint64_t expire = Window::dt_now_ + kRoomTimeoutMs;
};

// 还没被接受的邀请（此时还没有房间，只按发起方索引）。
struct PendingTradeInvite {
  uint64_t id = 0;
  uint64_t inviter = 0;
  uint64_t invitee = 0;
  uint64_t expire = 0;
};

std::flat_map<uint64_t, TradeRoom> g_rooms;        // trade_id -> 房间
std::flat_map<uint64_t, uint64_t> g_trade_of;      // client_id -> trade_id
std::flat_map<uint64_t, PendingTradeInvite> g_invites;  // 发起方 -> 邀请
uint64_t g_next_trade_id = 1;

bool Online(uint64_t client_id) {
  return ServerClientInstance::clients_.contains(client_id);
}

// 房间指针不跨插入使用（flat_map 插入/删除会让迭代器失效），
// 调用点都只在同一次操作内读写。
TradeRoom* RoomOf(uint64_t client_id) {
  auto it = g_trade_of.find(client_id);
  if (it == g_trade_of.end()) {
    return nullptr;
  }
  auto room = g_rooms.find(it->second);
  return room == g_rooms.end() ? nullptr : &room->second;
}

uint64_t PartnerOf(const TradeRoom& room, uint64_t client_id) {
  return room.a == client_id ? room.b : room.a;
}

bool& LockOf(TradeRoom& room, uint64_t client_id) {
  return room.a == client_id ? room.locked_a : room.locked_b;
}

uint32_t& SeqOf(TradeRoom& room, uint64_t client_id) {
  return room.a == client_id ? room.seq_a : room.seq_b;
}

std::vector<fbs::ItemUnionUnion>& OffersOf(TradeRoom& room,
                                           uint64_t client_id) {
  return room.a == client_id ? room.offers_a : room.offers_b;
}

uint64_t& MesoOf(TradeRoom& room, uint64_t client_id) {
  return room.a == client_id ? room.meso_a : room.meso_b;
}

void Send(uint64_t to, fbs::ServerCharacterTradeT msg) {
  if (to == 0 || !Online(to)) {
    return;
  }
  ServerResponse::SendToClient(to, msg);
}

// 一条只带 step（+ 单号）的通知。
void SendStep(uint64_t to, uint8_t step, uint64_t trade_id) {
  fbs::ServerCharacterTradeT sct;
  sct.step = step;
  sct.trade_id = trade_id;
  Send(to, std::move(sct));
}

// 带原因的拒绝（step 9）。name 用于客户端拼 "%s is doing something else"。
void SendRefused(uint64_t to, uint8_t reason, uint64_t name_client_id) {
  fbs::ServerCharacterTradeT sct;
  sct.step = 9;
  sct.reason = reason;
  if (name_client_id != 0 && Online(name_client_id)) {
    sct.player =
        std::make_unique<fbs::PlayerT>(ServerClientInstance::clients_[name_client_id].player_t);
  }
  Send(to, std::move(sct));
}

// 有没有人正在邀请 client_id（被邀请方的忙判）
bool BeingInvited(uint64_t client_id) {
  for (auto&& [inviter, inv] : g_invites) {
    if (inv.invitee == client_id) {
      return true;
    }
  }
  return false;
}

void CloseRoom(uint64_t trade_id) {
  auto it = g_rooms.find(trade_id);
  if (it == g_rooms.end()) {
    return;
  }
  g_trade_of.erase(it->second.a);
  g_trade_of.erase(it->second.b);
  g_rooms.erase(it);
}

// 结束一整单：通知双方并清状态。canceled = true 走"取消"，否则走"房间关闭无提示"。
void CancelRoom(TradeRoom& room, uint64_t by, bool notify_by) {
  const uint64_t trade_id = room.id;
  const uint64_t other = PartnerOf(room, by);
  if (notify_by) {
    SendStep(by, 5, trade_id);
  }
  SendStep(other, 5, trade_id);
  CloseRoom(trade_id);
}

// 静默撤掉被邀请方还挂着的邀请气泡。
void WithdrawInvite(const PendingTradeInvite& inv) {
  SendStep(inv.invitee, 14, inv.id);
}

}  // namespace

void ServerTradeInstance::HandleClientExit(uint64_t client_id) {
  // 095 MiniRoom OnLeave：成员掉线即关房。
  if (TradeRoom* room = RoomOf(client_id); room != nullptr) {
    const uint64_t trade_id = room->id;
    const uint64_t other = PartnerOf(*room, client_id);
    SendStep(other, 5, trade_id);
    CloseRoom(trade_id);
  }
  // 自己发出去、对方还没接受的邀请：静默撤掉气泡。
  if (auto it = g_invites.find(client_id); it != g_invites.end()) {
    WithdrawInvite(it->second);
    g_invites.erase(it);
  }
  // 自己是被邀请方：那条邀请也一并作废，并让发起方别再干等。
  for (auto it = g_invites.begin(); it != g_invites.end();) {
    if (it->second.invitee == client_id) {
      SendStep(it->second.inviter, 5, it->second.id);
      it = g_invites.erase(it);
      continue;
    }
    ++it;
  }
}

bool ServerTradeInstance::Run() {
  const uint64_t now = Window::dt_now_;
  // 邀请超时：发起方的交易栏一直在等，必须给个结果（095 邀请 30 秒）。
  for (auto it = g_invites.begin(); it != g_invites.end();) {
    if (it->second.expire > now) {
      ++it;
      continue;
    }
    const PendingTradeInvite inv = it->second;
    it = g_invites.erase(it);
    SendStep(inv.inviter, 5, inv.id);
    WithdrawInvite(inv);
  }
  // 房间寿命兜底：成交的 step 4 丢包时双方会一直锁着。
  std::vector<uint64_t> stale;
  for (auto&& [id, room] : g_rooms) {
    if (room.expire <= now) {
      stale.push_back(id);
    }
  }
  for (const uint64_t id : stale) {
    auto room = g_rooms.find(id);
    if (room == g_rooms.end()) {
      continue;
    }
    SendStep(room->second.a, 5, id);
    SendStep(room->second.b, 5, id);
    CloseRoom(id);
  }
  return true;
}

void ServerTradeInstance::HandleClient(uint64_t client_id,
                                       fbs::ClientCharacterTradeT& r) {
  switch (r.step) {
    case 0: {
      // 邀请：开房之前先挂起，等对方接受才建房间。
      const uint64_t target = r.to_id;
      if (RoomOf(client_id) != nullptr) {
        SendRefused(client_id, kReasonLater, 0);
        return;
      }
      if (target == 0 || target == client_id || !Online(target)) {
        SendRefused(client_id, kReasonNotFound, 0);
        return;
      }
      if (RoomOf(target) != nullptr || BeingInvited(target)) {
        SendRefused(client_id, kReasonBusy, target);
        return;
      }
      // 自己上一条没结果的邀请作废（maplegd：pending invitee 可以再邀请）。
      if (auto old = g_invites.find(client_id); old != g_invites.end()) {
        WithdrawInvite(old->second);
        g_invites.erase(old);
      }
      PendingTradeInvite inv;
      inv.id = g_next_trade_id++;
      inv.inviter = client_id;
      inv.invitee = target;
      inv.expire = Window::dt_now_ + kInviteTimeoutMs;
      const uint64_t trade_id = inv.id;
      g_invites[client_id] = std::move(inv);

      fbs::ServerCharacterTradeT sct;
      sct.step = 0;
      sct.trade_id = trade_id;
      sct.player =
          std::make_unique<fbs::PlayerT>(ServerClientInstance::clients_[client_id].player_t);
      Send(target, std::move(sct));
      return;
    }
    case 1: {
      // 接受：必须对得上一条"确实邀请过自己"的挂起邀请，单号也要匹配。
      auto it = g_invites.find(r.to_id);
      if (it == g_invites.end() || it->second.invitee != client_id ||
          (r.trade_id != 0 && it->second.id != r.trade_id)) {
        SendStep(client_id, 5, 0);  // 交易在打开前就被取消了
        return;
      }
      const PendingTradeInvite inv = it->second;
      g_invites.erase(it);
      if (!Online(inv.inviter) || inv.expire <= Window::dt_now_ ||
          RoomOf(inv.inviter) != nullptr || RoomOf(client_id) != nullptr) {
        SendStep(client_id, 5, inv.id);
        SendStep(inv.inviter, 5, inv.id);
        return;
      }
      TradeRoom room;
      room.id = inv.id;
      room.a = inv.inviter;
      room.b = client_id;
      room.expire = Window::dt_now_ + kRoomTimeoutMs;
      g_rooms[room.id] = std::move(room);
      g_trade_of[inv.inviter] = inv.id;
      g_trade_of[client_id] = inv.id;

      // 双方开窗：各自拿到对方的玩家信息。
      {
        fbs::ServerCharacterTradeT sct;
        sct.step = 1;
        sct.trade_id = inv.id;
        sct.player = std::make_unique<fbs::PlayerT>(
            ServerClientInstance::clients_[client_id].player_t);
        Send(inv.inviter, std::move(sct));
      }
      {
        fbs::ServerCharacterTradeT sct;
        sct.step = 1;
        sct.trade_id = inv.id;
        sct.player = std::make_unique<fbs::PlayerT>(
            ServerClientInstance::clients_[inv.inviter].player_t);
        Send(client_id, std::move(sct));
      }
      return;
    }
    case 10: {
      // 更新报价：只有已经开房、且本方还没按 TRADE 时才收。
      TradeRoom* room = RoomOf(client_id);
      if (room == nullptr || room->b == 0) {
        return;
      }
      if (r.trade_id != 0 && room->id != r.trade_id) {
        return;
      }
      if (LockOf(*room, client_id)) {
        return;  // 确认后不许改价
      }
      // UDP 无序/重复：序号必须严格递增，否则会把旧报价盖回来。
      uint32_t& seq = SeqOf(*room, client_id);
      if (r.seq != 0 && r.seq <= seq) {
        return;
      }
      if (r.seq != 0) {
        seq = r.seq;
      }
      OffersOf(*room, client_id) = std::move(r.payload);
      MesoOf(*room, client_id) = r.meso;
      if (room->expire <= Window::dt_now_) {
        room->expire = Window::dt_now_ + kRoomTimeoutMs;
      }
      const uint64_t other = PartnerOf(*room, client_id);
      // 对方已经确认过：报价一变，对方的确认就作废（否则可以"看到 A 再给 B"）。
      if (LockOf(*room, other)) {
        LockOf(*room, other) = false;
        SendStep(other, 13, room->id);
      }
      fbs::ServerCharacterTradeT sct;
      sct.step = 6;
      sct.trade_id = room->id;
      sct.payload = OffersOf(*room, client_id);
      sct.meso = MesoOf(*room, client_id);
      Send(other, std::move(sct));
      return;
    }
    case 2: {
      // 确认/锁定：双方都确认后发送成交(step=4)，各自带上对方物品用于结算。
      TradeRoom* room = RoomOf(client_id);
      if (room == nullptr || room->b == 0) {
        return;
      }
      if (r.trade_id != 0 && room->id != r.trade_id) {
        return;
      }
      if (LockOf(*room, client_id)) {
        return;
      }
      LockOf(*room, client_id) = true;
      const uint64_t trade_id = room->id;
      const uint64_t other = PartnerOf(*room, client_id);
      // 通知对方"我已确认"，让对方看到白色遮罩
      SendStep(other, 12, trade_id);
      if (!LockOf(*room, other)) {
        return;
      }
      // 成交：各自收到对方的报价。发完立刻关房，重复的 step 2 找不到房间，
      // 不会再发第二份 step 4（客户端 ApplyTrade 因此天然只跑一次）。
      {
        fbs::ServerCharacterTradeT sct;
        sct.step = 4;
        sct.trade_id = trade_id;
        sct.payload = OffersOf(*room, other);
        sct.meso = MesoOf(*room, other);
        Send(client_id, std::move(sct));
      }
      {
        fbs::ServerCharacterTradeT sct;
        sct.step = 4;
        sct.trade_id = trade_id;
        sct.payload = OffersOf(*room, client_id);
        sct.meso = MesoOf(*room, client_id);
        Send(other, std::move(sct));
      }
      CloseRoom(trade_id);
      return;
    }
    case 3: {
      // 取消：通知对方关窗；还没成立时撤掉自己的邀请并让被邀请方的气泡消失。
      if (TradeRoom* room = RoomOf(client_id); room != nullptr) {
        CancelRoom(*room, client_id, false);
        return;
      }
      if (auto it = g_invites.find(client_id); it != g_invites.end()) {
        WithdrawInvite(it->second);
        g_invites.erase(it);
      }
      return;
    }
    case 11: {
      // 交易留言：转发给对方（step 7），发送方本地回显。
      TradeRoom* room = RoomOf(client_id);
      if (room == nullptr) {
        return;
      }
      if (r.trade_id != 0 && room->id != r.trade_id) {
        return;
      }
      fbs::ServerCharacterTradeT sct;
      sct.step = 7;
      sct.trade_id = room->id;
      sct.msg = std::move(r.msg);
      // 客户端输入框限 70 字符（中文 UTF-8 最多 3 字节/字），这里兜一个字节上限，
      // 且回退到完整字符边界，别把多字节序列截断成乱码。
      constexpr size_t kMaxChatBytes = 280;
      if (sct.msg.size() > kMaxChatBytes) {
        size_t n = kMaxChatBytes;
        while (n > 0 && (static_cast<unsigned char>(sct.msg[n]) & 0xC0) == 0x80) {
          --n;
        }
        sct.msg.resize(n);
      }
      Send(PartnerOf(*room, client_id), std::move(sct));
      return;
    }
    case 9: {
      // 拒绝交易：只对自己收到的那条挂起邀请有效，绝不碰第三方。
      auto it = g_invites.find(r.to_id);
      if (it == g_invites.end() || it->second.invitee != client_id) {
        return;
      }
      const PendingTradeInvite inv = it->second;
      g_invites.erase(it);
      SendRefused(inv.inviter, kReasonDeclined, client_id);
      return;
    }
    default: {
      return;
    }
  }
}

void ServerTradeInstance::HandleServer(uint64_t client_id,
                                       fbs::ServerCharacterTradeT& r) {
  switch (r.step) {
    case 0: {
      // 收到邀请：弹出交易提示条，由玩家点击接受后才建立交易。
      if (r.player == nullptr) {
        return;
      }
      // maplegd：Trade Requests 关掉时直接拒绝，发起方的窗口会被关掉。
      if (!OptionUiSystem::SocialEnabled(u"trade")) {
        fbs::ClientCharacterTradeT ct;
        ct.to_id = r.player->client_id;
        ct.trade_id = r.trade_id;
        ct.step = 9;
        ClientRequest::SendToHost(ct);
        break;
      }
      PopupTipGameInstance::AddTradeTip(r.trade_id, *r.player);
      break;
    }
    case 1: {
      // 建立交易：打开交易窗口，显示对方。
      if (r.player == nullptr) {
        return;
      }
      // 先 Close()（它会清 other_id_），再设置对方信息和 id，最后 Open()。
      TradeUiSystem::Close();
      TradeUiSystem::other_ =
          ServerCharacterInstance::LoadGCharacter(r.player->character);
      TradeUiSystem::other_id_ = r.player->client_id;
      TradeUiSystem::trade_id_ = r.trade_id;
      TradeUiSystem::waiting_ = false;
      TradeUiSystem::Open();
      TradeUiSystem::partner_joined_ = true;
      break;
    }
    case 7: {
      // 对方发来的交易留言。
      if (!r.msg.empty()) {
        TradeUiSystem::messages_.push_back(
            TradeUiSystem::other_.name + u" : " +
            TradeUiSystem::DecodeChat(r.msg));
      }
      break;
    }
    case 6: {
      // 对方更新了报价：记录用于显示。
      TradeUiSystem::other_payload_ = std::move(r.payload);
      TradeUiSystem::other_meso_ = r.meso;
      break;
    }
    case 4: {
      // 成交：结算物品与金币并关闭。
      TradeUiSystem::other_payload_ = std::move(r.payload);
      TradeUiSystem::other_meso_ = r.meso;
      TradeUiSystem::ApplyTrade(r.trade_id);
      break;
    }
    case 13: {
      // 对方改了报价 → 我这边之前的确认作废（服务端已经把锁撤了）。
      TradeUiSystem::my_locked_ = false;
      TradeUiSystem::lock_time_ = 0;
      break;
    }
    case 14: {
      // 邀请被撤回：静默撤掉气泡，不打扰玩家。
      std::erase_if(PopupTipGameInstance::data_, [&r](const GamePopupTip& tip) {
        if (tip.type != PopupTipEnums::kTrade) {
          return false;
        }
        const auto* inv = std::any_cast<GameTradeInviteTip>(&tip.data);
        return inv != nullptr && (r.trade_id == 0 || inv->trade_id == r.trade_id);
      });
      break;
    }
    case 9: {
      // 对方拒绝交易：弹提示，点确定后关交易栏。
      const bool still_in_trade = TradeUiSystem::waiting_ ||
                                  TradeUiSystem::IsOpen();
      TradeUiSystem::waiting_ = false;
      TradeUiSystem::partner_left_ = true;
      if (!still_in_trade) {
        break;
      }
      NoticeUiSystem::Close();  // 先关掉可能还挂着的提示，保证这次能弹出来
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
      NoticeUiSystem::close_trade_with_notice_ = true;
      NoticeUiSystem::notice_text_ =
          TradeUiSystem::RefusalText(r.reason, r.player.get());
      NoticeUiSystem::on_confirm_ = [] { TradeUiSystem::Close(); };
      NoticeUiSystem::Open();
      break;
    }
    case 12: {
      // 对方已确认：显示白色遮罩
      TradeUiSystem::other_locked_ = true;
      break;
    }
    case 5: {
      // 对方取消了交易：弹提示，点确定后关窗
      TradeUiSystem::waiting_ = false;
      TradeUiSystem::partner_left_ = true;  // 对方已离开，界面里不再显示对方角色
      // 撤掉还挂着的交易邀请气泡
      std::erase_if(PopupTipGameInstance::data_, [](const GamePopupTip& tip) {
        return tip.type == PopupTipEnums::kTrade;
      });
      NoticeUiSystem::Close();
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
      NoticeUiSystem::close_trade_with_notice_ = true;
      if (TradeUiSystem::other_id_ == 0) {
        // 交易栏还没开（邀请阶段被撤回）：只提示，没有窗口可关
        NoticeUiSystem::notice_text_ =
            WzResource::LoadMSString(u"tradeCanceledBeforeOpen");
        NoticeUiSystem::on_confirm_ = nullptr;
      } else {
        NoticeUiSystem::notice_text_ = WzResource::LoadMSString(u"tradeCanceled");
        NoticeUiSystem::on_confirm_ = [] { TradeUiSystem::Close(); };
      }
      NoticeUiSystem::Open();
      break;
    }
    default: {
      break;
    }
  }
}

}  // namespace sdlms
