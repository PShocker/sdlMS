#include "src/server/server_instance/server_party_instance.h"

#include "src/client/system/logic/room_request_logic_system.h"
#include "src/client/game/game_party.h"
#include "src/client/game/game_popup_tip.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/party_game_instance.h"
#include "src/client/game_instance/popup_tip_game_instance.h"
#include "src/client/system/ui/option_ui_system.h"
#include "src/client/system/ui/statusbar_ui_system.h"
#include "src/client/system/ui/user_list_ui_system.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/flatbuffers/server.h"
#include "src/common/request/client_request.h"
#include "src/common/response/server_response.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_client_instance.h"
#include "src/server/server_system/server_reliable_system.h"

#include <algorithm>
#include <memory>
#include <optional>

namespace sdlms {

namespace {

// 095：邀请 30 秒内有效。
constexpr uint64_t kInviteTimeoutMs = 30 * 1000;

std::vector<ServerPartyInvite>& Invites() {
  static std::vector<ServerPartyInvite> invites;
  return invites;
}

uint64_t NextPartyId() {
  static uint64_t next = 1;
  return next++;
}

bool ClientAlive(uint64_t client_id) {
  return client_id != 0 &&
         ServerClientInstance::clients_.contains(client_id);
}

// 从 player states 里取 HP / MAX_HP（客户端上报、服务端实时维护）。
uint32_t LoadStateVal(const fbs::PlayerT& p, fbs::StateEnum type) {
  if (p.character == nullptr) {
    return 0;
  }
  for (const auto& st : p.character->states) {
    if (st->state == type) {
      return static_cast<uint32_t>(std::max<int64_t>(0, st->val));
    }
  }
  return 0;
}

// 给队员列表包填 players + hp/max_hp（对齐 095 PARTYDATA 全量）。
void FillMembers(fbs::ServerCharacterPartyT& m, ServerParty& party) {
  party.players.resize(party.client_ids.size());
  party.hp.resize(party.client_ids.size(), 0);
  party.max_hp.resize(party.client_ids.size(), 0);
  party.map_ids.resize(party.client_ids.size(), 0);
  uint8_t mask = 0;
  for (size_t i = 0; i < party.client_ids.size(); ++i) {
    const auto c_id = party.client_ids[i];
    if (ClientAlive(c_id)) {
      const auto& client = ServerClientInstance::clients_.at(c_id);
      party.players[i] = client.player_t;
      party.hp[i] = LoadStateVal(client.player_t, fbs::StateEnum_HP);
      party.max_hp[i] =
          LoadStateVal(client.player_t, fbs::StateEnum_MAX_HP);
      party.map_ids[i] = static_cast<uint32_t>(client.map_id);
      mask |= static_cast<uint8_t>(1u << i);
    } else {
      party.map_ids[i] = 0;
    }
    m.players.push_back(std::make_unique<fbs::PlayerT>(party.players[i]));
    m.hp.push_back(party.hp[i]);
    m.max_hp.push_back(party.max_hp[i]);
    m.map_ids.push_back(party.map_ids[i]);
  }
  m.x = mask;
  party.online_mask = mask;
}

// 请求号回显：HandleParty 处理某个客户端的请求期间，发给同一个人的事件带上
// 他的请求号（客户端据此知道「这条请求被答过」，邀请丢了也好重发）。
// 广播给别人的事件、以及没有人请求的事件都是 0。
uint64_t g_reply_client = 0;
uint64_t g_reply_request_id = 0;

struct ReplyScope {
  ReplyScope(uint64_t client, uint64_t request) {
    g_reply_client = client;
    g_reply_request_id = request;
  }
  ~ReplyScope() {
    g_reply_client = 0;
    g_reply_request_id = 0;
  }
};

void SendToClient(uint64_t client_id, fbs::ServerCharacterPartyT& m) {
  if (client_id == g_reply_client && m.request_id == 0) {
    m.request_id = g_reply_request_id;
  }
  if (ClientAlive(client_id)) {
    ServerResponse::SendToClient(client_id, m);
  }
}

// 全量队伍快照的版本号（服务端全局递增，重传不变）。客户端按它丢弃迟到的
// 旧快照；退回登录页会归零，所以服务端重启后也能重新开始。
uint64_t NextPartySyncSeq() {
  static uint64_t next = 0;
  return ++next;
}

// 广播全量队伍（成员变动/成员换图后所有人刷新，095 step 7 / maplegd
// ServerParties._send_party_data）。成员所在地图在同一份 players 里带过去，
// 走 ServerReliableSystem：UDP 丢包会重传，客户端回 ClientCharacterPartyAck
// 才停，避免世界地图上的队友位置一直停在旧地图。
void BroadcastParty(ServerParty& party, uint8_t skip_step = 7) {
  fbs::ServerCharacterPartyT m;
  m.step = skip_step;
  m.to_id = party.captain;
  m.seq = NextPartySyncSeq();
  FillMembers(m, party);
  for (auto c_id : party.client_ids) {
    if (!ClientAlive(c_id)) {
      continue;
    }
    // request_id 只回给发起请求的人；每个收件人单独序列化（可靠重传要
    // 原样重发同一份字节，不能把别人的请求号带过去）。
    m.request_id = c_id == g_reply_client ? g_reply_request_id : 0;
    ServerReliableSystem::PublishOne(c_id, ServerReliableSystem::kPartyData,
                                     /*map_id=*/0, /*key=*/0, m.seq, m);
  }
}

// 可靠地清空离队/解散成员手里的队伍快照。players 为空的 step 7 在客户端
// 就是「没有队伍」；用一个比离队前所有快照都大的 seq，旧快照即使迟到或
// 还在可靠重传队列里，也不会把刚离开的旧队伍重新复活。
void SendPartyCleared(const std::vector<uint64_t>& client_ids) {
  std::vector<uint64_t> recipients;
  for (auto c_id : client_ids) {
    if (ClientAlive(c_id)) {
      recipients.push_back(c_id);
    }
  }
  if (recipients.empty()) {
    return;
  }
  fbs::ServerCharacterPartyT m;
  m.step = 7;
  m.seq = NextPartySyncSeq();
  ServerReliableSystem::Publish(ServerReliableSystem::kPartyData,
                                /*map_id=*/0, /*key=*/0, m.seq, m,
                                recipients);
}

// 找到 client 所在队伍的迭代器。
std::flat_map<uint64_t, ServerParty>::iterator FindClientParty(
    uint64_t client_id) {
  for (auto it = ServerPartyInstance::data_.begin();
       it != ServerPartyInstance::data_.end(); ++it) {
    if (std::ranges::contains(it->second.client_ids, client_id)) {
      return it;
    }
  }
  return ServerPartyInstance::data_.end();
}

// 删除第 idx 个成员的全部并行数据（client_ids/players/hp/max_hp 同步收缩）。
void EraseMember(ServerParty& party, size_t idx) {
  party.client_ids.erase(party.client_ids.begin() + idx);
  if (idx < party.players.size()) {
    party.players.erase(party.players.begin() + idx);
  }
  if (idx < party.hp.size()) {
    party.hp.erase(party.hp.begin() + idx);
  }
  if (idx < party.max_hp.size()) {
    party.max_hp.erase(party.max_hp.begin() + idx);
  }
  if (idx < party.map_ids.size()) {
    party.map_ids.erase(party.map_ids.begin() + idx);
  }
}

// 掉线清退（偏离 095 掉线保留）：离线成员由服务端判定退队并广播 step 12
// （"%s玩家离开组队。"）；队长离线则把队长转让给队伍中的下一个人
// （队长身后第一个在线成员，找不到再从头数），不解散队伍。
// 全员离线时解散。返回 true 表示队伍已删除（调用方迭代器失效）。
bool SyncParty(std::flat_map<uint64_t, ServerParty>::iterator it) {
  auto& party = it->second;
  const bool captain_offline = !ClientAlive(party.captain);

  // 先定队长的下一个人：从队长位置往后找第一个在线成员（环绕），趁数据还在时选好。
  uint64_t next_captain = 0;
  if (captain_offline && !party.client_ids.empty()) {
    const auto cap_pos = std::ranges::find(party.client_ids, party.captain);
    const size_t start = cap_pos != party.client_ids.end()
                             ? static_cast<size_t>(cap_pos -
                                                   party.client_ids.begin())
                             : 0;
    for (size_t k = 1; k <= party.client_ids.size(); ++k) {
      const size_t i = (start + k) % party.client_ids.size();
      if (ClientAlive(party.client_ids[i])) {
        next_captain = party.client_ids[i];
        break;
      }
    }
  }

  // 广播每个离线者的退队提示（095 step 12 x=0）；掉线者不在 clients_ 里，
  // 用缓存的展示数据补 player 名字。
  for (size_t i = 0; i < party.client_ids.size(); ++i) {
    if (ClientAlive(party.client_ids[i])) {
      continue;
    }
    fbs::ServerCharacterPartyT m;
    m.step = 12;
    m.x = 0;
    m.to_id = party.client_ids[i];
    if (i < party.players.size() && party.players[i].character != nullptr) {
      m.player = std::make_unique<fbs::PlayerT>(party.players[i]);
    }
    for (auto c_id : party.client_ids) {
      SendToClient(c_id, m);
    }
  }

  // 移除全部离线成员（倒序删避免下标位移）。
  for (size_t i = party.client_ids.size(); i-- > 0;) {
    if (!ClientAlive(party.client_ids[i])) {
      EraseMember(party, i);
    }
  }
  if (party.client_ids.empty()) {
    ServerPartyInstance::data_.erase(it);
    return true;
  }
  if (captain_offline ||
      !std::ranges::contains(party.client_ids, party.captain)) {
    const uint64_t old_captain = party.captain;
    party.captain = next_captain != 0 ? next_captain : party.client_ids.front();
    // 095：队长掉线由服务端转让，并广播 step 20（x=1 掉线版文案）。
    if (party.captain != old_captain) {
      fbs::ServerCharacterPartyT m;
      m.step = 20;
      m.x = 1;
      if (ServerClientInstance::clients_.contains(party.captain)) {
        m.player = std::make_unique<fbs::PlayerT>(
            ServerClientInstance::clients_.at(party.captain).player_t);
      }
      for (auto c_id : party.client_ids) {
        SendToClient(c_id, m);
      }
    }
  }
  BroadcastParty(party);
  return false;
}

// 成员离队通用：leave_client 离队。
//   普通成员离队：广播 step 12（x: 0=主动离队 1=被踢）；
//   队长离队 / 最后一人离队 = 解散：离队者收 step 12，其余成员收 step 14
//   （客户端收到 14 就清空队伍数据）。
// 返回 true 表示队伍已删除。
bool LeaveParty(std::flat_map<uint64_t, ServerParty>::iterator it,
                uint64_t leave_client, bool kicked) {
  auto& party = it->second;
  const bool is_captain = party.captain == leave_client;
  // 095：队长退队就直接解散（不是转让），最后一人离开同样解散。
  const bool disband = is_captain || party.client_ids.size() <= 1;
  const std::vector<uint64_t> previous_members = party.client_ids;

  auto& clients = ServerClientInstance::clients_;
  for (auto c_id : party.client_ids) {
    fbs::ServerCharacterPartyT m;
    m.to_id = leave_client;
    if (disband && c_id != leave_client) {
      // 解散：其余成员只收 14，客户端据此清空队伍并提示"队长退队"
      m.step = 14;
      m.x = 0;
      SendToClient(c_id, m);
      continue;
    }
    // 095 step 12：其他人收到 "%s 离开/被退出"，本人收到自己的提示。
    m.step = 12;
    m.x = kicked ? 1 : 0;
    if (clients.contains(leave_client)) {
      m.player = std::make_unique<fbs::PlayerT>(
          clients.at(leave_client).player_t);
    }
    SendToClient(c_id, m);
  }

  if (disband) {
    // 解散时剩余成员已经收了 step 14；再给全员一个可靠的空快照，防止
    // 解散前尚未确认的旧 ServerCharacterParty 重传把队伍数据拉回来。
    SendPartyCleared(previous_members);
    ServerPartyInstance::data_.erase(it);
    return true;
  }

  if (auto pos = std::ranges::find(party.client_ids, leave_client);
      pos != party.client_ids.end()) {
    EraseMember(party, static_cast<size_t>(pos - party.client_ids.begin()));
  }
  BroadcastParty(party);
  // 离队者不在上面的 BroadcastParty 收件人里，单独给他可靠地清空。
  SendPartyCleared({leave_client});
  return false;
}

}  // namespace

ServerParty& ServerPartyInstance::LoadParty(uint64_t captain_id) {
  for (auto&& [key, party] : data_) {
    if (party.captain == captain_id) {
      return party;
    }
  }
  const auto id = NextPartyId();
  return data_[id] = ServerParty{.id = id, .captain = captain_id};
}

void ServerPartyInstance::HandleParty(uint64_t client_id,
                                      fbs::ClientCharacterPartyT& r) {
  if (!ClientAlive(client_id)) {
    return;
  }
  // 这个请求的应答（发给发起者本人的事件）回显它的请求号。
  ReplyScope reply_scope(client_id, r.request_id);
  auto& clients = ServerClientInstance::clients_;

  switch (r.step) {
    // 邀请入队（095 CP 145 step4）：右键玩家 Party。
    case 0: {
      const uint64_t to_id = r.to_id;
      if (to_id == client_id || !ClientAlive(to_id)) {
        return;
      }
      // 邀请人必须无队或为队长（095 SendJoinPartyMsg：非队长不可邀请）。
      auto it = FindClientParty(client_id);
      if (it != data_.end()) {
        if (it->second.captain != client_id) {
          // 21：只有队长才能邀请（17 表示“对方已在其他队伍”，别混用）。
          fbs::ServerCharacterPartyT m;
          m.step = 21;
          SendToClient(client_id, m);
          return;
        }
        // 18：队伍已满。
        if (it->second.client_ids.size() >= ServerParty::kMaxMembers) {
          fbs::ServerCharacterPartyT m;
          m.step = 18;
          SendToClient(client_id, m);
          return;
        }
      }
      // 目标已在队（095 step 9：已经加入其他组）。
      if (FindClientParty(to_id) != data_.end()) {
        fbs::ServerCharacterPartyT m;
        m.step = 17;
        // 带上被邀请人的名字，客户端在聊天栏提示「<名字>已经加入其他组。」
        m.player =
            std::make_unique<fbs::PlayerT>(clients.at(to_id).player_t);
        SendToClient(client_id, m);
        return;
      }
      // 同一目标 30 秒内不重复邀请。
      auto& invites = Invites();
      if (std::ranges::any_of(invites, [&](const ServerPartyInvite& inv) {
            return inv.to_client == to_id && inv.from_captain == client_id &&
                   inv.expire > Window::dt_now_;
          })) {
        return;
      }
      ServerPartyInvite inv;
      inv.from_captain = client_id;
      inv.to_client = to_id;
      inv.expire = Window::dt_now_ + kInviteTimeoutMs;
      invites.push_back(inv);

      // 给被邀请人弹确认框（095 step 4 → CUIFadeYesNo CreatePartyInvite）。
      fbs::ServerCharacterPartyT m;
      m.step = 5;
      m.to_id = client_id;
      m.player =
          std::make_unique<fbs::PlayerT>(clients.at(client_id).player_t);
      SendToClient(to_id, m);
      // 给邀请人回执（095 step 22："你已邀请%s"，带被邀请人 Player）。
      fbs::ServerCharacterPartyT ack;
      ack.step = 16;
      ack.to_id = to_id;
      ack.player = std::make_unique<fbs::PlayerT>(clients.at(to_id).player_t);
      SendToClient(client_id, ack);
      return;
    }
    // 接受邀请（095 CP 145 step3）：to_id = 邀请人。
    case 1: {
      const uint64_t inviter = r.to_id;
      auto& invites = Invites();
      // 必须存在有效邀请。
      auto inv_it = std::ranges::find_if(
          invites, [&](const ServerPartyInvite& inv) {
            return inv.to_client == client_id &&
                   inv.from_captain == inviter && inv.expire > Window::dt_now_;
          });
      if (inv_it == invites.end() || !ClientAlive(inviter)) {
        return;
      }
      invites.erase(inv_it);
      // 邀请人没队时自动替他建队（095：邀请即建队，Boss=邀请人）。
      auto inviter_party = FindClientParty(inviter);
      if (inviter_party == data_.end()) {
        if (FindClientParty(client_id) != data_.end()) {
          return;  // 接受者已在其它队
        }
        ServerParty party;
        party.id = NextPartyId();
        party.captain = inviter;
        party.client_ids.push_back(inviter);
        // Keyed by party id: the old captain-client_id key could still be
        // occupied by a party this client left behind, and assigning would
        // silently overwrite it.
        data_[party.id] = party;
        inviter_party = data_.find(party.id);
      }
      // 邀请人已不是队长（被转让等）：按无效邀请处理。
      if (inviter_party->second.captain != inviter) {
        return;
      }
      if (FindClientParty(client_id) != data_.end()) {
        return;
      }
      if (inviter_party->second.client_ids.size() >=
          ServerParty::kMaxMembers) {
        fbs::ServerCharacterPartyT m;
        m.step = 18;
        SendToClient(inviter, m);
        return;
      }
      {
        // 同一角色掉线后重新入队：复用它的掉线槽位，避免队伍里出现同名两行。
        // （掉线成员由 Run() 判定退队，正常不会再有掉线槽位，这里是同帧兜底。）
        auto& members = inviter_party->second;
        std::u16string new_name;
        if (clients.contains(client_id) &&
            clients.at(client_id).player_t.character != nullptr) {
          const auto& n = clients.at(client_id).player_t.character->name;
          new_name.assign(n.begin(), n.end());
        }
        bool replaced = false;
        for (size_t i = 0; i < members.client_ids.size() && !new_name.empty();
             ++i) {
          if (ClientAlive(members.client_ids[i])) {
            continue;
          }
          if (i >= members.players.size() ||
              members.players[i].character == nullptr) {
            continue;
          }
          const auto& old_name = members.players[i].character->name;
          if (std::u16string(old_name.begin(), old_name.end()) != new_name) {
            continue;
          }
          const auto old_id = members.client_ids[i];
          members.client_ids[i] = client_id;
          if (members.captain == old_id) {
            members.captain = client_id;
          }
          replaced = true;
          break;
        }
        if (!replaced) {
          members.client_ids.push_back(client_id);
        }
      }
      // 全员广播新成员（095 step 15）；收到方 UI 以 step7 全量刷新。
      {
        fbs::ServerCharacterPartyT m;
        m.step = 15;
        if (clients.contains(client_id)) {
          m.player = std::make_unique<fbs::PlayerT>(
              clients.at(client_id).player_t);
        }
        for (auto c_id : inviter_party->second.client_ids) {
          SendToClient(c_id, m);
        }
      }
      BroadcastParty(inviter_party->second);
      return;
    }
    // 拒绝邀请：通知邀请人（095 无包、本地忽略；这里给 19 提升体验）。
    case 2: {
      auto& invites = Invites();
      std::erase_if(invites, [&](const ServerPartyInvite& inv) {
        return inv.to_client == client_id &&
               inv.from_captain == r.to_id;
      });
      fbs::ServerCharacterPartyT m;
      m.step = 19;
      m.to_id = client_id;
      if (clients.contains(client_id)) {
        m.player =
            std::make_unique<fbs::PlayerT>(clients.at(client_id).player_t);
      }
      SendToClient(r.to_id, m);
      return;
    }
    // 退队（095 CP 145 step2）。
    case 3: {
      auto it = FindClientParty(client_id);
      if (it == data_.end()) {
        // 13：没有参加的组队。
        fbs::ServerCharacterPartyT m;
        m.step = 13;
        SendToClient(client_id, m);
        return;
      }
      LeaveParty(it, client_id, false);
      return;
    }
    // 踢人（095 CP 145 step5）：仅队长。
    // 创建队伍：自己建队并成为队长（095 CREATE 按钮）
    case 6: {
      if (FindClientParty(client_id) != data_.end()) {
        return;  // 已经在队伍里
      }
      ServerParty party;
      party.id = NextPartyId();
      party.captain = client_id;
      party.client_ids.push_back(client_id);
      data_[party.id] = party;
      BroadcastParty(data_[party.id]);
      return;
    }
    case 4: {
      auto it = FindClientParty(client_id);
      if (it == data_.end()) {
        fbs::ServerCharacterPartyT m;
        m.step = 13;  // 没有参加的组队
        SendToClient(client_id, m);
        return;
      }
      if (it->second.captain != client_id) {
        fbs::ServerCharacterPartyT m;
        m.step = 23;  // 不是队长
        SendToClient(client_id, m);
        return;
      }
      if (!std::ranges::contains(it->second.client_ids, r.to_id) ||
          r.to_id == client_id) {
        fbs::ServerCharacterPartyT m;
        m.step = 24;  // 对方不是你的队员
        SendToClient(client_id, m);
        return;
      }
      LeaveParty(it, r.to_id, true);
      return;
    }
    // 转让队长（095 CP 145 step6）：仅队长，必须是队员，且必须同图。
    case 5: {
      auto it = FindClientParty(client_id);
      if (it == data_.end()) {
        fbs::ServerCharacterPartyT m;
        m.step = 13;  // 没有参加的组队
        SendToClient(client_id, m);
        return;
      }
      if (it->second.captain != client_id) {
        fbs::ServerCharacterPartyT m;
        m.step = 23;  // 不是队长
        SendToClient(client_id, m);
        return;
      }
      if (!std::ranges::contains(it->second.client_ids, r.to_id) ||
          r.to_id == client_id) {
        fbs::ServerCharacterPartyT m;
        m.step = 24;  // 对方不是你的队员
        SendToClient(client_id, m);
        return;
      }
      // 095：转让队长必须同图（String[4089] "能转让给同一个场地的组队成员"）。
      if (!ServerClientInstance::clients_.contains(client_id) ||
          !ServerClientInstance::clients_.contains(r.to_id)) {
        return;
      }
      auto& captain_client = ServerClientInstance::clients_.at(client_id);
      auto& target_client = ServerClientInstance::clients_.at(r.to_id);
      if (captain_client.map_id != target_client.map_id) {
        fbs::ServerCharacterPartyT m;
        m.step = 25;  // 无法转让队长（不同地图）
        SendToClient(client_id, m);
        return;
      }
      it->second.captain = r.to_id;
      // 全队提示"X 成为新队长"（095 step 20 x=0），随后 step 7 刷新角色栏。
      {
        fbs::ServerCharacterPartyT m;
        m.step = 20;
        m.x = 0;
        m.player = std::make_unique<fbs::PlayerT>(target_client.player_t);
        for (auto c_id : it->second.client_ids) {
          SendToClient(c_id, m);
        }
      }
      BroadcastParty(it->second);
      return;
    }
    default: {
      return;
    }
  }
}

bool ServerPartyInstance::Run() {
  auto& invites = Invites();
  std::erase_if(invites, [](const ServerPartyInvite& inv) {
    return inv.expire <= Window::dt_now_;
  });
  for (auto it = data_.begin(); it != data_.end();) {
    uint8_t mask = 0;
    for (size_t i = 0; i < it->second.client_ids.size(); ++i) {
      if (ClientAlive(it->second.client_ids[i])) {
        mask |= static_cast<uint8_t>(1u << i);
      }
    }
    if (mask != it->second.online_mask) {
      SyncParty(it);
      it = data_.begin();
      continue;
    }
    ++it;
  }
  return true;
}

void ServerPartyInstance::SyncClientParty(uint64_t client_id) {
  auto it = FindClientParty(client_id);
  if (it == data_.end()) {
    return;
  }
  BroadcastParty(it->second);
}

void ServerPartyInstance::SyncClientPartyHp(uint64_t client_id) {
  auto it = FindClientParty(client_id);
  if (it == data_.end()) {
    return;
  }
  auto& party = it->second;
  const auto pos = std::ranges::find(party.client_ids, client_id);
  if (pos == party.client_ids.end()) {
    return;
  }
  const size_t idx = static_cast<size_t>(pos - party.client_ids.begin());
  uint32_t hp = 0;
  uint32_t max_hp = 0;
  auto& clients = ServerClientInstance::clients_;
  if (clients.contains(client_id)) {
    hp = LoadStateVal(clients.at(client_id).player_t, fbs::StateEnum_HP);
    max_hp = LoadStateVal(clients.at(client_id).player_t, fbs::StateEnum_MAX_HP);
  }
  // 缓存同步更新：掉线补发（step 12/14）和全量包用的都是这份缓存。
  if (idx < party.hp.size()) {
    party.hp[idx] = hp;
  }
  if (idx < party.max_hp.size()) {
    party.max_hp[idx] = max_hp;
  }
  // 只推变动者（095 组队血条），不再重发整份队伍。
  fbs::ServerCharacterPartyHpT m;
  m.client_id = client_id;
  m.hp = hp;
  m.max_hp = max_hp;
  for (auto c_id : party.client_ids) {
    if (ClientAlive(c_id)) {
      ServerResponse::SendToClient(c_id, m);
    }
  }
}

void ServerPartyInstance::HandleServerPartyHp(uint64_t client_id,
                                              fbs::ServerCharacterPartyHpT& r) {
  (void)client_id;
  auto& data = PartyGameInstance::data_;
  if (!data.has_value()) {
    return;
  }
  // 就地更新对应队员的 HP，不重建队伍（队伍窗口/血条下一帧自然刷新）。
  for (auto& m : data->members) {
    if (m.player.client_id != r.client_id) {
      continue;
    }
    m.hp = r.hp;
    m.max_hp = r.max_hp;
    return;
  }
}

void ServerPartyInstance::HandleServerParty(uint64_t client_id,
                                            fbs::ServerCharacterPartyT& r) {
  // 这条是某个请求的应答：发起方那边就不用再重发了。
  RoomRequestLogicSystem::Ack(r.request_id);
  // 带 seq 的全量队伍快照走可靠投递：无论新旧都先回执（ACK 丢了服务端会
  // 重发），只有比已应用的更新才改状态，旧快照不会再覆盖新位置/新队伍。
  if (r.seq != 0) {
    ClientRequest::SendPartyAck(r.seq);
    if (r.seq <= PartyGameInstance::sync_seq_) {
      return;
    }
    PartyGameInstance::sync_seq_ = r.seq;
  }
  auto& data = PartyGameInstance::data_;
  auto* chat = &UserListUiSystem::chat_log_;
  auto add_chat = [&](const std::u16string& line) {
    chat->push_back(line);
    if (chat->size() > 100) {
      chat->erase(chat->begin());
    }
    // 095：组队系统消息进主聊天栏（原来只塞进没人渲染的 UserListUiSystem::chat_log_
    // 和 MapleChat 聊天室的 chat_log_，玩家在聊天栏看不到“已邀请/已在其他组/
    // 成员已满/被踢出”等提示）。
    StatusbarUiSystem::PushSystemChat(line);
  };
  auto name_of = [](const fbs::PlayerT* p) -> std::u16string {
    if (p != nullptr && p->character != nullptr) {
      return {p->character->name.begin(), p->character->name.end()};
    }
    return u"???";
  };

  switch (r.step) {
    // 邀请弹窗（095 CUIFadeYesNo CreatePartyInvite，player=邀请人）。
    case 5: {
      if (r.player == nullptr) {
        return;
      }
      // maplegd：Party Invites 关掉时直接拒绝（邀请人会收到拒绝回执）。
      if (!OptionUiSystem::SocialEnabled(u"inviteParty")) {
        fbs::ClientCharacterPartyT cp;
        cp.step = 2;
        cp.to_id = r.player->client_id;
        ClientRequest::SendToHost(cp);
        return;
      }
      PopupTipGameInstance::AddTip(PopupTipEnums::kParty, *r.player);
      return;
    }
    // 全量队伍刷新。
    case 7: {
      // 解散/no party：服务端用空队伍通知时直接清空。
      if (r.players.empty()) {
        data = std::nullopt;
        return;
      }
      auto& pt = data.emplace();
      pt.captain_id = r.to_id;
      for (size_t i = 0; i < r.players.size(); ++i) {
        GamePartyMember m;
        m.player = *r.players[i];
        if (i < r.hp.size()) {
          m.hp = r.hp[i];
        }
        if (i < r.max_hp.size()) {
          m.max_hp = r.max_hp[i];
        }
        if (i < r.map_ids.size()) {
          m.map_id = r.map_ids[i];
        }
        // step 7 的 x 是在线位掩码（bit i = 第 i 名成员在线）。
        if (i < 8) {
          m.online = ((r.x >> i) & 1) != 0;
        }
        pt.members.push_back(std::move(m));
      }
      // 队伍窗口由 PartyHpUiSystem 在渲染时自动展示（默认显示）
      return;
    }
    // 成员变动：x 1=自己被踢 0=主动离队；player=变动者。
    case 12: {
      const auto leaver = name_of(r.player.get());
      const bool me = r.to_id == ServerMain::local_addr_;
      if (me) {
        // 自己离队/被踢：清空队伍数据（队伍窗口保持打开，显示 0/6）。
        const bool was_captain =
            data.has_value() && data->captain_id == ServerMain::local_addr_;
        data = std::nullopt;
        if (r.x == 1) {
          add_chat(WzResource::LoadMSString(
              u"party/t0", u"从组队被退出了。"));  // 095 String[324]
        } else if (was_captain) {
          add_chat(WzResource::LoadMSString(
              u"party/t1", u"队长退出，组队解散了。"));  // 095 String[329]
        } else {
          add_chat(WzResource::LoadMSString(
              u"party/t2", u"你离开了组队。"));  // 095 String[325]
        }
      } else if (r.x == 1) {
        // 095 String[326]：'%s'玩家从组队被退出了。
        add_chat(leaver + WzResource::LoadMSString(u"party/t3",
                                                   u"玩家从组队被退出了。"));
      } else {
        // 095 String[327]：'%s'玩家离开组队。
        add_chat(leaver +
                 WzResource::LoadMSString(u"party/t4", u"玩家离开组队。"));
      }
      return;
    }
    // 解散（队长退队）：其余成员清空队伍。
    case 14: {
      data = std::nullopt;
      add_chat(WzResource::LoadMSString(
          u"party/t5", u"队长退出组队，组队结束了。"));  // 095 String[328]
      return;
    }
    // 新成员加入（player=加入者；随后 step7 全量会刷新数据）。
    case 15: {
      const auto joiner = name_of(r.player.get());
      if (joiner == CharacterGameInstance::self_.name) {
        add_chat(WzResource::LoadMSString(u"party/t6",
                                          u"加入组队。"));  // 095 String[330]
      } else {
        // 095 String[331]：'%s'玩家参加到组队。
        add_chat(joiner +
                 WzResource::LoadMSString(u"party/t7", u"玩家参加到组队。"));
      }
      return;
    }
    // 已邀请回执（095 String[5514]：你已邀请"%s"加入你的队伍。）。
    case 16: {
      const auto invited = name_of(r.player.get());
      if (invited != u"???") {
        add_chat(WzResource::LoadMSString(u"party/t8", u"你已邀请") + invited +
                 WzResource::LoadMSString(u"party/t9", u"加入你的队伍。"));
      } else {
        add_chat(WzResource::LoadMSString(u"party/t10", u"已发送组队邀请。"));
      }
      return;
    }
    // 17：已经在其他组（step 17 带上了被邀请人，聊天栏提示要展示名字）。
    case 17: {
      const auto invited = name_of(r.player.get());
      if (invited == u"???") {
        add_chat(WzResource::LoadMSString(
            u"party/t11", u"已经加入其他组。"));  // 095 String[332]
      } else if (WzResource::GetLanguage() == WzLanguage::kEnglish) {
        add_chat(invited + u" has already joined another party.");
      } else {
        add_chat(invited + WzResource::LoadMSString(
                                u"party/t11", u"已经加入其他组。"));
      }
      return;
    }
    // 20：队长变更（x=1 队长掉线，x=0 主动转让）。
    case 20: {
      const auto who = name_of(r.player.get());
      if (r.x == 1) {
        add_chat(who + WzResource::LoadMSString(
                           u"party/t12", u"由于队长掉线，成为了新队长。"));
      } else {
        add_chat(who +
                 WzResource::LoadMSString(u"party/t13", u"成为了新队长。"));
      }
      return;
    }
    // 23：不是队长（踢人/转让等操作被拒）。
    case 23: {
      add_chat(
          WzResource::LoadMSString(u"party/t14", u"只有队长才能执行该操作。"));
      return;
    }
    // 24：对方不是自己的队员。
    case 24: {
      add_chat(
          WzResource::LoadMSString(u"party/t15", u"对方不是你的组队成员。"));
      return;
    }
    // 25：无法转让队长（095 String[4089]：必须同图）。
    case 25: {
      add_chat(WzResource::LoadMSString(u"party/t16",
                                        u"只能转让给同一张地图的组队成员。"));
      return;
    }
    // 18：组队成员已满。
    case 18: {
      add_chat(WzResource::LoadMSString(u"party/t17",
                                        u"组成员已满。"));  // 095 String[335]
      return;
    }
    // 21：只有队长才能邀请。
    case 21: {
      add_chat(WzResource::LoadMSString(
          u"party/t18", u"只有队长才能邀请。"));  // 095 String[321]
      return;
    }
    // 19：对方拒绝了邀请。
    case 19: {
      const auto refuser = name_of(r.player.get());
      if (refuser != u"???") {
        add_chat(refuser +
                 WzResource::LoadMSString(u"party/t19", u"拒绝了组队邀请。"));
      } else {
        add_chat(
            WzResource::LoadMSString(u"party/t20", u"对方拒绝了组队邀请。"));
      }
      return;
    }
    // 13：没有参加的组队。
    case 13: {
      add_chat(WzResource::LoadMSString(
          u"party/t21", u"没有参加的组队。"));  // 095 String[334]
      return;
    }
    default: {
      return;
    }
  }
}

std::optional<ServerParty> ServerPartyInstance::LoadClientParty(
    uint64_t client_id) {
  for (const auto& [k, v] : data_) {
    auto clients = v.client_ids;
    if (std::ranges::contains(clients, client_id)) {
      return v;
    }
  }
  return std::nullopt;
}

}  // namespace sdlms
