#include "src/server/server_instance/server_character_instance.h"

#include "src/client/game/game_character.h"
#include "src/client/game/game_chat.h"
#include "src/client/game/game_effect.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/chat_game_instance.h"
#include "src/client/game_instance/effect_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/pet_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/logic/mob_logic_system.h"
#include "src/client/system/ui/option_ui_system.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/flatbuffers/server.h"
#include "src/common/response/server_response.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server/server_mob.h"
#include "src/server/server_instance/server_client_instance.h"
#include "src/server/server_instance/server_party_instance.h"
#include "src/server/server_instance/server_scene_instance.h"
#include "src/server/server_main.h"

#include <SDL3/SDL_rect.h>
#include <wz/Property.h>

#include <algorithm>
#include <cstdio>
#include <cstdint>
#include <flat_set>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>


namespace sdlms {

void ServerCharacterInstance::HandleMv(uint64_t client_id,
                                       fbs::ClientCharacterMvT& m) {
  if (!ServerClientInstance::clients_.contains(client_id)) {
    return;
  }
  auto& client = ServerClientInstance::clients_.at(client_id);
  auto& character = client.player_t.character;

  character->state->x = m.payload->x2;
  character->state->y = m.payload->y2;
  character->state->page = m.payload->page;

  const auto client_map_id = m.map_id;
  if (!ServerSceneInstance::scenes_.contains(client_map_id)) {
    return;
  }
  auto clients = ServerSceneInstance::scenes_[client_map_id].clients;
  clients.erase(client_id);
  fbs::ServerCharacterMvT t;
  t.client_id = client_id;
  t.payload = std::move(m.payload);
  // 广播给其他所有客户端
  for (const auto c : clients) {
    ServerResponse::SendToClient(c, t);
  }
}

void ServerCharacterInstance::HandleFlip(uint64_t client_id,
                                         fbs::ClientCharacterFlipT& m) {
  if (!ServerClientInstance::clients_.contains(client_id)) {
    return;
  }
  auto& client = ServerClientInstance::clients_.at(client_id);
  auto& character = client.player_t.character;
  if (m.payload == nullptr) {
    return;
  }

  character->state->flip = m.payload->flip;

  const auto client_map_id = m.map_id;
  if (!ServerSceneInstance::scenes_.contains(client_map_id)) {
    return;
  }
  auto clients = ServerSceneInstance::scenes_[client_map_id].clients;
  clients.erase(client_id);
  fbs::ServerCharacterFlipT t;
  t.client_id = client_id;
  t.payload = std::move(m.payload);
  // 广播给其他所有客户端
  for (const auto c : clients) {
    ServerResponse::SendToClient(c, t);
  }
}

void ServerCharacterInstance::HandleAction(
    uint64_t client_id, fbs::ClientCharacterActionT& m) {
  if (!ServerClientInstance::clients_.contains(client_id)) {
    return;
  }
  auto& client = ServerClientInstance::clients_.at(client_id);
  auto& character = client.player_t.character;

  if (m.payload != nullptr) {
    character->state->action = std::string{m.payload->action.begin(),
                                            m.payload->action.end()};
    character->state->action_index = m.payload->action_index;
    character->state->action_animate = m.payload->action_animate;
  }

  const auto client_map_id = m.map_id;
  if (!ServerSceneInstance::scenes_.contains(client_map_id)) {
    return;
  }
  auto clients = ServerSceneInstance::scenes_[client_map_id].clients;
  clients.erase(client_id);
  fbs::ServerCharacterActionT t;
  t.client_id = client_id;
  t.payload = std::move(m.payload);
  // 广播给其他所有客户端
  for (const auto c : clients) {
    ServerResponse::SendToClient(c, t);
  }
}

void ServerCharacterInstance::HandleDie(uint64_t client_id,
                                        fbs::ClientCharacterDieT& m) {
  if (!ServerClientInstance::clients_.contains(client_id)) {
    return;
  }
  auto& client = ServerClientInstance::clients_.at(client_id);
  auto& character = client.player_t.character;
  if (m.payload == nullptr) {
    return;
  }

  character->state->x = m.payload->x;
  character->state->y = m.payload->y;
  character->state->action = "dead";
  character->state->action_animate = true;
  character->state->action_index = 0;
  // 死亡时清除服务端记录的 debuff，并广播 reset（客户端本地也会清）。
  RemovePlayerDebuffs(client_id);

  const auto client_map_id = m.map_id;
  if (!ServerSceneInstance::scenes_.contains(client_map_id)) {
    return;
  }
  auto clients = ServerSceneInstance::scenes_[client_map_id].clients;
  clients.erase(client_id);
  fbs::ServerCharacterDieT t;
  t.client_id = client_id;
  t.payload = std::move(m.payload);
  // 广播给其他所有客户端
  for (const auto c : clients) {
    ServerResponse::SendToClient(c, t);
  }
}

void ServerCharacterInstance::HandleFc(uint64_t client_id,
                                       fbs::ClientCharacterFcT& m) {
  if (!ServerClientInstance::clients_.contains(client_id)) {
    return;
  }
  auto& client = ServerClientInstance::clients_.at(client_id);
  auto& character = client.player_t.character;
  if (m.payload == nullptr) {
    return;
  }

  character->face->face_action = m.payload->face_action;

  const auto client_map_id = m.map_id;
  if (!ServerSceneInstance::scenes_.contains(client_map_id)) {
    return;
  }
  auto clients = ServerSceneInstance::scenes_[client_map_id].clients;
  clients.erase(client_id);
  fbs::ServerCharacterFcT t;
  t.client_id = client_id;
  t.payload = std::move(m.payload);
  // 广播给其他所有客户端
  for (const auto c : clients) {
    ServerResponse::SendToClient(c, t);
  }
}

void ServerCharacterInstance::HandleServerMv(uint64_t client_id,
                                             fbs::ServerCharacterMvT& m) {
  if (!CharacterGameInstance::others_.contains(m.client_id)) {
    return;
  }
  auto& mvs = CharacterGameInstance::others_[m.client_id].mvs;
  mvs.push_back(*m.payload);
}

void ServerCharacterInstance::HandleServerFlip(uint64_t client_id,
                                               fbs::ServerCharacterFlipT& m) {
  if (!CharacterGameInstance::others_.contains(m.client_id)) {
    return;
  }
  auto& c = CharacterGameInstance::others_[m.client_id].g_character;
  if (m.payload == nullptr) {
    return;
  }
  c.flip = m.payload->flip;
}

void ServerCharacterInstance::HandleServerAction(
    uint64_t client_id, fbs::ServerCharacterActionT& m) {
  if (!CharacterGameInstance::others_.contains(m.client_id)) {
    return;
  }
  auto& c = CharacterGameInstance::others_[m.client_id].g_character;
  if (m.payload == nullptr) {
    return;
  }
  const auto& a = m.payload;
  c.action = std::u16string{a->action.begin(), a->action.end()};
  c.action_index = a->action_index;
  c.action_animate = a->action_animate;
  c.action_time = 0;
  auto action = CharacterLogicSystem::LoadActionType(c);
  switch (action) {
    case CharacterLogicSystem::ActionEnum::kJump:
    case CharacterLogicSystem::ActionEnum::kStand: {
      c.skill = std::nullopt;
      break;
    }
    case CharacterLogicSystem::ActionEnum::kSkill:
    case CharacterLogicSystem::ActionEnum::kAttack: {
      CharacterLogicSystem::LoadSfx(c);
      break;
    }
    case CharacterLogicSystem::ActionEnum::kDead: {
      AudioGameInstance::PlayNow(u"Game.img/Tombstone");
      break;
    }
    default: {
      break;
    }
  }
}

void ServerCharacterInstance::HandleServerDie(uint64_t client_id,
                                              fbs::ServerCharacterDieT& m) {
  if (!CharacterGameInstance::others_.contains(m.client_id)) {
    return;
  }
  auto& c = CharacterGameInstance::others_[m.client_id].g_character;
  if (m.payload == nullptr) {
    return;
  }
  const auto& d = m.payload;
  c.pos.x = d->x;
  c.pos.y = d->y;
  c.action = u"dead";
  c.action_animate = true;
  c.action_index = 0;
  c.action_time = 0;
  GameTomb t{
      .ani_type = u"fall",
      .ani_index = 0,
      .ani_time = 0,
      .pos = {d->x, d->y - 300},
      .b = c.pos,
  };
  c.tomb = t;
}

void ServerCharacterInstance::HandleServerFc(uint64_t client_id,
                                             fbs::ServerCharacterFcT& m) {
  if (!CharacterGameInstance::others_.contains(m.client_id) ||
      m.payload == nullptr) {
    return;
  }
  const auto& f = m.payload;
  auto& c = CharacterGameInstance::others_[m.client_id].g_character;
  c.face.action = std::u16string{f->face_action.begin(), f->face_action.end()};
  c.face.index = 0;
  c.face.time = 0;
  if (c.face.action == u"default") {
    c.face.destroy = Window::dt_now_ + 4000;
  } else {
    c.face.destroy = UINT64_MAX;
  }
}

void ServerCharacterInstance::HandleSkill(uint64_t client_id,
                                          fbs::ClientCharacterSkillT& r) {
  if (ServerClientInstance::clients_.contains(client_id)) {
    auto map_id = ServerClientInstance::clients_.at(client_id).map_id;
    if (!ServerSceneInstance::scenes_.contains(map_id)) {
      return;
    }
    auto scenes = ServerSceneInstance::scenes_[map_id].clients;
    scenes.erase(client_id);
    fbs::ServerCharacterSkillT t;
    t.client_id = client_id;
    t.ski_id = r.ski_id;
    t.ski_lv = r.ski_lv;
    t.payload = std::move(r.payload);
    t.x = r.x;
    t.y = r.y;
    t.flip = r.flip;
    for (auto c : scenes) {
      ServerResponse::SendToClient(c, t);
    }
  }
}

void ServerCharacterInstance::HandleAttack(uint64_t client_id,
                                           fbs::ClientCharacterAttackT& r) {
  if (!ServerClientInstance::clients_.contains(client_id)) {
    return;
  }
  auto map_id = ServerClientInstance::clients_.at(client_id).map_id;
  if (!ServerSceneInstance::scenes_.contains(map_id)) {
    return;
  }
  auto& Mobs = ServerSceneInstance::scenes_.at(map_id).mobs;

  // maplegd server_field.handle_attack 在攻击收包时就按这一招的总伤害
  // 决定击杀，之后的新飞行道具不能再命中。这里用"当前 HP - 队列里尚未
  // 落地的伤害"做同样的提前判定：一旦确定会死，就立刻锁定 killed 以及
  // 击杀时仍在飞的命中的最后时刻；受击队列本身仍按原来的 due 语义落地，
  // 死亡动画由 RunHitting 等这些命中落地后再开始。
  auto pending_damage = [](const ServerMob& mob) {
    int64_t damage = 0;
    for (const auto& [hit_time, hit] : mob.hits) {
      (void)hit_time;
      if (!hit.settled && hit.hit_num > 0) {
        damage += hit.hit_num;
      }
    }
    return damage;
  };

  // 先按收包瞬间的目标状态筛出有效命中；同一个包里的多段命中一视同仁。
  std::vector<bool> accepted(r.payload.size(), false);
  std::flat_set<uint32_t> touched_set;
  std::vector<std::pair<uint32_t, int64_t>> touched;
  for (size_t i = 0; i < r.payload.size(); ++i) {
    const auto& a = r.payload[i];
    // 客户端权威架构：数值校验在客户端，服务端只做归属转发；
    // 但 mob_index 是客户端可控的，越界 at() 会把主机进程打崩，
    // 这里按“目标不存在”丢弃（294/295 同理防空指针）。
    if (!Mobs.contains(a->mob_index)) {
      continue;
    }
    auto& mob = Mobs.at(a->mob_index);
    // 死亡 / 渐显复活 / 已预定击杀 / 伤害已把 HP 打到 0：不再接受新命中。
    // 击杀那一招的多段命中在同一个包里，早已入队，仍会按 due 落地。
    if (mob.dead || mob.reviving || mob.killed || mob.kill_pending ||
        mob.hp <= 0) {
      continue;
    }
    accepted[i] = true;
    if (touched_set.insert(a->mob_index).second) {
      touched.emplace_back(a->mob_index, pending_damage(mob));
    }
  }

  for (size_t i = 0; i < r.payload.size(); ++i) {
    if (!accepted[i]) {
      continue;
    }
    const auto& a = r.payload[i];
    auto& mob = Mobs.at(a->mob_index);
    auto mob_info = MobGameInstance::LoadMobInfo(mob.id);
    // 095 CMob::GetPushedDamage：info/pushed 是受击/击退的伤害门槛。
    // 缺字段按 0 处理（任何伤害都能打出受击反应），不能把整次伤害丢掉。
    int32_t pushed = 0;
    if (mob_info != nullptr) {
      if (auto* pushed_node = mob_info->get_child(u"pushed");
          pushed_node != nullptr && pushed_node->type == wz::Type::Int) {
        pushed = static_cast<wz::Property<int>*>(pushed_node)->get();
      }
    }
    pushed = std::max<int32_t>(0, pushed);

    MobHit mh;
    mh.left = a->left;
    mh.hit_id = client_id;
    mh.hit_time = a->attack->delay;
    mh.hit_num = a->attack->num;
    // miss（0 伤害）不播受击/不击退；伤害 < pushed 也不进入受击状态（低伤害
    // 不打断怪物），只把仇恨拉到攻击者身上（RunHitting 结算时写 target_id）。
    mh.hit_push = mh.hit_num > 0 &&
                  mh.hit_num >= static_cast<int64_t>(pushed);
    mh.knockback = a->attack->knockback;
    // 只有 Rush 等技能会设置 >1 的速度倍率；Power Knockback 等不传这个
    // 字段（flatbuffer 默认 0），要按 1 倍处理而不是当成 0 倍。
    mh.knockback_speed =
        mh.knockback > 0.0f && a->attack->knockback_speed > 0.0f
            ? a->attack->knockback_speed
            : 1.0f;

    auto [hit_it, inserted] = mob.hits.emplace(mh.hit_time, mh);
    if (!inserted) {
      // 连续攻击可能落在同一毫秒：不能丢掉后一次伤害。
      hit_it->second.hit_num += mh.hit_num;
      hit_it->second.hit_push = hit_it->second.hit_push || mh.hit_push;
      hit_it->second.left = mh.left;
      hit_it->second.hit_id = mh.hit_id;
      hit_it->second.knockback =
          std::max(hit_it->second.knockback, mh.knockback);
      hit_it->second.knockback_speed =
          std::max(hit_it->second.knockback_speed, mh.knockback_speed);
    }
  }

  // 这一招加上已经在飞的伤害足以击杀：像 maplegd 服务端一样立刻把目标
  // 预定了，后续飞行道具在收包时就会被拒绝。这里不提前改 killed；等
  // RunHitting 把 HP 打到 0 时仍按原受击逻辑设置 killed_until，等待
  // 击杀时已经在飞的命中落地（和 maplegd 客户端 _take_hits 一致）。
  std::vector<uint32_t> killed_mobs;
  for (const auto& [mob_index, before] : touched) {
    auto& mob = Mobs.at(mob_index);
    if (mob.killed || mob.kill_pending || mob.hp <= 0) {
      continue;
    }
    const int64_t after = pending_damage(mob);
    if (before < mob.hp && after >= mob.hp && !mob.hits.empty()) {
      mob.kill_pending = true;
      killed_mobs.push_back(mob_index);
    }
  }

  // 转发
  const auto& clients = ServerSceneInstance::scenes_.at(map_id).clients;
  fbs::ServerCharacterAttackT t;
  t.client_id = client_id;
  t.killed_mobs = std::move(killed_mobs);
  t.mastery = r.mastery;
  for (size_t i = 0; i < r.payload.size(); ++i) {
    if (accepted[i]) {
      t.payload.push_back(std::move(r.payload[i]));
    }
  }
  if (t.payload.empty()) {
    return;
  }
  for (auto c : clients) {
    ServerResponse::SendToClient(c, t);
  }
}

void ServerCharacterInstance::HandleChat(uint64_t client_id,
                                         fbs::ClientCharacterChatT& r) {
  // 转发
  if (!ServerClientInstance::clients_.contains(client_id) ||
      ServerClientInstance::clients_.at(client_id).player_t.character ==
          nullptr) {
    return;
  }
  auto client_name =
      ServerClientInstance::clients_.at(client_id).player_t.character->name;

  // 095 CUser::OnChat 私聊：按名字找目标，仅发给目标与发送者。
  if (r.payload != nullptr && r.payload->type == fbs::ChatEnum_WHISPER) {
    std::u16string target{r.payload->to_name.begin(),
                          r.payload->to_name.end()};
    uint64_t to_id = 0;
    for (const auto& [id, c] : ServerClientInstance::clients_) {
      if (c.player_t.character == nullptr) {
        continue;
      }
      std::u16string name{c.player_t.character->name.begin(),
                          c.player_t.character->name.end()};
      if (name == target) {
        to_id = id;
        break;
      }
    }

    auto send = [&](uint64_t dst, std::u16string name, uint64_t cid) {
      fbs::ServerCharacterChatT m;
      m.client_id = cid;
      m.name = {name.begin(), name.end()};
      m.payload = std::make_unique<fbs::CharacterChatT>(*r.payload);
      ServerResponse::SendToClient(dst, m);
    };

    if (to_id == 0 || to_id == client_id) {
      fbs::ServerCharacterChatT m;
      m.client_id = client_id;
      std::u16string tag =
          WzResource::LoadMSString(u"whisper/tag", u"[Whisper]");
      m.name = {tag.begin(), tag.end()};
      m.payload = std::make_unique<fbs::CharacterChatT>(*r.payload);
      std::u16string err =
          WzResource::LoadMSString(u"whisper/notFound", u"Player not found.");
      m.payload->payload = {err.begin(), err.end()};
      ServerResponse::SendToClient(client_id, m);
      return;
    }
    // maplegd WhisperClient：对方关闭了 Whispers 时拒收，并告知发送者。
    // 只有目标就是本进程的本地玩家时才知道对方的选项。
    if (to_id == ServerMain::local_addr_ &&
        !OptionUiSystem::SocialEnabled(u"whisper")) {
      fbs::ServerCharacterChatT m;
      m.client_id = client_id;
      std::u16string tag =
          WzResource::LoadMSString(u"whisper/tag", u"[Whisper]");
      m.name = {tag.begin(), tag.end()};
      m.payload = std::make_unique<fbs::CharacterChatT>(*r.payload);
      std::u16string err =
          u"'" + target +
          WzResource::LoadMSString(u"whisper/disabled",
                                   u"' have currently disabled whispers.");
      m.payload->payload = {err.begin(), err.end()};
      ServerResponse::SendToClient(client_id, m);
      return;
    }
    send(to_id, {client_name.begin(), client_name.end()}, client_id);
    send(client_id, u"->" + target, to_id);
    return;
  }

  // 组队聊天：只发给队伍全员（不跟地图走，跨地图也能收到；095 同）。
  if (r.payload != nullptr && r.payload->type == fbs::ChatEnum_PARTY) {
    const auto party = ServerPartyInstance::LoadClientParty(client_id);
    if (!party.has_value()) {
      return;
    }
    fbs::ServerCharacterChatT m;
    m.client_id = client_id;
    m.name = client_name;
    m.payload = std::make_unique<fbs::CharacterChatT>(*r.payload);
    for (uint64_t member : party->client_ids) {
      if (ServerClientInstance::clients_.contains(member)) {
        ServerResponse::SendToClient(member, m);
      }
    }
    return;
  }

  // r.map_id comes from the client; a stale/absent scene must not throw.
  const auto scene_it = ServerSceneInstance::scenes_.find(r.map_id);
  if (scene_it == ServerSceneInstance::scenes_.end()) {
    return;
  }
  const auto& clients = scene_it->second.clients;
  fbs::ServerCharacterChatT t;
  t.name = client_name;
  t.client_id = client_id;
  t.payload = std::move(r.payload);
  for (auto c : clients) {
    ServerResponse::SendToClient(c, t);
  }
}

void ServerCharacterInstance::HandleServerChat(uint64_t client_id,
                                               fbs::ServerCharacterChatT& r) {
  GameCharacter* g_character = nullptr;
  if (r.client_id == ServerMain::local_addr_) {
    g_character = &CharacterGameInstance::self_;
  } else if (CharacterGameInstance::others_.contains(r.client_id)) {
    g_character = &CharacterGameInstance::others_[r.client_id].g_character;
  }
  // 地图聊天和组队聊天都给说话人头上挂气泡（maplegd chat_client：
  // _show_user_chat 的气泡 + _on_group_chat_line 里 party 行的 show_balloon）。
  if (g_character && r.payload != nullptr &&
      (r.payload->type == fbs::ChatEnum_MAP ||
       r.payload->type == fbs::ChatEnum_PARTY)) {
      GameChatballoon c;
      c.w = 100;
      c.destroy = Window::dt_now_ + 5000;
      c.text = {r.payload->payload.begin(), r.payload->payload.end()};
      c.size = 13;
      if (r.payload->type == fbs::ChatEnum_PARTY) {
        // 组队聊天固定用 ChatBalloon.img/party（095 的组队气泡：素材自带
        // clr = 0xFFCC3366，字就是粉红，因此不要再覆盖 color）。
        c.path = u"party";
      } else {
        // 没戴气泡戒指时是 0 号（默认）气泡；戒指的 info/chatBalloon 才是
        // 1~N。之前默认值和钳位都写成 1，导致不戴戒指也说成 1 号气泡。
        auto balloon_style =
            EquipGameInstance::LoadRingStyle(*g_character, u"chatBalloon", 0);
        auto path_text =
            std::to_string(std::max(0, static_cast<int>(balloon_style)));
        c.path = {path_text.begin(), path_text.end()};
      }
      g_character->chatballoon = c;
  }

  if (r.payload != nullptr) {
    // maplegd：Whispers 关闭时本客户端直接丢弃收到的私聊；服务器已经在
    // HandleChat 里把 "[Whisper] ... disabled whispers." 回给发送者。
    if (r.payload->type == fbs::ChatEnum_WHISPER) {
      const std::u16string sender{r.name.begin(), r.name.end()};
      const bool incoming =
          !sender.starts_with(u"->") &&
          sender != WzResource::LoadMSString(u"whisper/tag", u"[Whisper]");
      if (incoming && !OptionUiSystem::SocialEnabled(u"whisper")) {
        return;
      }
    }
    ChatGameInstance::chats_.push_back({
        .type = (GameChatEnum)r.payload->type,
        .owner = {r.name.begin(), r.name.end()},
        .text = {r.payload->payload.begin(), r.payload->payload.end()},
        .time = Window::dt_time_,
    });
  }
}

void ServerCharacterInstance::HandleCharacterPet(uint64_t client_id,
                                                 fbs::ClientCharacterPetT& r) {
  if (r.pet == nullptr) {
    return;
  }
  // 记录这只宠物的状态：玩家进入新地图/切换宠物/喂食后都会上报一次。
  pets_[client_id] = *r.pet;
  if (!ServerSceneInstance::scenes_.contains(r.map_id)) {
    return;
  }
  // 广播给同地图其他玩家 + 补发其他玩家的宠物给本人。
  SyncPetsToClient(client_id, r.map_id);
}

void ServerCharacterInstance::SyncPetsToClient(uint64_t client_id,
                                                uint32_t map_id) {
  if (!ServerSceneInstance::scenes_.contains(map_id)) {
    return;
  }
  const auto& clients = ServerSceneInstance::scenes_.at(map_id).clients;
  // 1) 广播给同地图其他玩家。
  if (pets_.contains(client_id)) {
    fbs::ServerCharacterPetT t;
    t.client_id = client_id;
    t.pet = std::make_unique<fbs::PetSaveT>(pets_.at(client_id));
    for (auto c : clients) {
      if (c == client_id) {
        continue;
      }
      ServerResponse::SendToClient(c, t);
    }
  }
  // 2) 新进入的玩家要看到同地图其他玩家已经有的宠物。
  for (auto c : clients) {
    if (c == client_id) {
      continue;
    }
    if (!pets_.contains(c)) {
      continue;
    }
    fbs::ServerCharacterPetT t;
    t.client_id = c;
    t.pet = std::make_unique<fbs::PetSaveT>(pets_.at(c));
    ServerResponse::SendToClient(client_id, t);
  }
}

void ServerCharacterInstance::HandleServerPet(uint64_t client_id,
                                              fbs::ServerCharacterPetT& r) {
  if (r.client_id == ServerMain::local_addr_) {
    return;
  }
  if (r.pet == nullptr || r.pet->item_id == 0 || !r.pet->active) {
    PetGameInstance::RemoveRemote(r.client_id);
    return;
  }
  PetSaveData state;
  state.item_id = r.pet->item_id;
  state.name = {r.pet->name.begin(), r.pet->name.end()};
  state.level = r.pet->level;
  state.fullness = r.pet->fullness;
  state.closeness = r.pet->closeness;
  state.active = r.pet->active;
  state.equip_id = r.pet->equip_id;
  state.skill = r.pet->skill;
  PetGameInstance::HandleRemote(r.client_id, state);
}

void ServerCharacterInstance::HandleCharacterPetMove(
    uint64_t client_id, fbs::ClientCharacterPetMoveT& r) {
  if (!ServerSceneInstance::scenes_.contains(r.map_id)) {
    return;
  }
  const auto& clients = ServerSceneInstance::scenes_.at(r.map_id).clients;
  fbs::ServerCharacterPetMoveT t;
  t.client_id = client_id;
  t.x = r.x;
  t.y = r.y;
  t.page = r.page;
  t.flip = r.flip;
  t.action = r.action;
  t.ani_index = r.ani_index;
  for (auto c : clients) {
    if (c == client_id) {
      continue;
    }
    ServerResponse::SendToClient(c, t);
  }
}

void ServerCharacterInstance::HandleServerPetMove(
    uint64_t client_id, fbs::ServerCharacterPetMoveT& r) {
  if (r.client_id == ServerMain::local_addr_) {
    return;
  }
  auto it = PetGameInstance::others_.find(r.client_id);
  if (it == PetGameInstance::others_.end()) {
    return;
  }
  auto& pet = it->second;
  pet.pos = {r.x, r.y};
  pet.page = r.page;
  pet.flip = r.flip;
  pet.fall = false;
  if (!r.action.empty()) {
    pet.action = {r.action.begin(), r.action.end()};
    pet.ani_index = r.ani_index;
    pet.ani_time = 0;
  }
}
void ServerCharacterInstance::HandleCharacterPetAction(
    uint64_t client_id, fbs::ClientCharacterPetActionT& r) {
  if (!ServerSceneInstance::scenes_.contains(r.map_id)) {
    return;
  }
  const auto& clients = ServerSceneInstance::scenes_.at(r.map_id).clients;
  fbs::ServerCharacterPetActionT t;
  t.client_id = client_id;
  t.action = r.action;
  t.chat = r.chat;
  t.x = r.x;
  t.y = r.y;
  for (auto c : clients) {
    if (c == client_id) {
      continue;
    }
    ServerResponse::SendToClient(c, t);
  }
}

void ServerCharacterInstance::HandleServerPetAction(
    uint64_t client_id, fbs::ServerCharacterPetActionT& r) {
  if (r.client_id == ServerMain::local_addr_) {
    return;
  }
  auto it = PetGameInstance::others_.find(r.client_id);
  if (it == PetGameInstance::others_.end()) {
    return;
  }
  auto& pet = it->second;
  std::u16string action{r.action.begin(), r.action.end()};
  // warp（095 CPet::ShowEffect(2)）：跟丢拉回，在广播携带的旧位置播
  // Effect/PetEff.img/<id>/warp 特效，宠物已经瞬移（下一个移动帧对齐）。
  if (action == u"warp") {
    auto key = PetGameInstance::LoadPetImageKey(pet.id);
    if (!key.empty()) {
      auto path = u"PetEff.img/" + key + u"/warp";
      if (WzResource::effect_->find(path) != nullptr) {
        GameEffect e{};
        e.id = path;
        e.type = GameEffect::EffectType::kEffect;
        e.lv = static_cast<uint8_t>(GameEffect::EffectSubType::kEffect);
        // 渲染以 pet.pos（拉回后的新位置）为基准，旧位置 = 新位置 + 偏移。
        e.pos = SDL_FPoint{r.x - pet.pos.x, r.y - pet.pos.y - 10.0f};
        e.z = false;
        e.flip = pet.flip;
        e.delay = 0;
        pet.effect.push_back(std::move(e));
      }
    }
    return;
  }
  if (!action.empty()) {
    pet.action = action;
    pet.ani_index = 0;
    pet.ani_time = 0;
    pet.action_end = Window::dt_now_ + 1500;
    pet.next_idle = Window::dt_now_ + 4000;
  }
  if (!r.chat.empty()) {
    auto idx_text =
        std::to_string(PetGameInstance::LoadPetChatBalloonIndex(pet.id));
    GameChatballoon balloon;
    balloon.text = {r.chat.begin(), r.chat.end()};
    balloon.path = std::u16string{idx_text.begin(), idx_text.end()};
    balloon.w = 120.0f;
    balloon.size = 14;
    balloon.destroy = Window::dt_now_ + 5000;
    pet.chatballoon = balloon;
  }
}

void ServerCharacterInstance::HandleCharacter(uint64_t client_id,
                                              fbs::ClientCharacterT& r) {
  if (ServerClientInstance::clients_.contains(client_id)) {
    auto map_id = r.map_id;
    if (!ServerSceneInstance::scenes_.contains(map_id)) {
      return;
    }
    auto scenes = ServerSceneInstance::scenes_[map_id].clients;
    scenes.erase(client_id);
    fbs::ServerCharacterT t;
    t.client_id = client_id;
    t.payload = std::move(r.payload);
    for (auto c : scenes) {
      ServerResponse::SendToClient(c, t);
    }
    // save
    ServerClientInstance::clients_[client_id].player_t.character =
        std::move(t.payload);
  }
}

void ServerCharacterInstance::HandleServerAtk(uint64_t client_id,
                                              fbs::ServerCharacterAttackT& r) {
  if (CharacterGameInstance::others_.contains(r.client_id)) {
    CharacterGameInstance::others_[r.client_id].g_character.weapon_mastery =
        r.mastery;
  }
  auto& Mobs = MobGameInstance::data_;
  std::flat_multiset<uint32_t> MobHit;
  auto& v = r.payload;
  for (uint32_t i = 0; i < v.size(); i++) {
    auto& ct = v[i];
    if (!Mobs.contains(ct->mob_index)) {
      continue;
    }
    auto& mob = Mobs[ct->mob_index].mob;
    // 尸体（die 动作）/ 复活渐显中：不再显示伤害数字与受击
    //（服务端已拒绝新命中，这里挡住乱序到达的旧包）。
    const auto mob_action = MobLogicSystem::LoadActionType(mob.action);
    if (mob_action == MobLogicSystem::ActionEnum::kDie ||
        mob_action == MobLogicSystem::ActionEnum::kRevive ||
        mob.revive_time != 0) {
      continue;
    }
    // miss（num == 0）：远端只飘 MISS，不播命中特效/音效
    //（maplegd Mob._take_remote_hit：damage <= 0 只显示 Miss 后返回）。
    const bool is_miss = ct->attack->num == 0;
    if (!is_miss && !ct->effect.empty()) {
      std::u16string effect_id{ct->effect.begin(), ct->effect.end()};
      uint32_t effect_index = 0;
      // 允许 "parent#frame" 指定动画帧，例如 DoubleStab hit#0 / hit#1。
      if (auto hash = effect_id.rfind(u'#'); hash != std::u16string::npos) {
        effect_index = static_cast<uint32_t>(std::stoul(
            std::string{effect_id.begin() + hash + 1, effect_id.end()}));
        effect_id.resize(hash);
      }
      GameEffect e = {
          .id = effect_id,
          .index = effect_index,
          .time = 0,
          .delay = ct->attack->delay,
          .type = GameEffect::EffectType::kEffect,
          .pos = SDL_FPoint{ct->attack->x, ct->attack->y},
          .z = false,
          .flip = ct->left,
      };
      if (WzResource::item_->find(e.id)) {
        e.lv = static_cast<uint8_t>(GameEffect::EffectSubType::kItem);
      } else if (WzResource::skill_->find(e.id)) {
        e.lv = static_cast<uint8_t>(GameEffect::EffectSubType::kSkill);
      }
      mob.effect.push_back(e);
    }
    // 声音：技能自己的 Hit 音效优先；没有时退回怪物 Damage
    //（maplegd mob.gd 的 _show_hit_effect，二者只播一个）。
    if (!is_miss) {
      if (!ct->sound.empty()) {
        std::u16string tmp{ct->sound.begin(), ct->sound.end()};
        AudioGameInstance::Play(tmp, ct->attack->delay, mob.pos);
      } else {
        std::u16string path = u"Mob.img/" + mob.id + u"/Damage";
        AudioGameInstance::Play(path, ct->attack->delay, mob.pos);
      }
    }
    // 伤害数字
    DamageData data = {
        .num = ct->attack->num,
        .type = static_cast<DamageData::DamageColor>(ct->attack->type),
    };
    GameEffect d = {
        .id = u"",
        .index = (uint32_t)MobHit.count(mob.index),
        .time = mob.index,
        .delay = ct->attack->delay,
        .type = GameEffect::EffectType::kDamage,
        .pos = SDL_FPoint{ct->attack->x, ct->attack->y - 10},
        .z = false,
        .flip = false,
        .data = data,
    };
    MobHit.insert(mob.index);
    EffectGameInstance::data_[7].emplace_back(d);
  }
  // 服务端在攻击收包时已经算出了这一招会击杀的怪；先让这一招自己的
  // 命中演出按上面的延迟照常播放，再把它们标成 killed，之后的攻击/
  // 技能命中不会再排进来（maplegd Mob.queue 拒绝 _killed 之后的命中）。
  for (uint32_t mob_index : r.killed_mobs) {
    if (Mobs.contains(mob_index)) {
      Mobs.at(mob_index).mob.killed = true;
    }
  }
}

void ServerCharacterInstance::HandleSki(
    uint32_t ski_id, uint8_t ski_lv,
    const std::vector<std::unique_ptr<fbs::CharacterSkillT>>& v,
    uint64_t client_id) {
  if (CharacterGameInstance::others_.contains(client_id)) {
    auto g_character = &CharacterGameInstance::others_[client_id].g_character;
    auto ski_id2 = std::to_string(ski_id);
    auto ski_id3 = std::u16string{ski_id2.begin(), ski_id2.end()};
    if (ski_id3.length() < 7) {
      ski_id3.insert(0, 7 - ski_id3.length(), u'0');
    }
    g_character->skill = ski_id3;
  }
  HandleSki(ski_id, ski_lv, v, client_id, INT32_MAX, INT32_MAX, false);
}

void ServerCharacterInstance::HandleSki(
    uint32_t ski_id, uint8_t ski_lv,
    const std::vector<std::unique_ptr<fbs::CharacterSkillT>>& v,
    uint64_t client_id, int32_t x, int32_t y, bool flip) {
  GameCharacter* g_character;
  if (client_id == 0) {
    g_character = &CharacterGameInstance::self_;
  } else if (CharacterGameInstance::others_.contains(client_id)) {
    g_character = &CharacterGameInstance::others_[client_id].g_character;
  } else {
    return;
  }
  auto ski_id2 = std::to_string(ski_id);
  auto ski_id3 = std::u16string{ski_id2.begin(), ski_id2.end()};

  if (ski_id3.length() < 7) {
    ski_id3.insert(0, 7 - ski_id3.length(), u'0');
  }
  // affected 是给"被队友施加增益"的受术者播的；施法者自己播技能
  // 的 effect/effect0（maplegd server_buffs.gd 对 session 不推 affected）。
  const uint64_t caster_id =
      client_id == 0 ? ServerMain::local_addr_ : client_id;

  g_character->skill = ski_id3;
  auto skills = SkillGameInstance::Skis();

  auto ski_it = skills.find(ski_id3);
  if (ski_it != skills.end() && ski_it->second.effect) {
    GameEffect e = {
        .id = ski_id3,
        .index = 0,
        .time = 0,
        .delay = Window::dt_now_,
        .type = GameEffect::EffectType::kSkillCustom,
        .pos = SDL_FPoint{(float)x, (float)y},
        .z = false,
        .flip = flip,
        .data = g_character,
    };
    auto& eff = g_character->effect;
    std::erase_if(eff, [&](const auto& ef) { return ef.id == e.id; });
    eff.push_back(e);
  } else {
    auto ski_node = SkillGameInstance::LoadSkiNode(ski_id3);

    const bool has_position = (x != INT32_MAX || y != INT32_MAX);
    const bool has_z =
        static_cast<bool>(ski_node->find(u"effect/z")) ||
        ski_id3 == u"4201002";  // Steal 的 effect 在人物背后

    if (ski_node->get_child(u"effect")) {
      GameEffect e = {
          .id = ski_id3,
          .index = 0,
          .time = 0,
          .delay = 0,
          .type = GameEffect::EffectType::kSkillUse,
          .pos = std::nullopt,
          .z = has_z,
          .order = std::nullopt,
          .data = g_character,
      };
      if (has_position) {
        e.pos = {static_cast<float>(x), static_cast<float>(y)};
        e.flip = flip;
      }
      g_character->effect.push_back(e);
    }
    for (int i = 0; ski_node->get_child("effect/" + std::to_string(i)); i++) {
      GameEffect e = {
          .id = ski_id3,
          .index = 0,
          .time = 0,
          .delay = 0,
          .type = GameEffect::EffectType::kSkillUse,
          .pos = std::nullopt,
          .z = has_z,
          .order = i,
          .data = g_character,
      };
      if (has_position) {
        e.pos = {static_cast<float>(x), static_cast<float>(y)};
        e.flip = flip;
      }
      g_character->effect.push_back(e);
    }
    if (ski_id3 == u"4201002") {
      // Steal 的 effect0 影子特效：客户端和服务端都通过技能包同步。
      std::erase_if(g_character->effect, [](const GameEffect& ef) {
        return ef.id == u"4201002" &&
               ef.type == GameEffect::EffectType::kSkillUse &&
               ef.order.has_value() && ef.order.value() == 0;
      });
      g_character->effect.push_back(GameEffect{
          .id = ski_id3,
          .index = 0,
          .time = 0,
          .delay = 0,
          .type = GameEffect::EffectType::kSkillUse,
          .pos = std::nullopt,
          .z = true,
          .order = 0,
          .data = g_character,
      });
    }
  }

  // maplegd character_view.gd：优先播 skillLevel/<等级>/Use，没有才退回
  // 技能自己的 Use。旧代码只看 /Use，很多按等级分音效的技能会播错/静音。
  auto base_sound = u"Skill.img/" + ski_id3 + u"/Use";
  auto level_text = std::to_string(ski_lv);
  auto level_sound =
      u"Skill.img/" + ski_id3 + u"/skillLevel/" +
      std::u16string{level_text.begin(), level_text.end()} + u"/Use";
  auto sound_path =
      AudioGameInstance::HasSound(level_sound) ? level_sound : base_sound;
  if (AudioGameInstance::HasSound(sound_path)) {
    AudioGameInstance::PlayNow(sound_path, g_character->pos);
  }

  auto& mob = MobGameInstance::data_;
  for (const auto& s : v) {
    if (s->player == 0) {
      GameEffect e2 = {
          .id = ski_id3,
          .index = 0,
          .time = 0,
          .delay = s->delay,
          .lv = ski_lv,
          .type = GameEffect::EffectType::kSkillHit,
          .pos = SDL_FPoint{s->x, s->y},
          .z = false,
      };
      if (mob.contains(s->mob)) {
        mob[s->mob].mob.effect.push_back(e2);
      } else {
        e2.flip = flip;
        auto page = g_character->page;
        EffectGameInstance::data_[page].emplace_back(e2);
      }
    } else {
      GameCharacter* c = nullptr;
      if (CharacterGameInstance::others_.contains(s->player)) {
        c = &CharacterGameInstance::others_[s->player].g_character;
      } else if (s->player == ServerMain::local_addr_) {
        c = &CharacterGameInstance::self_;
        // ski_buff
        // 注意：这里不能把 client_id=0 原样传进去——0 在技能实现里表示“我是施法者”，
        // 会再次广播技能、再次进到这里，形成无限递归（实测放一次 Rage 客户端 5 秒后栈溢出退出）。
        // 本地施法时用 local_addr_ 表示“被别人施加的增益”，只加 buff 不再广播。
        auto& skills = SkillGameInstance::Skis();
        const uint64_t apply_id =
            client_id == 0 ? ServerMain::local_addr_ : client_id;
        skills.at(ski_id3).use(apply_id, ski_lv);
      }
      if (c != nullptr && s->player != caster_id) {
        GameEffect e = {
            .id = ski_id3,
            .index = 0,
            .time = 0,
            .delay = 0,
            .type = GameEffect::EffectType::kSkillAffected,
            .pos = std::nullopt,
            .z = false,
            .data = g_character,
        };
        c->effect.push_back(e);
      }
    }
  }
}

void ServerCharacterInstance::HandleServerSki(uint64_t client_id,
                                              fbs::ServerCharacterSkillT& r) {
  HandleSki(r.ski_id, r.ski_lv, r.payload, r.client_id, r.x, r.y, r.flip);
}

void ServerCharacterInstance::LoadGCharacter(
    GameCharacter& g_character, const std::unique_ptr<fbs::CharacterT>& c) {
  if (c == nullptr || c->appearance == nullptr || c->state == nullptr ||
      c->face == nullptr) {
    return;
  }
  const auto& appearance = c->appearance;

  g_character.gender = c->gender;

  std::string tmp = std::format("{:08d}", appearance->body);
  CharacterGameInstance::AddBody(g_character, {tmp.begin(), tmp.end()});

  tmp = std::format("{:08d}", appearance->head);
  CharacterGameInstance::AddHead(g_character, {tmp.begin(), tmp.end()});

  tmp = std::format("{:08d}", appearance->face);
  CharacterGameInstance::AddFace(g_character, {tmp.begin(), tmp.end()});

  tmp = std::format("{:08d}", appearance->hair);
  CharacterGameInstance::AddHair(g_character, {tmp.begin(), tmp.end()});

  tmp = appearance->ear;
  CharacterGameInstance::AddEar(g_character, {tmp.begin(), tmp.end()});

  g_character.action = {
      c->state->action.begin(),
      c->state->action.end(),
  };
  g_character.action_index = c->state->action_index;
  g_character.action_time = 0;
  g_character.action_animate = c->state->action_animate;
  g_character.page = c->state->page;
  g_character.flip = c->state->flip;

  g_character.pos = SDL_FPoint{
      c->state->x,
      c->state->y,
  };

  g_character.fame = c->fame;
  g_character.level = c->level;
  g_character.id = c->id;
  g_character.attack_speed = c->attack_speed;
  g_character.job = {c->job.begin(), c->job.end()};
  g_character.face.action = {
      c->face->face_action.begin(),
      c->face->face_action.end(),
  };
  g_character.name = {c->name.begin(), c->name.end()};

  g_character.weapon = std::nullopt;
  g_character.weapon_deco = std::nullopt;

  g_character.cap = std::nullopt;
  g_character.cap_deco = std::nullopt;

  g_character.cape = std::nullopt;
  g_character.cape_deco = std::nullopt;

  g_character.coat = std::nullopt;
  g_character.coat_deco = std::nullopt;

  g_character.glove = std::nullopt;
  g_character.glove_deco = std::nullopt;

  g_character.pant = std::nullopt;
  g_character.pant_deco = std::nullopt;

  g_character.ring0_deco = std::nullopt;
  g_character.ring1_deco = std::nullopt;
  g_character.ring2_deco = std::nullopt;
  g_character.ring3_deco = std::nullopt;

  g_character.shield = std::nullopt;
  g_character.shield_deco = std::nullopt;

  g_character.longcoat = std::nullopt;
  g_character.longcoat_deco = std::nullopt;

  g_character.shoes = std::nullopt;
  g_character.shoes_deco = std::nullopt;

  g_character.accessory = std::nullopt;
  g_character.accessory_deco = std::nullopt;
  g_character.eye_accessory = std::nullopt;
  g_character.eye_accessory_deco = std::nullopt;
  g_character.face_accessory = std::nullopt;
  g_character.face_accessory_deco = std::nullopt;

  g_character.pet_equip = std::nullopt;

  // 广播重建是「还原快照」：正常顺序应用（盾、武器各自就位），
  // 然后把武器单独补回去 —— AddEquip 的 095 互斥逻辑会互相清掉武器/盾。
  for (auto& equip : c->equips) {
    if (equip == nullptr) {
      continue;
    }
    tmp = std::format("{:08d}", equip->equip_id);
    GameEquipItem e;
    e.id = {tmp.begin(), tmp.end()};
    for (const auto& scroll : equip->scroll) {
      tmp = std::format("{:08d}", scroll->scroll_id);
      e.scroll.push_back({{tmp.begin(), tmp.end()}, scroll->success});
    }
    EquipGameInstance::AddEquip(e, g_character, -1);
  }
  // 兜底：AddEquip 里「装盾卸双手武器 / 装双手武器卸盾」会互相清除，
  // 背包态快照必须原样保留，这里按上报数据把武器重新固定回去。
  for (auto& equip : c->equips) {
    if (equip == nullptr) {
      continue;
    }
    const int id = equip->equip_id;
    const int cat = id / 10000 % 100;
    if (cat < 30 || cat > 49) {
      continue;
    }
    tmp = std::format("{:08d}", id);
    GameEquipItem e;
    e.id = {tmp.begin(), tmp.end()};
    for (const auto& scroll : equip->scroll) {
      tmp = std::format("{:08d}", scroll->scroll_id);
      e.scroll.push_back({{tmp.begin(), tmp.end()}, scroll->success});
    }
    g_character.weapon = e;
    break;
  }
  for (auto& deco : c->decos) {
    tmp = std::format("{:08d}", deco->deco_id);
    GameDecoItem e;
    e.id = {tmp.begin(), tmp.end()};
    EquipGameInstance::AddEquipDeco(e, g_character, -1);
  }
}

GameCharacter ServerCharacterInstance::LoadGCharacter(
    const std::unique_ptr<fbs::CharacterT>& c) {
  GameCharacter g_character;
  LoadGCharacter(g_character, c);
  return g_character;
}

fbs::CharacterT ServerCharacterInstance::LoadCharactert(
    const GameCharacter& g) {
  fbs::CharacterT c;

  // 角色唯一 id（高32位时间戳+低32位随机数）：客户端靠它做好友/组队/交易定位，
  // 之前漏了这行，导致客户端 self_.id 和 others_ 里的 id 全是 0。
  c.id = g.id;

  c.appearance = std::make_unique<fbs::CharacterAppearanceT>();
  c.state = std::make_unique<fbs::LifeStateT>();
  c.face = std::make_unique<fbs::FaceT>();

  auto equips = EquipGameInstance::LoadEquips(g);
  for (const auto& eq : equips) {
    auto id = eq.id;
    fbs::EquipT et;
    et.equip_id = std::stoi(std::string{id.begin(), id.end()});
    for (const auto& scroll : eq.scroll) {
      fbs::EquipScrollT est;
      est.scroll_id =
          std::stoi(std::string{scroll.id.begin(), scroll.id.end()});
      est.success = scroll.success;
      et.scroll.push_back(std::make_unique<fbs::EquipScrollT>(est));
    }
    c.equips.push_back(std::make_unique<fbs::EquipT>(et));
  }

  auto decos = EquipGameInstance::LoadDecos(g);
  for (const auto& de : decos) {
    fbs::DecoT dt;
    dt.deco_id = std::stoi(std::string{de.id.begin(), de.id.end()});
    c.decos.push_back(std::make_unique<fbs::DecoT>(dt));
  }

  c.appearance->head = std::stoi(std::string{g.head.begin(), g.head.end()});
  c.appearance->body = std::stoi(std::string{g.body.begin(), g.body.end()});

  c.appearance->hair = std::stoi(std::string{g.hair.begin(), g.hair.end()});

  c.appearance->face =
      std::stoi(std::string{g.face.id.begin(), g.face.id.end()});

  c.appearance->ear = std::string{g.ear.begin(), g.ear.end()};

  c.state->action = std::string{g.action.begin(), g.action.end()};
  c.state->action_index = g.action_index;
  c.state->x = g.pos.x;
  c.state->y = g.pos.y;
  c.state->page = g.page;

  c.state->flip = g.flip;

  c.state->action_animate = g.action_animate;

  auto name = g.name;
  c.name = {name.begin(), name.end()};

  c.fame = g.fame;
  c.face->face_action = std::string{g.face.action.begin(), g.face.action.end()};
  c.job = std::string{g.job.begin(), g.job.end()};
  c.level = g.level;
  c.id = g.id;
  c.attack_speed = g.attack_speed;
  c.gender = g.gender;

  return c;
}

void ServerCharacterInstance::HandleServerPlayert(
    const std::unique_ptr<fbs::PlayerT>& c) {
  auto g_character = LoadGCharacter(c->character);

  if (g_character.action == u"dead") {
    GameTomb t{
        .ani_type = u"land",
        .ani_index = 0,
        .ani_time = 0,
        .pos = {g_character.pos.x, g_character.pos.y},
        .b = g_character.pos,
    };
    g_character.tomb = t;
  }
  CharacterOtherData cod;
  cod.g_character = g_character;
  cod.player_t = *c;

  auto it =
      CharacterGameInstance::others_.emplace(c->client_id, std::move(cod));
  auto& character = it.first->second.g_character;
  ServerCharacterInstance::HandleSState(character, c->character->states);
}

void ServerCharacterInstance::HandleState(uint64_t client_id,
                                          fbs::ClientCharacterStateT& r) {
  if (ServerClientInstance::clients_.contains(client_id)) {
    auto& c = ServerClientInstance::clients_.at(client_id).player_t.character;
    // HP 相关变化后需刷新队友窗口（095 PartyHP 实时同步）。
    bool hp_changed = false;
    for (const auto& st : r.payload) {
      HandleSaveState(*st, *c);
      if (st->state == fbs::StateEnum_HP ||
          st->state == fbs::StateEnum_MAX_HP) {
        hp_changed = true;
      }
    }
    if (!ServerSceneInstance::scenes_.contains(r.map_id)) {
      return;
    }
    auto scenes = ServerSceneInstance::scenes_[r.map_id].clients;
    scenes.erase(client_id);
    fbs::ServerCharacterStateT t;
    t.client_id = client_id;
    t.payload = std::move(r.payload);
    for (auto c : scenes) {
      ServerResponse::SendToClient(c, t);
    }
    if (hp_changed) {
      // 组队血条：只推这一个队员的 HP，不再重发整份队伍。
      ServerPartyInstance::SyncClientPartyHp(client_id);
    }
  }
}

void ServerCharacterInstance::HandleBuffItem(GameCharacter& g_character,
                                             const fbs::StateT& st) {
  auto tmp = std::format("{:08d}", st.val);
  std::u16string itm_id{tmp.begin(), tmp.end()};
  auto item_type = ItemGameInstance::LoadItemType(itm_id);
  if (item_type == u"Ins") {
    if (itm_id.starts_with(u"0301")) {
      if (st.sub_val == 1) {
        CharacterLogicSystem::RunSitChair(g_character, itm_id);
      } else {
        CharacterLogicSystem::RunUnsitChair(g_character);
      }
    }
  } else if (item_type == u"TamingMob") {
    // 骑宠（095 SetRidingVehicle）：远程玩家应用上/下骑。
    if (st.sub_val == 1) {
      CharacterLogicSystem::RunMount(g_character, itm_id);
    } else {
      CharacterLogicSystem::RunUnmount(g_character);
    }
  } else if (item_type == u"Consume") {
    if (itm_id.starts_with(u"0221")) {
      if (st.sub_val == 1) {
        ItemGameInstance::UseMorphItem(itm_id, g_character);
      } else {
        ItemGameInstance::UnuseMorphItem(itm_id, g_character);
      }
    }
  }
  return;
}

void ServerCharacterInstance::HandleScrollUse(GameCharacter& g_character,
                                              bool success) {
  GameEffect e = {
      .id = u"BasicEff.img/Enchant/Success",
      .index = 0,
      .time = 0,
      .delay = 0,
      .lv = static_cast<uint8_t>(GameEffect::EffectSubType::kEffect),
      .type = GameEffect::EffectType::kEffect,
      .pos = SDL_FPoint{0, 0},
      .z = false,
  };
  if (!success) {
    e.id = u"BasicEff.img/Enchant/Failure";
  }
  g_character.effect.emplace_back(e);
}

void ServerCharacterInstance::HandleMorphUse(GameCharacter& g_character,
                                             bool success) {
  std::u16string path = u"BasicEff.img/Transform";
  auto type = CharacterLogicSystem::LoadActionType(g_character);
  if (type == CharacterLogicSystem::ActionEnum::kClimb) {
    path = u"BasicEff.img/TransformOnLadder";
  }
  GameEffect e = {
      .id = path,
      .index = 0,
      .time = 0,
      .delay = 0,
      .lv = static_cast<uint8_t>(GameEffect::EffectSubType::kEffect),
      .type = GameEffect::EffectType::kEffect,
      .pos = SDL_FPoint{0, 0},
      .z = false,
  };
  g_character.effect.emplace_back(e);
  // maplegd character_view.gd：变身/解除变身时播 Game/Transform。
  AudioGameInstance::PlayNow(u"Game.img/Transform", g_character.pos);
}

void ServerCharacterInstance::HandleItemUse(GameCharacter& g_character,
                                            const fbs::StateT& st) {
  auto tmp = std::format("{:08d}", st.val);
  std::u16string itm_id{tmp.begin(), tmp.end()};
  auto item_type = ItemGameInstance::LoadItemType(itm_id);
  if (item_type == u"Consume") {
    if (itm_id.starts_with(u"0204")) {
      if (st.sub_val == 1) {
        HandleScrollUse(g_character, true);
      } else {
        HandleScrollUse(g_character, false);
      }
      return;
    }
    if (itm_id.starts_with(u"0221")) {
      if (st.sub_val == 1) {
        HandleMorphUse(g_character, true);
      } else {
        HandleMorphUse(g_character, false);
      }
      return;
    }
  }
}

void ServerCharacterInstance::HandleCharacterWeather(
    uint64_t client_id, fbs::ClientCharacterWeatherT& r) {
  if (!ServerClientInstance::clients_.contains(client_id)) {
    return;
  }
  // 095：空留言或超过 35 字直接忽略；道具必须是天气类（info/floatType）。
  if (r.message.empty() || r.message.size() > 35) {
    return;
  }
  auto tmp = std::format("{:08d}", r.item_id);
  std::u16string itm_id{tmp.begin(), tmp.end()};
  ItemGameInstance::ItemWeatherInfo weather;
  if (!ItemGameInstance::LoadItemWeather(itm_id, weather)) {
    return;
  }
  fbs::ServerCharacterWeatherT t;
  t.client_id = client_id;
  t.item_id = r.item_id;
  t.duration = 20000;
  t.message = r.message;
  // 同图广播（095 BlowWeather 对场内所有用户生效）。
  if (!ServerSceneInstance::scenes_.contains(r.map_id)) {
    return;
  }
  for (auto c : ServerSceneInstance::scenes_[r.map_id].clients) {
    ServerResponse::SendToClient(c, t);
  }
}

void ServerCharacterInstance::ApplyPlayerDebuff(
    uint64_t client_id, GameDebuff::DebuffType type, int64_t val,
    uint64_t duration_ms, uint32_t src_skill, uint8_t src_lv) {
  const uint64_t now = Window::dt_time_;
  if (duration_ms == 0) {
    return;
  }
  auto& entry = player_debuffs_[client_id][static_cast<int32_t>(type)];
  entry.val = val;
  entry.src_skill = src_skill;
  entry.src_lv = src_lv;
  entry.end = now + duration_ms;

  auto client_it = ServerClientInstance::clients_.find(client_id);
  if (client_it == ServerClientInstance::clients_.end()) {
    return;
  }
  auto scene_it = ServerSceneInstance::scenes_.find(client_it->second.map_id);
  if (scene_it == ServerSceneInstance::scenes_.end()) {
    return;
  }
  fbs::StateT st;
  st.state = fbs::StateEnum_DEBUFF;
  st.val = static_cast<int64_t>(type);
  st.sub_val = val;
  st.time = entry.end;
  st.delay = now;
  st.src_skill = src_skill;
  st.src_lv = src_lv;

  fbs::ServerCharacterStateT t;
  t.client_id = client_id;
  t.payload.push_back(std::make_unique<fbs::StateT>(std::move(st)));
  for (auto c : scene_it->second.clients) {
    ServerResponse::SendToClient(c, t);
  }
}

bool ServerCharacterInstance::RunDebuffs() {
  const uint64_t now = Window::dt_time_;
  for (auto it = player_debuffs_.begin(); it != player_debuffs_.end();) {
    auto& list = it->second;
    if (list.empty()) {
      it = player_debuffs_.erase(it);
      continue;
    }
    std::vector<int32_t> expired;
    for (const auto& [key, d] : list) {
      if (d.end != 0 && d.end <= now) {
        expired.push_back(key);
      }
    }
    if (expired.empty()) {
      ++it;
      continue;
    }
    fbs::ServerCharacterStateT t;
    t.client_id = it->first;
    for (int32_t key : expired) {
      auto ent = list.find(key);
      fbs::StateT st;
      st.state = fbs::StateEnum_DEBUFF;
      st.val = key;
      st.sub_val = 0;
      st.time = 0;  // reset：客户端据此移除
      st.delay = 0;
      if (ent != list.end()) {
        st.src_skill = ent->second.src_skill;
        st.src_lv = ent->second.src_lv;
        list.erase(ent);
      }
      t.payload.push_back(std::make_unique<fbs::StateT>(std::move(st)));
    }
    if (auto cit = ServerClientInstance::clients_.find(it->first);
        cit != ServerClientInstance::clients_.end()) {
      if (auto sit = ServerSceneInstance::scenes_.find(cit->second.map_id);
          sit != ServerSceneInstance::scenes_.end()) {
        for (auto c : sit->second.clients) {
          ServerResponse::SendToClient(c, t);
        }
      }
    }
    if (list.empty()) {
      it = player_debuffs_.erase(it);
    } else {
      ++it;
    }
  }
  return true;
}

void ServerCharacterInstance::ClearPlayerDebuffs(uint64_t client_id) {
  player_debuffs_.erase(client_id);
}

void ServerCharacterInstance::RemovePlayerDebuffs(uint64_t client_id) {
  auto it = player_debuffs_.find(client_id);
  if (it == player_debuffs_.end() || it->second.empty()) {
    return;
  }
  fbs::ServerCharacterStateT t;
  t.client_id = client_id;
  for (const auto& [key, d] : it->second) {
    fbs::StateT st;
    st.state = fbs::StateEnum_DEBUFF;
    st.val = key;
    st.sub_val = 0;
    st.time = 0;  // reset
    st.delay = 0;
    st.src_skill = d.src_skill;
    st.src_lv = d.src_lv;
    t.payload.push_back(std::make_unique<fbs::StateT>(std::move(st)));
  }
  if (auto cit = ServerClientInstance::clients_.find(client_id);
      cit != ServerClientInstance::clients_.end()) {
    if (auto sit = ServerSceneInstance::scenes_.find(cit->second.map_id);
        sit != ServerSceneInstance::scenes_.end()) {
      for (auto c : sit->second.clients) {
        ServerResponse::SendToClient(c, t);
      }
    }
  }
  player_debuffs_.erase(it);
}

void ServerCharacterInstance::HandleSState(
    GameCharacter& g_character,
    const std::vector<std::unique_ptr<fbs::StateT>>& v) {
  for (auto& st : v) {
    switch (st->state) {
      case fbs::StateEnum_BUFF_SKILL: {
        auto& skills = SkillGameInstance::Skis();
        auto ski_id2 = std::to_string(st->val);
        auto ski_id3 = std::u16string{ski_id2.begin(), ski_id2.end()};
        if (ski_id3.length() < 7) {
          ski_id3.insert(0, 7 - ski_id3.length(), u'0');
        }
        auto it = skills.find(ski_id3);
        if (it != skills.end() && it->second.state) {
          it->second.state(&g_character, st->sub_val);
        }
        break;
      }
      case fbs::StateEnum_BUFF_ITEM: {
        HandleBuffItem(g_character, *st);
        break;
      }
      case fbs::StateEnum_ITEM_USE: {
        HandleItemUse(g_character, *st);
        break;
      }
      case fbs::StateEnum_DEBUFF: {
        // 怪物技能等来源给玩家挂状态：val = DebuffType，sub_val = 数值，
        // time = 到期时刻（绝对毫秒）；time == 0 表示服务端 reset。
        if (st->time == 0) {
          g_character.debuffs.erase(
              static_cast<GameDebuff::DebuffType>(st->val));
          break;
        }
        if (st->time <= Window::dt_time_) {
          g_character.debuffs.erase(
              static_cast<GameDebuff::DebuffType>(st->val));
          break;
        }
        GameDebuff db;
        db.type = static_cast<GameDebuff::DebuffType>(st->val);
        db.val = st->sub_val;
        db.delay = st->delay;
        db.destroy = st->time;
        // 之前已经中过同一种状态：重复命中不重复刷系统提示。
        const bool is_new = !g_character.debuffs.contains(db.type);
        g_character.debuffs[db.type] = db;
        // v95 CUser::ShowAffectedSkillAni：本地玩家被怪物技能（120~126）挂上
        // debuff 时，往状态栏聊天记录插一条系统提示（CHATLOG_ADD(sText, 7)）。
        // 只对本地玩家、且是新挂上的状态提示；重复命中/进图恢复都不刷屏。
        if (is_new && st->src_skill >= 120 && st->src_skill <= 126 &&
            &g_character == &CharacterGameInstance::self_) {
          static const std::u16string kMobSkillMsg[] = {
              WzResource::LoadMSString(
                  u"buff/t0", u"你被封印了，无法使用技能。"),  // 120 封印
              WzResource::LoadMSString(
                  u"buff/t1", u"你被黑暗笼罩了，命中率下降。"),  // 121 黑暗
              WzResource::LoadMSString(u"buff/t2",
                                       u"你被虚弱了，无法跳跃。"),  // 122 虚弱
              WzResource::LoadMSString(u"buff/t3",
                                       u"你被击晕了，无法行动。"),  // 123 眩晕
              WzResource::LoadMSString(u"buff/t4",
                                       u"你被诅咒了。"),  // 124 诅咒
              WzResource::LoadMSString(
                  u"buff/t5", u"你中毒了，会持续损失 HP。"),  // 125 中毒
              WzResource::LoadMSString(u"buff/t6",
                                       u"你被减速了。"),  // 126 减速
          };
          GameChat chat{};
          chat.type = GameChatEnum::kSystem;
          chat.text =
              std::u16string(kMobSkillMsg[st->src_skill - 120]);
          chat.time = Window::dt_time_;
          ChatGameInstance::chats_.push_back(std::move(chat));
        }
        // 怪物技能（120~126）挂状态时，受害者身上要播
        // MobSkill/<id>.img/level/<lv>/affected；src_skill 由服务端随状态下发。
        if (st->src_skill != 0) {
          std::u16string id;
          for (char c : std::to_string(st->src_skill)) {
            id.push_back(static_cast<char16_t>(c));
          }
          // affected 的挂点（v95 CUser::LoadLayer 的 pos）：
          //   1 = 脸部/头顶锚点，0(缺省)/3 = 人物原点，2 = 身体中心。
          uint8_t affected_pos = 0;
          if (auto* level = SkillGameInstance::LoadMobSkillLevelNode(
                  st->src_skill, static_cast<uint8_t>(st->src_lv))) {
            if (auto* affected = level->get_child(u"affected")) {
              if (auto* pos_node = affected->get_child(u"pos");
                  pos_node != nullptr && pos_node->type == wz::Type::Int) {
                affected_pos = static_cast<uint8_t>(
                    static_cast<wz::Property<int32_t>*>(pos_node)->get());
              }
            }
          }
          // 同一种 debuff 重复命中：先清掉旧的再重播，避免叠多层。
          std::erase_if(g_character.effect, [](const GameEffect& ef) {
            return ef.type == GameEffect::EffectType::kMobSkillAffected;
          });
          g_character.effect.push_back(GameEffect{
              .id = id,
              .index = 0,
              .time = 0,
              .delay = 0,
              .lv = static_cast<uint8_t>(st->src_lv),
              .type = GameEffect::EffectType::kMobSkillAffected,
              .pos = std::nullopt,
              .z = false,
              .flip = false,
              .order = affected_pos,
              .data = &g_character,
          });
        }
        break;
      }
      default: {
        break;
      }
    }
  }
}

void ServerCharacterInstance::HandleServerState(uint64_t client_id,
                                                fbs::ServerCharacterStateT& r) {
  // 目标是本地玩家：状态挂在自己身上（怪物技能给玩家上状态走这里）
  if (r.client_id == ServerMain::local_addr_) {
    HandleSState(CharacterGameInstance::self_, r.payload);
    return;
  }
  if (CharacterGameInstance::others_.contains(r.client_id)) {
    auto& c = CharacterGameInstance::others_.at(r.client_id).player_t.character;
    if (c == nullptr) {
      return;
    }
    for (const auto& st : r.payload) {
      HandleSaveState(*st, *c);
    }
    HandleSState(CharacterGameInstance::others_.at(r.client_id).g_character,
                 r.payload);
  }
}

void ServerCharacterInstance::HandleSaveState(const fbs::StateT& st,
                                              fbs::CharacterT& c) {
  for (auto it = c.states.begin(); it != c.states.end();) {
    auto& ist = *it;
    if (ist->state == st.state) {
      if (st.state == fbs::StateEnum_HP || st.state == fbs::StateEnum_MAX_HP) {
        it = c.states.erase(it);
        continue;
      }
      if (st.val == ist->val) {
        it = c.states.erase(it);
        continue;
      }
    }
    it++;
  }
  switch (st.state) {
    case fbs::StateEnum_ITEM_USE: {
      break;
    }
    case fbs::StateEnum_BUFF_SKILL: {
      if (st.sub_val != 0) {
        c.states.push_back(std::make_unique<fbs::StateT>(st));
      }
      break;
    }
    // 椅子 / 坐骑 / 变身等常驻外观状态：只保存启用态（sub_val=1）。
    // 解除态的旧项已在上面按 (state, val) 移除，若再写入 sub_val=0 会让
    // 新进图玩家按包序随机把"上骑"覆盖成"下骑"。
    case fbs::StateEnum_BUFF_ITEM: {
      if (st.sub_val != 0) {
        c.states.push_back(std::make_unique<fbs::StateT>(st));
      }
      break;
    }
    default: {
      c.states.push_back(std::make_unique<fbs::StateT>(st));
      break;
    }
  }
}

void ServerCharacterInstance::HandleLvUp(GameCharacter& g_character) {
  GameEffect e = {
      .id = u"BasicEff.img/LevelUp",
      .index = 0,
      .time = 0,
      .delay = 0,
      .lv = static_cast<uint8_t>(GameEffect::EffectSubType::kEffect),
      .type = GameEffect::EffectType::kEffect,
      .pos = SDL_FPoint{0, 0},
      .z = false,
  };
  g_character.effect.emplace_back(e);
  AudioGameInstance::PlayNow(u"Game.img/LevelUp");
}

void ServerCharacterInstance::HandleLvUp(uint64_t client_id,
                                         fbs::ClientCharacterLvUpT& r) {
  if (ServerClientInstance::clients_.contains(client_id)) {
    auto map_id = r.map_id;
    if (!ServerSceneInstance::scenes_.contains(map_id)) {
      return;
    }
    auto scenes = ServerSceneInstance::scenes_[map_id].clients;
    scenes.erase(client_id);
    fbs::ServerCharacterLvUpT t;
    t.client_id = client_id;
    for (auto c : scenes) {
      ServerResponse::SendToClient(c, t);
    }
  }
}

}  // namespace sdlms
