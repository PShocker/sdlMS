#pragma once

#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/quest_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/flatbuffers/server.h"
#include "src/common/response/server_response.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server/server_reactor.h"
#include "src/server/server_instance/server_drop_instance.h"
#include "src/server/server_instance/server_scene_instance.h"
#include "src/server/server_system/server_reactor_system.h"

#include <SDL3/SDL_rect.h>
#include <wz/Property.h>

#include <algorithm>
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
//   任务物品只对"任务进行中且未集齐"的玩家掉落（sortDropEntries 的 needQuestItem）。
//   金币掉落（dropItems 的 meso 参数）因本地 Drop 协议没有金币类型暂缺。

namespace sdlms::reactor {

struct ReactorItem {
  uint32_t id;   // 8 位数字物品 id
  int chance;    // 1/N 掉落概率，chance=1 表示必掉
};

// maplegd: 反应堆掉落表项（从 ReactorDrop.img WZ 读取）。
struct ReactorDropEntry {
  std::u16string id;
  int chance;      // 1/N 概率（chance=1 必掉）
  int min_quantity;
  int max_quantity;
};

struct ReactorDropData {
  int meso_chance = 0;   // 楓币掉落概率（1/N，N=1/meso_chance）
  int meso_min = 0;
  int meso_max = 0;
  int min_items = 0;      // 最少掉落数，不足用楓币补齐
  std::vector<ReactorDropEntry> items;
};

// 从 sdlMS.wz 的 ReactorDrop.img 读取反应堆掉落表（缓存）。
inline std::vector<ReactorDropData>& ReactorDropCache() {
  static std::vector<ReactorDropData> cache;
  return cache;
}

// 读取 ReactorDrop.img / <reactor_id> 的掉落数据。
inline const ReactorDropData* LoadReactorDrops(const std::u16string& reactor_id) {
  auto& cache = ReactorDropCache();
  static std::flat_map<std::u16string, size_t> index;
  if (index.empty()) {
    auto* root = WzResource::ms_->get_root()->find(u"ReactorDrop.img");
    if (root == nullptr || root->get_children() == nullptr) {
      return nullptr;
    }
    for (auto [k, v] : *root->get_children()) {
      if (v.empty() || v[0] == nullptr) {
        continue;
      }
      auto* node = v[0];
      ReactorDropData data;
      auto read_int = [&](const char16_t* path, int def) -> int {
        auto* child = node->get_child(path);
        if (child == nullptr || child->type != wz::Type::Int) {
          return def;
        }
        return static_cast<wz::Property<int32_t>*>(child)->get();
      };
      data.meso_chance = read_int(u"chance", 0);
      data.meso_min = read_int(u"min_quantity", 0);
      data.meso_max = read_int(u"max_quantity", 0);
      data.min_items = read_int(u"min_items", 0);
      auto* items_node = node->get_child(u"items");
      if (items_node != nullptr && items_node->get_children() != nullptr) {
          for (auto [ik, iv] : *items_node->get_children()) {
            if (iv.empty() || iv[0] == nullptr) {
              continue;
            }
            auto* item_node = iv[0];
            auto read_item_int = [&](const char16_t* path, int def) -> int {
              auto* child = item_node->get_child(path);
              if (child == nullptr || child->type != wz::Type::Int) {
                return def;
              }
              return static_cast<wz::Property<int32_t>*>(child)->get();
            };
            ReactorDropEntry entry;
            entry.id = ik;
            entry.chance = read_item_int(u"chance", 1);
            entry.min_quantity = read_item_int(u"min_quantity", 1);
            entry.max_quantity = read_item_int(u"max_quantity", 1);
            data.items.push_back(std::move(entry));
          }
        }
      index[k] = cache.size();
      cache.push_back(std::move(data));
    }
  }
  auto it = index.find(reactor_id);
  if (it == index.end()) {
    return nullptr;
  }
  return &cache[it->second];
}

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

// 反应堆掉落的金币数量乘全局金币倍率（sdlMS.wz/Game.img/meso_ac，基础值
// 100 = 1 倍、200 = 2 倍）。只放大数量，掉不掉金币由 chance 那一层管。
inline int ReactorMesoAmount(int amount) {
  const int32_t ac = std::max(0, WzResource::LoadGameInt(u"meso_ac", 100));
  return amount * ac / 100;
}

// 反应堆掉落概率：掉落表里的 1/chance（chance=1 必掉）再乘全局掉落倍率
// （sdlMS.wz/Game.img/drop_ac，基础值 100 = 1 倍、200 = 2 倍），放大到
// 100% 以上按必掉处理。
inline double ReactorDropChance(int chance) {
  if (chance <= 0) {
    return 0.0;
  }
  const int32_t ac_percent =
      std::max(0, WzResource::LoadGameInt(u"drop_ac", 100));
  return std::min(1.0, static_cast<double>(ac_percent) /
                           (100.0 * static_cast<double>(chance)));
}

// 按掉落表随机：每项独立按 1/chance 判定。
inline void DropReactorItems(ServerReactorState& r,
                             std::span<const ReactorItem> items) {
  std::vector<fbs::DropT> dts;
  for (const auto& item : items) {
    std::bernoulli_distribution hit(ReactorDropChance(item.chance));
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

// maplegd: 从 ReactorDrop.img 统一掉落（金币 + 道具 + min_items 补齐）。
// 对齐 maplegd _drop_reactor_loot：
//   金币按 meso_chance 独立 roll；道具按 chance 独立 roll；
//   不足 min_items 用金币补齐；普通道具先出、任务道具后出，各自 shuffle。
inline void DropReactorLoot(ServerReactorState& r,
                            const std::u16string& reactor_id) {
  const auto* data = LoadReactorDrops(reactor_id);
  if (data == nullptr) {
    return;
  }
  std::vector<fbs::DropT> dts;

  // 金币掉落（maplegd: meso_chance 独立 roll）。
  if (data->meso_chance > 0) {
    std::bernoulli_distribution hit(ReactorDropChance(data->meso_chance));
    if (hit(RandomGameInstance::gen_)) {
      std::uniform_int_distribution<int> meso(data->meso_min, data->meso_max);
      // 全局金币倍率（meso_ac）：0 倍就不掉这枚金币。
      const int amount = ReactorMesoAmount(meso(RandomGameInstance::gen_));
      if (amount > 0) {
        fbs::DropT dt;
        dt.x1 = r.pos.x;
        dt.y1 = r.pos.y;
        fbs::ItemT it;
        it.item_id = 0;
        it.item_num = static_cast<uint32_t>(amount);
        dt.drop.Set(it);
        dts.push_back(dt);
      }
    }
  }

  // 道具掉落（maplegd: 每条独立概率 roll）。
  int item_count = 0;
  for (const auto& entry : data->items) {
    if (entry.chance <= 0) {
      continue;
    }
    std::bernoulli_distribution hit(ReactorDropChance(entry.chance));
    if (!hit(RandomGameInstance::gen_)) {
      continue;
    }
    auto item_id = std::stoul(std::string{entry.id.begin(), entry.id.end()});
    auto sid = std::u16string{std::format("{:08d}", item_id).begin(),
                               std::format("{:08d}", item_id).end()};
    if (!ItemGameInstance::CheckItem(sid)) {
      continue;
    }
    fbs::DropT dt;
    dt.x1 = r.pos.x;
    dt.y1 = r.pos.y;
    fbs::ItemT it;
    it.item_id = static_cast<uint32_t>(item_id);
    std::uniform_int_distribution<int> qty(entry.min_quantity, entry.max_quantity);
    it.item_num = static_cast<uint32_t>(qty(RandomGameInstance::gen_));
    dt.drop.Set(it);
    dts.push_back(dt);
    ++item_count;
  }

  // min_items 补齐（maplegd: 不足用金币补齐）。
  while (item_count < data->min_items && data->meso_min > 0) {
    std::uniform_int_distribution<int> meso(data->meso_min, data->meso_max);
    const int amount = ReactorMesoAmount(meso(RandomGameInstance::gen_));
    if (amount <= 0) {
      break;  // 金币倍率是 0：没法用金币补齐
    }
    fbs::DropT dt;
    dt.x1 = r.pos.x;
    dt.y1 = r.pos.y;
    fbs::ItemT it;
    it.item_id = 0;
    it.item_num = static_cast<uint32_t>(amount);
    dt.drop.Set(it);
    dts.push_back(dt);
    ++item_count;
  }

  if (!dts.empty()) {
    SendReactorDrops(r.pos, std::move(dts));
  }
}

}  // namespace sdlms::reactor
