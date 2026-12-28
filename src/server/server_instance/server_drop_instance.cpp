#include "src/server/server_instance/server_drop_instance.h"

#include "src/client/game/game_drop.h"
#include "src/client/game/game_gain_log.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/drop_game_instance.h"
#include "src/client/game_instance/gain_log_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/map_info_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/server.h"
#include "src/common/physic/physic.h"
#include "src/common/response/server_response.h"
#include "src/server/server/server_drop.h"
#include "src/server/server_instance/server_party_instance.h"
#include "src/server/server_instance/server_scene_instance.h"
#include "src/server/server_system/server_reliable_system.h"
#include "src/server/server_main.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <flat_map>
#include <flat_set>
#include <format>
#include <optional>
#include <utility>
#include <vector>

namespace sdlms {

namespace {

// 095 ITEM_EXPIRE 之外的拾取保护：掉落落地 5 秒内归属者独占。
// 玩家主动丢出的物品没有归属保护（owner = 0）。
constexpr uint64_t kDropProtectMs = 5000;

// 请求去重窗口：客户端重发同一个丢地/拾取请求（UDP 丢包）时，这段时间内还
// 认得出「这是同一个请求」，只补一份同样的回执，不再造第二件掉落、也不把
// 已经到手的道具当成「被别人捡走」。
constexpr uint64_t kRequestMemoryMs = 60 * 1000;

// 本局内人物丢出来的掉落物 id。重新进图时服务器会把这些掉落物再下发
// 一次，靠这个集合认出它们，客户端才不会让宠物又去主动捡。
std::flat_set<uint64_t> g_character_drop_ids;

// 最近处理过的丢地请求：键 = (发起者 client_id, 客户端请求号)。
struct DropRequestAnswer {
  uint32_t map_id = 0;
  uint64_t random_id = 0;
  std::vector<uint8_t> reply;  // 已经广播过的那份 ServerCharacterDrop
  uint64_t expire = 0;
};
std::flat_map<std::pair<uint64_t, uint64_t>, DropRequestAnswer> g_drop_requests;

// 已经处理完的拾取：掉落已从场景里摘掉（scene.drops.erase），但发起者的回执
// 可能还在路上 / 丢了。记住上一次成功的回执，同一个人重发同一个 random_id
// 就直接补回去——否则他会收到 random_id=0 当成「已经被捡走」，道具就此消失。
struct PickedDrop {
  uint32_t map_id = 0;
  uint64_t client_id = 0;
  bool pet = false;
  int8_t pet_index = -1;
  uint64_t expire = 0;
};
std::flat_map<uint64_t, PickedDrop> g_picked_drops;

// 两个玩家是否在同一队伍（095 ownType=1 的怪掉落队友共享拾取）。
bool IsSameParty(uint64_t a, uint64_t b) {
  if (a == 0 || b == 0 || a == b) {
    return a == b;
  }
  for (const auto& [id, party] : ServerPartyInstance::data_) {
    (void)id;
    const auto& members = party.client_ids;
    if (std::find(members.begin(), members.end(), a) != members.end() &&
        std::find(members.begin(), members.end(), b) != members.end()) {
      return true;
    }
  }
  return false;
}

// 拾取失败的回执：random_id = 0 让客户端知道「这次没捡到」并放开请求。
// 失败可以丢（客户端等不到就会重发同一个请求），所以走普通发送。
void SendPickFailed(uint64_t client_id) {
  fbs::ServerCharacterPickT t;
  t.random_id = 0;
  t.client_id = client_id;
  ServerResponse::SendToClient(client_id, t);
}

// 拾取成功的回执：可靠投递（每个收件人重传直到回 ClientCharacterPickAck）。
void PublishPickSuccess(uint32_t map_id, uint64_t random_id, uint64_t client_id,
                        bool pet, int8_t pet_index,
                        const std::vector<uint64_t>& client_ids) {
  fbs::ServerCharacterPickT t;
  t.random_id = random_id;
  t.client_id = client_id;
  // pet_index >= 0 表示这一件是宠物捡的，回包要带上，客户端才能让掉落物
  // 飞向宠物。
  if (pet) {
    t.pet = true;
    t.pet_index = pet_index;
  }
  ServerReliableSystem::Publish(ServerReliableSystem::kPickReply, map_id,
                                random_id, 0, t, client_ids);
}

}  // namespace

float ServerDropInstance::CalAvailableTime(float y1, float y2) {
  const float VY = 400.0f;                      // 初速度（向上）
  const float G = 800.0f;                       // 重力加速度
  const float MAX_RISE = VY * VY / (2.0f * G);  // 最大上升高度 = 100.0f

  float max_height = y1 - MAX_RISE;

  // 总下落距离 = 从最高点到y2
  float total_fall_distance = y2 - max_height;

  if (total_fall_distance < 0) {
    // y2在最高点上方，无法到达
    return -1.0f;
  }

  // 上升到最高点的时间
  float rise_time = VY / G;  // 0.5s

  // 从最高点下落到y2的时间
  float fall_time = sqrtf(2.0f * total_fall_distance / G);

  return rise_time + fall_time;
}

void ServerDropInstance::SaveDrop(uint64_t map_id, const fbs::DropT& drop,
                                  uint64_t owner, bool party_share,
                                  bool from_character) {
  auto& scene = ServerSceneInstance::scenes_[map_id];
  ServerDrop sd;
  sd.dt = drop;
  // 095 ITEM_EXPIRE_TIME：地面掉落 3 分钟后消失。
  sd.destroy = Window::dt_now_ + 180 * 1000;
  sd.available = Window::dt_now_ + CalAvailableTime(drop.y1, drop.y2) * 1000;
  sd.owner = owner;
  sd.party_share = party_share;
  sd.from_character = from_character;
  scene.drops.emplace(drop.random_id, sd);
}

void ServerDropInstance::SaveDelayDrop(uint64_t map_id, uint64_t d,
                                       const fbs::DropT& drop, uint64_t owner,
                                       bool party_share) {
  auto& scene = ServerSceneInstance::scenes_[map_id];
  ServerDrop sd;
  sd.dt = drop;
  // 095 ITEM_EXPIRE_TIME：地面掉落 3 分钟后消失。
  sd.destroy = Window::dt_now_ + (d - Window::dt_time_) + 180 * 1000;
  sd.available = Window::dt_now_ + (d - Window::dt_time_) +
                 CalAvailableTime(drop.y1, drop.y2) * 1000;
  sd.owner = owner;
  sd.party_share = party_share;
  scene.delay_drops[d].emplace_back(sd);
}

void ServerDropInstance::HandleClientDrop(uint64_t client_id,
                                          fbs::ClientCharacterDropT& r) {
  auto map_id = r.map_id;

  // 同一个（发起者, 请求号）重发：上一次已经建过掉落了（回执可能还在重传
  // 路上），这里只把同一份回执再登记一次——绝不再造第二件，否则重发就等于
  // 复制道具。
  if (r.request_id != 0) {
    auto it = g_drop_requests.find({client_id, r.request_id});
    if (it != g_drop_requests.end() && it->second.map_id == map_id &&
        it->second.expire > Window::dt_now_) {
      ServerReliableSystem::PublishRaw(client_id,
                                       ServerReliableSystem::kDropReply, map_id,
                                       it->second.random_id, 0,
                                       it->second.reply);
      return;
    }
  }

  auto dts = CreateDts({*r.payload}, map_id);
  if (dts.empty() || dts[0] == nullptr) {
    return;
  }
  for (const auto& dt : dts) {
    // 玩家主动丢出的物品没有归属保护，落地后任何玩家都可手动拾取。
    SaveDrop(map_id, *dt, 0, false, true);
  }
  fbs::ServerCharacterDropT t;
  t.client_id = client_id;
  t.payload = std::move(dts[0]);
  const uint64_t random_id = t.payload->random_id;
  // 回执是「谁丢了什么」的权威结论：丢了这条，发起者的光标会一直持物，
  // 别人也看不到那件掉落。走可靠投递，每个收件人重传直到回 ACK。
  const auto bytes = ServerResponse::Serialize(t);
  const auto& clients = ServerSceneInstance::scenes_[map_id].clients;
  for (const auto c : clients) {
    ServerReliableSystem::PublishRaw(c, ServerReliableSystem::kDropReply,
                                     map_id, random_id, 0, bytes);
  }
  if (r.request_id != 0) {
    g_drop_requests[{client_id, r.request_id}] = DropRequestAnswer{
        .map_id = map_id,
        .random_id = random_id,
        .reply = bytes,
        .expire = Window::dt_now_ + kRequestMemoryMs,
    };
  }
}

void ServerDropInstance::HandlePick(uint64_t client_id,
                                    fbs::ClientCharacterPickT& r) {
  auto map_id = r.map_id;
  auto& scene = ServerSceneInstance::scenes_[map_id];

  // 重发：这一件已经由同一个人（或他的宠物）捡走了。补一份同样的成功回执，
  // 绝不能回 random_id=0——那会让客户端以为「被别人捡走」而把道具丢掉。
  if (auto picked = g_picked_drops.find(r.random_id);
      picked != g_picked_drops.end() &&
      picked->second.expire > Window::dt_now_) {
    if (picked->second.map_id == map_id &&
        picked->second.client_id == client_id) {
      PublishPickSuccess(map_id, r.random_id, client_id, picked->second.pet,
                         picked->second.pet_index, {client_id});
    } else {
      SendPickFailed(client_id);
    }
    return;
  }

  if (scene.drops.contains(r.random_id)) {
    if (scene.drops[r.random_id].available <= Window::dt_now_) {
      // 095 TryPickUpDrop：落地 5 秒保护期内只有归属者可拾取
      //（party_share 的怪掉落含同队）。非归属者按“已被捡走”回失败包。
      const auto& sd = scene.drops[r.random_id];
      // 人物丢出来的物品只能由玩家手动拾取，宠物捡取请求一律拒绝。
      if (r.pet_index >= 0 && sd.from_character) {
        SendPickFailed(client_id);
        return;
      }
      if (sd.owner != 0 && sd.owner != client_id &&
          Window::dt_now_ < sd.available + kDropProtectMs &&
          (!sd.party_share || !IsSameParty(sd.owner, client_id))) {
        SendPickFailed(client_id);
        return;
      }
      // 本地客户端背包放不下就别放行：客户端 RunPick 里也预检过一次，但从
      // 发请求到这里之间背包可能被占满（宠物刚捡走一件、别处入包）。放行
      // 就会变成「掉落物飞进包里 → 入包失败 → 物品蒸发」，这里直接回失败包，
      // 掉落物留在原地，腾出格子还能再捡。
      if (client_id == ServerMain::local_addr_) {
        if (auto dit = DropGameInstance::data_.find(r.random_id);
            dit != DropGameInstance::data_.end() &&
            PackageGameInstance::LoadEmptyIndex(dit->second.data).empty()) {
          // 宠物自动捡取时不弹窗（玩家没按任何键，弹窗只会打扰；
          // pet_logic_system 里本来也会静默跳过），只有玩家自己按拾取键才提示。
          if (r.pet_index < 0) {
            NoticeUiSystem::OpenNoSpace(dit->second.data->type);
          }
          SendPickFailed(client_id);
          return;
        }
      }
      auto clients = ServerSceneInstance::scenes_[map_id].clients;
      std::vector<uint64_t> client_ids(clients.begin(), clients.end());
      PublishPickSuccess(map_id, r.random_id, client_id, r.pet_index >= 0,
                         r.pet_index, client_ids);
      // 记住这次成功：掉落已经从场景里摘掉，发起者重发同一个请求时能补回执。
      g_picked_drops[r.random_id] = PickedDrop{
          .map_id = map_id,
          .client_id = client_id,
          .pet = r.pet_index >= 0,
          .pet_index = r.pet_index,
          .expire = Window::dt_now_ + kRequestMemoryMs,
      };
      scene.drops.erase(r.random_id);
    } else {
      SendPickFailed(client_id);
    }
  } else {
    // 掉落物已被其他玩家/宠物捡走或已消失，也必须回包，否则客户端
    // CharacterLogicSystem::ccp_ 会一直保留 random_id，之后无法再捡取。
    SendPickFailed(client_id);
  }
}

void ServerDropInstance::RunHousekeeping() {
  const auto now = Window::dt_now_;
  std::erase_if(g_drop_requests,
                [&](const auto& kv) { return kv.second.expire <= now; });
  std::erase_if(g_picked_drops,
                [&](const auto& kv) { return kv.second.expire <= now; });
}

void ServerDropInstance::HandleServerPick(uint64_t client_id,
                                          fbs::ServerCharacterPickT& r) {
  if (r.client_id == ServerMain::local_addr_ && r.random_id == 0) {
    // 捡取物品失败
    CharacterLogicSystem::ccp_ = {};
    CharacterLogicSystem::ccp_time_ = 0;
    return;
  }
  if (DropGameInstance::data_.contains(r.random_id)) {
    auto& dt = DropGameInstance::data_.at(r.random_id);
    // 可靠的拾取回执可能到达两次（重传窗口内先收到一份、又补一份）：
    // 已经入过包就只清请求状态，绝不再加一件进背包。
    if (r.client_id == ServerMain::local_addr_ && dt.bag_applied) {
      CharacterLogicSystem::ccp_ = {};
      CharacterLogicSystem::ccp_time_ = 0;
      return;
    }
    GameDropPick gdp;
    gdp.client_id = r.client_id;
    if (r.pet) {
      gdp.pet_index = r.pet_index;
    }
    dt.picker = gdp;
    dt.pick_time = Window::dt_now_;
    dt.type = GameDrop::DropEnum::kPick;

    if (r.client_id == ServerMain::local_addr_) {
      auto itm = dt.data;
      // 客户端 RunPick 会先用 LoadEmptyIndex 预检，但预检到落地之间背包可能
      // 已经满了（宠物和角色抢同一个掉落、堆叠被别处占满）。放不进去时不能
      // 装成捡到了：原来这里丢弃返回值，照样播拾取音效、照样写"获得记录"，
      // 于是记录里写着"获得了 X"、背包里却没有。
      if (PackageGameInstance::AddNewItem(itm).has_value()) {
        dt.bag_applied = true;
        AudioGameInstance::PlayNow(u"Game.img/PickUpItem");
        auto itm_num = ItemGameInstance::LoadItemNum(dt.data);
        itm_num = std::max(1, itm_num);
        GainLogGameInstance::Add(dt.data->id, itm_num, GainEnum::kItem);
      } else {
        NoticeUiSystem::OpenNoSpace(dt.data->type);
      }

      CharacterLogicSystem::ccp_ = {};
      CharacterLogicSystem::ccp_time_ = 0;
    }
  }
}

void ServerDropInstance::HandleServerDt(const fbs::DropT& dt) {
  GameDrop drop;
  drop.random_id = dt.random_id;
  drop.page = dt.page;
  drop.vspeed = -400;
  drop.pos = SDL_FPoint{dt.x1, dt.y1};
  drop.goal = SDL_FPoint{dt.x2, dt.y2};
  // 095/客户端物理：上升 0.5s 到最高点，再下落到 y2。
  // 水平位移应覆盖整个飞行时间，而不是只在上升阶段移动。
  constexpr float kGravity = 800.0f;
  constexpr float kRiseTime = 400.0f / kGravity;
  constexpr float kMaxRise = 400.0f * 400.0f / (2.0f * kGravity);
  const float max_height = dt.y1 - kMaxRise;
  const float fall_distance = std::max(0.0f, dt.y2 - max_height);
  const float fall_time = std::sqrt(2.0f * fall_distance / kGravity);
  const float flight_time = kRiseTime + fall_time;
  drop.hspeed = (dt.x2 - dt.x1) / std::max(flight_time, 0.001f);

  switch (dt.drop.type) {
    case fbs::ItemUnion_Equip: {
      auto equip_t = dt.drop.AsEquip();
      auto tmp = std::format("{:08d}", equip_t->equip_id);
      std::u16string drop_id{tmp.begin(), tmp.end()};
      // A deco item travels as an EquipT too, so recover its real type or it
      // comes back as a normal equip after being dropped and picked up.
      if (ItemGameInstance::LoadItemType(drop_id) == u"Deco") {
        GameDecoItem deco;
        deco.id = drop_id;
        drop.data = std::polymorphic<GameItem>(deco);
        break;
      }
      GameEquipItem equip;
      equip.id = drop_id;
      drop.data =
          std::polymorphic<GameItem>(std::in_place_type<GameEquipItem>, equip);
      break;
    }
    case fbs::ItemUnion_Item: {
      auto item = dt.drop.AsItem();
      auto tmp = std::format("{:08d}", item->item_id);
      drop.data =
          ItemGameInstance::LoadItem({tmp.begin(), tmp.end()}, item->item_num);
      break;
    }
    default: {
      break;
    }
  }
  DropGameInstance::data_.emplace(dt.random_id, drop);
}

void ServerDropInstance::HandleServerSceneDt(const fbs::DropT& dt) {
  HandleServerDt(dt);
  auto& drop = DropGameInstance::data_.at(dt.random_id);
  if (g_character_drop_ids.contains(dt.random_id)) {
    drop.from_character = true;
  }
  drop.hspeed = 0;
  drop.pos.x = dt.x2;
  drop.pos.y = dt.y2;
  drop.type = GameDrop::DropEnum::kLand;
  return;
}

void ServerDropInstance::HandleServerDrop(uint64_t client_id,
                                           fbs::ServerCharacterDropT& r) {
  bool skip_drop = false;
  if (CursorGameInstance::cursor_hand_net_.has_value()) {
    if (r.client_id == ServerMain::local_addr_) {
      CursorGameInstance::cursor_hand_net_ = std::nullopt;
      CursorGameInstance::hand_drop_request_ = std::nullopt;
      if (CursorGameInstance::cursor_hand_.has_value()) {
        auto& hand = CursorGameInstance::cursor_hand_.value();
        switch (hand.type) {
          case CursorGameInstance::CursorHandType::kEquipment: {
            break;
          }
          case CursorGameInstance::CursorHandType::kPackage: {
            int num = 1;
            switch (r.payload->drop.type) {
              case fbs::ItemUnion_Item: {
                auto item = r.payload->drop.AsItem();
                num = item->item_num;
                break;
              }
              default: {
                break;
              }
            }
            auto& itm = PackageGameInstance::data_[hand.val][hand.sub_val];
            switch (static_cast<ItemEnum>(hand.val)) {
              case ItemEnum::kEquip: {
                itm = std::polymorphic<GameItem>(GameEquipItem{});
                break;
              }
              case ItemEnum::kDeco: {
                itm = std::polymorphic<GameItem>(GameDecoItem{});
                break;
              }
              default: {
                ItemGameInstance::DecItemNum(itm, num);
                auto itm_num = ItemGameInstance::LoadItemNum(itm);
                if (itm_num == 0) {
                  itm->id = u"";
                }
                break;
              }
            }
            break;
          }
          default: {
            break;
          }
        }
      } else {
        // meso：金币丢弃需校验余额，防 uint64 下溢。
        auto item = r.payload->drop.AsItem();
        if (item != nullptr) {
          auto num = item->item_num;
          if (PackageGameInstance::meso_ >= num) {
            PackageGameInstance::meso_ -= num;
          } else {
            // 余额不足：不扣金币，标记跳过掉落创建（防凭空刷金）。
            skip_drop = true;
          }
        }
      }

      CursorGameInstance::cursor_hand_ = std::nullopt;
    }
  }
  // 余额不足时不创建地面掉落，也不播掉落音效。
  if (!skip_drop) {
    // 可靠通道重传的同一份回执：掉落已经在场上了，别再建一份、也别再播一次
    // 掉落音。（扣背包那一步在上面由 cursor_hand_net_ 守住，同样只做一次。）
    if (DropGameInstance::data_.contains(r.payload->random_id)) {
      return;
    }
    HandleServerDt(*r.payload);
    if (auto it = DropGameInstance::data_.find(r.payload->random_id);
        it != DropGameInstance::data_.end()) {
      it->second.from_character = true;
      g_character_drop_ids.insert(r.payload->random_id);
    }
    AudioGameInstance::PlayNow(
        u"Game.img/DropItem",
        SDL_FPoint{r.payload->x1, r.payload->y1});
  }
}

std::vector<std::unique_ptr<fbs::DropT>> ServerDropInstance::CreateDts(
    const std::vector<fbs::DropT>& dts, uint32_t map_id) {
  std::vector<std::unique_ptr<fbs::DropT>> r;

  auto& gen_ = RandomGameInstance::gen_;
  std::uniform_int_distribution<uint64_t> dist(1, UINT64_MAX);

  const auto& s_fhs = ServerSceneInstance::scenes_.at(map_id).fhs;
  std::flat_map<int32_t, GameFoothold> g_fhs;
  for (const auto& [key, value] : s_fhs) {
    g_fhs.emplace(key, value.fh);
  }
  auto border = MapInfoGameInstance::LoadMrBorder(map_id);
  border.w -= 80;
  auto dts_size = dts.size();
  const auto dt_w = 24;

  int n = 0;
  auto max_h = std::pow(400, 2) / (2 * 800);

  for (auto dt : dts) {
    uint64_t random_id = 0;
    do {
      random_id = dist(gen_);
    } while (ServerSceneInstance::scenes_[map_id].drops.contains(random_id));
    dt.random_id = random_id;
    int x;
    if (dts_size == 1) {
      x = 0;
    } else {
      float center_offset = (dts_size - 1) / 2.0f;
      x = (int)((n - center_offset) * dt_w);
    }

    dt.x2 = dt.x1 + x;
    dt.y2 = dt.y1 - max_h;

    // 提取判断墙面
    auto ins = Physic::FallIntersectPos({dt.x1, dt.y1}, {dt.x2, dt.y2}, g_fhs);
    auto hspeed = (dt.x1 > dt.x2) ? -1 : 1;

    for (const auto& [k, v] : ins) {
      if (!v.fh.k.has_value()) {
        auto check = Physic::FallCollideWall(hspeed, v.fh, g_fhs);
        if (check) {
          dt.x2 = v.pos.x;
          break;
        }
      }
    }

    int32_t tmp_fh = 0;
    uint8_t tmp_page = 0;
    float tmp_hsp = 0;
    float tmp_vsp = 10000;
    SDL_FPoint tmp_fp{dt.x2, dt.y2};
    Physic::Fall(tmp_fp, 100000, tmp_hsp, tmp_vsp, tmp_vsp, tmp_vsp, border,
                 true, true, tmp_fh, tmp_page, g_fhs);
    if (tmp_fp.y == border.h) {
      // 如果这个掉落物会掉落在地图外，则修正x为原始x
      tmp_fp = {dt.x1, dt.y2};
      Physic::Fall(tmp_fp, 100000, tmp_hsp, tmp_vsp, tmp_vsp, tmp_vsp, border,
                   true, true, tmp_fh, tmp_page, g_fhs);
    }
    dt.page = tmp_page;

    dt.x2 = tmp_fp.x;
    dt.y2 = tmp_fp.y;

    r.push_back(std::make_unique<fbs::DropT>(dt));
    n++;
  }
  return r;
}

void ServerDropInstance::HandleServerDropFade(fbs::ServerDropFadeT& r) {
  auto& data = DropGameInstance::data_;
  for (const auto id : r.drop_ids) {
    if (data.contains(id)) {
      data.at(id).type = GameDrop::DropEnum::kFade;
      data.at(id).fade_time = Window::dt_now_;
    }
  }
  return;
}

void ServerDropInstance::HandleClientDropFade(fbs::ClientDropFadeT& r) {
  auto map_id = r.map_id;
  auto& drops = ServerSceneInstance::scenes_.at(map_id).drops;
  for (auto id : r.random_id) {
    if (drops.contains(id)) {
      drops.at(id).destroy = Window::dt_now_;
    }
  }
  return;
}

void ServerDropInstance::HandleClientCreateDrop(uint64_t client_id,
                                                fbs::ClientCreateDropT& r) {
  auto map_id = r.map_id;

  std::vector<fbs::DropT> dt;
  for (auto& p : r.drops) {
    dt.push_back(*p);
  }
  auto dts = CreateDts(dt, map_id);
  for (const auto& dt : dts) {
    // 095 ownType=1：击碎反应堆/击杀怪掉落（客户端发起的延迟掉落），
    // 5 秒内归属者与同队可拾取。
    SaveDelayDrop(map_id, r.delay, *dt, client_id, true);
  }
}

void ServerDropInstance::HandleServerCreateDrop(uint64_t client_id,
                                                fbs::ServerCreateDropT& r) {
  bool has_position = false;
  SDL_FPoint at{};
  for (const auto& dt : r.payload) {
    ServerDropInstance::HandleServerDt(*dt);
    if (!has_position && dt != nullptr) {
      at = SDL_FPoint{dt->x1, dt->y1};
      has_position = true;
    }
  }
  if (has_position) {
    AudioGameInstance::PlayNow(u"Game.img/DropItem", at);
  }
}

}  // namespace sdlms
