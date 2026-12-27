#pragma once

#include "src/common/flatbuffers/common.h"

#include <uv.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

namespace sdlms {

// 一次 ServerScene 的可靠分块传输（服务端侧）。
struct ServerSceneTransfer {
  bool active = false;
  uint64_t transfer_id = 0;
  uint64_t request_id = 0;
  uint32_t map_id = 0;
  uint32_t total_size = 0;
  uint32_t chunk_count = 0;
  // 一轮发送的游标；收到部分 ACK 后下一轮跳过已确认块。
  uint32_t send_cursor = 0;
  uint32_t received_count = 0;
  uint64_t round_ready_ms = 0;
  uint64_t last_activity_ms = 0;
  // 已序列化的完整 NetPacket，每个元素是一条可直接 ServerSend 的块报文。
  std::vector<std::vector<uint8_t>> chunks;
  // received 位图，长度 ceil(chunk_count / 8)。
  std::vector<uint8_t> received;
};

struct ServerClient {
  uint64_t client_id;
  uint64_t map_id;

  fbs::PlayerT player_t;
  uint64_t heartbeat;

  // 收到完整快照并回 ClientSceneAck 之前为 false：期间推给该客户端的其它
  // 服务器消息进入 outbox，待确认后再按原顺序补发。
  bool scene_ready = false;
  bool outbox_paused = false;
  std::deque<std::vector<uint8_t>> outbox;
  std::size_t outbox_bytes = 0;
  ServerSceneTransfer scene_transfer;
};

}  // namespace sdlms
