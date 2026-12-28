#include "src/client/game_instance/popup_tip_game_instance.h"

#include "src/client/game/game_popup_tip.h"
#include "src/client/game_instance/audio_game_instance.h"

namespace sdlms {

namespace {

// 请求类提示（组队/交易/聊天邀请）的停留时间。
// maplegd 的 RequestNotice 停 180 秒（它的服务端不设邀请超时）；
// sdlMS 的邀请 30 秒就过期，气泡挂久了只会留下点不出结果的按钮，
// 所以两边对齐到 30 秒。
constexpr uint64_t kRequestHoldMs = 30 * 1000;

}  // namespace

bool PopupTipGameInstance::CheckType(PopupTipEnums type) {
  for (int i = 0; i < data_.size(); i++) {
    if (data_[i].type == type) {
      return false;
    }
  }
  return true;
}

void PopupTipGameInstance::AddTip(PopupTipEnums type, fbs::PlayerT player_t) {
  // 已有同类型邀请时往上叠一层，避免新的把旧的盖住
  int slot = 0;
  for (const auto& t : data_) {
    if (t.type == PopupTipEnums::kParty || t.type == PopupTipEnums::kTrade) {
      ++slot;
    }
  }

  if (!CheckType(type)) {
    return;
  }
  GamePopupTip tp;
  tp.type = type;
  tp.data = player_t;
  // 组队/交易邀请按已有条数往上叠，新的不会盖住旧的
  if (type == PopupTipEnums::kParty || type == PopupTipEnums::kTrade) {
    tp.slot = slot;
  }
  // 请求类提示的停留时间 = 服务端邀请的有效期（30 秒），
  // 免得气泡还挂着、点 OK 却已经过期（maplegd 服务端不超时，气泡停 180 秒）。
  tp.destroy = Window::dt_now_ + kRequestHoldMs;
  data_.emplace_back(tp);
  AudioGameInstance::PlayNow(u"UI.img/Invite");
}

void PopupTipGameInstance::AddTradeTip(uint64_t trade_id,
                                       fbs::PlayerT player_t) {
  // 交易邀请不按类型去重：旧实现"同类只留一条"会把后到的邀请直接吞掉，
  // 发起方那边就一直挂在"等待对方接受"里（服务端 30 秒后才超时）。
  // 这里改成按条叠放（slot 递增），谁都能被看见、被回答。
  // 但**同一单**（trade_id 相同）只留一条：交易事件走可靠投递，邀请包被重传时
  // 会再来一次，不去重就会叠出两个气泡。
  for (const auto& t : data_) {
    if (t.type != PopupTipEnums::kTrade) {
      continue;
    }
    const auto* inv = std::any_cast<GameTradeInviteTip>(&t.data);
    if (inv != nullptr && inv->trade_id == trade_id) {
      return;
    }
  }
  int slot = 0;
  for (const auto& t : data_) {
    if (t.type == PopupTipEnums::kParty || t.type == PopupTipEnums::kTrade) {
      ++slot;
    }
  }
  GamePopupTip tp;
  tp.type = PopupTipEnums::kTrade;
  GameTradeInviteTip inv;
  inv.trade_id = trade_id;
  inv.player = std::move(player_t);
  tp.data = std::move(inv);
  tp.slot = slot;
  tp.destroy = Window::dt_now_ + kRequestHoldMs;
  data_.emplace_back(tp);
  AudioGameInstance::PlayNow(u"UI.img/Invite");
}

void PopupTipGameInstance::Load() {
  data_.clear();
  suppress_quest_tip_ = true;
}

void PopupTipGameInstance::EndLoad() {
  suppress_quest_tip_ = false;
}

void PopupTipGameInstance::AddQuestTip(const std::u16string& id) {
  if (suppress_quest_tip_) {
    return;
  }
  GamePopupTip tp;
  tp.type = PopupTipEnums::kQuest;
  tp.data = id;
  // maplegd QuestCompleteNotice.HOLD_MS = 6000
  tp.destroy = Window::dt_now_ + 6 * 1000;
  data_.emplace_back(tp);
  // 任务条件满足 / 新的任务 pop_tip
  AudioGameInstance::PlayNow(u"UI.img/Invite");
}

void PopupTipGameInstance::AddMapleChatTip(uint64_t sn, fbs::PlayerT player_t) {
  if (!CheckType(PopupTipEnums::kMapleChat)) {
    return;
  }
  GamePopupTip tp;
  tp.type = PopupTipEnums::kMapleChat;
  GameMapleChatInviteTip inv;
  inv.sn = sn;
  inv.player = std::move(player_t);
  tp.data = std::move(inv);
  tp.destroy = Window::dt_now_ + kRequestHoldMs;
  data_.emplace_back(tp);
  // 所有请求类 poptip 弹出时都播提示音（MapleChat 邀请也一样）。
  AudioGameInstance::PlayNow(u"UI.img/Invite");
}

}  // namespace sdlms
