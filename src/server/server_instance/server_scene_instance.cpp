#include "src/server/server_instance/server_scene_instance.h"
#include "src/server/server_instance/server_character_instance.h"
#include "src/server/server_instance/server_minigame_instance.h"
#include "src/server/server_instance/server_party_instance.h"

#include "src/client/window/window.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/flatbuffers/server.h"
#include "src/common/net/scene_transfer_constants.h"
#include "src/common/response/server_response.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server/server_scene.h"
#include "src/server/server_instance/server_client_instance.h"
#include "src/server/server_instance/server_foothold_instance.h"
#include "src/server/server_instance/server_mob_instance.h"
#include "src/server/server_instance/server_player_shop_instance.h"
#include "src/server/server_instance/server_reactor_instance.h"
#include "src/server/server_system/server_reliable_system.h"
#include "src/server/server_main.h"

#include <SDL3/SDL_log.h>

#include <algorithm>
#include <ranges>
#include <string>
#include <utility>

namespace sdlms {

void ServerSceneInstance::CleanClient(uint64_t client_id,
                                      fbs::ClientSceneT client_scene) {
  auto client_it = ServerClientInstance::clients_.find(client_id);
  if (client_it == ServerClientInstance::clients_.end()) {
    return;
  }
  // 换图后宠物位置要从主人客户端的新移动包重新算，下次进图也要重新补
  // 初始快照。即使客户端已经不在 scenes_.clients 里（例如先进商城、或
  // 服务端 WarpClient 先前已经摘过一次），也必须清掉旧地图的位姿标记。
  ServerCharacterInstance::pet_moves_.erase(client_id);
  ServerCharacterInstance::pet_sync_maps_.erase(client_id);
  auto scene_it = ServerSceneInstance::scenes_.find(client_it->second.map_id);
  if (scene_it == ServerSceneInstance::scenes_.end()) {
    return;
  }
  // 只有真的从场景里摘掉了才广播离场：fade=false 重试、服务端先行的
  // WarpClient 都可能让 CleanClient 对同一个客户端调用多次。
  if (scene_it->second.clients.erase(client_id) == 0) {
    return;
  }
  const uint32_t map_id = scene_it->first;
  fbs::ServerCharacterOutT r;
  r.client_id = client_id;
  // 离场是一次性结论：丢了别人会一直看见这个「幽灵」。可靠投递。
  std::vector<uint64_t> client_ids(scene_it->second.clients.begin(),
                                   scene_it->second.clients.end());
  ServerReliableSystem::Publish(ServerReliableSystem::kCharacterOut, map_id,
                                client_id, 0, r, client_ids);
}

void ServerSceneInstance::SaveClient(uint64_t client_id,
                                     fbs::ClientSceneT client_scene) {
  auto& clients = ServerClientInstance::clients_;
  auto& scenes = ServerSceneInstance::scenes_;

  const auto map_id = client_scene.map_id;
  const auto now = Window::dt_now_;
  auto [it, inserted] = clients.try_emplace(client_id);
  auto& client = it->second;

  if (inserted) {
    client.client_id = client_id;
    client.map_id = map_id;
    client.heartbeat = now;
    client.player_t.client_id = client_id;
    client.player_t.character = std::move(client_scene.character);
  } else {
    client.map_id = map_id;
    client.heartbeat = now;
    client.player_t.character->state = std::move(client_scene.character->state);
  }

  // 从这里到客户端确认完整快照前，所有实时广播都进 outbox 暂存，避免它们
  // 和尚未收完的快照抢 UDP 接收缓冲；确认后再按原顺序补发。
  client.scene_ready = false;
  client.outbox_paused = true;
  client.outbox.clear();
  client.outbox_bytes = 0;
  client.scene_transfer = ServerSceneTransfer{};

  // 将客户端加入场景
  scenes[map_id].clients.insert(client_id);
  // maplegd ServerParties.on_field_entered：成员进图后队伍记录里的 map_id
  // 跟着更新，并把带地图位置的全量队伍快照可靠地发给所有队员。此时本客户端
  // 的进图广播还没恢复，快照会先在 outbox 排队，场景 ACK 后再送达。
  ServerPartyInstance::SyncClientParty(client_id);
  // 新进图的客户端补发一次房间气泡列表，否则建房时不在场的玩家看不到已有房间。
  ServerMinigameInstance::SendBalloonsToClient(client_id, map_id);
}

std::vector<uint8_t> ServerSceneInstance::BuildSceneSnapshot(
    uint64_t client_id, fbs::ClientSceneT client_scene) {
  fbs::ServerSceneT r;
  r.map_id = client_scene.map_id;
  r.fade = true;
  r.request_id = client_scene.request_id;

  auto scene = ServerSceneInstance::scenes_[client_scene.map_id];
  scene.clients.erase(client_id);
  for (const auto& c : scene.clients) {
    const auto& client = ServerClientInstance::clients_.at(c);
    r.players.push_back(std::make_unique<fbs::PlayerT>(client.player_t));
  }
  for (const auto& d : scene.drops | std::views::values) {
    r.drops.push_back(std::make_unique<fbs::DropT>(d.dt));
  }
  for (const auto& rs : scene.reactors) {
    auto& rt = r.reactors.emplace_back(std::make_unique<fbs::ReactorT>());
    rt->reactor_index = rs.index;
    rt->state = rs.state;
  }
  // 区域技能（神秘之门/毒雾）：进图补发仍有效的实体。
  for (const auto& rski : scene.rskis) {
    if (rski.end <= Window::dt_time_) {
      continue;
    }
    auto& entry = r.region_skill.emplace_back(std::make_unique<fbs::RSkillT>());
    entry->client_id = rski.client_id;
    entry->ski_id =
        static_cast<uint32_t>(std::stoi(std::string{rski.id.begin(),
                                                    rski.id.end()}));
    entry->ski_lv = rski.lv;
    entry->x = rski.pos.x;
    entry->y = rski.pos.y;
    entry->flip = rski.flip;
    entry->page = rski.page;
    entry->start = rski.start;
    entry->end = rski.end;
    entry->val = rski.val;
    if (rski.goal_map != 0) {
      entry->portal = std::make_unique<fbs::RSkillPortalT>();
      entry->portal->goal_map = rski.goal_map;
      entry->portal->goal_x = rski.goal_pos.x;
      entry->portal->goal_y = rski.goal_pos.y;
    }
  }
  for (const auto& [k, m] : scene.mobs) {
    auto& mobt = r.mobs.emplace_back(std::make_unique<fbs::MobT>());
    mobt->mob_hp = m.hp;
    mobt->mob_index = m.index;
    mobt->mob_id = std::stoi(std::string{m.id.begin(), m.id.end()});
    mobt->life_version = m.life_version;
    mobt->dead = m.dead;
    mobt->state = std::make_unique<fbs::LifeStateT>();
    mobt->state->action = std::string{m.action.begin(), m.action.end()};
    mobt->state->flip = m.flip;
    mobt->state->page = m.page;
    mobt->state->x = m.pos.x;
    mobt->state->y = m.pos.y;
    // 095：重进图补发怪物身上的 debuff（此前 states 未填充，后进图
    // 玩家看不到（也不参与判定）怪物的冰冻/中毒/减速等状态）。
    for (const auto& [type, sd] : m.debuffs) {
      auto& st = mobt->states.emplace_back(std::make_unique<fbs::StateT>());
      st->state = fbs::StateEnum_DEBUFF;
      st->val = static_cast<int64_t>(type);
      st->sub_val = sd.db.val;
      st->delay = sd.db.delay;
      st->time = sd.db.destroy;
      st->src_skill = sd.src_skill;
      st->src_lv = sd.src_lv;
    }
    for (const auto& [src, sd] : m.slows) {
      auto& st = mobt->states.emplace_back(std::make_unique<fbs::StateT>());
      st->state = fbs::StateEnum_DEBUFF;
      st->val = static_cast<int64_t>(GameDebuff::DebuffType::kSlow);
      st->sub_val = sd.db.val;
      st->delay = sd.db.delay;
      st->time = sd.db.destroy;
      st->src_skill = sd.src_skill;
      st->src_lv = sd.src_lv;
    }
    // 进图补发怪物自身增益（BUFF_SKILL 的 time 是剩余持续时间，不是绝对时间）。
    const uint64_t now = Window::dt_now_;
    auto add_buff_state = [&](const ServerMob::SelfBuff& buff) {
      if (buff.skill_id == 0 || buff.end <= now) {
        return;
      }
      auto& st = mobt->states.emplace_back(std::make_unique<fbs::StateT>());
      st->state = fbs::StateEnum_BUFF_SKILL;
      st->val = 1;
      st->time = buff.end - now;
      st->src_skill = static_cast<uint32_t>(buff.skill_id);
      st->src_lv = buff.skill_lv;
    };
    add_buff_state(m.buff_pad);
    add_buff_state(m.buff_mad);
    if (m.pimmune_end > now) {
      auto& st = mobt->states.emplace_back(std::make_unique<fbs::StateT>());
      st->state = fbs::StateEnum_BUFF_SKILL;
      st->val = 1;
      st->time = m.pimmune_end - now;
      st->src_skill = 140;
      st->src_lv = m.pimmune_lv;
    }
  }

  return ServerResponse::Serialize(r);
}

void ServerSceneInstance::SendInScene(uint64_t client_id,
                                      fbs::ClientSceneT client_scene) {
  fbs::ServerCharacterInT r;
  const auto& p = ServerClientInstance::clients_.at(client_id).player_t;

  r.player = std::make_unique<fbs::PlayerT>(p);

  // 入场是一次性结论：丢了别人就永远看不见这个人。可靠投递（按收件人重传
  // 直到回 ClientCharacterInAck，客户端对重复的入场消息是幂等的）。
  std::vector<uint64_t> client_ids;
  for (const auto c : ServerSceneInstance::scenes_[client_scene.map_id].clients) {
    if (c != client_id) {
      client_ids.push_back(c);
    }
  }
  ServerReliableSystem::Publish(ServerReliableSystem::kCharacterIn,
                                client_scene.map_id, client_id, 0, r,
                                client_ids);
}

void ServerSceneInstance::SendInFade(uint64_t client_id,
                                     fbs::ClientSceneT client_scene) {
  if (client_scene.map_id == 0) {
    return;
  }
  fbs::ServerSceneT r;
  r.map_id = client_scene.map_id;
  r.fade = false;
  r.client_id = client_id;
  r.time = Window::dt_time_;
  r.request_id = client_scene.request_id;
  ServerResponse::SendToClient(client_id, r);
}

void ServerSceneInstance::InitScene(uint64_t client_id,
                                    fbs::ClientSceneT client_scene) {
  //
  auto map_id = client_scene.map_id;
  if (!scenes_.contains(map_id)) {
    ServerSceneState scene;
    scene.map_id = map_id;

    ServerMobInstance::LoadMob(scene);
    ServerFootholdInstance::LoadFh(scene);
    ServerReactorInstance::LoadReactor(scene);

    scenes_[map_id] = scene;
  }
}

void ServerSceneInstance::NotifyWarp(uint64_t client_id, uint32_t map_id) {
  if (map_id == 0) {
    return;
  }
  auto it = ServerClientInstance::clients_.find(client_id);
  if (it == ServerClientInstance::clients_.end()) {
    return;
  }
  if (it->second.map_id == map_id) {
    return;
  }
  auto& client = it->second;
  // 先从旧场景移除并通知旧场景其他人。CleanClient 自己保证幂等；稍后客户端
  // 发回来的 fade=false 再清一次时，client.map_id 已经是目标图，不会重复广播。
  CleanClient(client_id, fbs::ClientSceneT{});
  client.map_id = map_id;
  client.scene_ready = true;
  client.outbox_paused = false;
  client.outbox.clear();
  client.outbox_bytes = 0;
  client.scene_transfer = ServerSceneTransfer{};
  entry_requests_.erase(client_id);

  // 只发换图通知，不带场景快照：客户端收到后自己 EnterPrepare，
  // 再按正常换图握手（渐隐、ClientScene{fade=true}）进入目标图。
  fbs::ServerSceneT r;
  r.map_id = map_id;
  r.fade = false;
  r.client_id = client_id;
  r.time = Window::dt_time_;
  ServerResponse::SendToClient(client_id, r);
}

void ServerSceneInstance::WarpClient(uint64_t client_id, uint32_t map_id) {
  if (map_id == 0) {
    return;
  }
  auto it = ServerClientInstance::clients_.find(client_id);
  if (it == ServerClientInstance::clients_.end()) {
    return;
  }
  if (it->second.map_id == map_id) {
    return;
  }
  // 所有客户端（包括同进程的本地玩家）都只收换图通知，然后走同一套
  // EnterPrepare -> 渐隐 -> 可靠分块快照。不再有“直接推整张 ServerScene”
  // 的不可靠旁路，也不会在服务端 tick 里重入本地客户端的进图逻辑。
  NotifyWarp(client_id, map_id);
}

void ServerSceneInstance::HandleScene(uint64_t client_id,
                                      fbs::ClientSceneT client_scene) {
  // 客户端偶发把脚本门的 tm=999999999 当目标地图发过来（例如回城卷轴
  // 的“最近的村庄”哨兵没有解析）。这类请求没有地图数据，继续走
  // InitScene 会在 LoadMob 的空 map_node 上崩，直接丢弃。
  if (client_scene.map_id != 0 &&
      WzResource::LoadMapNode(client_scene.map_id) == nullptr) {
    return;
  }
  if (!client_scene.fade) {
    if (client_scene.map_id == 0) {
      // 进商城：只是离开场景，不是换图请求（没有后续 fade=true）。
      SendInFade(client_id, client_scene);
      CleanClient(client_id, client_scene);
      return;
    }
    if (client_scene.request_id == 0) {
      return;
    }
    auto request_it = entry_requests_.find(client_id);
    const bool same_request =
        request_it != entry_requests_.end() &&
        request_it->second.request_id == client_scene.request_id &&
        request_it->second.map_id == client_scene.map_id;
    if (!same_request) {
      // 新的一次握手：丢掉上一请求未完成的传输/暂存广播。fade=false 的
      // 超时重发 request_id 不变，不会走到这里。
      if (auto client_it = ServerClientInstance::clients_.find(client_id);
          client_it != ServerClientInstance::clients_.end()) {
        auto& client = client_it->second;
        client.scene_transfer = ServerSceneTransfer{};
        client.outbox.clear();
        client.outbox_bytes = 0;
        client.outbox_paused = false;
        client.scene_ready = true;
      }
      entry_requests_[client_id] = SceneEntryRequest{
          .request_id = client_scene.request_id,
          .map_id = client_scene.map_id,
      };
      // 只在新请求第一次到达时广播离场；重复的 fade=false 只补发回包。
      CleanClient(client_id, client_scene);
    }
    // fade=false 的迟到重试若发生在客户端已经发过 fade=true 之后，不能再
    // 回 ServerScene{fade=false}：它只会占着 outbox 并被客户端忽略。
    if (same_request && request_it->second.transfer_started) {
      return;
    }
    // 每次 fade=false 都回包（无论是否重复），否则请求重试无法恢复丢包。
    SendInFade(client_id, client_scene);
    return;
  }

  if (client_scene.character == nullptr) {
    return;
  }
  auto request_it = entry_requests_.find(client_id);
  if (request_it == entry_requests_.end() ||
      request_it->second.request_id != client_scene.request_id ||
      request_it->second.map_id != client_scene.map_id) {
    return; // 旧请求/伪造请求的迟到 fade=true
  }
  auto& request = request_it->second;
  if (request.completed) {
    return; // ACK 已确认进图，迟到重发不重建快照、不重复广播入场
  }
  if (request.transfer_started) {
    // 同一个请求的重发（通常是初始 fade=true 丢了）：复用同一个
    // transfer_id，清空服务端已收位图并尽快重发全部块。不能新建快照，
    // 否则重复的 ServerCharacterIn/拍场景会让两边状态乱套。
    auto client_it = ServerClientInstance::clients_.find(client_id);
    if (client_it != ServerClientInstance::clients_.end()) {
      auto& transfer = client_it->second.scene_transfer;
      if (transfer.active && transfer.transfer_id == request.transfer_id) {
        std::fill(transfer.received.begin(), transfer.received.end(), 0);
        transfer.received_count = 0;
        transfer.send_cursor = 0;
        transfer.round_ready_ms = 0;
        transfer.last_activity_ms = Window::dt_now_;
      }
    }
    return;
  }

  InitScene(client_id, client_scene);
  SaveClient(client_id, client_scene);
  auto& client = ServerClientInstance::clients_.at(client_id);
  auto& transfer = client.scene_transfer;

  const auto bytes = BuildSceneSnapshot(client_id, client_scene);
  const uint32_t chunk_count =
      static_cast<uint32_t>((bytes.size() +
                             scene_transfer::kChunkBytes - 1) /
                            scene_transfer::kChunkBytes);
  if (bytes.empty() || chunk_count == 0 ||
      chunk_count > scene_transfer::kMaxChunkCount) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "scene snapshot too large/invalid for client %llu: %llu bytes",
                 static_cast<unsigned long long>(client_id),
                 static_cast<unsigned long long>(bytes.size()));
    return;
  }
  transfer = ServerSceneTransfer{};
  transfer.active = true;
  transfer.transfer_id = ++next_transfer_id_;
  transfer.request_id = client_scene.request_id;
  transfer.map_id = client_scene.map_id;
  transfer.total_size = static_cast<uint32_t>(bytes.size());
  transfer.chunk_count = chunk_count;
  transfer.received.assign((chunk_count + 7) / 8, 0);
  transfer.chunks.reserve(chunk_count);
  transfer.round_ready_ms = 0;
  transfer.last_activity_ms = Window::dt_now_;

  for (uint32_t i = 0; i < chunk_count; ++i) {
    const uint32_t offset = i * scene_transfer::kChunkBytes;
    const uint32_t count = std::min<uint32_t>(
        scene_transfer::kChunkBytes,
        static_cast<uint32_t>(bytes.size()) - offset);
    fbs::ServerSceneChunkT chunk;
    chunk.request_id = client_scene.request_id;
    chunk.transfer_id = transfer.transfer_id;
    chunk.map_id = client_scene.map_id;
    chunk.chunk_index = i;
    chunk.chunk_count = chunk_count;
    chunk.total_size = static_cast<uint32_t>(bytes.size());
    chunk.data.assign(bytes.begin() + offset, bytes.begin() + offset + count);
    transfer.chunks.push_back(ServerResponse::Serialize(chunk));
  }

  request.transfer_started = true;
  request.transfer_id = transfer.transfer_id;

  // 进图补发本图已有的摆摊/雇佣商店招牌。此刻客户端处于 outbox_paused，
  // 会先暂存，等 ClientSceneAck 后再随其它广播一起补发。
  ServerPlayerShopInstance::SendStallsTo(client_id, client_scene.map_id);
}

