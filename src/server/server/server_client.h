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
  // 已处理的最近一次 ClientCharacter.request_id：客户端没收到 ACK 会重发同一个
  // 请求号，这里用来只补 ACK、不重复广播（UDP 乱序时旧请求也直接忽略）。
  uint64_t character_sync_request_id = 0;
  // 已处理的最近一次 ClientCharacterDie.request_id：客户端没收到
  // ServerCharacterDieAck 会用同一个号重发，这里用来只补 ACK、不重复广播。
  uint64_t die_request_id = 0;

  // 收到完整快照并回 ClientSceneAck 之前为 false：期间推给该客户端的其它
  // 服务器消息进入 outbox，待确认后再按原顺序补发。
  bool scene_ready = false;
  bool outbox_paused = false;
  std::deque<std::vector<uint8_t>> outbox;
  std::size_t outbox_bytes = 0;
  ServerSceneTransfer scene_transfer;
};

}  // namespace sdlms
