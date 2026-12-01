#pragma once

#include "src/client/game_instance/quest_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/flatbuffers/server.h"
#include "src/common/response/server_response.h"
#include "src/server/server/server_reactor.h"
#include "src/server/server_instance/server_drop_instance.h"
#include "src/server/server_instance/server_scene_instance.h"
#include "src/server/server_system/server_reactor_system.h"

#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <format>
#include <random>
#include <span>
#include <string>
#include <utility>
#include <vector>

// 095 反应堆 action 脚本的共享掉落实现。
// 各脚本文件（q90008.cpp、vFlowerItem0.cpp 等）只写掉落表和注册，
// 与 NPC 侧 cab_common.h 同一套组织方式。
//
// 掉落语义对齐 095（HeavenMS ReactorActionManager.dropItems + reactordrops 表）：
//   chance 表示 1/N 的掉落概率（random < dropRate / chance，dropRate 默认 1）；
//   任务物品只对“任务进行中且未集齐”的玩家掉落（sortDropEntries 的 needQuestItem）。
//   金币掉落（dropItems 的 meso 参数）因本地 Drop 协议没有金币类型暂缺。

namespace sdlms::reactor {

struct ReactorItem {
  uint32_t id;   // 8 位数字物品 id
  int chance;    // 1/N 掉落概率，chance=1 表示必掉
};

// 生成掉落并保存、广播给同图玩家。
inline void SendReactorDrops(const SDL_FPoint& pos,
                              std::vector<fbs::DropT> dts) {
  if (dts.empty()) {
    return;
  }
  const auto map_id = ServerReactorSystem::map_id_;
  auto scene_it = ServerSceneInstance::scenes_.find(map_id);
  if (scene_it == ServerSceneInstance::scenes_.end()) {
    return;
  }

  fbs::ServerReactorDropT srd;
  srd.payload = ServerDropInstance::CreateDts(dts, map_id);
  for (const auto& dt : srd.payload) {
    ServerDropInstance::SaveDrop(map_id, *dt);
  }
  auto clients = scene_it->second.clients;
  for (auto c : clients) {
    ServerResponse::SendToClient(c, srd);
  }
}

// 按掉落表随机：每项独立按 1/chance 判定。
inline void DropReactorItems(ServerReactorState& r,
                             std::span<const ReactorItem> items) {
  std::vector<fbs::DropT> dts;
  for (const auto& item : items) {
    std::bernoulli_distribution hit(1.0 / item.chance);
    if (!hit(RandomGameInstance::gen_)) {
      continue;
    }
    fbs::DropT dt;
    dt.x1 = r.pos.x;
    dt.y1 = r.pos.y;
    fbs::ItemT it;
    it.item_id = item.id;
    it.item_num = 1;
    dt.drop.Set(it);
    dts.push_back(dt);
  }
  SendReactorDrops(r.pos, std::move(dts));
}

// 任务物品掉落：只在任务进行中、当前阶段需要该物品且尚未集齐时各掉 1 个。
inline void DropQuestItems(ServerReactorState& r,
                           const std::u16string& quest_id,
                           std::span<const uint32_t> item_ids) {
  auto quest_it = QuestGameInstance::progress_quests_.find(quest_id);
  if (quest_it == QuestGameInstance::progress_quests_.end()) {
    return;
  }
  const auto& quest = quest_it->second;

  std::vector<fbs::DropT> dts;
  for (uint32_t id : item_ids) {
    const auto tmp = std::format("{:08d}", id);
    const std::u16string key{tmp.begin(), tmp.end()};
    if (!quest.check_item.contains(key)) {
      continue;  // 当前阶段不收这个物品
    }
    const auto need = quest.check_item.at(key).count;
    const auto have =
        quest.item.contains(key) ? quest.item.at(key).count : 0;
    if (have >= need) {
      continue;  // 已集齐
    }
    fbs::DropT dt;
    dt.x1 = r.pos.x;
    dt.y1 = r.pos.y;
    fbs::ItemT it;
    it.item_id = id;
    it.item_num = 1;
    dt.drop.Set(it);
    dts.push_back(dt);
  }
  SendReactorDrops(r.pos, std::move(dts));
}

}  // namespace sdlms::reactor
