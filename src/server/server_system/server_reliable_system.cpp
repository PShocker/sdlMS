#include "src/server/server_system/server_reliable_system.h"

#include "src/client/window/window.h"
#include "src/server/server_instance/server_client_instance.h"
#include "src/server/server_instance/server_scene_instance.h"
#include "src/server/server_main.h"

#include <algorithm>

namespace sdlms {

namespace {

// 未确认时的重传间隔。
constexpr uint64_t kRetryMs = 200;
// 重传死线：超过这么久还没收到 ACK 就放弃（收件人可能已经掉线或换了图）。
constexpr uint64_t kDeadlineMs = 30000;

}  // namespace

void ServerReliableSystem::Register(uint64_t client_id, uint8_t kind,
                                    uint32_t map_id, uint64_t key,
                                    uint64_t version,
                                    const std::vector<uint8_t>& bytes) {
  if (bytes.empty()) {
    return;
  }
  const auto now = Window::dt_now_;
  auto& pending = pending_[client_id];
  // 同一件东西来了更新版本（怪已经复活、掉落重复创建）时旧版本作废。
  std::erase_if(pending, [&](const Pending& old) {
    return old.kind == kind && old.map_id == map_id && old.key == key &&
           old.version <= version;
  });
  Pending item;
  item.kind = kind;
  item.map_id = map_id;
  item.key = key;
  item.version = version;
  item.packet = bytes;
  item.next_retry_ms = now + kRetryMs;
  item.deadline_ms = now + kDeadlineMs;
  // 普通客户端直接发；正在等场景快照 ACK 的客户端由 outbox 暂存，等 Enter
  // 完成、snapshot ack 后再按顺序处理。
  ServerResponse::SendRawToClient(client_id, item.packet.data(),
                                  item.packet.size());
  pending.push_back(std::move(item));
}

void ServerReliableSystem::HandleAck(uint64_t client_id, uint8_t kind,
                                     uint32_t map_id, uint64_t key,
                                     uint64_t version) {
  auto it = pending_.find(client_id);
  if (it == pending_.end()) {
    return;
  }
  auto& pending = it->second;
  std::erase_if(pending, [&](const Pending& item) {
    return item.kind == kind && item.map_id == map_id && item.key == key &&
           item.version == version;
  });
  if (pending.empty()) {
    pending_.erase(it);
  }
}

bool ServerReliableSystem::Run() {
  if (pending_.empty()) {
    return true;
  }
  const auto now = Window::dt_now_;
  std::vector<uint64_t> empty_clients;
  for (auto&& [client_id, pending] : pending_) {
    auto client_it = ServerClientInstance::clients_.find(client_id);
    for (auto item_it = pending.begin(); item_it != pending.end();) {
      bool valid = client_it != ServerClientInstance::clients_.end();
      if (valid && item_it->map_id != 0) {
        const auto& client = client_it->second;
        auto scene_it = ServerSceneInstance::scenes_.find(item_it->map_id);
        valid = client.map_id == item_it->map_id &&
                scene_it != ServerSceneInstance::scenes_.end() &&
                scene_it->second.clients.contains(client_id);
      }
      if (!valid || now >= item_it->deadline_ms) {
        item_it = pending.erase(item_it);
        continue;
      }
      if (now >= item_it->next_retry_ms) {
        item_it->next_retry_ms = now + kRetryMs;
        // 还在加载新地图的客户端：最初那份在 outbox 里，等它 Enter + ACK；
        // 此时直接塞给旧场景的它没有意义。场景就绪后才开始 UDP 重传。
        if (client_it->second.scene_ready) {
          ServerMain::ServerSend(item_it->packet.data(), item_it->packet.size(),
                                 client_id);
        }
      }
      ++item_it;
    }
    if (pending.empty()) {
      empty_clients.push_back(client_id);
    }
  }
  for (const auto client_id : empty_clients) {
    pending_.erase(client_id);
  }
  return true;
}

size_t ServerReliableSystem::PendingCount() {
  size_t count = 0;
  for (const auto& [client_id, pending] : pending_) {
    (void)client_id;
    count += pending.size();
  }
  return count;
}

}  // namespace sdlms
