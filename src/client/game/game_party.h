#pragma once

#include "src/common/flatbuffers/common.h"

#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <string>
#include <vector>

namespace sdlms {

// 组队员条目：名字 + 等级 + HP（095 PARTYDATA.party.anLevel / HP 显示）。
struct GamePartyMember {
  fbs::PlayerT player;
  uint32_t hp = 0;
  uint32_t max_hp = 0;
  // 成员所在地图（对齐 maplegd ServerParty.members 的 map_id）。世界地图
  // 在当前 WorldMap 的对应 spot 上画 partyPos；0 表示不可见。
  uint32_t map_id = 0;
  // 服务端成员掉线即判退队（偏离 095 掉线保留），正常收到的成员都在线；
  // 保留 online 标记用于灰显兼容。
  bool online = true;
};

struct GameParty {
  uint64_t captain_id = 0;
  std::vector<GamePartyMember> members;  // 队长在首位（095 adwCharacterID[0] 为开队者）
};

}  // namespace sdlms
