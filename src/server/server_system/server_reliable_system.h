#pragma once

#include "src/common/response/server_response.h"

#include <cstdint>
#include <flat_map>
#include <vector>

namespace sdlms {

// 服务端 → 客户端「一次性权威消息」的可靠投递。
//
// 裸 UDP 上一条只发一次的下行消息丢了，两边就永久不一致：怪物生死丢了别人
// 一直看见活怪、拾取回执丢了道具直接蒸发、丢地回执丢了光标永久持物、
// 角色进出图丢了会留下幽灵玩家。这类消息一律走这里：
//   * 发出时按收件人各存一份序列化字节；
//   * 每 kRetryMs 给还没确认的收件人重传一次（只对已经进图就绪的客户端，
//     正在等场景快照的客户端，最初那份在 outbox 里排队，等它 Enter + ACK）；
//   * 收到客户端对应那张 *Ack 回执表才停止，或到 kDeadlineMs 放弃。
//
// 客户端按 (kind, map_id, key, version) 幂等处理：重复到达只补一次 ACK，
// 不重复结算经验/掉落/入包。
class ServerReliableSystem {
 public:
  // 消息种类：待确认表内部按它归类（线上的回执已经按种类拆成一一对应的
  // Client*Ack 表，由 request_handler 把字段摊成 (kind, map_id, key, version)
  // 再交进来）。
  enum Kind : uint8_t {
    // ServerMobLifeState：key = mob_index，version = life_version。
    kMobLife = 0,
    // ServerCharacterDrop：key = 掉落 random_id。
    kDropReply = 1,
    // ServerCharacterPick：key = 掉落 random_id。
    kPickReply = 2,
    // ServerCharacterIn：key = 进图者的 client_id。
    kCharacterIn = 3,
    // ServerCharacterOut：key = 离场者的 client_id。
    kCharacterOut = 4,
    // ServerCreateMob：key = 批次里第一只怪的 mob_index。
    kCreateMob = 5,
    // ServerCreateDrop：key = 批次里第一件掉落的 random_id。
    kCreateDrop = 6,
    // ServerDropFade：key = 第一件消失掉落的 random_id。
    kDropFade = 7,
    // ServerCharacterTrade：一条交易事件，key = event_seq（服务端全局单调，
    // 每条事件一个号，重传时号不变）。客户端回 ClientTradeEventAck 才停。
    kTradeEvent = 8,
    // ServerCharacter：发送者的整份角色数据更新（外观/装备等），
    // key = 发送者 client_id，version = ClientCharacter.request_id。
    // 客户端回 ClientCharacterAck 才停。
    kCharacterSync = 9,
    // ServerCharacterLvUp：同图有人升级，key = 升级者 client_id，
    // version = ServerCharacterLvUp.seq（服务端全局单调，重传不变）。
    // 客户端回 ClientCharacterLvUpAck 才停。
    kCharacterLvUp = 10,
    // ServerCharacterDie：同图有人死亡，key = 死亡者 client_id，
    // version = ServerCharacterDie.request_id（死亡请求号，重传不变）。
    // 客户端回 ClientCharacterDieAck 才停。
    kCharacterDie = 11,
    // ServerCharacterParty step=7：全量队伍快照（含成员地图位置）。
    // key = 0，version = 快照 seq（服务端全局单调，重传不变）。
    // 客户端回 ClientCharacterPartyAck 才停。
    kPartyData = 12,
  };

  // 序列化一次，再给每个收件人各登记一份重传。
  template <typename T>
  static void Publish(uint8_t kind, uint32_t map_id, uint64_t key,
                      uint64_t version, T& message,
                      const std::vector<uint64_t>& client_ids) {
    if (client_ids.empty()) {
      return;
    }
    const auto bytes = ServerResponse::Serialize(message);
    for (const auto client_id : client_ids) {
      Register(client_id, kind, map_id, key, version, bytes);
    }
  }

  // 单收件人版本（请求-应答类：丢地回执、拾取回执）。
  template <typename T>
  static void PublishOne(uint64_t client_id, uint8_t kind, uint32_t map_id,
                         uint64_t key, uint64_t version, T& message) {
    const auto bytes = ServerResponse::Serialize(message);
    Register(client_id, kind, map_id, key, version, bytes);
  }

  // 已经序列化好的字节再登记一份（同一个请求重发时补回执用）。
  static void PublishRaw(uint64_t client_id, uint8_t kind, uint32_t map_id,
                         uint64_t key, uint64_t version,
                         const std::vector<uint8_t>& bytes) {
    Register(client_id, kind, map_id, key, version, bytes);
  }

  // 客户端回执：摘掉对应条目，服务端停止重传。
  // 回执在线上是 8 张按种类拆开的表（client.fbs 的 *Ack），分发处按种类把
  // 字段摊成 (kind, map_id, key, version) 交给这里——待确认表只认这四样。
  static void HandleAck(uint64_t client_id, uint8_t kind, uint32_t map_id,
                        uint64_t key, uint64_t version);

  // 每帧：重传到期条目、清理死线与已经不在该图的收件人。
  static bool Run();

  // 同一个 key 还在等确认的条目数（测试/日志用）。
  static size_t PendingCount();

 private:
  struct Pending {
    uint8_t kind = 0;
    uint32_t map_id = 0;
    uint64_t key = 0;
    uint64_t version = 0;
    std::vector<uint8_t> packet;  // 顶层 NetPacket 字节
    uint64_t next_retry_ms = 0;
    uint64_t deadline_ms = 0;
  };

  static void Register(uint64_t client_id, uint8_t kind, uint32_t map_id,
                       uint64_t key, uint64_t version,
                       const std::vector<uint8_t>& bytes);

  static inline std::flat_map<uint64_t, std::vector<Pending>> pending_;
};

}  // namespace sdlms
