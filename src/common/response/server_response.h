#pragma once

#include "src/common/flatbuffers/protocol.h"
#include "src/common/flatbuffers/server.h"
#include "src/server/server_main.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace sdlms {

class ServerResponse {
 public:
  // 把一条消息序列化为顶层 NetPacket 字节。可靠场景快照需要先拿到完整字节
  // 再切块，不能直接交给 uv_udp_send。
  template <typename T>
  static std::vector<uint8_t> Serialize(T& message_data) {
    fbs::NetPacketT packet;
    fbs::NetPayloadUnion u;
    u.Set((message_data));
    packet.payload = u;

    flatbuffers::FlatBufferBuilder builder;
    auto packet_offset = fbs::NetPacket::Pack(builder, &packet);
    builder.Finish(packet_offset);
    auto point = builder.GetBufferPointer();
    auto size = builder.GetSize();
    return std::vector<uint8_t>(point, point + size);
  }

  template <typename T>
  static void SendToClient(uint64_t client_id, T& message_data) {
    const auto bytes = Serialize(message_data);
    SendRawToClient(client_id, bytes.data(), bytes.size());
  }

  // 心跳应答等控制包必须绕过进图暂存队列：否则客户端会因收不到心跳而
  // 在加载期间误判断线并退出（它们足够小，不会影响快照的发送节奏）。
  template <typename T>
  static void SendImmediately(uint64_t client_id, T& message_data) {
    const auto bytes = Serialize(message_data);
    ServerMain::ServerSend(bytes.data(), bytes.size(), client_id);
  }

  // 所有普通服务器消息的出口：目标客户端正在等场景快照（或还在补发暂存
  // 消息）时先入队，否则直接发送。可靠快照的块走 ServerMain::ServerSend，
  // 不经过这个队列。
  static void SendRawToClient(uint64_t client_id, const uint8_t* data,
                              std::size_t len);
};

}  // namespace sdlms
