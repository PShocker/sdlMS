#pragma once

#include "src/common/flatbuffers/client.h"
#include "src/server/server/server_scene.h"

#include <cstdint>
#include <flat_map>
#include <vector>

namespace sdlms {

class ServerSceneInstance {
 private:
  struct SceneEntryRequest {
    uint64_t request_id = 0;
    uint32_t map_id = 0;
    bool transfer_started = false;
    bool completed = false;
    uint64_t transfer_id = 0;
  };

  static void CleanClient(uint64_t client_id, fbs::ClientSceneT client_scene);
  static void SaveClient(uint64_t client_id, fbs::ClientSceneT client_scene);
  // 构建 ServerScene{fade=true} 快照并序列化成完整 NetPacket 字节。
  static std::vector<uint8_t> BuildSceneSnapshot(
      uint64_t client_id, fbs::ClientSceneT client_scene);
  static void SendInScene(uint64_t client_id, fbs::ClientSceneT client_scene);
  static void SendInFade(uint64_t client_id, fbs::ClientSceneT client_scene);
  static void InitScene(uint64_t client_id, fbs::ClientSceneT client_scene);
  // 只给客户端发一条 ServerScene{fade=false}，让它自己 EnterPrepare。
  // 同进程的本地玩家也必须走这条路：直接推整张场景会在服务端 tick 里
  // 重入客户端进图逻辑。
  static void NotifyWarp(uint64_t client_id, uint32_t map_id);

 public:
  static void HandleScene(uint64_t client_id, fbs::ClientSceneT client_scene);

  // 服务端主动把玩家送到另一张图：组队任务阶段推进、超时/通关回城用。
  // 所有客户端统一只收 ServerScene{fade=false} 通知，再走正常的可靠分块快照。
  static void WarpClient(uint64_t client_id, uint32_t map_id);
  // 客户端 ACK：记录已收到的块，全部到齐后把暂存广播放行并广播入场。
  static void HandleSceneAck(uint64_t client_id, fbs::ClientSceneAckT& ack);
  // 每帧：按小窗口发送/重传快照块，排空已确认客户端的暂存广播，清理超时。
  static bool Run();
  // 客户端退出时清掉握手请求状态（clients_ 里的传输/暂存随记录一起销毁）。
  static void OnClientExit(uint64_t client_id);

  //   注意，地图可能存在组队地图，如果是组队图，高32位是原始地图id，低32是组队地图的组队号
  static inline std::flat_map<uint64_t, ServerSceneState> scenes_;
  static inline std::flat_map<uint64_t, SceneEntryRequest> entry_requests_;
  static inline uint64_t next_transfer_id_ = 0;
};

}  // namespace sdlms
