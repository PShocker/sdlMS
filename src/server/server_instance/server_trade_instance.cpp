#include "src/server/server_instance/server_trade_instance.h"

#include "src/client/game/game_popup_tip.h"
#include "src/client/game_instance/popup_tip_game_instance.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system/ui/option_ui_system.h"
#include "src/client/system/ui/trade_ui_system.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/flatbuffers/server.h"
#include "src/common/request/client_request.h"
#include "src/common/response/server_response.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_character_instance.h"
#include "src/server/server_instance/server_client_instance.h"

#include <flat_map>
#include <flat_set>
#include <memory>
#include <vector>

namespace sdlms {

namespace {

// 交易配对：client_id -> 对方 client_id
std::flat_map<uint64_t, uint64_t> g_trade_pair;
// 已经撤回邀请的发起方（对方点接受时才告诉他“交易已取消”）
std::flat_set<uint64_t> g_trade_withdrawn;
// 已确认（锁定）的 client_id
std::flat_set<uint64_t> g_trade_locked;
// 双方各自放入交易的物品
std::flat_map<uint64_t, std::vector<fbs::ItemUnionUnion>> g_trade_offers;
// 双方各自放入交易的金币
std::flat_map<uint64_t, uint64_t> g_trade_meso;

void ClearTrade(uint64_t a, uint64_t b) {
  g_trade_locked.erase(a);
  g_trade_locked.erase(b);
  g_trade_pair.erase(a);
  g_trade_pair.erase(b);
  g_trade_offers.erase(a);
  g_trade_offers.erase(b);
  g_trade_meso.erase(a);
  g_trade_meso.erase(b);
  g_trade_withdrawn.erase(a);
  g_trade_withdrawn.erase(b);
}

}  // namespace

void ServerTradeInstance::HandleClientExit(uint64_t client_id) {
  // 095 MiniRoom OnLeave：成员掉线即关房、双方回滚。
  // 已建立交易（pair）时掉线：通知对方取消并清理双方全部状态，
  // 防止残留 locked 让对方永远无法成交、残留 offers 被下一个
  // 交易对象在 step=4 时凭空取走（物品复制漏洞）。
  if (auto it = g_trade_pair.find(client_id); it != g_trade_pair.end()) {
    const uint64_t other = it->second;
    fbs::ServerCharacterTradeT sct;
    sct.step = 5;  // 对方取消
    ServerResponse::SendToClient(other, sct);
    ClearTrade(client_id, other);
    return;
  }
  // 未成对阶段的残留（报价/锁定/撤回标记）：只清自己一侧。
  g_trade_locked.erase(client_id);
  g_trade_withdrawn.erase(client_id);
  g_trade_offers.erase(client_id);
  g_trade_meso.erase(client_id);
}

void ServerTradeInstance::HandleClient(uint64_t client_id,
                                       fbs::ClientCharacterTradeT& r) {
  switch (r.step) {
    case 0: {
      g_trade_withdrawn.erase(client_id);
      // 邀请：把发起者信息转发给对方。
      if (!ServerClientInstance::clients_.contains(r.to_id)) {
        return;
      }
      // 095 CUniqueModeless：已在交易中不能再次发起邀请。
      if (g_trade_pair.contains(client_id)) {
        return;
      }
      fbs::ServerCharacterTradeT sct;
      sct.step = 0;
      sct.player = std::make_unique<fbs::PlayerT>(
          ServerClientInstance::clients_[client_id].player_t);
      ServerResponse::SendToClient(r.to_id, sct);
      return;
    }
    case 1: {
      // 接受：建立交易，双方各自收到对方玩家信息并开窗。
      if (!ServerClientInstance::clients_.contains(r.to_id) ||
          g_trade_withdrawn.contains(r.to_id)) {
        // 发起方已经关掉窗口/下线：告诉接受方交易已取消
        g_trade_withdrawn.erase(r.to_id);
        fbs::ServerCharacterTradeT sct;
        sct.step = 5;
        ServerResponse::SendToClient(client_id, sct);
        return;
      }
      // 095 CUniqueModeless：双方都已在其他交易中时拒绝。
      if (g_trade_pair.contains(client_id) ||
          g_trade_pair.contains(r.to_id)) {
        return;
      }
      // 建立交易前清理双方可能残留的旧报价/锁定数据（防物品复制）。
      g_trade_offers.erase(client_id);
      g_trade_offers.erase(r.to_id);
      g_trade_meso.erase(client_id);
      g_trade_meso.erase(r.to_id);
      g_trade_locked.erase(client_id);
      g_trade_locked.erase(r.to_id);
      g_trade_pair[client_id] = r.to_id;
      g_trade_pair[r.to_id] = client_id;

      fbs::ServerCharacterTradeT sct;
      sct.step = 1;
      sct.player = std::make_unique<fbs::PlayerT>(
          ServerClientInstance::clients_[client_id].player_t);
      ServerResponse::SendToClient(r.to_id, sct);
      sct.player = std::make_unique<fbs::PlayerT>(
          ServerClientInstance::clients_[r.to_id].player_t);
      ServerResponse::SendToClient(client_id, sct);
      return;
    }
    case 2: {
      // 确认/锁定：双方都确认后发送成交(step=4)，各自带上对方物品用于结算。
      g_trade_locked.insert(client_id);
      auto it = g_trade_pair.find(client_id);
      if (it == g_trade_pair.end()) {
        return;
      }
      const uint64_t other = it->second;
      // 通知对方“我已确认”，让对方看到白色遮罩
      {
        fbs::ServerCharacterTradeT lock_ct;
        lock_ct.step = 12;
        ServerResponse::SendToClient(other, lock_ct);
      }
      if (!g_trade_locked.contains(other)) {
        return;
      }
      fbs::ServerCharacterTradeT sct;
      sct.step = 4;  // 成交
      // client_id 收到对方的物品与金币
      sct.payload = g_trade_offers[other];
      sct.meso = g_trade_meso[other];
      ServerResponse::SendToClient(client_id, sct);
      // other 收到 client_id 的物品与金币
      sct.payload = g_trade_offers[client_id];
      sct.meso = g_trade_meso[client_id];
      ServerResponse::SendToClient(other, sct);
      ClearTrade(client_id, other);
      return;
    }
    case 3: {
      // 取消：通知对方关闭。
      auto it = g_trade_pair.find(client_id);
      if (it == g_trade_pair.end()) {
        // 还没建立交易（对方还在邀请气泡里）：先记下撤回，等对方点“接受”
        // 时再告诉他交易已取消（气泡先留着）。
        g_trade_withdrawn.insert(client_id);
        return;
      }
      const uint64_t other = it->second;
      fbs::ServerCharacterTradeT sct;
      sct.step = 5;  // 取消
      ServerResponse::SendToClient(other, sct);
      ClearTrade(client_id, other);
      return;
    }
    case 11: {
      // 交易留言：转发给对方（step 7），发送方本地回显。
      auto it = g_trade_pair.find(client_id);
      if (it == g_trade_pair.end()) {
        return;
      }
      fbs::ServerCharacterTradeT sct;
      sct.step = 7;
      sct.msg = std::move(r.msg);
      ServerResponse::SendToClient(it->second, sct);
      return;
    }
    case 9: {
      // 对方拒绝交易：通知发起方关窗，清理双方全部状态防物品复制。
      fbs::ServerCharacterTradeT sct;
      sct.step = 9;
      ServerResponse::SendToClient(r.to_id, sct);
      ClearTrade(client_id, r.to_id);
      return;
    }
    case 10: {
      // 更新报价：记录本方物品与金币，转发给对方显示。
      g_trade_offers[client_id] = r.payload;
      g_trade_meso[client_id] = r.meso;
      auto it = g_trade_pair.find(client_id);
      if (it == g_trade_pair.end()) {
        return;
      }
      fbs::ServerCharacterTradeT sct;
      sct.step = 6;  // 对方报价更新
      sct.payload = g_trade_offers[client_id];
      sct.meso = g_trade_meso[client_id];
      ServerResponse::SendToClient(it->second, sct);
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
        ct.step = 9;
        ClientRequest::SendToHost(ct);
        break;
      }
      PopupTipGameInstance::AddTip(PopupTipEnums::kTrade, *r.player);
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
      TradeUiSystem::waiting_ = false;
      TradeUiSystem::Open();
      break;
    }
    case 7: {
      // 对方发来的交易留言。
      if (!r.msg.empty()) {
        TradeUiSystem::messages_.push_back(
            TradeUiSystem::other_.name + u" : " +
            std::u16string{r.msg.begin(), r.msg.end()});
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
      TradeUiSystem::ApplyTrade();
      TradeUiSystem::Close();
      break;
    }
    case 9: {
      // 对方拒绝交易：弹提示，点确定后关交易栏。
      // 拒绝后不再渲染对方人物（partner_left_ 会让 RenderAvatars 只画自己）
      // 只有发起方还停留在交易栏（waiting_ 或交易窗开着）时才弹提示，
      // 已经关窗/离开的玩家不该被打扰。
      const bool still_in_trade = TradeUiSystem::waiting_ ||
                                  TradeUiSystem::IsOpen();
      TradeUiSystem::waiting_ = false;
      TradeUiSystem::partner_left_ = true;
      if (!still_in_trade) {
        break;
      }
      NoticeUiSystem::Close();  // 先关掉可能还挂着的提示，保证这次能弹出来
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
      NoticeUiSystem::notice_text_ = WzResource::LoadMSString(u"tradeRejected");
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