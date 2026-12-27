#pragma once

#include <cstddef>
#include <cstdint>

namespace sdlms::scene_transfer {

// 每块原始数据的大小。序列化后的 NetPacket（表头 + 向量 + 字段）仍小于
// 常见以太网 MTU 1500，避免由 IP 层把一个不可恢复的 UDP 大包分片。
inline constexpr uint32_t kChunkBytes = 1024;
inline constexpr uint32_t kMaxSnapshotBytes = 4u * 1024u * 1024u;
inline constexpr uint32_t kMaxChunkCount =
    (kMaxSnapshotBytes + kChunkBytes - 1) / kChunkBytes;

// 服务端每帧最多发送的块数，避免一次性把几十个 UDP 包倒进接收方的缓冲。
inline constexpr uint32_t kChunksPerTick = 4;
// 一整轮发送完后等待 ACK 的时间；仍有缺块时再从第 0 块扫描补发。
inline constexpr uint64_t kRetransmitDelayMs = 300;
// 服务端多久没收到该传输的任何 ACK 就清掉这个卡住的在线客户端。
inline constexpr uint64_t kTransferTimeoutMs = 30000;
// 快照确认后每帧从暂存队列补发的报文数。确认期间其它广播只入队。
inline constexpr uint32_t kOutboxMessagesPerTick = 16;
inline constexpr size_t kMaxOutboxBytes = 4u * 1024u * 1024u;

// 客户端看门狗：fade=false 的握手请求、fade=true 的进图请求在无进展时重发。
inline constexpr uint64_t kReplyRetryMs = 500;
inline constexpr uint64_t kSnapshotRetryMs = 600;
// 客户端等待回复/快照的总时间上限，超时后退出到登录页并提示连接失败。
inline constexpr uint64_t kClientEntryTimeoutMs = 20000;

}  // namespace sdlms::scene_transfer
