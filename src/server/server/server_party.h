#pragma once

#include "src/common/flatbuffers/server.h"

#include <cstdint>
#include <vector>

namespace sdlms {

// 095 组队（PARTYDATA）：上限 6 人，队长（Boss）在首位。
struct ServerParty {
  uint64_t id = 0;
  uint64_t captain = 0;
  std::vector<uint64_t> client_ids;  // 含队长，队长在首位

  // 成员掉线即由服务端判定退队（偏离 095 掉线保留）：退队广播（step 12）时
  // 掉线者已不在 clients_ 里，所以要缓存他们的展示数据来补名字。
  // 与 client_ids 同序：在线时刷新缓存，掉线后用最后一次的数据。
  std::vector<fbs::PlayerT> players;
  std::vector<uint32_t> hp;
  std::vector<uint32_t> max_hp;
  // 与 client_ids 同序的成员所在地图（对齐 maplegd ServerParty.members 的
  // map_id，是世界地图 partyPos 的来源）。
  std::vector<uint32_t> map_ids;
  uint8_t online_mask = 0;  // 上次广播的在线位掩码（bit i = 第 i 位在线）

  // 095：解散时全员收到变动；本实现用 id 递增区分不同队伍。
  static constexpr size_t kMaxMembers = 6;
};

// 待处理的入队邀请（095 PartyInvite 30 秒有效期）。
struct ServerPartyInvite {
  uint64_t from_captain = 0;  // 邀请发起人（必为队长）
  uint64_t to_client = 0;
  uint64_t expire = 0;        // Window::dt_now_ + 30s
};

}  // namespace sdlms
