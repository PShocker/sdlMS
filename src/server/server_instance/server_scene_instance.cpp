#include "src/server/server_instance/server_scene_instance.h"
#include "src/server/server_instance/server_character_instance.h"
#include "src/server/server_instance/server_minigame_instance.h"
#include "src/server/server_instance/server_party_instance.h"

#include "src/client/window/window.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/flatbuffers/server.h"
#include "src/common/response/server_response.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server/server_scene.h"
#include "src/server/server_instance/server_client_instance.h"
#include "src/server/server_instance/server_foothold_instance.h"
#include "src/server/server_instance/server_mob_instance.h"
#include "src/server/server_instance/server_player_shop_instance.h"
#include "src/server/server_instance/server_reactor_instance.h"
#include "src/server/server_main.h"

#include <ranges>
#include <string>
#include <utility>

namespace sdlms {

void ServerSceneInstance::CleanClient(uint64_t client_id,
                                      fbs::ClientSceneT client_scene) {
  if (ServerClientInstance::clients_.contains(client_id)) {
    // 地图切换
    auto map_id = ServerClientInstance::clients_.at(client_id).map_id;
    auto& scenes = ServerSceneInstance::scenes_[map_id];
    scenes.clients.erase(client_id);
    fbs::ServerCharacterOutT r;
    for (const auto other : scenes.clients) {
      r.client_id = client_id;
      ServerResponse::SendToClient(other, r);
    }
    // 换图后宠物位置要从主人客户端的新移动包重新算，下次进图也要重新补
    // 初始快照（否则新地图里其他玩家的宠物会停在旧地图的坐标）。
    ServerCharacterInstance::pet_moves_.erase(client_id);
    ServerCharacterInstance::pet_sync_maps_.erase(client_id);
  }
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

  // 将客户端加入场景
  scenes[map_id].clients.insert(client_id);
  // 新进图的客户端补发一次房间气泡列表，否则建房时不在场的玩家看不到已有房间。
  ServerMinigameInstance::SendBalloonsToClient(client_id, map_id);
}

void ServerSceneInstance::SendSceneClients(uint64_t client_id,
                                           fbs::ClientSceneT client_scene) {
  fbs::ServerSceneT r;
  r.map_id = client_scene.map_id;
  r.fade = true;

  auto scene = ServerSceneInstance::scenes_[client_scene.map_id];
  scene.clients.erase(client_id);
  for (const auto& c : scene.clients) {
    auto client = ServerClientInstance::clients_.at(c);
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

  ServerResponse::SendToClient(client_id, r);
}

void ServerSceneInstance::SendInScene(uint64_t client_id,
                                      fbs::ClientSceneT client_scene) {
  fbs::ServerCharacterInT r;
  const auto& p = ServerClientInstance::clients_.at(client_id).player_t;

  r.player = std::make_unique<fbs::PlayerT>(p);

  auto scene = ServerSceneInstance::scenes_[client_scene.map_id];
  scene.clients.erase(client_id);
  for (const auto c : scene.clients) {
    ServerResponse::SendToClient(c, r);
  }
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
  // 先从旧场景移除并通知旧场景其他人。客户端收到通知后发回来的 ClientScene
  // 还会再清一次，但那时 client.map_id 已经是目标图，清不到旧场景。
  CleanClient(client_id, fbs::ClientSceneT{});
  it->second.map_id = map_id;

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
  auto& client = it->second;
  if (client.map_id == map_id) {
    return;
  }
  // 本地玩家和服务器在同一进程：直接推 ServerScene{fade=true} 会在服务端 tick
  // 里重入客户端进图逻辑。改为只发 ServerScene{fade=false}，让客户端自己
  // EnterPrepare，和走传送门时的换图流程保持一致。
  if (client_id == ServerMain::local_addr_) {
    NotifyWarp(client_id, map_id);
    return;
  }
  // 1) 从旧场景移除，并通知旧场景其他人这角色离场。
  CleanClient(client_id, fbs::ClientSceneT{});
  // 2) 新场景：首次进入时加载怪物 / 地形 / 反应堆。
  fbs::ClientSceneT scene;
  scene.map_id = map_id;
  scene.fade = true;
  InitScene(client_id, scene);
  client.map_id = map_id;
  scenes_[map_id].clients.insert(client_id);
  // 3) 把新场景快照发给本人，并通知新场景其他人有人进场。
  SendSceneClients(client_id, scene);
  SendInScene(client_id, scene);
  // 4) 补发宠物：已记录的宠物广播给同图其他人，其他人的宠物发给本人。
  ServerCharacterInstance::SyncPetsToClient(client_id, map_id);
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
  if (client_scene.fade == false) {
    // 黑屏过渡
    SendInFade(client_id, client_scene);
    CleanClient(client_id, client_scene);
  } else {
    InitScene(client_id, client_scene);
    SaveClient(client_id, client_scene);
    SendSceneClients(client_id, client_scene);
    // 进图补发本图已有的摆摊/雇佣商店招牌。
    ServerPlayerShopInstance::SendStallsTo(client_id, client_scene.map_id);
    SendInScene(client_id, client_scene);
  }
}

}  // namespace sdlms
