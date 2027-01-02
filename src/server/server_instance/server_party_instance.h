#pragma once

#include "src/common/flatbuffers/client.h"
#include "src/common/flatbuffers/server.h"
#include "src/server/server/server_party.h"

#include <cstdint>
#include <flat_map>
#include <optional>

namespace sdlms {

class ServerPartyInstance {
 private:
  static ServerParty& LoadParty(uint64_t captain_id);

 public:
  static inline std::flat_map<uint64_t, ServerParty> data_;

  static std::optional<ServerParty> LoadClientParty(uint64_t client_id);

  static void HandleParty(uint64_t client_id, fbs::ClientCharacterPartyT& r);
  static void HandleServerParty(uint64_t client_id,
                                fbs::ServerCharacterPartyT& r);
  // 只同步某位队员的 HP（095 组队血条实时刷新）：发 ServerCharacterPartyHp，
  // 不再重发整份队伍。
  static void HandleServerPartyHp(uint64_t client_id,
                                  fbs::ServerCharacterPartyHpT& r);
  // 帧循环：清理过期邀请；成员掉线由服务端判定退队（偏离 095 掉线保留），
  // 队长掉线则把队长转让给队伍中的下一个人。
  static bool Run();
  // 队伍成员变动、成员换图或资料变化后向全员刷新一次全量队伍（可靠
  // step 7，含成员地图）。HP 变化不要用它，走 SyncClientPartyHp。
  static void SyncClientParty(uint64_t client_id);
  // 某位队员的 HP/MAX_HP 变化：只把这一个人推给全队（不再重发整份队伍）。
  static void SyncClientPartyHp(uint64_t client_id);
};

}  // namespace sdlms
