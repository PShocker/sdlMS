#pragma once

#include "src/common/flatbuffers/client.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/flatbuffers/server.h"
#include "src/server/server/server_drop.h"

#include <cstdint>
#include <flat_map>

namespace sdlms {

class ServerDropInstance {
 private:
  static float CalAvailableTime(float y1, float y2);

 public:
  // 095 掉落归属：owner = 归属者 client_id（0 = 无归属），party_share =
  // true 时同队可拾取（怪掉落的 ownType=1 语义）。落地 5 秒保护期内
  // 非归属者拾取会被服务端拒绝。
  static void SaveDrop(uint64_t map_id, const fbs::DropT& drop,
                       uint64_t owner = 0, bool party_share = false,
                       bool from_character = false);
  static void SaveDelayDrop(uint64_t map_id, uint64_t d,
                            const fbs::DropT& drop, uint64_t owner = 0,
                            bool party_share = false);

  static std::vector<std::unique_ptr<fbs::DropT>> CreateDts(
      const std::vector<fbs::DropT>& dts, uint32_t map_id);

  static void HandleServerDt(const fbs::DropT& dt);
  static void HandleServerSceneDt(const fbs::DropT& dt);
  static void HandleClientDrop(uint64_t client_id,
                               fbs::ClientCharacterDropT& r);
  static void HandleClientDropFade(fbs::ClientDropFadeT& r);
  static void HandlePick(uint64_t client_id, fbs::ClientCharacterPickT& r);
  static void HandleServerPick(uint64_t client_id,
                               fbs::ServerCharacterPickT& r);
  static void HandleServerDrop(uint64_t client_id,
                               fbs::ServerCharacterDropT& r);

  static void HandleServerDropFade(fbs::ServerDropFadeT& r);

  static void HandleClientCreateDrop(uint64_t client_id,
                                     fbs::ClientCreateDropT& r);
  static void HandleServerCreateDrop(uint64_t client_id,
                                     fbs::ServerCreateDropT& r);

  // 清理丢地/拾取请求的去重记忆（ServerDropSystem::Run 每帧调用）。
  static void RunHousekeeping();
};

}  // namespace sdlms
