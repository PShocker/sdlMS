#pragma once

#include "src/common/flatbuffers/client.h"
#include "src/server/server/server_scene.h"

#include <cstdint>
#include <flat_map>
#include <vector>

namespace sdlms {

class ServerSceneInstance {
 private:
  static void CleanClient(uint64_t client_id, fbs::ClientSceneT client_scene);
  static void SaveClient(uint64_t client_id, fbs::ClientSceneT client_scene);
  static void SendSceneClients(uint64_t client_id,
                               fbs::ClientSceneT client_scene);
  static void SendInScene(uint64_t client_id, fbs::ClientSceneT client_scene);
  static void SendInFade(uint64_t client_id, fbs::ClientSceneT client_scene);
  static void InitScene(uint64_t client_id, fbs::ClientSceneT client_scene);
  // 只给客户端发一条 ServerScene{fade=false}，让它自己 EnterPrepare。
  // 同进程的本地玩家必须走这条路：直接推整张场景会重入客户端进图逻辑。
  static void NotifyWarp(uint64_t client_id, uint32_t map_id);

 public:
  static void HandleScene(uint64_t client_id, fbs::ClientSceneT client_scene);

  // 服务端主动把玩家送到另一张图：组队任务阶段推进、超时/通关回城用。
  // 远端客户端直接推整张场景；同进程的本地玩家只发 ServerScene{fade=false}，
  // 由客户端自己 EnterPrepare 走正常换图握手。
  static void WarpClient(uint64_t client_id, uint32_t map_id);

  //   注意，地图可能存在组队地图，如果是组队图，高32位是原始地图id，低32是组队地图的组队号
  static inline std::flat_map<uint64_t, ServerSceneState> scenes_;
};

}  // namespace sdlms