void ServerSceneInstance::HandleSceneAck(uint64_t client_id,
                                         fbs::ClientSceneAckT& ack) {
  auto client_it = ServerClientInstance::clients_.find(client_id);
  if (client_it == ServerClientInstance::clients_.end()) {
    return;
  }
  auto& client = client_it->second;
  auto& transfer = client.scene_transfer;
  if (!transfer.active || transfer.transfer_id != ack.transfer_id ||
      transfer.request_id != ack.request_id ||
      transfer.received.size() != (transfer.chunk_count + 7) / 8) {
    return;
  }
  if (ack.received.size() != transfer.received.size()) {
    return;
  }
  transfer.last_activity_ms = Window::dt_now_;
  for (uint32_t i = 0; i < transfer.chunk_count; ++i) {
    const uint8_t mask = static_cast<uint8_t>(1u << (i % 8));
    if ((ack.received[i / 8] & mask) == 0 ||
        (transfer.received[i / 8] & mask) != 0) {
      continue;
    }
    transfer.received[i / 8] |= mask;
    ++transfer.received_count;
  }
  if (transfer.received_count != transfer.chunk_count) {
    return;
  }

  // 客户端已经完整重组、校验并执行过 Enter；现在才允许实时广播恢复给它。
  const uint64_t map_id = transfer.map_id;
  const uint64_t request_id = transfer.request_id;
  transfer.active = false;
  auto request_it = entry_requests_.find(client_id);
  if (request_it != entry_requests_.end() &&
      request_it->second.request_id == request_id &&
      request_it->second.transfer_id == transfer.transfer_id) {
    request_it->second.completed = true;
  }
  client.scene_ready = true;

  fbs::ClientSceneT scene;
  scene.fade = true;
  scene.map_id = static_cast<uint32_t>(map_id);
  scene.request_id = request_id;
  SendInScene(client_id, scene);
  ServerCharacterInstance::SyncPetsToClient(client_id,
                                            static_cast<uint32_t>(map_id));

  transfer.chunks.clear();
  transfer.chunks.shrink_to_fit();
  transfer.received.clear();
  transfer.received.shrink_to_fit();
  if (client.outbox.empty()) {
    client.outbox_paused = false;
  }
  SDL_Log("scene snapshot acknowledged: client=%llu map=%llu request=%llu",
          static_cast<unsigned long long>(client_id),
          static_cast<unsigned long long>(map_id),
          static_cast<unsigned long long>(request_id));
}

