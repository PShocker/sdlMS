#pragma once

#include "src/client/window/window.h"
#include "src/common/flatbuffers/common.h"

#include <any>
#include <cstdint>

namespace sdlms {

enum class PopupTipEnums {
  kTrade,
  kParty,
  kQuest,
  // MapleChat 聊天邀请（095 CUIFadeYesNo CreateMSMInvite）。
  kMapleChat,
};

// MapleChat 聊天邀请提示：sn = 邀请人所在房间 SN。
struct GameMapleChatInviteTip {
  uint64_t sn = 0;
  fbs::PlayerT player;
};

// 交易邀请提示：trade_id = 服务端下发的交易单号（接受时原样回传，防止凭空配对）。
struct GameTradeInviteTip {
  uint64_t trade_id = 0;
  fbs::PlayerT player;
};

struct GamePopupTip {
  PopupTipEnums type;
  int32_t alpha = 0;
  uint64_t destroy = Window::dt_now_ + 120 * 1000;
  std::any data;
  // 同类型邀请的堆叠槽位（0 = 最下面，1 = 往上一格）
  int slot = 0;
};

}  // namespace sdlms
