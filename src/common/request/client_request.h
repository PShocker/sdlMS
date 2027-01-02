#pragma once

#include "src/common/flatbuffers/client.h"
#include "src/common/flatbuffers/protocol.h"
#include "src/server/server_main.h"

#include <cstdint>

namespace sdlms {

class ClientRequest {
 public:
  template <typename T>
  static void SendToHost(T& message_data) {
    // 构建 NetPacket
    fbs::NetPacketT packet;
    fbs::NetPayloadUnion u;
    u.Set((message_data));
    packet.payload = u;

    // 序列化并发送
    flatbuffers::FlatBufferBuilder builder;
    auto packet_offset = fbs::NetPacket::Pack(builder, &packet);
    builder.Finish(packet_offset);
    auto addr = ServerMain::host_ ? &ServerMain::host_addr_ : nullptr;

    auto point = builder.GetBufferPointer();
    auto size = builder.GetSize();
    ServerMain::ServerSend(point, size, addr);
  }

  // ---- 可靠服务端消息（ServerReliableSystem）的回执 ----
  //
  // 收到并应用了一条「带 ACK 重传」的服务端消息后回一条，服务端据此停止重传。
  // 重复收到的同一条消息也要回 ACK——不回的话服务端会一直重发到死线。
  // 每种下层消息一张回执表，这里只按种类给几个薄封装，参数就是那张表的键。

  // 怪物死亡/复活（ServerMobLifeState）：认版本号。
  static void SendMobLifeAck(uint32_t map_id, uint32_t mob_index,
                             uint64_t life_version) {
    fbs::ClientMobLifeAckT ack{.map_id = map_id,
                               .mob_index = mob_index,
                               .life_version = life_version};
    SendToHost(ack);
  }

  // 丢地回执（ServerCharacterDrop）。
  static void SendCharacterDropAck(uint32_t map_id, uint64_t random_id) {
    fbs::ClientCharacterDropAckT ack{.map_id = map_id,
                                     .random_id = random_id};
    SendToHost(ack);
  }

  // 拾取成功回执（ServerCharacterPick）。
  static void SendCharacterPickAck(uint32_t map_id, uint64_t random_id) {
    fbs::ClientCharacterPickAckT ack{.map_id = map_id,
                                     .random_id = random_id};
    SendToHost(ack);
  }

  // 有人进图（ServerCharacterIn）。
  static void SendCharacterInAck(uint32_t map_id, uint64_t client_id) {
    fbs::ClientCharacterInAckT ack{.map_id = map_id, .client_id = client_id};
    SendToHost(ack);
  }

  // 有人离场（ServerCharacterOut）。
  static void SendCharacterOutAck(uint32_t map_id, uint64_t client_id) {
    fbs::ClientCharacterOutAckT ack{.map_id = map_id, .client_id = client_id};
    SendToHost(ack);
  }

  // ServerCharacter（同图玩家的整份角色数据更新）的可靠回执：
  // client_id 是该角色所属的玩家，request_id 是 ServerCharacter.request_id。
  static void SendCharacterSyncAck(uint32_t map_id, uint64_t client_id,
                                   uint64_t request_id) {
    fbs::ClientCharacterAckT ack{
        .map_id = map_id,
        .client_id = client_id,
        .request_id = request_id,
    };
    SendToHost(ack);
  }

  // ServerCharacterLvUp（同图有人升级）的可靠回执：client_id 是升级的那个人，
  // seq 是 ServerCharacterLvUp.seq（重传时号不变，重复/迟到的也要回）。
  static void SendCharacterLvUpAck(uint32_t map_id, uint64_t client_id,
                                   uint64_t seq) {
    fbs::ClientCharacterLvUpAckT ack{
        .map_id = map_id,
        .client_id = client_id,
        .seq = seq,
    };
    SendToHost(ack);
  }

  // ServerCharacterDie（同图有人死亡）的可靠回执：client_id 是死亡者，
  // request_id 是 ServerCharacterDie.request_id（重传时不变）。
  static void SendCharacterDieAck(uint32_t map_id, uint64_t client_id,
                                  uint64_t request_id) {
    fbs::ClientCharacterDieAckT ack{
        .map_id = map_id,
        .client_id = client_id,
        .request_id = request_id,
    };
    SendToHost(ack);
  }

  // ServerCharacterParty step=7（可靠全量队伍快照）的回执：seq 是
  // ServerCharacterParty.seq，重传时不变；重复/迟到的也要回。
  static void SendPartyAck(uint64_t seq) {
    fbs::ClientCharacterPartyAckT ack{.seq = seq};
    SendToHost(ack);
  }

  // 中途造怪的一整批（ServerCreateMob）。
  static void SendCreateMobAck(uint32_t map_id, uint32_t mob_index) {
    fbs::ClientCreateMobAckT ack{.map_id = map_id, .mob_index = mob_index};
    SendToHost(ack);
  }

  // 掉落出现的一整批（ServerCreateDrop）。
  static void SendCreateDropAck(uint32_t map_id, uint64_t random_id) {
    fbs::ClientCreateDropAckT ack{.map_id = map_id, .random_id = random_id};
    SendToHost(ack);
  }

  // 掉落消失的一整批（ServerDropFade）。
  static void SendDropFadeAck(uint32_t map_id, uint64_t random_id) {
    fbs::ClientDropFadeAckT ack{.map_id = map_id, .random_id = random_id};
    SendToHost(ack);
  }

  // 交易事件（ServerCharacterTrade）：认的是那条事件的序号。
  static void SendTradeEventAck(uint64_t event_seq) {
    fbs::ClientTradeEventAckT ack{.event_seq = event_seq};
    SendToHost(ack);
  }

  // 客户端请求号：丢地/拾取这类「发出去要等回执」的请求带上它，重发时
  // 保持不变，服务端据此认出「这是同一个请求」，只补回执不再重复执行。
  static uint64_t NextRequestId() {
    static uint64_t next = 0;
    return ++next;
  }
};

}  // namespace sdlms