bool ServerSceneInstance::Run() {
  const auto now = Window::dt_now_;
  std::vector<uint64_t> timed_out;
  for (auto&& [client_id, client] : ServerClientInstance::clients_) {
    auto& transfer = client.scene_transfer;
    if (transfer.active) {
      if (now - transfer.last_activity_ms >=
          scene_transfer::kTransferTimeoutMs) {
        timed_out.push_back(client_id);
        continue;
      }
      if (transfer.send_cursor < transfer.chunk_count) {
        uint32_t sent = 0;
        while (transfer.send_cursor < transfer.chunk_count &&
               sent < scene_transfer::kChunksPerTick) {
          const uint32_t index = transfer.send_cursor++;
          const uint8_t mask = static_cast<uint8_t>(1u << (index % 8));
          if ((transfer.received[index / 8] & mask) != 0) {
            continue;
          }
          const auto& packet = transfer.chunks[index];
          ServerMain::ServerSend(packet.data(), packet.size(), client_id);
          ++sent;
        }
        if (transfer.send_cursor >= transfer.chunk_count) {
          transfer.round_ready_ms =
              now + scene_transfer::kRetransmitDelayMs;
        }
      } else if (now >= transfer.round_ready_ms) {
        // 新的一轮只扫描还没 ACK 的块；已确认的块不会重发。
        transfer.send_cursor = 0;
      }
    }

    if (client.outbox_paused && client.scene_ready) {
      uint32_t sent = 0;
      while (!client.outbox.empty() &&
             sent < scene_transfer::kOutboxMessagesPerTick) {
        auto& packet = client.outbox.front();
        ServerMain::ServerSend(packet.data(), packet.size(), client_id);
        client.outbox_bytes -= packet.size();
        client.outbox.pop_front();
        ++sent;
      }
      if (client.outbox.empty()) {
        client.outbox_paused = false;
      }
    }
  }
  for (const uint64_t client_id : timed_out) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "scene snapshot transfer timed out for client %llu",
                 static_cast<unsigned long long>(client_id));
    ServerClientInstance::ClientExit(client_id);
  }
  return true;
}

void ServerSceneInstance::OnClientExit(uint64_t client_id) {
  entry_requests_.erase(client_id);
}

}  // namespace sdlms
