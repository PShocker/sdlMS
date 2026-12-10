#pragma once

// 影分身（4111001）投掷物加倍。
//
// 095 里影分身会跟着本体一起扔出飞镖：本体每发一颗，影分身也发一颗
// （从身后出手、稍晚一点）。伤害线已经由 CreateAttackPayload 的
// Shadow Partner 追加一条计算，这里只补客户端可见的第二颗飞行道具。

#include "src/client/game/game_skill.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/request/client_request.h"
#include "src/server/server_instance/server_ball_instance.h"

#include <algorithm>

namespace sdlms {

inline bool ShadowPartnerActive() {
  return std::ranges::any_of(SkillGameInstance::ski_,
                             [](const GameSkill& s) {
                               return s.id == u"4111001";
                             });
}

// 发送本体弹道；影分身激活时额外发一颗平行轨迹的复制弹道。
inline void SendBallWithShadow(fbs::ClientCharacterBallT& cct) {
  ClientRequest::SendToHost(cct);
  ServerBallInstance::HandleServerB(cct.payload);
  if (!ShadowPartnerActive() || cct.payload == nullptr ||
      cct.payload->ball == nullptr) {
    return;
  }
  fbs::ClientCharacterBallT shadow = cct;  // 深拷贝弹道
  auto* ball = shadow.payload->ball.get();
  // 从人物身后出手：朝右时在左侧，朝左时在右侧。
  const float offset =
      CharacterGameInstance::self_.flip == 1 ? -26.0f : 26.0f;
  ball->x1 += offset;
  // x2 is mob-relative once the ball targets a mob (closest_pos - mob.pos),
  // so only x1 gets the world-space offset.
  ball->delay += 40;  // 影分身稍晚出手
  ClientRequest::SendToHost(shadow);
  ServerBallInstance::HandleServerB(shadow.payload);
}

}  // namespace sdlms
