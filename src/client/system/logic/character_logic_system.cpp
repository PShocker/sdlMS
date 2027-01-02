#include "src/client/system/logic/character_logic_system.h"

#include "src/client/game/game_character.h"
#include "src/client/game/game_tomb.h"
#include "src/client/game_instance/afterimage_game_instance.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/ball_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/chat_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/drop_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/foothold_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/ladderrope_game_instance.h"
#include "src/client/game_instance/map_info_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/npc_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/party_game_instance.h"
#include "src/client/game_instance/portal_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/game_instance/reactor_game_instance.h"
#include "src/client/game_instance/region_skill_game_instance.h"
#include "src/client/game_instance/seat_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/game_skill/crossbow_attack.h"
#include "src/client/game_skill/assassin_attack.h"
#include "src/client/game_skill/bandit_attack.h"
#include "src/client/game_skill/fighter_attack.h"
#include "src/client/game_skill/fighter_final_attack.h"
#include "src/client/game_skill/hunter_attack.h"
#include "src/client/game_skill/page_attack.h"
#include "src/client/game_skill/page_final_attack.h"
#include "src/client/game_skill/spearman_attack.h"
#include "src/client/game_skill/spearman_final_attack.h"
#include "src/client/system/logic/cursor_logic_system.h"
#include "src/client/system/logic/mob_logic_system.h"
#include "src/client/system/ui/craft_ui_system.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system/ui/revive_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/physic/physic.h"
#include "src/common/request/client_request.h"
#include "src/common/script/script.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_ball_instance.h"
#include "src/server/server_instance/server_character_instance.h"
#include "src/server/server_instance/server_mob_instance.h"
#include "src/server/server_main.h"

#include <SDL3/SDL_rect.h>
#include <wz/Property.h>
#include <wz/Types.h>

#include <algorithm>
#include <any>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <flat_map>
#include <flat_set>
#include <format>
#include <memory>
#include <numbers>
#include <optional>
#include <ranges>
#include <string>
#include <vector>


namespace sdlms {


namespace {

// maplegd PlayerMovementController / PlayerHits：
//   FAST_FALL_SPEED = 500 px/s
//   FALL_DAMAGE_UPDATES = 44（用 30ms 的逻辑 update 计数，落地那一次也计入）
//   MapInfoData.FieldLimit.NO_FALL_DAMAGE = 1 << 20
constexpr float kFallDamageSpeed = 500.0f;
constexpr uint32_t kFallDamageUpdates = 44;
constexpr uint32_t kFallUpdateMs = 30;
constexpr int32_t kNoFallDamageFieldLimit = 1 << 20;
constexpr uint64_t kHitInvulnerableMs = 1500;
constexpr uint64_t kHitAlertMs = 5000;
constexpr float kHitKnockbackSpeed = 270.0f;

// ---- 跳跃 / 空中横向控制（maplegd PhysicsConstants）--------------------------
// Physics.img：walk_speed 125、walk_force 140000、float_drag2 10000、mass 100。
// 空中横向控制的力是 2×float_drag2（→ 200 px/s²），但 air_control_limit =
// walk_speed / walk_force × float_drag2 ≈ 8.93 px/s —— 滞空时只能把横向速度
// 补到 8.93，再快就补不动了，速度靠起跳带上去。
constexpr float kPhysicsWalkSpeed = 125.0f;
constexpr float kPhysicsWalkForce = 140000.0f;
constexpr float kPhysicsFloatDrag2 = 10000.0f;
constexpr float kPhysicsMass = 100.0f;
constexpr float kAirControlLimit =
    kPhysicsWalkSpeed / kPhysicsWalkForce * kPhysicsFloatDrag2;
constexpr float kAirControlAccel = 2.0f * kPhysicsFloatDrag2 / kPhysicsMass;
// maplegd JUMP_BOOST_FACTOR：起跳时按方向把横向速度顶到走路上限的 80%。
constexpr float kJumpBoostFactor = 0.8f;
// 095 CVecCtrl::JustJump 的绳/梯分支（0x993EA0）：跳离时横向 = 走路上限 × 1.3
//（100% 速度时 162.5 px/s）、纵向 = 普通起跳初速度 × 0.5（游泳/飞行地图 0.3）。
constexpr float kLadderJumpSpeedFactor = 1.3f;
constexpr float kLadderJumpFactor = 0.5f;

// 095 CStaticFoothold::m_uvy：落脚点方向的 y 分量（dy / 长度，平地 = 0）。
// 可走地面在数据里都是 x1 < x2，所以它和几何坡度同号：> 0 表示向右下坡。
float FootholdDirectionY(int32_t fh) {
  if (fh == 0) {
    return 0.0f;
  }
  auto it = FootholdGameInstance::data_.find(fh);
  if (it == FootholdGameInstance::data_.end()) {
    return 0.0f;
  }
  const auto& f = it->second;
  const float dx = static_cast<float>(f.x2 - f.x1);
  const float dy = static_cast<float>(f.y2 - f.y1);
  const float len = std::sqrt(dx * dx + dy * dy);
  if (len <= 0.0f) {
    return 0.0f;
  }
  return dy / len;
}

// 这一段落脚点是"向右下坡"吗（几何坡度，与数据 x1→x2 的存储方向无关）。
// FootholdDirectionY 是沿数据链方向的 y 分量，x1 > x2 的段（墙/天花板，以及
// 极少数反向存的斜坡）符号和几何坡度相反，判断"哪边是下坡"不能用它。
bool FootholdDescendsRight(int32_t fh) {
  if (fh == 0) {
    return false;
  }
  auto it = FootholdGameInstance::data_.find(fh);
  if (it == FootholdGameInstance::data_.end()) {
    return false;
  }
  const auto& f = it->second;
  const int64_t dx = static_cast<int64_t>(f.x2) - static_cast<int64_t>(f.x1);
  const int64_t dy = static_cast<int64_t>(f.y2) - static_cast<int64_t>(f.y1);
  return dx != 0 && dx * dy > 0;
}

// 095 CAttrFoothold（落脚点的 walk / drag / force）与 095 nSlow（速度变 n%）。
// RunWalk 用它算行走钳位与加速度，RunJump 用同一套数值算起跳横向加成。
struct WalkMods {
  float walk = 1.0f;
  float drag = 1.0f;
  float force = 0.0f;
  float slow = 1.0f;
};

WalkMods LoadWalkMods(const GameCharacter& g_character, int32_t fh) {
  WalkMods mods;
  if (fh != 0) {
    auto it = FootholdGameInstance::data_.find(fh);
    if (it != FootholdGameInstance::data_.end()) {
      mods.walk = it->second.walk;
      mods.drag = it->second.drag;
      mods.force = it->second.force;
    }
  }
  // maplegd CharacterStats（TemporaryStats.SLOW）：n 是"速度变成 n%"（负数是在
  // 现有速度上再加 n），不是"下降 n%"。游戏速度区间 30..140。
  if (auto it = g_character.debuffs.find(GameDebuff::DebuffType::kSlow);
      it != g_character.debuffs.end()) {
    const int64_t n = it->second.val;
    if (n >= 0) {
      mods.slow = std::clamp(static_cast<float>(n), 30.0f, 140.0f) / 100.0f;
    } else {
      mods.slow = std::clamp(1.0f + static_cast<float>(n) / 100.0f, 0.1f, 1.4f);
    }
  }
  return mods;
}

// 按住的方向：-1 左 / 1 右 / 0 没有。冰冻（nFreeze）期间不能改变横向速度，
// 混乱（nDisorder）左右反转 —— RunWalk / RunJump / RunFall 共用同一套判定。
int32_t InputDirection(const GameCharacter& g_character) {
  if (g_character.debuffs.contains(GameDebuff::DebuffType::kFreeze)) {
    return 0;
  }
  bool left = CharacterLogicSystem::character_action_input_.contains("left");
  bool right = CharacterLogicSystem::character_action_input_.contains("right");
  if (g_character.debuffs.contains(GameDebuff::DebuffType::kDisorder)) {
    std::swap(left, right);
  }
  return left ? -1 : right ? 1 : 0;
}

int32_t LoadMobInfoInt(wz::Node* node, const char16_t* key, int32_t def) {
  if (node == nullptr) {
    return def;
  }
  auto* child = node->get_child(key);
  if (child == nullptr || child->type != wz::Type::Int) {
    return def;
  }
  return static_cast<wz::Property<int32_t>*>(child)->get();
}

uint64_t teleport_lock_until_ = 0;
// 每次真正进入场景时递增。角色/网络同步用的函数级静态缓存据此丢掉上一张图、
// 上一角色或上一次登录留下的“已发送”状态（同一张图重新登录也要重置）。
uint64_t network_sync_generation_ = 0;

// Movement.skill 的编码：技能 id 转 uint32（0 = 没有技能，普通攻击/非技能动作）。
uint32_t SkillIdValue(const std::optional<std::u16string>& skill) {
  if (!skill.has_value() || skill->empty()) {
    return 0;
  }
  try {
    return static_cast<uint32_t>(
        std::stoul(std::string{skill->begin(), skill->end()}));
  } catch (...) {
    return 0;
  }
}

// maplegd Mob.is_hit_by：帧的 lt/rb 或帧里任何一个 rect/<n> 附加矩形与判定区
// 相交就算命中（多部位怪的长矛 / 尾巴伸出画布才算得到）。
bool AnyHitRectIntersects(const std::vector<SDL_FRect>& rects,
                          const SDL_FRect& area) {
  return std::ranges::any_of(rects, [&area](const SDL_FRect& rect) {
    return SDL_HasRectIntersectionFloat(&rect, &area);
  });
}

// ---- 墓碑（Effect/Tomb.img；maplegd life/tombstone.gd）------------------------
// 下落：从落点正上方 600 px 线性落到落点，耗时 880 ms（FALL_HEIGHT / FALL_MS）。
// 落点：从 (x, y - 20) 起往下找最近的一块可站立地面，允许比脚底低 80 px；
// 找不到就在 x±15 各再试一次；还是找不到就当作落在地图外（不显示墓碑）。
// Fly / swim 地图不搜索，直接落在脚底。
constexpr float kTombFallHeight = 600.0f;
constexpr float kTombFallMs = 880.0f;
constexpr float kTombSearchRaise = 20.0f;
constexpr float kTombSearchDepth = 80.0f;
constexpr float kTombSearchSide = 15.0f;

// 从 [x],[from_y] 往下（不限深度）找最近的可站立地面，返回它的 y。
std::optional<float> FindTombGroundBelow(float x, float from_y) {
  auto& fhs = FootholdGameInstance::data_;
  if (fhs.empty()) {
    return std::nullopt;
  }
  const SDL_FPoint from{x, from_y};
  const SDL_FPoint to{x, from_y + 100000.0f};
  auto inter = Physic::FallIntersectPos(from, to, fhs);
  for (const auto& [y, hit] : inter) {
    // 只有带斜率的 foothold 才算可站立地面（竖直墙不算）。
    if (hit.fh.k.has_value()) {
      return hit.pos.y;
    }
  }
  return std::nullopt;
}

// maplegd Tombstone.find_landing：返回 {落点, 是否显示}。
std::pair<SDL_FPoint, bool> FindTombLanding(float x, float y) {
  if (MapInfoGameInstance::IsFlyingMap(SceneSystemInstance::map_id_)) {
    return {SDL_FPoint{x, y}, true};
  }
  auto below = FindTombGroundBelow(x, y - kTombSearchRaise);
  if (!below.has_value()) {
    return {SDL_FPoint{x, y}, true};
  }
  if (*below <= y + kTombSearchDepth) {
    return {SDL_FPoint{x, *below}, true};
  }
  below = FindTombGroundBelow(x + kTombSearchSide, y - kTombSearchRaise);
  if (!below.has_value()) {
    return {SDL_FPoint{x, y}, false};
  }
  if (*below <= y + kTombSearchDepth) {
    return {SDL_FPoint{x + kTombSearchSide, *below}, true};
  }
  below = FindTombGroundBelow(x - kTombSearchSide, y - kTombSearchRaise);
  if (!below.has_value()) {
    return {SDL_FPoint{x + kTombSearchSide, y}, false};
  }
  return {SDL_FPoint{x - kTombSearchSide, *below}, true};
}

}  // namespace

static const std::flat_set<EquipGameInstance::WeaponType> shoot_weapons = {
    EquipGameInstance::WeaponType::kBow,
    EquipGameInstance::WeaponType::kCrossbow,
    EquipGameInstance::WeaponType::kClaw,
    EquipGameInstance::WeaponType::kGun,
};
static const std::flat_map<EquipGameInstance::WeaponType,
                           std::flat_set<std::u16string>>
    weapon_attack_action = {
        {EquipGameInstance::WeaponType::kS1A1M1D,
         {u"stabO1", u"stabO2", u"swingO1", u"swingO2", u"swingO3"}},
        {EquipGameInstance::WeaponType::kSpear,
         {u"swingT2", u"swingP1", u"swingP2", u"stabT1", u"stabT2"}},
        {EquipGameInstance::WeaponType::kBow, {u"shoot1"}},
        {EquipGameInstance::WeaponType::kCrossbow, {u"shoot2"}},
        {EquipGameInstance::WeaponType::kS2A2M2,
         {u"stabO1", u"stabO2", u"swingT1", u"swingT2", u"swingT3"}},
        {EquipGameInstance::WeaponType::kWand, {u"swingO1", u"swingO2"}},
        {EquipGameInstance::WeaponType::kClaw, {u"swingO1", u"swingO2"}},
        {EquipGameInstance::WeaponType::kGun, {u"shot"}},
};
static const std::flat_map<EquipGameInstance::WeaponType,
                           std::flat_set<std::u16string>>
    weapon_attack_action2 = {
        {EquipGameInstance::WeaponType::kBow, {u"swingT1", u"swingT3"}},
        {EquipGameInstance::WeaponType::kCrossbow, {u"swingT1", u"stabT1"}},
        {EquipGameInstance::WeaponType::kClaw, {u"stabO1", u"stabO2"}},
        {EquipGameInstance::WeaponType::kGun, {u"swingP1", u"stabT2"}},
};

SDL_FRect CharacterLogicSystem::LoadRect(GameCharacter& g_character) {
  const auto stand_w = 44.0f;
  const auto stand_h = 65.0f;
  const auto prone_w = 46.0f;
  const auto prone_h = 31.0f;
  SDL_FRect rect;
  if (g_character.action == u"prone" || g_character.action == u"proneStab") {
    rect.x = g_character.pos.x - prone_w / 2;
    rect.y = g_character.pos.y - prone_h;
    rect.w = prone_w;
    rect.h = prone_h;
  } else {
    rect.x = g_character.pos.x - stand_w / 2;
    rect.y = g_character.pos.y - stand_h;
    rect.w = stand_w;
    rect.h = stand_h;
  }
  if (g_character.flip == 1) {
    rect.x += 2 * (g_character.pos.x - rect.x) - rect.w;
  }
  return rect;
}

// 095 FindHitReactor 用反应堆当前帧精灵边界做攻击命中框；
// 帧数据缺失时回退 ±20 的固定框，模板完全缺失时跳过。
bool LoadReactorHitRect(const GameReactor& r, SDL_FRect& out) {
  out = SDL_FRect{r.pos.x - 20, r.pos.y - 20, 40, 40};
  auto node = WzResource::LoadLinkReactorNode(r.id);
  if (node == nullptr) {
    return true;  // 固定框兑底
  }
  auto* state_node = node->get_child(std::to_string(r.state));
  auto* frame = state_node != nullptr ? state_node->get_child(u"0") : nullptr;
  if (frame != nullptr && frame->type == wz::Type::UOL) {
    frame = static_cast<wz::Property<wz::WzUOL>*>(frame)->get_uol();
  }
  if (frame == nullptr || frame->type != wz::Type::Canvas) {
    return true;  // 无帧 / 非画布：固定框兑底
  }
  auto* texture = WzResource::LoadTexture(frame);
  if (texture == nullptr) {
    return true;
  }
  SDL_FPoint o{0, 0};
  auto* origin = frame->get_child(u"origin");
  if (origin != nullptr &&
      (origin->type == wz::Type::Vector2D || origin->type == wz::Type::UOL)) {
    o = WzResource::LoadFpoint(origin);
  }
  out = SDL_FRect{r.pos.x - o.x, r.pos.y - o.y, static_cast<float>(texture->w),
                  static_cast<float>(texture->h)};
  return true;
}

CheckReactors CharacterLogicSystem::RunReactorCheck(GameCharacter& g,
                                                    SDL_FRect g_r) {
  auto& g_pos = g.pos;
  std::vector<CheckReactors::Reactors> v;
  std::flat_map<uint32_t, CheckReactors::Reactors> m;
  for (const auto& rs : ReactorGameInstance::data_) {
    for (const auto& r : rs) {
      // 095 FindHitReactor：命中动画播放中（nAniState != 0）不可再被打中。
      if (r.hit) {
        continue;
      }
      // link 反应堆沿链解析到真实模板。
      auto node = WzResource::LoadLinkReactorNode(r.id);
      auto event = node != nullptr
                       ? node->find(std::to_string(r.state) + "/event/0")
                       : nullptr;
      if (event == nullptr) {
        continue;
      }
      auto* type_node = event->get_child(u"type");
      if (type_node == nullptr || type_node->type != wz::Type::Int) {
        continue;
      }
      // 095：type 0~4 为可击型（0 普通命中、2 沼泽植物等）；
      // 100 道具型、触摸型等其它事件不参与普通攻击判定。
      auto type = static_cast<wz::Property<int32_t>*>(type_node)->get();
      if (type < 0 || type > 4) {
        continue;
      }
      SDL_FRect reactor_r;
      if (!LoadReactorHitRect(r, reactor_r)) {
        continue;
      }
      if (SDL_HasRectIntersectionFloat(&reactor_r, &g_r)) {
        auto& r_pos = r.pos;
        auto dis = (r_pos.x - g_pos.x) * (r_pos.x - g_pos.x) +
                   (r_pos.y - g_pos.y) * (r_pos.y - g_pos.y);
        SDL_FRect res;
        SDL_GetRectIntersectionFloat(&reactor_r, &g_r, &res);
        float attack_x = res.x + res.w / 2 - r_pos.x;
        float attack_y = res.y + res.h / 2 - r_pos.y;
        m[dis] = {
            .r = r,
            .x = attack_x,
            .y = attack_y,
        };
      }
    }
  }
  v.append_range(m.values());
  return {v};
}

CheckMobs CharacterLogicSystem::RunAttackCheck(SDL_FPoint pos, SDL_FRect g_r,
                                               int num) {
  std::vector<CheckMobs::Mobs> v;
  std::flat_multimap<float, CheckMobs::Mobs> m;
  auto& g_pos = pos;
  for (const auto& [k, v] : MobGameInstance::data_) {
    auto& mob = v.mob;
    // 渐显中的怪物不参与人物攻击判定。
    if (mob.revive_time != 0 && Window::dt_now_ - mob.revive_time < 1000) {
      continue;
    }
    auto mob_action = MobLogicSystem::LoadActionType(mob.action);
    if (mob_action == MobLogicSystem::ActionEnum::kRevive ||
        mob_action == MobLogicSystem::ActionEnum::kDie) {
      continue;
    }
    if (mob.hp <= 0) {
      continue;
    }
    // 服务端已经判定这一击会击杀（还在等飞行中的命中落地）：
    // 后续飞行道具攻击不再把它选作目标（maplegd 的 Mob.queue 会丢弃
    // _killed 之后的命中，这里直接在选怪阶段跳过）。
    if (mob.killed) {
      continue;
    }
    auto rects = MobLogicSystem::LoadHitRects(mob);
    if (rects.empty()) {
      continue;
    }
    auto& m_r = rects.front();
    if (AnyHitRectIntersects(rects, g_r)) {
      auto& m_pos = mob.pos;
      auto dis = (m_pos.x - g_pos.x) * (m_pos.x - g_pos.x) +
                 (m_pos.y - g_pos.y) * (m_pos.y - g_pos.y);
      SDL_FRect res;
      SDL_GetRectIntersectionFloat(&m_r, &g_r, &res);
      float attack_x = res.x + res.w / 2 - m_pos.x;
      float attack_y = res.y + res.h / 2 - m_pos.y;
      CheckMobs::Mobs cm = {
          .mob = v.mob,
          .x = attack_x,
          .y = attack_y,
      };
      // 选怪只按几何和距离；命中率在 CreateAttackPayload 里按每条伤害线
      // 分别 roll（maplegd DamageFormulas.roll_attack / roll_magic）。
      m.emplace(dis, cm);
    }
  }
  if (m.size() > num) {
    m.erase(m.begin() + num, m.end());
  }
  v.append_range(m.values());
  return {v, {}};
}

CheckMobs CharacterLogicSystem::RunAttackCheck(GameCharacter& g_character,
                                               SDL_FRect g_r, int num) {
  return RunAttackCheck(g_character.pos, g_r, num);
}

CheckMobs CharacterLogicSystem::RunAttackCheck(GameCharacter& g_character,
                                               SDL_FRect g_r) {
  return RunAttackCheck(g_character, g_r, UINT32_MAX);
}

namespace {

// 飞行道具（箭 / 飞镖 / 魔法弹）能选作目标的怪：maplegd Mob.can_be_hit，
// 渐显中、已死、服务端已经判定这一击击杀的怪都跳过。
bool ShotTargetable(const GameMob& mob) {
  if (mob.revive_time != 0 && Window::dt_now_ - mob.revive_time < 1000) {
    return false;
  }
  if (mob.hp <= 0 || mob.killed) {
    return false;
  }
  const auto mob_action = MobLogicSystem::LoadActionType(mob.action);
  return mob_action != MobLogicSystem::ActionEnum::kRevive &&
         mob_action != MobLogicSystem::ActionEnum::kDie;
}

struct ShotCandidate {
  GameMob mob;
  SDL_FRect rect;
  float dist2;
};

// maplegd CharacterAttack.find_in_bands / find_all_in_bands（0x141D81B00）：
// 从 near_x 沿朝向每 20px 切一带扫到 far_x，每带纵向半高 = 该带距角色 x 的
// 距离 / SHOT_BAND_SLOPE(4)，带内按怪的生成序取。count == 1 就是
// find_in_bands（只取第一个命中的怪）。
std::vector<ShotCandidate> CollectShotBands(SDL_FPoint origin, float from_x,
                                            int near_x, int far_x, int count) {
  std::vector<ShotCandidate> found;
  if (count <= 0 || near_x == far_x) {
    return found;
  }
  const bool rightward = near_x <= far_x;
  int x = near_x;
  while (static_cast<int>(found.size()) < count &&
         (rightward ? x < far_x : x > far_x)) {
    int left;
    int right;
    int distance;
    if (rightward) {
      left = x;
      distance = x - static_cast<int>(from_x);
      x += 20;
      right = std::min(x, far_x);
    } else {
      right = x;
      distance = static_cast<int>(from_x) - x;
      x -= 20;
      left = std::max(x, far_x);
    }
    const int reach = distance / 4;
    SDL_FRect band = {
        .x = static_cast<float>(left),
        .y = origin.y - static_cast<float>(reach),
        .w = static_cast<float>(right - left),
        .h = static_cast<float>(reach * 2),
    };
    for (const auto& [k, v] : MobGameInstance::data_) {
      if (static_cast<int>(found.size()) >= count) {
        break;
      }
      const auto& mob = v.mob;
      if (std::ranges::any_of(found, [&](const ShotCandidate& c) {
            return c.mob.index == mob.index;
          })) {
        continue;
      }
      if (!ShotTargetable(mob)) {
        continue;
      }
      auto rects = MobLogicSystem::LoadHitRects(mob);
      if (rects.empty()) {
        continue;
      }
      if (!AnyHitRectIntersects(rects, band)) {
        continue;
      }
      const float dx = mob.pos.x - from_x;
      const float dy = mob.pos.y - origin.y;
      found.push_back({mob, rects.front(), dx * dx + dy * dy});
    }
  }
  return found;
}

// maplegd CharacterAttack._find_in_area + _find_nearest（0x141D7F890）：
// 方框里的怪先按生成序取至多 MAX_CANDIDATES(15) 个，再按到 at 的平方距离
// 稳定排序，取最近的 count 个。
std::vector<ShotCandidate> CollectShotBox(const SDL_FRect& box, SDL_FPoint at,
                                          int count) {
  std::vector<ShotCandidate> found;
  if (count <= 0) {
    return found;
  }
  for (const auto& [k, v] : MobGameInstance::data_) {
    if (static_cast<int>(found.size()) >= 15) {
      break;
    }
    const auto& mob = v.mob;
    if (!ShotTargetable(mob)) {
      continue;
    }
    auto rects = MobLogicSystem::LoadHitRects(mob);
    if (rects.empty()) {
      continue;
    }
    if (!AnyHitRectIntersects(rects, box)) {
      continue;
    }
    const float dx = mob.pos.x - at.x;
    const float dy = mob.pos.y - at.y;
    found.push_back({mob, rects.front(), dx * dx + dy * dy});
  }
  std::stable_sort(found.begin(), found.end(),
                   [](const ShotCandidate& a, const ShotCandidate& b) {
                     return a.dist2 < b.dist2;
                   });
  if (static_cast<int>(found.size()) > count) {
    found.erase(found.begin() + count, found.end());
  }
  return found;
}

// 飞行道具的命中点：maplegd WeaponAttack.get_hit_point(area, body)，取攻击
// 区域与怪身体矩形重叠区的中心（两者不相交时贴到最近的一条边）。
SDL_FPoint LoadShotHitPoint(const SDL_FRect& attack_area,
                            const SDL_FRect& body) {
  float left = attack_area.x;
  float top = attack_area.y;
  float right = attack_area.x + attack_area.w;
  float bottom = attack_area.y + attack_area.h;
  if (left >= body.x + body.w) {
    left = body.x + body.w - 1.0f;
  } else if (right <= body.x) {
    right = body.x + 1.0f;
  }
  if (top >= body.y + body.h) {
    top = body.y + body.h - 1.0f;
  } else if (bottom <= body.y) {
    bottom = body.y + 1.0f;
  }
  const float overlap_left = std::max(left, body.x);
  const float overlap_top = std::max(top, body.y);
  const float overlap_right = std::min(right, body.x + body.w);
  const float overlap_bottom = std::min(bottom, body.y + body.h);
  return {
      static_cast<float>(
          static_cast<int>((overlap_right + overlap_left) / 2.0f)),
      static_cast<float>(
          static_cast<int>((overlap_bottom + overlap_top) / 2.0f)),
  };
}

// 把选中的怪都放进 data：命中率按每条伤害线在 CreateAttackPayload 里掷，
// 选怪本身不受命中结果影响（maplegd 的命中掷骰在伤害结算里）。
// block_terrain / group 对应 shoot_skill 的地形遮挡，distance_delay 对应箭矢
// 1.5ms/px 的飞行时间，damage_falloff 对应 Iron Arrow 的 0.8^i 衰减。
void BuildShotResult(GameCharacter& g_character,
                     const std::vector<ShotCandidate>& candidates,
                     const SDL_FRect& area, SDL_FPoint origin,
                     bool block_terrain, int32_t group, bool distance_delay,
                     float damage_falloff, CheckMobs* result,
                     float shot_ms_per_pixel = 1.5f) {
  int target_order = 0;
  for (const auto& candidate : candidates) {
    const auto& mob = candidate.mob;
    const SDL_FPoint point = LoadShotHitPoint(area, candidate.rect);
    if (block_terrain) {
      if (const auto blocked = Physic::LineBlock(
              origin, point, group, FootholdGameInstance::data_);
          blocked.has_value()) {
        result->block_end = blocked;
        continue;
      }
    }
    CheckMobs::Mobs cm = {
        .mob = mob,
        .x = point.x - mob.pos.x,
        .y = point.y - mob.pos.y,
    };
    const float dx = point.x - origin.x;
    const float dy = point.y - origin.y;
    cm.delay =
        distance_delay
            ? static_cast<uint64_t>(std::sqrt(dx * dx + dy * dy) *
                                     shot_ms_per_pixel)
            : 0;
    cm.damage_mult =
        damage_falloff >= 1.0f
            ? 1.0f
            : static_cast<float>(std::pow(
                  static_cast<double>(damage_falloff),
                  static_cast<double>(target_order)));
    cm.target_order = target_order;
    ++target_order;
    result->data.push_back(cm);
  }
}

}  // namespace

uint32_t CharacterLogicSystem::AttackHitChance(GameCharacter& g_character,
                                               const GameMob& mob) {
  auto* info = MobGameInstance::LoadMobInfo(mob.id);
  int32_t mob_eva = LoadMobInfoInt(info, u"eva", 0);
  if (auto it = mob.debuffs.find(GameDebuff::DebuffType::kAvoidDown);
      it != mob.debuffs.end()) {
    mob_eva =
        std::max<int32_t>(0, mob_eva - static_cast<int32_t>(it->second.val));
  }
  auto chance = CharacterStatGameInstance::CalcHitChance(
      static_cast<uint32_t>(mob_eva),
      static_cast<uint32_t>(LoadMobInfoInt(info, u"level", 1)));
  if (auto dark = g_character.debuffs.find(GameDebuff::DebuffType::kDarkness);
      dark != g_character.debuffs.end()) {
    const int64_t d = std::clamp<int64_t>(dark->second.val, 0, 100);
    chance = chance * static_cast<uint32_t>(100 - d) / 100;
  }
  return chance;
}

CheckMobs CharacterLogicSystem::RunBandFirstAttackCheck(
    GameCharacter& g_character, SDL_FPoint origin, int near_x, int far_x) {
  // maplegd CharacterAttack.find_in_bands：横带从角色 x 起算，只取 1 个目标。
  CheckMobs result;
  if (near_x == far_x) {
    return result;
  }
  const auto candidates =
      CollectShotBands(origin, g_character.pos.x, near_x, far_x, 1);
  SDL_FRect area = {
      .x = static_cast<float>(std::min(near_x, far_x)),
      .y = origin.y,
      .w = static_cast<float>(std::abs(far_x - near_x)),
      .h = 1.0f,
  };
  BuildShotResult(g_character, candidates, area, origin, false, 0, false, 1.0f,
                  &result);
  return result;
}

CheckMobs CharacterLogicSystem::RunShotBoxAttackCheck(
    GameCharacter& g_character, SDL_FPoint origin, int near_x, int far_x,
    int count, int32_t group, bool block_terrain, bool distance_delay,
    float damage_falloff, float shot_ms_per_pixel) {
  // maplegd shoot_skill 的无 process 119 分支：SHOT_BOX_REACH(10) 高的方框。
  CheckMobs result;
  if (count <= 0 || near_x == far_x) {
    return result;
  }
  SDL_FRect box = {
      .x = static_cast<float>(std::min(near_x, far_x)),
      .y = origin.y - 10.0f,
      .w = static_cast<float>(std::abs(far_x - near_x)),
      .h = 20.0f,
  };
  const auto candidates = CollectShotBox(box, origin, count);
  BuildShotResult(g_character, candidates, box, origin, block_terrain, group,
                  distance_delay, damage_falloff, &result,
                  shot_ms_per_pixel);
  return result;
}

int CharacterLogicSystem::LoadShootRange(const GameCharacter& g_character) {
  // maplegd WeaponAttack.SHOOT_RANGES：弓 / 弩 300，爪 200。
  switch (EquipGameInstance::LoadWeaponType(g_character)) {
    case EquipGameInstance::WeaponType::kBow:
    case EquipGameInstance::WeaponType::kCrossbow: {
      return 300;
    }
    case EquipGameInstance::WeaponType::kClaw: {
      return 200;
    }
    default: {
      return 0;
    }
  }
}

CheckMobs CharacterLogicSystem::RunBandLineAttackCheck(
    GameCharacter& g_character, SDL_FPoint origin, int near_x, int far_x,
    int count, int32_t group, bool block_terrain, bool distance_delay,
    float damage_falloff) {
  CheckMobs result;
  if (count <= 0 || near_x == far_x) {
    return result;
  }
  count = std::clamp(count, 1, 15);
  const auto& g_pos = g_character.pos;
  std::vector<ShotCandidate> candidates =
      CollectShotBands(origin, g_pos.x, near_x, far_x, count);
  // maplegd CharacterAttack._sort_by_distance（SortMobsByDistance2 0x142A0DE10）：
  // 分带选出的候选再按到攻击原点的平方距离稳定排序（近的在前）。
  std::stable_sort(candidates.begin(), candidates.end(),
                   [](const ShotCandidate& a, const ShotCandidate& b) {
                     return a.dist2 < b.dist2;
                   });
  SDL_FRect area = {
      .x = static_cast<float>(std::min(near_x, far_x)),
      .y = origin.y,
      .w = static_cast<float>(std::abs(far_x - near_x)),
      .h = 1.0f,
  };
  BuildShotResult(g_character, candidates, area, origin, block_terrain, group,
                  distance_delay, damage_falloff, &result);
  return result;
}

bool CharacterLogicSystem::RunAction(GameCharacter& g_character,
                                     const std::u16string& action) {
  if (g_character.action == action) {
    return false;
  }
  g_character.action = action;
  g_character.action_index = 0;
  g_character.action_time = 0;
  g_character.action_step = 1;
  return true;
}

bool CharacterLogicSystem::RunFaceAction(GameCharacter& g_character,
                                         const std::u16string& action) {
  if (g_character.face.action == action) {
    return false;
  }
  g_character.face.action = action;
  g_character.face.index = 0;
  g_character.face.time = 0;
  g_character.face.destroy = Window::dt_now_ + 4000;
  return true;
}

void CharacterLogicSystem::ShowHitFace(GameCharacter& g_character,
                                       uint64_t duration_ms) {
  g_character.face.action = u"hit";
  g_character.face.index = 0;
  g_character.face.time = 0;
  g_character.face.destroy = Window::dt_now_ + duration_ms;
}

void CharacterLogicSystem::ResetUiPreview(GameCharacter& g_character) {
  g_character.color = {255, 255, 255, 255};
  g_character.face.action = u"default";
  g_character.face.index = 0;
  g_character.face.time = 0;
  g_character.face.destroy = 0;
}

void CharacterLogicSystem::RunWalkAction(GameCharacter& g_character) {
  if (g_character.weapon.has_value()) {
    auto weapon_id = g_character.weapon.value().id;
    const auto& avatar_data = CharacterGameInstance::avatar_data_;
    if (avatar_data.at(weapon_id).data.contains(u"walk1")) {
      RunAction(g_character, u"walk1");
    } else {
      RunAction(g_character, u"walk2");
    }
  } else {
    RunAction(g_character, u"walk1");
  }
  return;
}

void CharacterLogicSystem::RunStandAction(GameCharacter& g_character) {
  if (g_character.weapon.has_value()) {
    auto weapon_id = g_character.weapon.value().id;
    const auto& avatar_data = CharacterGameInstance::avatar_data_;
    if (avatar_data.at(weapon_id).data.contains(u"stand1")) {
      RunAction(g_character, u"stand1");
    } else {
      RunAction(g_character, u"stand2");
    }
  } else {
    RunAction(g_character, u"stand1");
  }
  return;
}

void CharacterLogicSystem::RunClimbAction(GameCharacter& g_character) {
  const auto& c_lr = LadderropeGameInstance::data_.at(self_lr_);
  if (c_lr.l == 1) {
    RunAction(g_character, u"ladder");
  } else {
    RunAction(g_character, u"rope");
  }
  return;
}

bool CharacterLogicSystem::IsClimbCastAction(const std::u16string& action) {
  return action == u"ladder2" || action == u"rope2";
}

// maplegd player_combat._try_buff：人挂在绳子/梯子上时，施法动作用
// ladder2 / rope2（00002000.img 里这两条是引用 ladder / rope 的外链动作，
// 2 帧 × 300ms），人继续挂在原地，播完回到 ladder / rope。
void CharacterLogicSystem::RunClimbCastAction(GameCharacter& g_character) {
  if (self_lr_ == 0) {
    return;
  }
  const auto& c_lr = LadderropeGameInstance::data_.at(self_lr_);
  const std::u16string action = c_lr.l == 1 ? u"ladder2" : u"rope2";
  // 没有外链动作数据时保持爬绳姿势，宁可不播施法动画也不要崩。
  if (!CharacterGameInstance::extern_action_.contains(action)) {
    return;
  }
  // 站着不动时 action_animate 是 false（RunClimbing 会置 false），这里必须
  // 打开，否则 RunAnimate 不会推进，动作会永远停在第一帧。
  g_character.action_animate = true;
  RunAction(g_character, action);
}

// maplegd player_combat._show_notice（ShowStringPoolNoticeThrottled_q）：同一句
// 1 秒内只提示一次；只有一个"最后一句"槽位，所以换一句立刻显示。
void CharacterLogicSystem::ShowSkillNotice(const std::u16string& text) {
  static std::u16string last_text;
  static uint64_t last_at = 0;
  const uint64_t now = Window::dt_now_;
  if (text == last_text && now < last_at) {
    return;
  }
  last_text = text;
  last_at = now + 1000;
  GameChat chat{};
  chat.type = GameChatEnum::kSystem;
  chat.text = text;
  chat.time = Window::dt_time_;
  ChatGameInstance::chats_.push_back(std::move(chat));
}

// 对齐 maplegd player_combat.try_skill：绳/梯上放不出来的技能直接在聊天栏
// 打一行提示（那边是 ROPE_MESSAGE）。
void CharacterLogicSystem::ShowRopeSkillNotice() {
  ShowSkillNotice(WzResource::LoadMSString(u"character_logic/t0",
                                           u"在绳子或梯子上无法使用该技能。"));
}

// 地图技能限制的提示：095 CField::IsSkillForbiden 显示的是 String pool 905
//「该技能无法在当前地图使用。」（maplegd 的 FIELD_SKILL_MESSAGE 同义）。
void CharacterLogicSystem::ShowMapSkillNotice() {
  ShowSkillNotice(WzResource::LoadMSString(
      u"character_logic/t4", u"该技能无法在当前地图使用。"));
}

// maplegd ONLY_MOVE_SKILL_MESSAGE。
void CharacterLogicSystem::ShowOnlyMoveSkillNotice() {
  ShowSkillNotice(WzResource::LoadMSString(
      u"character_logic/t5", u"只有传送技能可以在此地图使用。"));
}

// maplegd player_combat.can_pay 的 NO_MP_MESSAGE：只提示 MP（本地这三个技能
// 没有 hpCon），按 COST_MESSAGE_GAP_MS = 2000 节流，不是静默失败。
void CharacterLogicSystem::ShowMpShortNotice() {
  static uint64_t last_at = 0;
  const uint64_t now = Window::dt_now_;
  if (now < last_at) {
    return;
  }
  last_at = now + 2000;
  ShowSkillNotice(WzResource::LoadMSString(
      u"character_logic/t6", u"MP不足，无法使用该技能。"));
}

// maplegd SkillData.is_movement_skill：Teleport / Rush 这类移动技能
//（MOVE_SKILL_IDS + processtype 8 / 9 / 12）。
bool CharacterLogicSystem::IsMovementSkill(const std::u16string& id) {
  static const std::flat_set<std::u16string> kMoveSkillIds = {
      u"2101001",
      u"2201001",
      u"2301000",
      u"8001002",
  };
  if (kMoveSkillIds.contains(id)) {
    return true;
  }
  for (const int process : SkillGameInstance::LoadSkiProcessTypes(id)) {
    if (process == 8 || process == 9 || process == 12) {
      return true;
    }
  }
  return false;
}

// maplegd TemporaryStats.is_buff_skill：本地没有那张硬编码 id 表，按数据判 ——
// level 节点里有 time（buff 持续秒数）且没有任何攻击类 processtype。
// 攻击技能（Holy Arrow 116、方框法术 2、近战 108/1/118/48/110、射击 115/117/
// 119/134）一律不算 buff；Heal 没有 time，也不算。
bool CharacterLogicSystem::IsBuffSkill(const std::u16string& id) {
  for (const int process : SkillGameInstance::LoadSkiProcessTypes(id)) {
    if (process == 1 || process == 2 || process == 48 || process == 108 ||
        process == 110 || process == 115 || process == 116 || process == 117 ||
        process == 118 || process == 119 || process == 134) {
      return false;
    }
  }
  const auto lv = JobSkillGameInstance::LoadSkiLevel(id);
  return SkillGameInstance::LoadSkiLevelInt(
             id, static_cast<uint8_t>(std::max(1, static_cast<int>(lv))),
             u"time", 0) > 0;
}

// maplegd player_combat.passes_field_gate(skill) 的三条，顺序一致：
//   1) 移动技能 + "Limit Skill"（bit1）→ 拒绝
//   2) 地图 noSkill 黑名单命中 → 拒绝
//   3) 非移动技能 + "只许移动技能"（bit28）→ 拒绝
bool CharacterLogicSystem::PassesFieldSkillGate(const std::u16string& id) {
  const uint32_t map_id = SceneSystemInstance::map_id_;
  const bool moving = IsMovementSkill(id);
  if (moving && MapInfoGameInstance::IsMoveSkillLimited(map_id)) {
    ShowMapSkillNotice();
    return false;
  }
  if (MapInfoGameInstance::IsSkillBannedByNoSkill(map_id, id)) {
    ShowMapSkillNotice();
    return false;
  }
  if (!moving && MapInfoGameInstance::IsOnlyMoveSkills(map_id)) {
    ShowOnlyMoveSkillNotice();
    return false;
  }
  return true;
}

// maplegd avatar.is_playing_once()：攻击 / 技能 / 施法姿势这类一次性动作还在播。
// RunStateMachine 的 kAttack/kSkill 分支在动画播完时把 action_animate 置 false
//（并把动作名留在原地），所以"在播"= 类型是攻击/技能且 action_animate 为真。
bool CharacterLogicSystem::IsOneTimeActionPlaying(GameCharacter& g_character) {
  const auto action_type = LoadActionType(g_character);
  return (action_type == ActionEnum::kAttack ||
          action_type == ActionEnum::kSkill) &&
         g_character.action_animate;
}

// maplegd player_combat._fits_skill_weapon（skills.md 5.5）：技能根节点的
// weapon 列表为空 = 任何武器都能用（空手也放行）；否则当前武器类型必须在表
// 里。空手按 39 计（maplegd Avatar.BAREHANDS 1392000 的 1392000/10000%100）。
// 拿错武器与空手各给一句提示（SP 2946 / SP 2947）。
bool CharacterLogicSystem::WeaponFitsSkill(const GameCharacter& g_character,
                                           const std::u16string& id) {
  constexpr int kBareHandsWeaponType = 39;
  const bool bare = !g_character.weapon.has_value();
  const int weapon_type =
      bare ? kBareHandsWeaponType
           : static_cast<int>(
                 EquipGameInstance::LoadWeaponEnum(g_character.weapon->id));
  // maplegd player_combat._fits_skill_weapon：带 weapon 表的技能必须命中。
  if (SkillGameInstance::SkillFitsWeapon(id, weapon_type)) {
    // 表为空时 maplegd 放行任何武器；但近战 / 射击类技能本身就要挥动武器
    // （空手时 RunAttackAction 也不会出动作），所以空手再补一道。
    if (bare && SkillGameInstance::SkiNeedsWeapon(id)) {
      ShowSkillNotice(WzResource::LoadMSString(
          u"character_logic/t1", u"未装备武器，无法使用该技能。"));
      return false;
    }
    return true;
  }
  ShowSkillNotice(
      bare ? WzResource::LoadMSString(u"character_logic/t2",
                                      u"未装备武器，无法使用该技能。")
           : WzResource::LoadMSString(
                 u"character_logic/t3",
                 u"当前武器无法使用该技能，请装备合适的武器。"));
  return false;
}

bool CharacterLogicSystem::RunAnimate(GameCharacter& g_character) {
  bool r = false;
  if (!g_character.action_animate) {
    return r;
  }
  auto delta = Window::delta_time_;
  auto action_type = LoadActionType(g_character);
  float speed = 1;
  switch (action_type) {
    case ActionEnum::kAttack:
    case ActionEnum::kSkill: {
      speed = LoadAttackSpeed(g_character);
      break;
    }
    default: {
      break;
    }
  }
  g_character.action_time += delta * speed;
  //   获取动作延迟时间
  uint32_t delay = 100;
  uint32_t size = 0;
  if (!g_character.morph.empty()) {
    auto node = WzResource::morph_->find(g_character.morph + u".img");
    auto action = LoadMorphType(g_character);
    node = node->get_child(action);
    size = node->children_count();
    node = node->get_child(std::to_string(g_character.action_index));
    if (node->get_child(u"delay")) {
      delay = static_cast<wz::Property<int>*>(node->get_child(u"delay"))->get();
    }
  } else if (CharacterGameInstance::extern_action_.contains(
                 g_character.action)) {
    auto& action_info =
        CharacterGameInstance::extern_action_.at(g_character.action);
    delay = std::abs(action_info[g_character.action_index].delay);
    size = action_info.size();
  } else {
    auto& action_info =
        CharacterGameInstance::bone_data_.at(g_character.action);
    delay = action_info[g_character.action_index].delay;
    size = action_info.size();
  }
  if (g_character.action_time >= delay) {
    if (action_type == ActionEnum::kStand && size > 1) {
      // 发包里 stand1/stand2 是 0→1→2，直接回到 0 会突兀地“弹回”。
      // 站立动作来回播：0→1→2→1→0→1→…（端点不重复）。
      int next =
          static_cast<int>(g_character.action_index) + g_character.action_step;
      if (next < 0 || next >= static_cast<int>(size)) {
        g_character.action_step =
            static_cast<int8_t>(-g_character.action_step);
        next = static_cast<int>(g_character.action_index) +
               g_character.action_step;
        r = true;
      }
      g_character.action_index = static_cast<uint32_t>(
          std::clamp(next, 0, static_cast<int>(size) - 1));
    } else {
      g_character.action_index += 1;
      r = g_character.action_index >= size;
      g_character.action_index = g_character.action_index % size;
    }
    g_character.action_time = 0;
  }
  return r;
}

bool CharacterLogicSystem::RunFlip(GameCharacter& g_character) {
  // 在梯子/绳子上固定朝左，方向键不能改变朝向。
  if (self_lr_ != 0) {
    g_character.flip = 0;
    return false;
  }
  if (g_character.debuffs.contains(GameDebuff::DebuffType::kDizz)) {
    return false;
  }
  // 095 nFreeze：冰冻期间不能转向。
  if (g_character.debuffs.contains(GameDebuff::DebuffType::kFreeze)) {
    return false;
  }
  if (self_flip_cooldown_ > Window::dt_now_) {
    return false;
  }
  if (character_action_input_.contains("left")) {
    g_character.flip = 0;
    self_flip_cooldown_ = Window::dt_now_ + 50;
    return true;
  }
  if (character_action_input_.contains("right")) {
    g_character.flip = 1;
    self_flip_cooldown_ = Window::dt_now_ + 50;
    return true;
  }
  return false;
}

void CharacterLogicSystem::RunPick(GameCharacter& g_character) {
  if (ccp_.random_id != 0) {
    // 回执还没来：隔 500ms 重发同一个请求（请求号不变，服务端据此认出
    // 「这是同一件」——它已经把这件记成被人捡走时会把同样的成功回执补回来）。
    // 一直没回应就放弃，别把拾取键永久卡死。
    constexpr uint64_t kPickRetryMs = 500;
    constexpr int kPickRetryMax = 6;
    if (Window::dt_now_ - ccp_time_ <= kPickRetryMs) {
      return;
    }
    if (ccp_retry_ >= kPickRetryMax) {
      ccp_ = {};
      ccp_time_ = 0;
      ccp_retry_ = 0;
    } else {
      ++ccp_retry_;
      ccp_time_ = Window::dt_now_;
      ClientRequest::SendToHost(ccp_);
      return;
    }
  }
  if (g_character.debuffs.contains(GameDebuff::DebuffType::kDizz)) {
    return;
  }
  if (character_action_input_.contains("pick")) {
    // 满格时捡不起来：原来这里直接 continue，玩家按 Z 毫无反应，和商店/仓库
    // 那些弹「格子空间不足」的地方不一致。遍历完再弹一次提示（带冷却，
    // 避免按住 Z 每帧弹窗）。
    constexpr uint64_t kPickFullNoticeGap = 1500;
    static uint64_t next_pick_full_notice = 0;
    std::optional<ItemEnum> full_type;
    const auto pos = g_character.pos;
    for (auto& v : DropGameInstance::data_ | std::views::values) {
      if (v.type != GameDrop::DropEnum::kLand || v.local_fade) {
        continue;
      }
      // 095 TryPickUpDrop：拾取框对掉落落点 x±25、y-50..+10（原
      // x-20..+40/y±20 朝右偏且缺上方判定）。
      if (pos.x != std::clamp(pos.x, v.goal.x - 25, v.goal.x + 25) ||
          pos.y != std::clamp(pos.y, v.goal.y - 50, v.goal.y + 10)) {
        continue;
      }
      if (PackageGameInstance::LoadEmptyIndex(v.data).empty()) {
        if (!full_type.has_value()) {
          full_type = v.data->type;
        }
        continue;
      }
      ccp_.map_id = SceneSystemInstance::map_id_;
      ccp_.random_id = v.random_id;
      // pet_index < 0 表示由角色自己捡（宠物捡取时填宠物栏位）。
      ccp_.pet_index = -1;
      // 请求号：重发时不变，服务端按它去重（见 ServerDropInstance::HandlePick）。
      ccp_.request_id = ClientRequest::NextRequestId();
      ccp_time_ = Window::dt_now_;
      ccp_retry_ = 0;
      ClientRequest::SendToHost(ccp_);
      return;
    }
    if (full_type.has_value() && Window::dt_now_ >= next_pick_full_notice) {
      next_pick_full_notice = Window::dt_now_ + kPickFullNoticeGap;
      NoticeUiSystem::OpenNoSpace(full_type.value());
    }
    return;
  }
}

bool CharacterLogicSystem::RunHarvest(GameCharacter& g_character) {
  bool r = false;
  if (g_character.debuffs.contains(GameDebuff::DebuffType::kDizz)) {
    return r;
  }
  if (character_action_input_.contains("harvest")) {
    if (CursorGameInstance::cursor_hand_net_.has_value()) {
      return false;
    }
    // npc talk
    auto g_pos = g_character.pos;
    for (auto& m : NpcGameInstance::data_) {
      for (auto& g_npc : m) {
        auto n_pos = g_npc.pos;
        auto dx = n_pos.x - g_pos.x;
        auto dy = n_pos.y - g_pos.y;
        if (dx * dx + dy * dy <= std::pow(100, 2)) {
          return CursorLogicSystem::EventClickNpc(g_npc);
        }
      }
    }
  }
  return r;
}

bool CharacterLogicSystem::RunWalk(GameCharacter& g_character) {
  bool r = true;
  if (g_character.debuffs.contains(GameDebuff::DebuffType::kDizz)) {
    return r;
  }
  // 095 SecondaryStat nFreeze：冰冻期间不能移动（攻击/技能不受限）。
  const bool frozen =
      g_character.debuffs.contains(GameDebuff::DebuffType::kFreeze);
  // 095 SecondaryStat nDisorder：左右输入反转。
  const bool reverse =
      g_character.debuffs.contains(GameDebuff::DebuffType::kDisorder);

  // 095 CAttrFoothold 的 walk/drag/force + nSlow：当前落脚点与减速 debuff 对
  // 行走的影响（RunJump 的起跳加成用同一套数值，见 LoadWalkMods）。
  const WalkMods mods = LoadWalkMods(g_character, self_fh_);
  const float walk = mods.walk;
  const float drag = mods.drag;
  const float force = mods.force;
  const float slow = mods.slow;

  bool input_left = character_action_input_.contains("left");
  bool input_right = character_action_input_.contains("right");
  if (reverse) {
    std::swap(input_left, input_right);
  }
  if (frozen) {
    input_left = false;
    input_right = false;
  }

  if (input_left) {
    self_hforce_ = -1400;
    RunWalkAction(g_character);
  } else if (input_right) {
    self_hforce_ = 1400;
    RunWalkAction(g_character);
  } else {
    // 左右都没输入，stand或alert
    if (self_alert_cooldown_ > Window::dt_now_) {
      RunAction(g_character, u"alert");
    } else {
      RunStandAction(g_character);
    }
    self_hforce_ = 0;
    if (self_hspeed_ == 0 && force == 0) {
      return r;
    }
  }
  // 移动
  auto delta_time = Window::delta_time_ / 1000.0f;

  auto map_id = SceneSystemInstance::map_id_;
  auto border = MapInfoGameInstance::LoadMrBorder(map_id);

  auto hforce = self_hforce_;
  if (drag != 1.0f) {
    hforce *= drag;
  }
  auto hspeed_min = CharacterStatGameInstance::GetHspeedMin();
  auto hspeed_max = CharacterStatGameInstance::GetHspeedMax();
  if (walk != 1.0f) {
    hspeed_min *= walk;
    hspeed_max *= walk;
  }
  // 095 nSlow：速度上限按百分比下降（下限保留 10%）。
  if (slow != 1.0f) {
    hspeed_min *= slow;
    hspeed_max *= slow;
  }
  // 斜坡速度修正（095 CVecCtrl::CalcWalk / maplegd max_walk_speed + _calc_walk）：
  //   上坡上限 = 原值，下坡上限 ×(1 + dir_y²)（dir_y = 落脚点方向的 y 分量）。
  // 下坡方向按几何坡度判断：direction_y 是沿数据链的 y 分量，x1 > x2 的段
  // 符号相反，用它会加错边。
  const float direction_y = FootholdDirectionY(self_fh_);
  const float slope_squared = direction_y * direction_y;
  if (slope_squared > 0.0f) {
    if (FootholdDescendsRight(self_fh_)) {
      hspeed_max *= 1.0f + slope_squared;  // 向右下坡
    } else {
      hspeed_min *= 1.0f + slope_squared;  // 向左下坡
    }
  }
  if (force != 0.0f) {
    // 095 CVecCtrl::CalcWalk：force 为传送带恒力（WZ 百分数 /100）。
    auto input = input_left ? -1 : input_right ? 1 : 0;
    auto magnitude = std::abs(force);
    if (input == 0) {
      hforce += force * 1400.0f;
    } else if (input * force > 0) {
      hforce *= std::clamp(2.0f * magnitude, 0.1f, 4.0f);
    } else {
      hforce *= std::clamp(0.2f / magnitude, 0.1f, 4.0f);
    }
  }

  r = Physic::Walk(g_character.pos, delta_time, self_hspeed_, self_vspeed_,
                   hforce, hspeed_min, hspeed_max, 800, true, self_fh_, border,
                   FootholdGameInstance::data_);
  return r;
}

bool CharacterLogicSystem::RunFall(GameCharacter& g_character,
                                   bool* hard_landing) {
  if (hard_landing != nullptr) {
    *hard_landing = false;
  }
  if (self_fh_ != 0) {
    self_fall_fast_ms_ = 0;
    return false;
  }
  // maplegd PlayerMovementController.prepare_update（0x140A43890）：
  // update 开始时 vy >= 500 才计入连续高速下落；不足 500 立即清零。
  // sdlMS 一帧的物理时长不固定，以 30ms 为一个逻辑 update 累积，使
  // 60/120/144Hz 下的判伤高度与地图表现不随帧率改变。
  if (self_vspeed_ >= kFallDamageSpeed) {
    self_fall_fast_ms_ += static_cast<uint64_t>(Window::delta_time_);
  } else {
    self_fall_fast_ms_ = 0;
  }
  auto delta_time = Window::delta_time_ / 1000.0;
  // 095 nFreeze：冰冻期间不能改变水平速度（相当于定身在空中）。
  const bool frozen =
      g_character.debuffs.contains(GameDebuff::DebuffType::kFreeze);
  if (!frozen && !g_character.debuffs.contains(GameDebuff::DebuffType::kDizz)) {
    // maplegd _calc_float 的空中横向控制：力是 2×float_drag2（200 px/s²），
    // 但上限只有 air_control_limit ≈ 8.93 px/s，而且只在没到上限时加速
    //（_accelerate 超过上限不减速）。原来是 ±0.1 px/s per ms（100 px/s²）
    // 且没有上限，滞空 555ms 就能补 55 px/s，连点跳能跑到比走路上限还快。
    const int32_t dir = InputDirection(g_character);
    const float step = kAirControlAccel * static_cast<float>(delta_time);
    if (dir > 0 && self_hspeed_ < kAirControlLimit) {
      self_hspeed_ = std::min(kAirControlLimit, self_hspeed_ + step);
    } else if (dir < 0 && self_hspeed_ > -kAirControlLimit) {
      self_hspeed_ = std::max(-kAirControlLimit, self_hspeed_ - step);
    }
  }
  auto vspeed = self_vspeed_ + delta_time * 2000;
  if (self_vspeed_ <= 0 && vspeed > 0) {
    self_fall_min_ = g_character.pos.y;
  }
  self_vspeed_ = vspeed;
  auto fall_collide = self_foothold_cooldown_ <= Window::dt_now_;

  auto map_id = SceneSystemInstance::map_id_;
  auto border = MapInfoGameInstance::LoadMrBorder(map_id);

  bool r = Physic::Fall(g_character.pos, delta_time, self_hspeed_, self_vspeed_,
                        CharacterStatGameInstance::GetVspeedMin(),
                        CharacterStatGameInstance::GetVspeedMax(), border,
                        fall_collide, true, self_fh_, g_character.page,
                        FootholdGameInstance::data_, self_fall_fh_);
  if (!r) {
    // 落地这次 update 也参与计数；先取走计数并清零，避免下一次普通
    // 行走/起跳沿用上一次的下落累计。
    const uint32_t fall_updates =
        static_cast<uint32_t>(self_fall_fast_ms_ / kFallUpdateMs);
    self_fall_fast_ms_ = 0;
    self_two_jump_cooldown_ = 0;
    self_fall_fh_ = self_fh_;
    if (fall_updates > kFallDamageUpdates && RunFallDamage(fall_updates)) {
      if (hard_landing != nullptr) {
        *hard_landing = true;
      }
      // 物理上已经落地，但受击击退已把角色重新设为腾空动作；告诉调用方
      // 不要再用普通的“落地→站立”覆盖受击动作与速度。
      return true;
    }
  }
  return r;
}

uint32_t CharacterLogicSystem::CalcFallDamage(
    uint32_t fast_falling_updates) {
  if (fast_falling_updates <= 18) {
    return 0;
  }
  // maplegd PlayerHits.on_landed_hard（CVecCtrlUser 0x140A55500）：
  // max(1, 36 - 336 / (fast_falling_updates - 18))，整数除法向零取整。
  return static_cast<uint32_t>(std::max<int32_t>(
      1, 36 - 336 / static_cast<int32_t>(fast_falling_updates - 18)));
}

bool CharacterLogicSystem::RunFallDamage(uint32_t fast_falling_updates) {
  auto& sf = CharacterGameInstance::self_;
  const uint64_t now = Window::dt_now_;
  // maplegd on_landed_hard：仅在受击计时器正好为 0（未处于命中/闪避后的
  // 无敌窗口）、未死亡且地图没有 fieldLimit.NO_FALL_DAMAGE 时生效。
  // 这里不能拿共享的 self_invincible_cooldown_ 代替受击计时器：Dark Sight
  // 每帧把它续到 now+100，Rush 期间也会续 100ms，它们都不是 body_attack
  // 的无敌窗口。用专门的 self_hit_invincible_cooldown_ 与回避窗口判断。
  if (self_hit_invincible_cooldown_ > now ||
      self_miss_invincible_cooldown_ > now || sf.action == u"dead" ||
      (MapInfoGameInstance::LoadFieldLimit(SceneSystemInstance::map_id_) &
       kNoFallDamageFieldLimit) != 0) {
    return false;
  }

  // 不掷命中/回避，不经过防御、等级减伤或 Stance：maplegd 明言坠落伤只走
  // “同一次受击”的后半段。Bless 吸收与其它承伤被动按 sdlMS 已有受击入口
  // 的次序列入：先 Bless，再处理 Magic Guard 等承伤技能。
  const uint64_t damage_after_bless = CharacterStatGameInstance::ApplyDamageAbsorb(
      CalcFallDamage(fast_falling_updates));
  uint64_t hp_damage = damage_after_bless;
  // 受击处理期间技能可能结束自己（例如 4111000 Meso Saver 在致命伤时
  // 会 erase 当前 buff）；先复制回调再调用，避免遍历中删除元素造成 UB。
  std::vector<std::function<uint64_t(GameMob*, uint64_t)>> hit_handlers;
  hit_handlers.reserve(SkillGameInstance::ski_.size());
  for (const auto& buff : SkillGameInstance::ski_) {
    if (buff.hit) {
      hit_handlers.push_back(buff.hit);
    }
  }
  for (auto& hit : hit_handlers) {
    hp_damage = hit(nullptr, hp_damage);
  }

  // 受击会把坐着的人站起（maplegd _take_damage）；坠落时通常已经在空中，
  // 这里仍按共用受击规则处理。
  const ActionEnum action_type = LoadActionType(sf);
  // maplegd _take_damage 不打断一次性攻击/技能动作。保留当前动作，让
  // kAttack/kSkill 分支继续推进 RunAnimate，只施加伤害和移动冲量。
  const bool keep_once_action =
      action_type == ActionEnum::kAttack || action_type == ActionEnum::kSkill;
  if (action_type == ActionEnum::kSit) {
    RunUnsitChair(sf);
  }

  // _take_damage 的命中分支：+1500ms 无敌（不是回避），并启动 5 秒 alert。
  self_invincible_cooldown_ = now + kHitInvulnerableMs;
  self_hit_invincible_cooldown_ = now + kHitInvulnerableMs;
  self_miss_invincible_cooldown_ = 0;
  self_alert_cooldown_ = std::max(self_alert_cooldown_, now + kHitAlertMs);

  // add_impact(±KNOCKBACK_SPEED, -KNOCKBACK_SPEED)：朝角色当前面向的方向
  // 弹开（maplegd on_landed_hard：面向左 → -270，面向右 → +270）。
  // maplegd 在下一 update 读取该冲量；落在同一次 update 末尾时等价于这里
  // 离开落脚点并应用冲量。普通下落/跳跃时角色切到 jump；若正在播一次性
  // 攻击/技能动作，则保留该动作继续播。速度合并和取整顺序按
  // MovementController._merge_impulse → _apply_impact 保留。
  const bool facing_left = sf.flip == 0;
  const float impulse_x = facing_left ? -kHitKnockbackSpeed : kHitKnockbackSpeed;
  if (impulse_x < 0.0f) {
    if (self_hspeed_ > impulse_x) {
      self_hspeed_ = std::max(self_hspeed_ + impulse_x, impulse_x);
    }
  } else if (self_hspeed_ < impulse_x) {
    self_hspeed_ = std::min(self_hspeed_ + impulse_x, impulse_x);
  }
  if (self_vspeed_ > -kHitKnockbackSpeed) {
    self_vspeed_ =
        std::max(self_vspeed_ - kHitKnockbackSpeed, -kHitKnockbackSpeed);
  }
  self_hspeed_ = static_cast<float>(static_cast<int32_t>(self_hspeed_));
  self_vspeed_ = static_cast<float>(static_cast<int32_t>(self_vspeed_));

  if (!keep_once_action) {
    // 从落地跳跃帧重新开始播 jump，而不是沿用空中已经播到一半的帧序。
    // 先用 RunStandAction 选当前武器实际存在的 stand1/stand2 作过渡，
    // 不能写死 stand1（部分武器只有 stand2）。
    RunStandAction(sf);
    RunAction(sf, u"jump");
    sf.action_animate = true;
  }
  self_fall_fh_ = self_fh_;
  self_fh_ = 0;
  self_lr_ = 0;

  const int32_t hp = CharacterStatGameInstance::GetHp();
  const int64_t hp_loss = static_cast<int64_t>(std::min<uint64_t>(
      hp_damage, static_cast<uint64_t>(std::max<int32_t>(0, hp))));
  const int32_t new_hp =
      std::max<int32_t>(0, hp - static_cast<int32_t>(hp_loss));
  if (new_hp == 0) {
    CharacterStatGameInstance::SetHp(0);
    RunDieAction(sf);
  } else {
    CharacterStatGameInstance::SetHp(new_hp);
    // maplegd avatar.set_expression(FaceExpression.HIT, invulnerable_ms)。
    ShowHitFace(sf, kHitInvulnerableMs);
  }

  // 紫色受伤数字：maplegd 显示 Bless 后、Magic Guard 分摊前的本次伤害值
  // （_take_damage 的 damage 实参），并让同图其他玩家也看到。
  if (damage_after_bless > 0) {
    fbs::AttackT at{
        .delay = Window::dt_time_,
        .num = damage_after_bless,
        .x = sf.pos.x,
        .y = sf.pos.y - 30,
        .type = static_cast<uint8_t>(DamageData::DamageColor::kPurple),
    };
    ServerMobInstance::HandleSAttack(0, at);
    fbs::ClientMobAttackT cma;
    cma.map_id = SceneSystemInstance::map_id_;
    cma.payload = std::make_unique<fbs::AttackT>(at);
    ClientRequest::SendToHost(cma);
  }
  return true;
}

bool CharacterLogicSystem::RunProne(GameCharacter& g_character) {
  if (g_character.debuffs.contains(GameDebuff::DebuffType::kDizz)) {
    return false;
  }
  if (self_fh_ == 0 || self_lr_ != 0) {
    return false;
  }
  if (character_action_input_.contains("down")) {
    RunAction(g_character, u"prone");
    self_hspeed_ = 0;
    self_vspeed_ = 0;
    return true;
  }
  return false;
}

bool CharacterLogicSystem::RunJump(GameCharacter& g_character) {
  if (g_character.debuffs.contains(GameDebuff::DebuffType::kDizz)) {
    return false;
  }
  // 095 nWeaken（虚弱）：跳跃禁用（HeavenMS WEAKEN）。
  if (g_character.debuffs.contains(GameDebuff::DebuffType::kWeaken)) {
    return false;
  }
  // 跳跃键边沿：按住不会连续触发二段跳，必须松开再按一次。
  const bool jump_down = character_action_input_.contains("jump");
  const bool jump_pressed = jump_down && !self_jump_input_down_;
  self_jump_input_down_ = jump_down;
  if (jump_down) {
    auto g_action = LoadActionType(g_character);
    switch (g_action) {
      case ActionEnum::kStand:
      case ActionEnum::kAlert:
      case ActionEnum::kWalk: {
        self_vspeed_ = CharacterStatGameInstance::GetVspeedMin() * 0.1f;
        // maplegd _jump 的起跳横向加成：按着方向起跳时把 vx 顶到走路上限的
        // JUMP_BOOST_FACTOR（80%），本来就快过上限的压回上限。少了这一段，
        // 站着起跳 vx 还是 0，而空中控制只补得到 ~9 px/s、落地还要减半，
        // 表现就是"按住方向+跳 一会儿就不往前走了"。
        const int32_t dir = InputDirection(g_character);
        if (dir != 0) {
          const WalkMods mods = LoadWalkMods(g_character, self_fh_);
          // 095 max_walk_speed(pfh, shoe, dir)：上限还要乘 (dir_y² × 坡向 + 1)，
          // 下坡（+1）加成、上坡（-1）扣减。坡向按 input_x × dir_y ≥ 0 取 +1。
          const float direction_y = FootholdDirectionY(self_fh_);
          const float slope_dir =
              (static_cast<float>(dir) * direction_y >= 0.0f) ? 1.0f : -1.0f;
          const float limit = CharacterStatGameInstance::GetHspeedMax() *
                              mods.walk * mods.slow *
                              (direction_y * direction_y * slope_dir + 1.0f);
          const float along = static_cast<float>(dir) * self_hspeed_;
          if (limit * kJumpBoostFactor > along) {
            self_hspeed_ +=
                static_cast<float>(dir) * limit * kJumpBoostFactor;
          }
          if (static_cast<float>(dir) * self_hspeed_ > limit) {
            self_hspeed_ = static_cast<float>(dir) * limit;
          }
        }
        break;
      }
      case ActionEnum::kProne: {
        // 下跳
        const auto& c_fh = FootholdGameInstance::data_.at(self_fh_);
        if (!c_fh.forbid_fall_down) {
          for (auto& fh : FootholdGameInstance::data_ | std::views::values) {
            if (fh.x1 > fh.x2) {
              continue;
            }
            const auto& pos = g_character.pos;
            if (pos.x < fh.x1 || pos.x > fh.x2) {
              continue;
            }
            if (fh.k.has_value()) {
              auto y = fh.k.value() * pos.x + fh.intercept.value();
              if (y >= pos.y + 10 && y <= pos.y + 600) {
                self_vspeed_ = -100;
                self_hspeed_ = 0;
                self_fh_ = 0;
                self_foothold_cooldown_ = Window::dt_now_ + 120;
                RunAction(g_character, u"jump");
                self_two_jump_cooldown_ = Window::dt_now_ + 400;
                AudioGameInstance::PlayNow(u"Game.img/Jump");
                break;
              }
            }
          }
        }
        return false;
        break;
      }
      case ActionEnum::kJump: {
        // two jump：必须重新按一次跳跃键（按住不会自动二段跳），
        // 并且本次滞空还没用过二段跳。
        if (jump_pressed && self_two_jump_cooldown_ <= Window::dt_now_) {
          auto ski_id = JobSkillGameInstance::LoadTwoJump();
          if (!ski_id.empty()) {
            RunSkill(g_character, ski_id);
          }
        }
        return true;
        break;
      }
      case ActionEnum::kClimb: {
        // 左右键优先于上下键：正在向上/向下爬时也能主动跳离绳索/梯子。
        // 095 CVecCtrl::JustJump（m_pLadderOrRope != null）：横向 = 走路上限 × 1.3
        //（100% 速度时 162.5 px/s）、纵向 = 普通起跳速度 × 0.5。原来是写死的
        // ±140 / -310。
        const int32_t dir = InputDirection(g_character);
        if (dir != 0) {
          self_hspeed_ = static_cast<float>(dir) *
                         CharacterStatGameInstance::GetHspeedMax() *
                         kLadderJumpSpeedFactor;
          g_character.flip = self_hspeed_ < 0 ? false : true;
          g_character.action_animate = true;
          self_vspeed_ = CharacterStatGameInstance::GetVspeedMin() * 0.1f *
                         kLadderJumpFactor;
          self_lr_ = 0;
          self_ladderrope_cooldown_ = Window::dt_now_ + 120;
        } else if (character_action_input_.contains("up") ||
                   character_action_input_.contains("down")) {
          return false;
        } else {
          return false;
        }
        break;
      }
      default: {
        break;
      }
    }
    self_two_jump_cooldown_ = 0;  // 二段跳可立刻接在第一段跳之后
    self_fall_fh_ = self_fh_;
    self_fh_ = 0;
    RunAction(g_character, u"jump");
    AudioGameInstance::PlayNow(u"Game.img/Jump");
    return true;
  }
  return false;
}

bool CharacterLogicSystem::RunClimb(GameCharacter& g_character) {
  if (g_character.debuffs.contains(GameDebuff::DebuffType::kDizz)) {
    return false;
  }
  if (self_ladderrope_cooldown_ > Window::dt_now_) {
    return false;
  }
  if (character_action_input_.contains("up") ||
      character_action_input_.contains("down")) {
    auto& pos = g_character.pos;
    for (const auto& [id, lr] : LadderropeGameInstance::data_) {
      // 判断x坐标是否在梯子范围内
      if (pos.x >= lr.x - 15 && pos.x <= lr.x + 15) {
        float y_min = lr.t;
        float y_max = lr.b + 5;
        if (character_action_input_.contains("up")) {
          // 按上键
          if (self_fh_ != 0) {
            // 可爬范围为[b,b+5]
            y_min = lr.b;
            y_max = lr.b + 5;
          }
        } else {
          // 按下键
          if (self_fh_ != 0) {
            y_min = lr.t - 10;
            y_max = lr.t;
          }
        }

        if (pos.y >= y_min && pos.y <= y_max) {
          self_lr_ = id;
          self_vspeed_ = 0;
          self_hspeed_ = 0;
          // 上梯/上绳的瞬间固定朝左。
          g_character.flip = 0;
          pos.x = lr.x;
          pos.y = std::clamp(pos.y, (float)lr.t, (float)lr.b);
          g_character.page = lr.page;
          RunClimbAction(g_character);
          return true;
        }
      }
    }
  }
  return false;
}

bool CharacterLogicSystem::RunClimbing(GameCharacter& g_character) {
  if (g_character.debuffs.contains(GameDebuff::DebuffType::kDizz)) {
    RunAction(g_character, u"jump");
    return false;
  }
  if (self_climb_animate_cooldown_ >= Window::dt_now_) {
    g_character.action_animate = true;
    return true;
  } else {
    g_character.action_animate = false;
  }
  if (character_action_input_.contains("up")) {
    self_vspeed_ = -100;
  } else if (character_action_input_.contains("down")) {
    self_vspeed_ = 100;
  } else {
    self_vspeed_ = 0;
  }
  g_character.action_animate = !(self_vspeed_ == 0);
  g_character.pos.y += self_vspeed_ * Window::delta_time_ / 1000.0f;
  auto c_lr = LadderropeGameInstance::data_.at(self_lr_);
  if (g_character.pos.y < c_lr.t) {
    if (c_lr.uf == 1) {
      g_character.action_animate = true;
      g_character.pos.y = c_lr.t - 5;
      self_ladderrope_cooldown_ = Window::dt_now_ + 80;
      self_vspeed_ = 0;
      self_fh_ = 0;
      self_lr_ = 0;
      return false;
    } else {
      g_character.action_animate = false;
      g_character.pos.y = c_lr.t;
    }
  } else if (g_character.pos.y > c_lr.b) {
    g_character.pos.y = c_lr.b;
    g_character.action_animate = true;
    self_ladderrope_cooldown_ = Window::dt_now_ + 80;
    self_vspeed_ = 0;
    self_fh_ = 0;
    self_lr_ = 0;
    return false;
  }

  return true;
}

bool CharacterLogicSystem::RunSitting(GameCharacter& g_character) {
  if (self_alert_cooldown_ > Window::dt_now_) {
    RunAction(g_character, u"alert");
    return false;
  }
  // 坐在便携椅上时按左/右方向键起身（maplegd Player.tick：坐着时按住
  // move_left / move_right 会 stand_up；上/下方向键不取消）。
  const bool direction =
      character_action_input_.contains("left") ||
      character_action_input_.contains("right");
  if (direction && self_sit_cooldown_ <= Window::dt_now_) {
    self_sit_cooldown_ = Window::dt_now_ + 300;
    RunUnsitChair(g_character);
    return false;
  }
  return true;
}

bool CharacterLogicSystem::IsAlert() {
  return self_alert_cooldown_ > Window::dt_now_;
}

bool CharacterLogicSystem::IsTeleportLocked() {
  return Window::dt_now_ < teleport_lock_until_;
}

void CharacterLogicSystem::StartTeleportLockout() {
  teleport_lock_until_ = Window::dt_now_ + 500;
}

bool CharacterLogicSystem::RunSkill(GameCharacter& g_character,
                                    const std::u16string& id) {
  if (g_character.debuffs.contains(GameDebuff::DebuffType::kDizz)) {
    return false;
  }
  // 095 IsSkillAvailable：封印（nSeal）禁用全部主动技能。
  if (g_character.debuffs.contains(GameDebuff::DebuffType::kSeal)) {
    return false;
  }
  // 地图技能限制（对齐 maplegd player_combat.passes_field_gate）：
  // fieldLimit bit1「Limit Skill」只挡移动技能、bit28 只许移动技能、
  // 地图 info/noSkill 黑名单。以前这里用 IsSkillDisabled 直接禁掉所有技能，
  // 带 bit1 的图（本地 089000000 / 090040000 / 090050000）连 Heal 都放不出来。
  if (!PassesFieldSkillGate(id)) {
    return false;
  }
  // 本地 WZ req 前置表（095 reqSkill 同义）：前置技能等级不达标时不能
  // 释放。数据驱动，各技能不再按 095 硬编码模拟（Booster 精通 5 级等）。
  if (!JobSkillGameInstance::MeetsSkillReq(id)) {
    return false;
  }
  if (!g_character.morph.empty()) {
    return false;
  }
  auto& skills = SkillGameInstance::Skis();
  if (skills.contains(id)) {
    auto ski_lv = JobSkillGameInstance::LoadSkiLevel(id);
    const auto& ski = skills[id];
    if (!ski.use) {
      return false;
    }
    bool use = false;
    const bool buff_skill = IsBuffSkill(id);
    if (ski.cd < Window::dt_now_) {
      // maplegd player_combat.try_skill / _try_buff 的次序：冷却 →
      //「请求间隔 + 一次性动作」→ 武器表 → 状态（空中 / 绳梯）→ 消耗。
      // 前两条只对攻击类技能与 Heal 生效（_can_attack）：buff 技能走自己的
      // 500ms 间隔（_try_buff），移动技能（Teleport）有自己的锁。
      if (buff_skill) {
        if (self_buff_request_ != 0 &&
            Window::dt_now_ - self_buff_request_ < 500) {
          return false;
        }
      } else if (!IsMovementSkill(id)) {
        // 200ms 请求间隔（CW CanSendExclRequest）：普通攻击与上一招技能都算。
        if (self_skill_request_ != 0 &&
            Window::dt_now_ - self_skill_request_ < 200) {
          return false;
        }
        // 上一招的一次性动作还没播完 → 不放（maplegd avatar.is_playing_once）。
        if (IsOneTimeActionPlaying(g_character)) {
          return false;
        }
      }
      // 武器不匹配直接拒绝：不进冷却、不扣 MP，只在聊天栏给一行提示。
      if (!WeaponFitsSkill(g_character, id)) {
        return false;
      }
      auto action_type = LoadActionType(g_character);
      switch (action_type) {
        case ActionEnum::kJump: {
          if (ski.fall) {
            use = true;
          }
          break;
        }
        case ActionEnum::kClimb: {
          if (ski.climb) {
            use = true;
          } else if (id != u"2301001") {
            // maplegd player_combat.try_skill：绳/梯上不能用攻击类技能，
            // 直接在聊天栏给一行提示（Heal 那边是静默拒绝，不提示）。
            ShowRopeSkillNotice();
          }
          break;
        }
        default: {
          use = true;
          break;
        }
      }
    }
    if (use) {
      if (ski.can_use && !ski.can_use(ski_lv)) {
        return false;
      }
      const bool free_use = ski.skip_mp && ski.skip_mp();
      int mp_cost =
          free_use ? 0 : SkillGameInstance::LoadSkiMpCost(id, ski_lv);
      // 095 CheckConsumeForActiveSkill：咏唱（keydown）技能 MP 免费。
      if (mp_cost > 0 && SkillGameInstance::IsKeydownSkill(id, ski_lv)) {
        mp_cost = 0;
      }
      // 095 CheckConsumeForActiveSkill：Infinity buff 激活时 MP 消耗为 0。
      if (mp_cost > 0 && SkillGameInstance::IsInfinityActive()) {
        mp_cost = 0;
      }
      // 元素增幅（2111000/2211000）：MP 消耗增加 x%（buff 层提供）。
      if (mp_cost > 0) {
        const int mp_rate = CharacterStatGameInstance::GetBuffMpCostRate();
        if (mp_rate != 0) {
          mp_cost =
              std::max(1, mp_cost * (100 + mp_rate) / 100);
        }
      }
      if (mp_cost > 0 && CharacterStatGameInstance::GetMp() < mp_cost) {
        // maplegd can_pay：MP 不足会飘一行提示（2 秒节流），不是静默失败。
        ShowMpShortNotice();
        return false;
      }
      for (auto& buff : SkillGameInstance::ski_) {
        if (buff.action) {
          buff.action(&buff, id);
        }
      }
      // 记录本次技能 id：CreateAttackPayload 据此自动读取 Skill.wz 的
      // elemAttr/elemAttr2（与 maplegd 从技能数据取元素一致）。
      SkillGameInstance::current_skill_id_ = id;
      ski.use(0, ski_lv);
      SkillGameInstance::current_skill_id_.clear();
      // Teleport 等没有自身动作的技能不会进入 kAttack/kSkill 分支，
      // HandleSki 设置的 skill 会一直留着，导致法杖的普通攻击也被
      // RenderAfterimage 当成 "技能状态" 而不再画残影。没有动作的
      // 技能就没有动画收尾来清它，这里立即清掉。
      const auto post_skill_action = LoadActionType(g_character);
      if (post_skill_action != ActionEnum::kAttack &&
          post_skill_action != ActionEnum::kSkill) {
        g_character.skill = std::nullopt;
      }
      // maplegd player_combat._play_swing：每次挥击（普通攻击、攻击技能、Heal）
      // 都调 controller.start_alert()，角色进入 5 秒 alert 姿态；受击是另一条
      // （RunBeingHit）。start_alert 取较长的剩余时间，这里同样取 max。
      self_alert_cooldown_ =
          std::max(self_alert_cooldown_, Window::dt_now_ + 5000);
      // 绳/梯上的 buff：maplegd 把施法动作换成 ladder2/rope2（人留在绳上）。
      // 技能自己的 use() 可能已经把动作设成 alert2 之类的地面动作，也可能
      // 只标了 self_climb_animate_cooldown_（原来"站着不动"的写法），两种都
      // 在这里统一换成绳上的施法姿势。
      if (self_lr_ != 0) {
        const auto after = LoadActionType(g_character);
        const bool cast_action =
            after == ActionEnum::kSkill || after == ActionEnum::kAttack;
        const bool freeze_marked =
            self_climb_animate_cooldown_ > Window::dt_now_;
        if (cast_action || freeze_marked) {
          RunClimbCastAction(g_character);
        }
      }
      if (mp_cost > 0) {
        CharacterStatGameInstance::SetMp(CharacterStatGameInstance::GetMp() -
                                         mp_cost);
      }
      // 记下这一次请求的时刻：maplegd 在 _play_swing / _try_buff 里分别写
      // 普通攻击·攻击技能·Heal 的 200ms 间隔与 buff 的 500ms 间隔。
      // Teleport 两边都不写（它只发技能请求，不动 _last_request_ms）。
      if (buff_skill) {
        self_buff_request_ = Window::dt_now_;
      } else if (!IsMovementSkill(id)) {
        self_skill_request_ = Window::dt_now_;
      }
      // 095 以 Skill.wz 的 cooltime 为准；技能自身设置的动画冷却不能更短。
      // LoadSkiCooldown 返回毫秒（cooltimeMS，缺省 1000×cooltime）。
      const int cooldown = SkillGameInstance::LoadSkiCooldown(id, ski_lv);
      if (cooldown > 0) {
        auto& used_skill = SkillGameInstance::Skis()[id];
        const uint64_t until =
            Window::dt_now_ + static_cast<uint64_t>(cooldown);
        used_skill.cd = std::max(used_skill.cd, until);
      }
      // maplegd reuse 间隔（SkillData.get_reuse_delay）：非 cooltime 技能也有一层
      // 最短连发间隔（默认 300ms、buff 600ms、短间隔 120ms、长/突进 1000/1700），
      // 间隔内再按直接忽略。和 cooltime 一起取较大值写进 ski.cd。
      const uint64_t reuse = SkillGameInstance::LoadSkiReuseDelay(id, ski_lv);
      if (reuse > 0) {
        auto& used_skill = SkillGameInstance::Skis()[id];
        used_skill.cd = std::max(used_skill.cd, Window::dt_now_ + reuse);
      }
      // 记下这次冷却的总时长：快捷栏按它画冷却遮罩（maplegd KeySlot 需要
      // [end, length]），太短的 reuse 间隔由快捷栏按「≥1 秒才显示」过滤。
      {
        auto& used_skill = SkillGameInstance::Skis()[id];
        const uint64_t now = Window::dt_now_;
        used_skill.cd_length = used_skill.cd > now ? used_skill.cd - now : 0;
      }
      CharacterLogicSystem::LoadSfx(g_character);
    }
  }
  return true;
}

bool CharacterLogicSystem::RunSkill(GameCharacter& g_character) {
  if (!character_skill_input_.empty()) {
    const auto& id = *character_skill_input_.begin();
    return RunSkill(g_character, {id.begin(), id.end()});
  }
  return false;
}

bool CharacterLogicSystem::RunAttackAction(GameCharacter& g_character,
                                           bool shoot, bool force_stand) {
  if (!g_character.weapon.has_value()) {
    return false;
  }
  auto g_action = LoadActionType(g_character);
  // 三蜗牛等投掷技能在趴地时使用站立攻击动作，而不是 proneStab。
  if (force_stand && g_action == ActionEnum::kProne) {
    g_action = ActionEnum::kStand;
  }
  auto g_weapon = g_character.weapon->id;
  auto g_weapon_info = EquipGameInstance::LoadEquipInfo(g_weapon);
  auto WeaponType = EquipGameInstance::LoadWeaponType(g_character);
  switch (g_action) {
    case ActionEnum::kStand:
    case ActionEnum::kAlert:
    case ActionEnum::kWalk:
    case ActionEnum::kJump: {
      auto& gen_ = RandomGameInstance::gen_;
      auto actions = &weapon_attack_action.at(WeaponType);
      if (!shoot) {
        if (weapon_attack_action2.contains(WeaponType)) {
          actions = &weapon_attack_action2.at(WeaponType);
        }
      }
      std::uniform_int_distribution<> dis(0, actions->size() - 1);
      auto selected = *std::next(actions->begin(), dis(gen_));
      RunAction(g_character, selected);
      break;
    }
    case ActionEnum::kProne: {
      RunAction(g_character, u"proneStab");
      break;
    }
    default: {
      break;
    }
  }
  return true;
}

bool CharacterLogicSystem::RunSkillAction(GameCharacter& g_character,
                                           const std::u16string& id, int lv,
                                           bool shoot) {
  // maplegd SkillData：技能动作优先取 level 的 "action"（如 1311000 的
  // burster1/burster2、3111002 的 shoot1），没有才用武器动作。
  auto* node = SkillGameInstance::LoadSkiLevelNode(
      id, static_cast<uint8_t>(std::max(1, lv)));
  if (node != nullptr) {
    auto* action = node->get_child(u"action");
    if (action != nullptr && action->type == wz::Type::String) {
      auto name = static_cast<wz::Property<std::u16string>*>(action)->get();
      if (!name.empty() &&
          CharacterGameInstance::extern_action_.contains(name)) {
        RunAction(g_character, name);
        return true;
      }
    }
  }
  return RunAttackAction(g_character, shoot);
}

bool CharacterLogicSystem::RunAttack(GameCharacter& g_character) {
  if (g_character.debuffs.contains(GameDebuff::DebuffType::kDizz)) {
    return false;
  }
  if (!g_character.morph.empty()) {
    return false;
  }
  if (!g_character.weapon.has_value()) {
    return false;
  }
  if (self_attack_cooldown_ > Window::dt_now_) {
    return false;
  }
  auto g_action = LoadActionType(g_character);
  if (g_action == ActionEnum::kAttack || g_action == ActionEnum::kSkill) {
    return false;
  }
  if (!character_action_input_.contains("attack")) {
    return false;
  }
  auto g_weapon = g_character.weapon->id;
  auto g_weapon_info = EquipGameInstance::LoadEquipInfo(g_weapon);
  uint64_t delay;
  auto WeaponType = EquipGameInstance::LoadWeaponType(g_character);
  bool shoot_weapon = shoot_weapons.contains(WeaponType);
  // 无形箭（3101003/3201003）：弓/弩攻击不消耗箭矢，没有箭矢也能射。
  const bool soul_arrow =
      (WeaponType == EquipGameInstance::WeaponType::kBow ||
       WeaponType == EquipGameInstance::WeaponType::kCrossbow) &&
      std::ranges::any_of(SkillGameInstance::ski_, [](const GameSkill& s) {
        return s.id == u"3101003" || s.id == u"3201003";
      });
  // maplegd WeaponAttack.get_shoot_range + player_combat._get_shoot_range_bonus：
  // 弓 / 弩基础 300、爪 200，再叠加 The Eye of Amazon / Keen Eyes 的 range。
  // 没有射程数据的武器（枪）沿用旧的 350。
  const int weapon_shoot_range = LoadShootRange(g_character);
  int shoot_range = weapon_shoot_range > 0 ? weapon_shoot_range : 350;
  if (WeaponType == EquipGameInstance::WeaponType::kBow ||
      WeaponType == EquipGameInstance::WeaponType::kCrossbow) {
    shoot_range +=
        static_cast<int>(CharacterStatGameInstance::GetAttackRangeBonus());
  } else if (WeaponType == EquipGameInstance::WeaponType::kClaw) {
    shoot_range +=
        static_cast<int>(CharacterStatGameInstance::GetThrowRangeBonus());
  }
  auto& gen_ = RandomGameInstance::gen_;
  const std::flat_set<std::u16string>* actions;
  if (weapon_attack_action2.contains(WeaponType)) {
    actions = &weapon_attack_action2.at(WeaponType);
  } else {
    actions = &weapon_attack_action.at(WeaponType);
  }
  std::uniform_int_distribution<> dis(0, actions->size() - 1);
  auto selected = *std::next(actions->begin(), dis(gen_));
  RunAction(g_character, selected);
  // maplegd player_combat._play_swing：普通攻击同样写 _last_request_ms，
  // 之后 200ms 内的技能请求会被拒（CanSendExclRequest）。
  self_skill_request_ = Window::dt_now_;
  auto g_r_opt = AfterimageGameInstance::LoadRect(g_character);
  if (!g_r_opt.has_value()) {
    return false;
  }
  SDL_FRect g_r = g_r_opt.value();
  auto rt = RunReactorCheck(g_character, g_r);
  auto ball = PackageGameInstance::LoadActiveBall();
  switch (g_action) {
    case ActionEnum::kStand:
    case ActionEnum::kAlert:
    case ActionEnum::kWalk: {
      self_hspeed_ = 0;
      [[fallthrough]];
    }
    case ActionEnum::kJump: {
      if (g_action == ActionEnum::kJump &&
          (WeaponType == EquipGameInstance::WeaponType::kBow ||
           WeaponType == EquipGameInstance::WeaponType::kCrossbow)) {
        shoot_weapon = false;
      }
      if (!rt.data.empty()) {
        shoot_weapon = false;
      }
      if (ball == nullptr && !soul_arrow) {
        shoot_weapon = false;
      }
      actions = &weapon_attack_action.at(WeaponType);
      if (!shoot_weapon) {
        if (weapon_attack_action2.contains(WeaponType)) {
          actions = &weapon_attack_action2.at(WeaponType);
        }
      }
      std::uniform_int_distribution<> dis(0, actions->size() - 1);
      auto selected = *std::next(actions->begin(), dis(gen_));
      RunAction(g_character, selected);
      break;
    }
    case ActionEnum::kProne: {
      shoot_weapon = false;
      RunAction(g_character, u"proneStab");
      break;
    }
    default: {
      return false;
      break;
    }
  }
  delay = AfterimageGameInstance::LoadBeatTime(g_character);
  self_alert_cooldown_ = Window::dt_now_ + 5000;
  LoadSfx(g_character);
  // reactor
  if (!rt.data.empty()) {
    auto& r = rt.data[0];
    fbs::ClientReactorT crt;
    crt.map_id = SceneSystemInstance::map_id_;
    crt.payload = std::make_unique<fbs::ReactorT>();
    crt.payload->reactor_index = r.r.index;
    crt.payload->delay = delay;
    ClientRequest::SendToHost(crt);
    return true;
  }
  if (shoot_weapon) {
    // maplegd CharacterAttack.shoot（0x14292D720）：箭从身前 SHOT_START(65) 出发，
    // 在 y = feet - SHOT_HEIGHT(28) 这条线上按 20px 分带扫到射程尽头
    // （find_in_bands 0x141D81B00，带半高 = 距角色的距离 /4），只取第一个怪。
    // 地形遮挡仍由 CreateBallPayload 的弹道求交处理。
    const SDL_FPoint shot_origin{g_character.pos.x, g_character.pos.y - 28.0f};
    const int shot_direction = g_character.flip ? 1 : -1;
    const int shot_near_x =
        static_cast<int>(g_character.pos.x) + shot_direction * 65;
    const int shot_far_x =
        static_cast<int>(g_character.pos.x) + shot_direction * shoot_range;
    auto cm = CharacterLogicSystem::RunBandFirstAttackCheck(
        g_character, shot_origin, shot_near_x, shot_far_x);
    auto cash_ball = PackageGameInstance::LoadActiveCashBall();
    std::u16string path;
    std::u16string effect;
    if (!cash_ball.empty()) {
      path = BallGameInstance::LoadCashBallPath(cash_ball);
      effect = BallGameInstance::LoadCashBallEffect(cash_ball);
    } else {
      // 无形箭下没有箭矢也能射：LoadBallPath 会返回技能自己的 ball。
      path = BallGameInstance::LoadBallPath(
          ball != nullptr ? (*ball)->id : std::u16string{});
      effect = u"Afterimage/hit.img/maceF";
    }
    // 无形箭：有箭/无箭都不消耗。
    if (ball != nullptr && !soul_arrow) {
      // 4100000 Claw Mastery：每次爪类射击只 roll 一次，成功时整发不扣。
      if (!SkillGameInstance::ClawMasteryRetrieves((*ball)->id)) {
        ItemGameInstance::DecItemNum(*ball, 1);
      }
    }

    auto page = g_character.page;
    SDL_FPoint pos = g_character.pos;
    pos.y -= 28;
    SDL_FPoint goal = pos;
    if (g_character.flip) {
      goal.x += shoot_range;
    } else {
      goal.x -= shoot_range;
    }
    auto cct = BallGameInstance::CreateBallPayload(cm, pos, goal, delay, page,
                                                   700, path);
    if (!cm.data.empty()) {
      cm.data = {cm.data[0]};
      cm.data[0].hits = {50};
      auto d = BallGameInstance::LoadBallTime(cct);
      auto cat = SkillGameInstance::CreateAttackPayload(cm, pos, d);
      cat.payload[0]->effect = {effect.begin(), effect.end()};
      ClientRequest::SendToHost(cat);
      // 只有弓/弩的飞行道具攻击才触发 Ultimate。
      TriggerBowFinalAttack(cm, d);
      TriggerCrossbowFinalAttack(cm, d);
    }
    ServerBallInstance::HandleServerB(cct.payload);
    ClientRequest::SendToHost(cct);
    // 4111001 影分身：普通攻击扔出的飞行道具也加倍（从身后补发一颗）。
    if (std::ranges::any_of(SkillGameInstance::ski_,
                            [](const GameSkill& s) {
                              return s.id == u"4111001";
                            })) {
      fbs::ClientCharacterBallT shadow = cct;
      if (shadow.payload != nullptr && shadow.payload->ball != nullptr) {
        const float offset = g_character.flip ? -26.0f : 26.0f;
        shadow.payload->ball->x1 += offset;
        shadow.payload->ball->x2 += offset;
        shadow.payload->ball->delay += 40;
        ServerBallInstance::HandleServerB(shadow.payload);
        ClientRequest::SendToHost(shadow);
      }
    }
  } else {
    auto cm = RunAttackCheck(g_character, g_r, 1);
    if (!cm.data.empty()) {
      cm.data = {cm.data[0]};
      cm.data[0].hits = {100};
      auto hit_type = AfterimageGameInstance::LoadHitType(g_character);
      auto effect =
          "Afterimage/hit.img/" + std::string{hit_type.begin(), hit_type.end()};
      auto cat = SkillGameInstance::CreateAttackPayload(cm, g_character.pos,
                                                        delay, 0, effect, "");
      ClientRequest::SendToHost(cat);
      if (!cm.data.empty()) {
        RegisterFinalAttack(g_character, delay);
        RegisterPageFinalAttack(g_character, delay);
        RegisterSpearmanFinalAttack(g_character, delay);
      }
    } else {
      SkillGameInstance::CreateAttackPayload(cm, g_character.pos, delay);
    }
  }
  for (auto& buff : SkillGameInstance::ski_) {
    if (buff.action) {
      buff.action(&buff, u"");
    }
  }
  return true;
}

bool CharacterLogicSystem::RunSeat(GameCharacter& g_character) {
  if (self_seat_.has_value()) {
    // 095 CField seat：坐着时再按坐下键/方向键/跳跃起身。
    bool stand = character_action_input_.contains("sit") ||
                 character_action_input_.contains("up") ||
                 character_action_input_.contains("left") ||
                 character_action_input_.contains("right") ||
                 character_action_input_.contains("jump");
    if (stand && self_sit_cooldown_ <= Window::dt_now_) {
      self_seat_.reset();
      self_fh_ = 0;
      self_hspeed_ = 0;
      self_vspeed_ = 0;
      self_sit_cooldown_ = Window::dt_now_ + 300;
      RunAction(g_character, u"jump");
      return true;
    }
    g_character.pos = *self_seat_;
    self_hspeed_ = 0;
    self_vspeed_ = 0;
    RunAction(g_character, u"sit");
    return true;
  }

  // 095 CField seat：站在座位附近按坐下键（默认 X）坐下。
  if (!character_action_input_.contains("sit") || self_fh_ == 0 ||
      self_sit_cooldown_ > Window::dt_now_) {
    return false;
  }
  for (const auto& seat : SeatGameInstance::data_) {
    // 095 FindSeatByPosition：以玩家为基准 ±10×±30 判座位点（原来以
    // 座位为基准 ±25 过宽，会隔空坐上旁边的椅子/坐成并排）。
    if (std::abs(g_character.pos.x - seat.pos.x) <= 10.0f &&
        std::abs(g_character.pos.y - seat.pos.y) <= 30.0f) {
      self_seat_ = seat.pos;
      g_character.pos = seat.pos;
      self_fh_ = 0;
      self_hspeed_ = 0;
      self_vspeed_ = 0;
      self_sit_cooldown_ = Window::dt_now_ + 300;
      RunAction(g_character, u"sit");
      return true;
    }
  }
  return false;
}

bool CharacterLogicSystem::RunFly(GameCharacter& g_character) {
  // 095：飞行地图 + 坐骑时进入飞行姿态（fly 动作），不受重力和落脚点约束。
  self_fly_ = true;
  self_fh_ = 0;
  self_lr_ = 0;
  RunAction(g_character, u"fly");

  auto dt = Window::delta_time_ / 1000.0f;
  auto max_h = CharacterStatGameInstance::GetHspeedMax();

  if (character_action_input_.contains("left")) {
    self_hspeed_ -= 1400.0f * dt;
  } else if (character_action_input_.contains("right")) {
    self_hspeed_ += 1400.0f * dt;
  } else {
    self_hspeed_ *= std::max(0.0f, 1.0f - 4.0f * dt);
  }
  self_hspeed_ = std::clamp(self_hspeed_, -max_h, max_h);

  if (character_action_input_.contains("up")) {
    self_vspeed_ -= 1200.0f * dt;
  } else if (character_action_input_.contains("down")) {
    self_vspeed_ += 1000.0f * dt;
  } else {
    self_vspeed_ *= std::max(0.0f, 1.0f - 4.0f * dt);
  }
  self_vspeed_ = std::clamp(self_vspeed_, -400.0f, 400.0f);

  g_character.pos.x += self_hspeed_ * dt;
  g_character.pos.y += self_vspeed_ * dt;

  auto border = MapInfoGameInstance::LoadMrBorder(SceneSystemInstance::map_id_);
  if (border.w > border.x && border.h > border.y) {
    g_character.pos.x =
        std::clamp(g_character.pos.x, border.x + 10, border.w - 10);
    g_character.pos.y =
        std::clamp(g_character.pos.y, border.y + 10, border.h - 10);
  }

  RunFlip(g_character);
  return true;
}

bool CharacterLogicSystem::RunSwim(GameCharacter& g_character) {
  // 095 CVecCtrl::IsSwimming 的水中运动：低重力、可上下控制、水平阻尼。
  self_swim_ = true;
  self_fh_ = 0;
  self_lr_ = 0;
  RunAction(g_character, u"fly");

  auto dt = Window::delta_time_ / 1000.0f;
  auto max_h = CharacterStatGameInstance::GetHspeedMax() * 0.6f;

  if (character_action_input_.contains("left")) {
    self_hspeed_ -= 900.0f * dt;
  } else if (character_action_input_.contains("right")) {
    self_hspeed_ += 900.0f * dt;
  } else {
    self_hspeed_ *= std::max(0.0f, 1.0f - 3.0f * dt);
  }
  self_hspeed_ = std::clamp(self_hspeed_, -max_h, max_h);

  if (character_action_input_.contains("up")) {
    self_vspeed_ -= 900.0f * dt;
  } else if (character_action_input_.contains("down")) {
    self_vspeed_ += 700.0f * dt;
  } else {
    // 轻微下沉，保持浮在水面附近。
    self_vspeed_ += 120.0f * dt;
  }
  self_vspeed_ = std::clamp(self_vspeed_, -220.0f, 200.0f);

  g_character.pos.x += self_hspeed_ * dt;
  g_character.pos.y += self_vspeed_ * dt;

  if (auto rect =
          MapInfoGameInstance::LoadSwimRect(SceneSystemInstance::map_id_);
      rect.has_value()) {
    g_character.pos.x =
        std::clamp(g_character.pos.x, rect->x + 10, rect->x + rect->w - 10);
    g_character.pos.y =
        std::clamp(g_character.pos.y, rect->y + 4, rect->y + rect->h - 4);
  }

  RunFlip(g_character);
  return true;
}

bool CharacterLogicSystem::RunPortal(GameCharacter& g_character) {
  // 特殊情况，如果掉到了地图外,直接传送到sp出生点
  auto border = MapInfoGameInstance::LoadMrBorder(SceneSystemInstance::map_id_);
  if (g_character.pos.y >= border.h) {
    // no change map
    auto sp = PortalGameInstance::data_.find(u"sp");
    if (sp == PortalGameInstance::data_.end()) {
      return false;
    }
    const auto& tn = sp->second;
    g_character.pos = tn.pos;
    // maplegd ServerField._rescue_fall：掉出地图回到 sp 点落在传送门
    // 的精确位置，不像主动传送那样再上抬 10px。
    self_hspeed_ = 0;
    self_vspeed_ = 0;
    self_fh_ = 0;
    RunAction(g_character, u"jump");
    self_portal_cooldown_ = Window::dt_now_ + 1200;
    return true;
  }
  if (g_character.debuffs.contains(GameDebuff::DebuffType::kDizz)) {
    return false;
  }
  if (self_portal_cooldown_ <= Window::dt_now_) {
    const bool up = character_action_input_.contains("up");
    // 095 HandleUpKeyDown：按上进门要求在脚点上（空中不可进门）。
    const bool on_ground = self_fh_ != 0;
    // 2311001 神秘之门（RSkill 区域实体）：站在门上按上进入。
    if (up && on_ground) {
      const uint64_t goal =
          RegionSkillGameInstance::FindDoor(g_character.pos);
      if (goal != 0) {
        SceneSystemInstance::EnterPrepare(static_cast<uint32_t>(goal), u"sp",
                                         0);
        self_portal_cooldown_ = Window::dt_now_ + 1200;
        return true;
      }
    }
    for (const auto& por : PortalGameInstance::data_ | std::views::values) {
      // 095 FindPortal：所有传送门统一 ±20×±50 触发窗口；
      // 碰撞门（pt3）用 FindPortal_Collision 的 hRange/vRange（默认 ±50）。
      const auto& g_pos = g_character.pos;
      const auto& p_pos = por.pos;
      const int half_w = por.pt == 3 ? 50 : 20;
      const bool is_near =
          g_pos.x == std::clamp(g_pos.x, p_pos.x - half_w, p_pos.x + half_w) &&
          g_pos.y == std::clamp(g_pos.y, p_pos.y - 50, p_pos.y + 50);

      // 095 脚本传送门：pt 7/8（tm=999999999 的 SCRIPT 门）和 pt 14
      // （组队任务的 next00 门）都按 WZ 的 script 字段触发脚本；
      // 未注册的脚本（目标图本地不存在等，如 market00~03）静默跳过。
      const bool script_portal = por.pt == 7 || por.pt == 8 || por.pt == 14;
      if (script_portal && !por.script.empty()) {
        if (up && is_near && on_ground) {
          auto& fns = Script::fns();
          if (auto it = fns.find(por.script); it != fns.end()) {
            it->second(std::any{});
            self_portal_cooldown_ = Window::dt_now_ + 1000;
            return true;
          }
        }
        if (por.tm == 999999999) {
          continue;
        }
      } else if (por.tm == 999999999) {
        continue;
      }

      // 095 FindPortal：所有非 sp 类型都可按上进入（含 pt3 碰撞门主动
      // 进入）；pt3 额外支持不按上键的碰撞自动进入。
      if ((up && on_ground && por.pt >= 1 && por.pt != 5) || por.pt == 3) {
        if (is_near) {
          if (por.tm != SceneSystemInstance::map_id_) {
            // need to change map
            SceneSystemInstance::EnterPrepare(por.tm, por.tn, 0);
            self_portal_cooldown_ = Window::dt_now_ + 1000;
          } else {
            // no change map
            const auto& tn = PortalGameInstance::data_.find(por.tn)->second;
            g_character.pos = tn.pos;
            // maplegd PlayerMobility.TELEPORT_DROP：同图传送落点比目标门高 10px。
            g_character.pos.y -= 10;
            self_hspeed_ = 0;
            self_vspeed_ = 0;
            self_fh_ = 0;
            RunAction(g_character, u"jump");
            self_portal_cooldown_ = Window::dt_now_ + 1200;
            AudioGameInstance::PlayNow(u"Game.img/Portal");
            return true;
          }
        }
      }
    }
  }
  return false;
}

bool CharacterLogicSystem::RunFace(GameCharacter& g_character) {
  if (!character_face_input_.empty()) {
    auto& face = *character_face_input_.begin();
    RunFaceAction(g_character, std::u16string{face.begin(), face.end()});
    return true;
  }
  return false;
}

void CharacterLogicSystem::RunFaceAnimate(GameCharacter& g_character) {
  g_character.face.time += Window::delta_time_;
  const auto& delays = CharacterGameInstance::face_data_.at(g_character.face.id)
                           .delay.at(g_character.face.action);
  auto delay = delays[g_character.face.index];
  if (delay != 0) {
    if (g_character.face.time >= delay) {
      g_character.face.index += 1;
      if (g_character.face.index >= delays.size()) {
        if (g_character.face.action == u"blink" ||
            (g_character.face.destroy <= Window::dt_now_)) {
          g_character.face.action = u"default";
          g_character.face.destroy = Window::dt_now_ + 4000;
        }
        g_character.face.index = 0;
      }
      g_character.face.time = 0;
    }
    return;
  }
  if (g_character.face.destroy <= Window::dt_now_) {
    if (g_character.face.action == u"default") {
      g_character.face.action = u"blink";
    } else {
      g_character.face.action = u"default";
    }
    g_character.face.index = 0;
    g_character.face.time = 0;
    g_character.face.destroy = Window::dt_now_ + 4000;
  }
  return;
}

CharacterLogicSystem::PosType CharacterLogicSystem::LoadPosType(
    GameCharacter& g_character) {
  auto swim_r = MapInfoGameInstance::LoadSwimRect(SceneSystemInstance::map_id_);
  if (swim_r.has_value()) {
    if (SDL_PointInRectFloat(&g_character.pos, &swim_r.value())) {
      return PosType::kSwim;
    }
  } else {
    return PosType::kLand;
  }
  return PosType::kLand;
}

void CharacterLogicSystem::RunNetworkSyncState() {
  if (ccs_.payload.empty()) {
    return;
  }
  ccs_.map_id = SceneSystemInstance::map_id_;
  ClientRequest::SendToHost(ccs_);
  ccs_.payload.clear();
}

const static int32_t MIN_SEND_INTERVAL_MS = 33;

void CharacterLogicSystem::RunNetworkSyncPos() {
  const auto& sf = CharacterGameInstance::self_;
  const auto map_id = SceneSystemInstance::map_id_;

  // 095 CMovePath 风格：动作/朝向随移动路径元素一起同步。移动段累计到
  // 33ms 发一段；动作或朝向变化时，先把变化前已累计的位移按旧状态发出去，
  // 再发一个 time=0 的状态元素作为精确的动作边界，之后的新位移自然带新状态。
  static bool initialized = false;
  static uint32_t last_map_id = 0;
  static uint64_t last_character_id = 0;
  static SDL_FPoint sent_pos{};
  static int32_t pending_ms = 0;
  static uint64_t last_seen_ms = 0;
  static uint64_t seen_generation = 0;
  static std::u16string last_action;
  static uint32_t last_action_index = 0;
  static bool last_action_animate = false;
  static bool last_flip = false;
  static uint32_t last_skill = 0;
  static float last_vx = 0.0f;
  static float last_vy = 0.0f;
  static std::vector<fbs::MovementT> outbox;
  static uint64_t outbox_first_ms = 0;
  static uint64_t path_seq = 0;
  static uint64_t last_keyframe_ms = 0;
  constexpr size_t kMaxMovePathElements = 2;
  constexpr uint64_t kMovePathFlushMs = 50;
  // 周期权威快照的间隔。调大后减少常态流量，但丢包/卡顿后的兜底纠偏
  // 最晚也要等这么久；卡顿恢复时若已到期仍会立即补发快照。
  constexpr uint64_t kKeyframeIntervalMs = 1000;

  auto flush_path = [&](bool snapshot = false) {
    if (outbox.empty()) {
      return;
    }
    fbs::MovePathT path;
    path.elements.reserve(outbox.size());
    for (auto& element : outbox) {
      path.elements.push_back(
          std::make_unique<fbs::MovementT>(std::move(element)));
    }
    outbox.clear();
    outbox_first_ms = 0;
    fbs::ClientCharacterMvT mvt;
    mvt.map_id = map_id;
    path.seq = ++path_seq;
    path.snapshot = snapshot;
    mvt.payload = std::make_unique<fbs::MovePathT>(std::move(path));
    ClientRequest::SendToHost(mvt);
  };
  auto append_movement = [&](float x1, float y1, float x2, float y2,
                             uint32_t time_ms, const std::u16string& action,
                             uint32_t action_index, bool action_animate,
                             bool flip, float vx, float vy, uint8_t page,
                             uint32_t skill) {
    fbs::MovementT mv;
    mv.x1 = x1;
    mv.y1 = y1;
    mv.x2 = x2;
    mv.y2 = y2;
    mv.page = page;
    mv.time = time_ms;
    mv.action = std::string{action.begin(), action.end()};
    mv.action_index = action_index;
    mv.action_animate = action_animate;
    mv.flip = flip;
    mv.vx = vx;
    mv.vy = vy;
    mv.skill = skill;
    if (outbox.empty()) {
      outbox_first_ms = Window::dt_now_;
    }
    outbox.push_back(std::move(mv));
  };

  const uint64_t now = Window::dt_now_;
  if (last_seen_ms == now) {
    return;
  }
  const int32_t frame_ms = static_cast<int32_t>(
      std::min<uint64_t>(now - last_seen_ms, 100));
  last_seen_ms = now;
  auto maybe_send_keyframe = [&]() {
    if (now - last_keyframe_ms < kKeyframeIntervalMs) {
      return;
    }
    last_keyframe_ms = now;
    // 先按正常顺序把尚未发送的位移和 outbox 冲掉，快照永远排在其后。
    if (sf.pos.x != sent_pos.x || sf.pos.y != sent_pos.y) {
      if (pending_ms == 0) {
        pending_ms = frame_ms;
      }
      append_movement(sent_pos.x, sent_pos.y, sf.pos.x, sf.pos.y,
                      static_cast<uint32_t>(pending_ms), sf.action,
                      sf.action_index, sf.action_animate, sf.flip, self_hspeed_,
                      self_vspeed_, sf.page, SkillIdValue(sf.skill));
      sent_pos = sf.pos;
      pending_ms = 0;
    }
    if (!outbox.empty()) {
      flush_path(false);
    }
    // 单个零时长元素就是当前权威状态；接收端只在发现不一致时才用
    // 80ms 追帧纠偏，一致就忽略，不会打断正常插值。
    append_movement(sf.pos.x, sf.pos.y, sf.pos.x, sf.pos.y, 0, sf.action,
                    sf.action_index, sf.action_animate, sf.flip, self_hspeed_,
                    self_vspeed_, sf.page, SkillIdValue(sf.skill));
    flush_path(true);
    last_action = sf.action;
    last_action_index = sf.action_index;
    last_action_animate = sf.action_animate;
    last_flip = sf.flip;
    last_skill = SkillIdValue(sf.skill);
    last_vx = self_hspeed_;
    last_vy = self_vspeed_;
  };

  // sent_pos 只能在换图、换角色或重新登录时重置；否则换图/复活后的第一包
  // 会把上一张图、上一个角色或死亡前的位置当作 x1。
  if (!initialized || seen_generation != network_sync_generation_ ||
      last_map_id != map_id || last_character_id != sf.id) {
    initialized = true;
    seen_generation = network_sync_generation_;
    last_map_id = map_id;
    last_character_id = sf.id;
    sent_pos = sf.pos;
    pending_ms = 0;
    last_action = sf.action;
    last_action_index = sf.action_index;
    last_action_animate = sf.action_animate;
    last_flip = sf.flip;
    last_skill = SkillIdValue(sf.skill);
    last_vx = self_hspeed_;
    last_vy = self_vspeed_;
    outbox.clear();
    outbox_first_ms = 0;
    last_keyframe_ms = now;
    return;
  }

  if (sf.action == u"dead") {
    // 死亡期间不发移动包；但基线要跟到当前位置，复活后的第一段不能从
    // 死亡前的位置插值过来。
    sent_pos = sf.pos;
    pending_ms = 0;
    last_action = sf.action;
    last_action_index = sf.action_index;
    last_action_animate = sf.action_animate;
    last_flip = sf.flip;
    last_skill = SkillIdValue(sf.skill);
    last_vx = 0.0f;
    last_vy = 0.0f;
    outbox.clear();
    outbox_first_ms = 0;
    return;
  }

  const bool state_changed =
      sf.action != last_action || sf.action_animate != last_action_animate ||
      sf.flip != last_flip || SkillIdValue(sf.skill) != last_skill;
  if (state_changed) {
    pending_ms += frame_ms;
    if (sf.pos.x != sent_pos.x || sf.pos.y != sent_pos.y) {
      // 这段位移发生在旧状态期间，先按旧状态冲出去。
      append_movement(sent_pos.x, sent_pos.y, sf.pos.x, sf.pos.y,
                      static_cast<uint32_t>(pending_ms), last_action,
                      last_action_index, last_action_animate, last_flip,
                      last_vx, last_vy, sf.page, last_skill);
    }
    // 零时长状态元素：远端在队列里到此元素时精确切换动作/朝向。
    append_movement(sf.pos.x, sf.pos.y, sf.pos.x, sf.pos.y, 0, sf.action,
                    sf.action_index, sf.action_animate, sf.flip, self_hspeed_,
                    self_vspeed_, sf.page, SkillIdValue(sf.skill));
    // 动作边界不等待批量窗口：旧状态位移和零时长状态元素同一包立即发出。
    flush_path();
    sent_pos = sf.pos;
    pending_ms = 0;
    last_action = sf.action;
    last_action_index = sf.action_index;
    last_action_animate = sf.action_animate;
    last_flip = sf.flip;
    last_skill = SkillIdValue(sf.skill);
    last_vx = self_hspeed_;
    last_vy = self_vspeed_;
    maybe_send_keyframe();
    return;
  }

  // 动作帧序号会逐帧变化，但不单独触发状态事件；保留上一帧序号，供
  // 下一次动作真正变化时给“旧状态位移”封口。
  last_action_index = sf.action_index;
  last_vx = self_hspeed_;
  last_vy = self_vspeed_;

  const bool moved = sf.pos.x != sent_pos.x || sf.pos.y != sent_pos.y;
  if (!moved) {
    pending_ms = 0;
    if (!outbox.empty() &&
        (outbox.size() >= kMaxMovePathElements ||
         now - outbox_first_ms >= kMovePathFlushMs)) {
      flush_path();
    }
    maybe_send_keyframe();
    return;
  }

  pending_ms += frame_ms;
  if (pending_ms < MIN_SEND_INTERVAL_MS) {
    maybe_send_keyframe();
    return;
  }

  append_movement(sent_pos.x, sent_pos.y, sf.pos.x, sf.pos.y,
                  static_cast<uint32_t>(pending_ms), sf.action,
                  sf.action_index, sf.action_animate, sf.flip, self_hspeed_,
                  self_vspeed_, sf.page, SkillIdValue(sf.skill));
  sent_pos = sf.pos;
  pending_ms = 0;
  // 连续移动时通常两个元素装一包；动作边界走上面的立即 flush。
  if (outbox.size() >= kMaxMovePathElements ||
      now - outbox_first_ms >= kMovePathFlushMs) {
    flush_path();
  }
  maybe_send_keyframe();
}

void CharacterLogicSystem::RunNetworkSyncFace() {
  const auto& sf = CharacterGameInstance::self_;
  auto map_id = SceneSystemInstance::map_id_;
  static std::u16string face;
  static uint64_t seen_generation = 0;
  if (seen_generation != network_sync_generation_) {
    seen_generation = network_sync_generation_;
    face.clear();
  }
  if (face != sf.face.action) {
    if (sf.face.action != u"blink") {
      fbs::FaceT ft;
      ft.face_action = {
          sf.face.action.begin(),
          sf.face.action.end(),
      };
      fbs::ClientCharacterFcT fct;
      fct.map_id = map_id;
      fct.payload = std::make_unique<fbs::FaceT>(ft);
      ClientRequest::SendToHost(fct);
      face = sf.face.action;
    }
  }
}

namespace {

// ClientCharacter 是客户端 -> 服务端的 UDP 一次性请求：丢了服务端就一直是
// 旧角色数据（外观/装备等）。发出后保留同一份 payload/request_id 补发，
// 直到收到 ServerCharacterAck；30s 还收不到就放弃（服务端可能已掉线）。
constexpr uint64_t kCharacterSyncRetryMs = 200;
constexpr uint64_t kCharacterSyncDeadlineMs = 30000;
// ClientCharacterDie 也改成请求-应答：丢失后原样补发，直到收到
// ServerCharacterDieAck；服务端按 request_id 幂等，重复只补 ACK。
constexpr uint64_t kCharacterDieRetryMs = 200;
constexpr uint64_t kCharacterDieDeadlineMs = 30000;

}  // namespace

void CharacterLogicSystem::RunNetworkSyncSelf() {
  const auto& sf = CharacterGameInstance::self_;
  // 攻速（Booster 等）属于角色数据的一部分：变化时自动触发 CharacterT 同步，
  // 否则远程玩家按旧攻速播放你的攻击动画。
  static uint64_t last_id = 0;
  static int8_t last_attack_speed = 0;
  if (last_id != sf.id) {
    last_id = sf.id;
    last_attack_speed = sf.attack_speed;
  } else if (last_attack_speed != sf.attack_speed) {
    last_attack_speed = sf.attack_speed;
    cct_.map_id = SceneSystemInstance::map_id_;
  }

  const uint64_t now = Window::dt_now_;
  if (cct_.map_id != 0) {
    auto c = ServerCharacterInstance::LoadCharactert(sf);
    cct_.payload = std::make_unique<fbs::CharacterT>(std::move(c));
    // 每次真实改动都换新的 request_id：旧的待确认请求被覆盖，迟到的旧 ACK
    // 也不会把新请求的补发停掉。
    cct_.request_id = ClientRequest::NextRequestId();
    cct_pending_map_id_ = cct_.map_id;
    cct_retry_at_ = now + kCharacterSyncRetryMs;
    cct_deadline_ = now + kCharacterSyncDeadlineMs;
    ClientRequest::SendToHost(cct_);
    cct_.map_id = 0;
    return;
  }
  if (cct_.request_id == 0 || cct_.payload == nullptr) {
    return;
  }
  if (now >= cct_deadline_) {
    // 一直收不到回执（服务端掉线等）：停止补发，等下一次角色改动再发新请求。
    cct_.request_id = 0;
    cct_.payload.reset();
    cct_pending_map_id_ = 0;
    cct_retry_at_ = 0;
    cct_deadline_ = 0;
    return;
  }
  if (now >= cct_retry_at_) {
    cct_retry_at_ = now + kCharacterSyncRetryMs;
    // 原样补发同一份 payload 与 request_id；cct_.map_id 只是“待发送”标记，
    // 发完立刻恢复 0，避免下一帧又当成新改动。
    cct_.map_id = cct_pending_map_id_;
    ClientRequest::SendToHost(cct_);
    cct_.map_id = 0;
  }
}

void CharacterLogicSystem::RunNetworkSyncHp() {
  auto sf_hp = CharacterStatGameInstance::GetHp();
  if (self_hp_synced_ != sf_hp) {
    fbs::StateT st;
    st.state = fbs::StateEnum_HP;
    st.val = sf_hp;
    ccs_.payload.push_back(std::make_unique<fbs::StateT>(st));
    self_hp_synced_ = sf_hp;
  }
}

void CharacterLogicSystem::RunNetworkSyncMaxHp() {
  auto sf_max_hp = CharacterStatGameInstance::GetHpMax();
  if (self_max_hp_synced_ != sf_max_hp) {
    fbs::StateT st;
    st.state = fbs::StateEnum_MAX_HP;
    st.val = sf_max_hp;
    ccs_.payload.push_back(std::make_unique<fbs::StateT>(st));
    self_max_hp_synced_ = sf_max_hp;
  }
}

void CharacterLogicSystem::QueueFullStateSync() {
  auto& sf = CharacterGameInstance::self_;
  const int32_t hp = CharacterStatGameInstance::GetHp();
  const int32_t max_hp = CharacterStatGameInstance::GetHpMax();
  auto push = [](fbs::StateEnum type, int64_t val, int64_t sub_val) {
    fbs::StateT st;
    st.state = type;
    st.val = val;
    st.sub_val = sub_val;
    ccs_.payload.push_back(std::make_unique<fbs::StateT>(st));
  };
  // 服务端给新 client 建记录时（重新登录/切角色/心跳超时后重新进图）用的
  // Character 数据不带 states；而增量同步在数值没变时不会再发。进图时无条件
  // 补发一次，避免服务端角色 states 一直是空的（组队血条显示 0、后进图玩家
  // 看不到已存在的 buff/椅子/坐骑）。
  push(fbs::StateEnum_HP, hp, 0);
  push(fbs::StateEnum_MAX_HP, max_hp, 0);
  self_hp_synced_ = hp;
  self_max_hp_synced_ = max_hp;
  // 椅子 / 坐骑是常驻外观状态（BUFF_ITEM），一并补发；服务端 HandleSaveState
  // 对相同的 state+val 会先移除再写入，不会重复叠加。
  auto push_item_state = [](const std::u16string& id) {
    if (id.empty()) {
      return;
    }
    try {
      fbs::StateT st;
      st.state = fbs::StateEnum_BUFF_ITEM;
      st.val = std::stoi(std::string{id.begin(), id.end()});
      st.sub_val = 1;
      ccs_.payload.push_back(std::make_unique<fbs::StateT>(st));
    } catch (...) {
    }
  };
  if (sf.chair.has_value()) {
    push_item_state(sf.chair->id);
  }
  push_item_state(sf.mount_item);
}

void CharacterLogicSystem::ResetNetworkSyncState() {
  ++network_sync_generation_;
  // 换图后旧 map_id 的 ClientCharacter 重发已经不该再落到旧场景。如果还有
  // 未确认（或还没发出去）的角色数据，按新图重新排一次；新的 request_id
  // 会让旧请求的迟到 ACK 失效。
  if (cct_.map_id != 0 || cct_.request_id != 0) {
    cct_.map_id = SceneSystemInstance::map_id_;
    cct_.request_id = 0;
    cct_.payload.reset();
    cct_pending_map_id_ = 0;
    cct_retry_at_ = 0;
    cct_deadline_ = 0;
  }
  // 换图/复活后旧地图的死亡请求不再补发；新的死亡会分配新的请求号。
  death_request_.map_id = 0;
  death_request_.request_id = 0;
  death_request_.payload.reset();
  death_retry_at_ = 0;
  death_deadline_ = 0;
}

void CharacterLogicSystem::HandleCharacterSyncAck(uint32_t map_id,
                                                   uint64_t request_id) {
  // 只认当前待确认请求号的回执；旧请求的迟到 ACK 不能停掉新请求。
  if (request_id == 0 || cct_.request_id != request_id ||
      cct_pending_map_id_ != map_id) {
    return;
  }
  cct_.request_id = 0;
  cct_.payload.reset();
  cct_pending_map_id_ = 0;
  cct_retry_at_ = 0;
  cct_deadline_ = 0;
}

void CharacterLogicSystem::HandleCharacterDieAck(uint32_t map_id,
                                                 uint64_t request_id) {
  // 只认当前待确认的死亡请求号；旧请求的迟到 ACK 不能停掉新请求。
  if (request_id == 0 || death_request_.request_id != request_id ||
      death_request_.map_id != map_id) {
    return;
  }
  death_request_.map_id = 0;
  death_request_.request_id = 0;
  death_request_.payload.reset();
  death_retry_at_ = 0;
  death_deadline_ = 0;
}

void CharacterLogicSystem::ClearCharacterSync() {
  cct_.map_id = 0;
  cct_.request_id = 0;
  cct_.payload.reset();
  cct_pending_map_id_ = 0;
  cct_retry_at_ = 0;
  cct_deadline_ = 0;
  death_request_.map_id = 0;
  death_request_.request_id = 0;
  death_request_.payload.reset();
  death_retry_at_ = 0;
  death_deadline_ = 0;
}

void CharacterLogicSystem::RunNetworkSync() {
  RunNetworkDieRetry();
  // 动作/朝向已经并进 Movement 路径；这里只调度位置状态、角色数据和脸部同步。
  RunNetworkSyncPos();
  RunNetworkSyncSelf();
  RunNetworkSyncHp();
  RunNetworkSyncMaxHp();
  RunNetworkSyncState();
  static uint64_t time = 0;
  // 节流：频率限制
  if (Window::dt_now_ - time <= MIN_SEND_INTERVAL_MS) {
    return;
  }
  time = Window::dt_now_;
  RunNetworkSyncFace();
}

void CharacterLogicSystem::RunNetworkDieSync(GameCharacter& g_character) {
  fbs::DieT d;
  d.x = g_character.pos.x;
  d.y = g_character.pos.y;
  death_request_.map_id = SceneSystemInstance::map_id_;
  death_request_.request_id = ClientRequest::NextRequestId();
  death_request_.payload = std::make_unique<fbs::DieT>(d);
  const uint64_t now = Window::dt_now_;
  death_retry_at_ = now + kCharacterDieRetryMs;
  death_deadline_ = now + kCharacterDieDeadlineMs;
  ClientRequest::SendToHost(death_request_);
  return;
}

void CharacterLogicSystem::RunNetworkDieRetry() {
  if (death_request_.request_id == 0 || death_request_.payload == nullptr) {
    return;
  }
  const uint64_t now = Window::dt_now_;
  if (now >= death_deadline_) {
    // 一直收不到回执（服务端掉线等）：停止补发，等下一次死亡再发新请求。
    death_request_.map_id = 0;
    death_request_.request_id = 0;
    death_request_.payload.reset();
    death_retry_at_ = 0;
    death_deadline_ = 0;
    return;
  }
  if (now >= death_retry_at_) {
    death_retry_at_ = now + kCharacterDieRetryMs;
    // 原样补发同一份坐标和 request_id；服务端已经收到时只补 ACK。
    ClientRequest::SendToHost(death_request_);
  }
}

CharacterLogicSystem::ActionEnum CharacterLogicSystem::LoadActionType(
    GameCharacter& g_character) {
  const static std::flat_map<std::u16string, ActionEnum> MapName = {
      {u"stand1", ActionEnum::kStand},    {u"stand2", ActionEnum::kStand},
      {u"alert", ActionEnum::kAlert},     {u"walk1", ActionEnum::kWalk},
      {u"walk2", ActionEnum::kWalk},      {u"prone", ActionEnum::kProne},
      {u"jump", ActionEnum::kJump},       {u"ladder", ActionEnum::kClimb},
      {u"rope", ActionEnum::kClimb},      {u"proneStab", ActionEnum::kAttack},
      {u"stabO1", ActionEnum::kAttack},   {u"stabO2", ActionEnum::kAttack},
      {u"swingO1", ActionEnum::kAttack},  {u"swingO2", ActionEnum::kAttack},
      {u"swingO3", ActionEnum::kAttack},  {u"stabT1", ActionEnum::kAttack},
      {u"swingP1", ActionEnum::kAttack},  {u"shoot1", ActionEnum::kAttack},
      {u"shoot2", ActionEnum::kAttack},   {u"shootF", ActionEnum::kAttack},
      {u"swingT1", ActionEnum::kAttack},  {u"swingT2", ActionEnum::kAttack},
      {u"swingT3", ActionEnum::kAttack},  {u"shot", ActionEnum::kAttack},
      {u"stabT2", ActionEnum::kAttack},   {u"dead", ActionEnum::kDead},
      {u"alert2", ActionEnum::kSkill},    {u"alert3", ActionEnum::kSkill},
      {u"alert4", ActionEnum::kSkill},    {u"alert5", ActionEnum::kSkill},
      {u"assaulter", ActionEnum::kSkill}, {u"avenger", ActionEnum::kSkill},
      {u"burster1", ActionEnum::kSkill},  {u"burster2", ActionEnum::kSkill},
      {u"craft", ActionEnum::kSkill},     {u"crawl", ActionEnum::kSkill},
      {u"ladder2", ActionEnum::kSkill},   {u"magic1", ActionEnum::kSkill},
      {u"magic2", ActionEnum::kSkill},    {u"magic3", ActionEnum::kSkill},
      {u"prone2", ActionEnum::kSkill},    {u"rope2", ActionEnum::kSkill},
      {u"savage", ActionEnum::kSkill},    {u"shoot6", ActionEnum::kSkill},
      {u"shootDb1", ActionEnum::kSkill},  {u"shotC1", ActionEnum::kSkill},
      {u"sit", ActionEnum::kSit},         {u"fly", ActionEnum::kSkill},
      {u"rushO", ActionEnum::kSkill},     {u"rush", ActionEnum::kSkill},
      {u"rushT", ActionEnum::kSkill},     {u"evasionStep", ActionEnum::kSkill},
      {u"windStep", ActionEnum::kSkill},  {u"heal", ActionEnum::kSkill},
      {u"blink", ActionEnum::kSkill},     {u"swingP2", ActionEnum::kAttack},
      {u"swingOF", ActionEnum::kAttack},  {u"swingTF", ActionEnum::kAttack},
      {u"swingPF", ActionEnum::kAttack},  {u"stabOF", ActionEnum::kAttack},
      {u"stabTF", ActionEnum::kAttack},
  };
  // 空/未知 action（刚进游戏、换图或数据里没有的动作名）按站立处理，
  // 避免 flat_map::at 抛异常导致进程 abort。
  auto action_it = MapName.find(g_character.action);
  if (action_it == MapName.end()) {
    return ActionEnum::kStand;
  }
  auto action = action_it->second;
  if (action == ActionEnum::kDead) {
    return action;
  }
  if (g_character.skill.has_value()) {
    if (action != ActionEnum::kSkill) {
      return action;
    }
    return ActionEnum::kSkill;
  }
  return action;
};

std::optional<GameTomb> CharacterLogicSystem::MakeTomb(float x, float y,
                                                       bool landed) {
  const auto [landing, shown] = FindTombLanding(x, y);
  if (!shown) {
    return std::nullopt;
  }
  GameTomb t{};
  t.ani_type = landed ? u"land" : u"fall";
  // landed 时直接停在落点，否则从落点正上方 FALL_HEIGHT 开始落。
  t.pos = landed ? landing
                 : SDL_FPoint{landing.x, landing.y - kTombFallHeight};
  t.b = landing;
  return t;
}

void CharacterLogicSystem::RunTomb(GameCharacter& g_character) {
  if (!g_character.tomb.has_value()) {
    return;
  }
  auto& tomb = g_character.tomb.value();
  // maplegd Tombstone._show：落点正上方 600 px 线性落到落点，耗时 880 ms
  // （600 / 880 px 每毫秒），到点后停在落点。
  tomb.pos.y += Window::delta_time_ * (kTombFallHeight / kTombFallMs);
  tomb.pos.y = std::min(tomb.b.y, tomb.pos.y);
  tomb.ani_time += Window::delta_time_;
  auto node = WzResource::effect_->find(u"Tomb.img/" + tomb.ani_type);
  auto texture_node = node->get_child(std::to_string(tomb.ani_index));
  if (texture_node->type == wz::Type::UOL) {
    texture_node =
        static_cast<wz::Property<wz::WzUOL>*>(texture_node)->get_uol();
  }
  auto delay =
      static_cast<wz::Property<int>*>(texture_node->get_child(u"delay"))->get();
  if (tomb.ani_time >= delay) {
    tomb.ani_time = 0;
    tomb.ani_index += 1;
    if (tomb.ani_index >= node->children_count()) {
      if (tomb.ani_type == u"fall") {
        tomb.ani_type = u"land";
      }
      tomb.ani_index = 0;
    }
  }

  const float velocity = 0.05f;  // 角速度
  const float radius = 10.0f;    // 半径
  g_character.pos.x = tomb.b.x + radius * std::cos(tomb.rotation);
  g_character.pos.y = tomb.b.y - 10 + radius * std::sin(tomb.rotation);
  tomb.rotation += velocity;
  if (tomb.rotation >= 2 * std::numbers::pi) {
    tomb.rotation -= 2 * std::numbers::pi;  // 保持角度在 [0, 2π) 范围内
  }
  return;
}

void CharacterLogicSystem::RunAnimateChair(GameCharacter& g_character) {
  if (!g_character.chair.has_value()) {
    return;
  }
  auto chair_id = g_character.chair->id;
}

void CharacterLogicSystem::RunStateMachine() {
  auto& g_character = CharacterGameInstance::self_;
  // 落地后重置二段跳状态：无论从哪条路径落地（跳跃下落、走落、被击退），
  // 只要脚踩在 foothold 上就允许下一次二段跳。
  if (self_fh_ != 0) {
    self_two_jump_cooldown_ = 0;
    // 二段跳技能自身的施放冷却也要一起清掉，落地即恢复可用。
    auto& skis = SkillGameInstance::Skis();
    for (const char16_t* id : {u"4111005", u"4211005"}) {
      if (auto it = skis.find(id); it != skis.end()) {
        it->second.cd = 0;
      }
    }
  }
  if (CraftUiSystem::Crafting()) {
    // 制作期间屏蔽移动、跳跃、攻击、技能和使用物品等动作。
    character_action_input_.clear();
    character_skill_input_.clear();
    character_item_input_.clear();
    self_hspeed_ = 0;
    self_vspeed_ = 0;

    const auto craft_action =
        (CharacterGameInstance::bone_data_.contains(u"craft") ||
         CharacterGameInstance::extern_action_.contains(u"craft"))
            ? u"craft"
            : u"alert";
    if (g_character.action != craft_action) {
      g_character.action = craft_action;
      g_character.action_index = 0;
      g_character.action_time = 0;
      g_character.action_step = 1;
      g_character.action_animate = true;
      g_character.skill = std::nullopt;
    }
    RunFace(g_character);
    RunFaceAnimate(g_character);
    RunAnimate(g_character);
    RunNetworkSync();
    return;
  }
  auto o_character = g_character;

  // 095 CVecCtrl::IsSwimming：在游泳地图的水域内切换到游泳状态，
  // 不参与落脚点碰撞，离开水面后恢复普通下落。
  // 角色骨骼没有 swim 动作，095/本数据包都用 fly 动作表现水中/飞行姿态。
  if (MapInfoGameInstance::IsSwimming(SceneSystemInstance::map_id_,
                                      g_character.pos)) {
    RunFace(g_character);
    RunFaceAnimate(g_character);
    RunSwim(g_character);
    RunAnimate(g_character);
    RunNetworkSync();
    return;
  }

  // 095 飞行状态：仅在飞行地图且骑乘时启用（数据驱动的飞行技能可复用）。
  if (MapInfoGameInstance::IsFlyingMap(SceneSystemInstance::map_id_) &&
      !g_character.mount.empty()) {
    RunFace(g_character);
    RunFaceAnimate(g_character);
    RunFly(g_character);
    RunAnimate(g_character);
    RunNetworkSync();
    return;
  }
  if (self_fly_) {
    self_fly_ = false;
    self_fh_ = 0;
    self_vspeed_ = 0;
    RunAction(g_character, u"jump");
  }
  if (self_swim_) {
    self_swim_ = false;
    self_fh_ = 0;
    self_vspeed_ = 0;
    RunAction(g_character, u"jump");
  }

  RunItem(g_character);
  auto g_action = LoadActionType(g_character);
  RunFace(g_character);
  RunFaceAnimate(g_character);
  switch (g_action) {
    case ActionEnum::kStand:
    case ActionEnum::kAlert:
    case ActionEnum::kWalk: {
      RunAnimate(g_character);
      RunFlip(g_character);
      RunPick(g_character);
      if (RunHarvest(g_character)) {
        break;
      }
      if (RunClimb(g_character)) {
        break;
      }
      if (RunSeat(g_character)) {
        break;
      }
      if (RunProne(g_character)) {
        break;
      }
      // 跳跃要优先于移动判定：在斜坡/落脚点边缘，RunWalk 可能返回 false
      // （WalkFh 判定"走出落脚点"），旧顺序会直接切到 jump 动作并吞掉这次
      // 跳跃输入，表现为"在斜坡上移动时有时跳不起来"。
      if (RunJump(g_character)) {
        break;
      }
      if (!RunWalk(g_character)) {
        RunAction(g_character, u"jump");
        break;
      }
      if (RunAttack(g_character)) {
        break;
      }
      if (RunSkill(g_character)) {
        break;
      }
      if (RunPortal(g_character)) {
        break;
      }
      RunJump(g_character);
      break;
    }
    case ActionEnum::kProne: {
      RunFlip(g_character);
      RunPick(g_character);
      if (!RunProne(g_character)) {
        RunStandAction(g_character);
      }
      if (RunJump(g_character)) {
        break;
      }
      if (RunClimb(g_character)) {
        break;
      }
      if (RunAttack(g_character)) {
        break;
      }
      if (RunSkill(g_character)) {
        break;
      }
      if (RunPortal(g_character)) {
        break;
      }
      break;
    }
    case ActionEnum::kJump: {
      RunFlip(g_character);
      bool hard_landing = false;
      if (!RunFall(g_character, &hard_landing)) {
        // 刚落地后，瞬间动作不一定是stand，需要再进行一次状态机
        RunStandAction(g_character);
        RunStateMachine();
        break;
      }
      if (hard_landing) {
        // 坠落伤害已经把动作设为受击 jump、清空 foothold 并设置好面向方向
        // 击退速度；不要在本帧继续执行攻击/技能/跳跃/传送输入。
        break;
      }
      if (RunAttack(g_character)) {
        break;
      }
      if (RunSkill(g_character)) {
        break;
      }
      if (RunClimb(g_character)) {
        break;
      }
      if (RunPortal(g_character)) {
        break;
      }
      if (RunJump(g_character)) {
        break;
      }
      break;
    }
    case ActionEnum::kClimb: {
      RunAnimate(g_character);
      RunFlip(g_character);
      if (RunJump(g_character)) {
        break;
      }
      if (!RunClimbing(g_character)) {
        RunAction(g_character, u"jump");
      }
      if (RunPortal(g_character)) {
        break;
      }
      if (RunSkill(g_character)) {
        break;
      }
      break;
    }
    case ActionEnum::kSit: {
      // 地图座位（SeatGameInstance）：坐着时由 RunSeat 处理起身。
      if (self_seat_.has_value()) {
        RunSeat(g_character);
        break;
      }
      if (!RunSitting(g_character)) {
        RunStateMachine();
      }
      break;
    }
    case ActionEnum::kSkill:
    case ActionEnum::kAttack: {
      // 绳/梯上的施法姿势（ladder2/rope2）：人留在绳上、不坠落，动作播完
      // 回到 ladder / rope（maplegd 的 buff 在绳上施法）。
      if (self_lr_ != 0 && IsClimbCastAction(g_character.action)) {
        if (RunAnimate(g_character)) {
          RunClimbAction(g_character);
        }
        break;
      }
      bool hard_landing = false;
      bool fall = RunFall(g_character, &hard_landing);
      if (hard_landing) {
        // 落地重伤已扣血并施加击退；正播的一次性攻击/技能动作按照
        // maplegd 的 avatar.is_playing_once 语义继续播完，不能在这里清掉 skill。
        break;
      }
      if (RunAnimate(g_character)) {
        // 冷却
        self_flip_cooldown_ = Window::dt_now_ + 33;
        self_attack_cooldown_ = Window::dt_now_ + 33;
        if (!fall) {
          // 落地
          self_vspeed_ = 0;
          self_hspeed_ = 0;
          RunStandAction(g_character);
        } else {
          RunAction(g_character, u"jump");
        }
        g_character.skill = std::nullopt;
        RunNetworkSync();
        RunStateMachine();
      }
      break;
    }
    case ActionEnum::kDead: {
      RunTomb(g_character);
      break;
    }
    default: {
      std::abort();
    }
  }
  RunNetworkSync();
}

void CharacterLogicSystem::RunOthersMv() {
  // 允许约两个 33ms 分段的平滑缓冲；积压超过它（比如对方进图加载期间，
  // 本客户端还没处理完场景快照，却已经排队了对方整整一段历史）就合并成
  // 一段从当前位置到最新目标的追帧。
  constexpr double kMaxMoveBacklogMs = 120.0;
  constexpr uint32_t kMoveCatchUpMs = 80;
  constexpr double kMoveBufferMs = 60.0;

  for (auto& c : CharacterGameInstance::others_ | std::views::values) {
    auto& mvs = c.mvs;

    auto apply_move_state = [&c](const fbs::MovementT& mv) {
      ServerCharacterInstance::ApplyServerMoveState(c, mv);
    };
    // time=0 是动作/朝向状态元素，不是位移：即使还没攒够缓冲时间、
    // 或者本帧的移动时间已经用完，也要马上在当前位置应用。
    auto drain_state_events = [&]() {
      while (!mvs.empty() && mvs.front().time == 0) {
        const auto& mv = mvs.front();
        c.g_character.pos.x = mv.x2;
        c.g_character.pos.y = mv.y2;
        c.g_character.page = mv.page;
        apply_move_state(mv);
        c.move_elapsed_ms = 0.0;
        c.move_vx = mv.vx;
        c.move_vy = mv.vy;
        mvs.erase(mvs.begin());
      }
    };

    if (!mvs.empty()) {
      double backlog_ms = 0.0;
      for (size_t i = 0; i < mvs.size(); ++i) {
        double remain_ms = static_cast<double>(mvs[i].time);
        if (i == 0) {
          remain_ms -= c.move_elapsed_ms;
        }
        backlog_ms += std::max(remain_ms, 0.0);
      }
      if (backlog_ms > kMaxMoveBacklogMs) {
        auto first_state = mvs.front();
        const auto latest = mvs.back();
        auto& pos = c.g_character.pos;
        mvs.clear();
        c.move_elapsed_ms = 0.0;
        if (pos.x != latest.x2 || pos.y != latest.y2) {
          fbs::MovementT catch_up;
          catch_up.x1 = pos.x;
          catch_up.y1 = pos.y;
          catch_up.x2 = latest.x2;
          catch_up.y2 = latest.y2;
          catch_up.time = kMoveCatchUpMs;
          catch_up.page = latest.page;
          // 被压缩的区间从 first_state 开始，期间先保持起始状态。
          catch_up.action = std::move(first_state.action);
          catch_up.action_index = first_state.action_index;
          catch_up.action_animate = first_state.action_animate;
          catch_up.flip = first_state.flip;
          catch_up.skill = first_state.skill;
          catch_up.vx = latest.vx;
          catch_up.vy = latest.vy;
          mvs.push_back(catch_up);
        } else {
          c.g_character.page = latest.page;
        }
        // 追帧到达最新位置后，用零时长元素补上最新状态。
        fbs::MovementT tail;
        tail.x1 = latest.x2;
        tail.y1 = latest.y2;
        tail.x2 = latest.x2;
        tail.y2 = latest.y2;
        tail.time = 0;
        tail.page = latest.page;
        tail.action = latest.action;
        tail.action_index = latest.action_index;
        tail.action_animate = latest.action_animate;
        tail.flip = latest.flip;
        tail.skill = latest.skill;
        tail.vx = latest.vx;
        tail.vy = latest.vy;
        mvs.push_back(std::move(tail));
      }
    }

    drain_state_events();

    if (mvs.empty()) {
      c.move_elapsed_ms = 0.0;
      c.move_wait_ms = 0.0;
      c.move_started = false;
      continue;
    }

    if (!c.move_started) {
      double buffered_ms = 0.0;
      for (const auto& queued : mvs) {
        buffered_ms += static_cast<double>(queued.time);
      }
      c.move_wait_ms += static_cast<double>(std::max(Window::delta_time_, 0));
      if (buffered_ms >= kMoveBufferMs || c.move_wait_ms >= kMoveBufferMs) {
        c.move_started = true;
        c.move_wait_ms = 0.0;
      }
    }

    if (c.move_started) {
      double budget_ms =
          static_cast<double>(std::max(Window::delta_time_, 0));
      // 一帧的时间可以跨过多个分段；到分段边界后剩余的毫秒继续走下一段，
      // 这样 34ms 的分段在 60Hz 下不会因为取整被拖成 50ms。
      while (budget_ms > 0.0 && !mvs.empty()) {
        auto& mv = mvs.front();
        if (mv.time == 0) {
          c.g_character.pos.x = mv.x2;
          c.g_character.pos.y = mv.y2;
          c.g_character.page = mv.page;
          apply_move_state(mv);
          c.move_elapsed_ms = 0.0;
          c.move_vx = mv.vx;
          c.move_vy = mv.vy;
          mvs.erase(mvs.begin());
          continue;
        }
        if (c.move_elapsed_ms == 0.0) {
          // 元素携带的是本段生效的状态；从实际显示位置起步，不用可能
          // 落后于场景快照的 x1。
          apply_move_state(mv);
          mv.x1 = c.g_character.pos.x;
          mv.y1 = c.g_character.pos.y;
        }
        const double duration_ms = static_cast<double>(mv.time);
        const double remain_ms = duration_ms - c.move_elapsed_ms;
        if (remain_ms <= 0.0) {
          c.g_character.pos.x = mv.x2;
          c.g_character.pos.y = mv.y2;
          c.g_character.page = mv.page;
          c.move_elapsed_ms = 0.0;
          c.move_vx = mv.vx;
          c.move_vy = mv.vy;
          mvs.erase(mvs.begin());
          continue;
        }
        if (budget_ms < remain_ms) {
          c.move_elapsed_ms += budget_ms;
          // 095 CMovePath 的 Hermite 混合：上一段终点速度作为起点速度，
          // 本段 vx/vy 作为终点速度。以秒为单位的端点切线长度是 v*时长。
          const float t = static_cast<float>(c.move_elapsed_ms / duration_ms);
          const float t2 = t * t;
          const float t3 = t2 * t;
          const float h00 = 2.0f * t3 - 3.0f * t2 + 1.0f;
          const float h10 = t3 - 2.0f * t2 + t;
          const float h01 = -2.0f * t3 + 3.0f * t2;
          const float h11 = t3 - t2;
          const float duration_s = static_cast<float>(duration_ms / 1000.0);
          c.g_character.pos.x =
              h00 * mv.x1 + h10 * c.move_vx * duration_s + h01 * mv.x2 +
              h11 * mv.vx * duration_s;
          c.g_character.pos.y =
              h00 * mv.y1 + h10 * c.move_vy * duration_s + h01 * mv.y2 +
              h11 * mv.vy * duration_s;
          c.g_character.page = mv.page;
          budget_ms = 0.0;
        } else {
          budget_ms -= remain_ms;
          c.g_character.pos.x = mv.x2;
          c.g_character.pos.y = mv.y2;
          c.g_character.page = mv.page;
          c.move_elapsed_ms = 0.0;
          c.move_vx = mv.vx;
          c.move_vy = mv.vy;
          mvs.erase(mvs.begin());
          // 时间刚好用尽时，后面的零时长状态元素仍必须在同一帧应用，
          // 否则落地那一帧会停在 ground + jump 的姿势。
          drain_state_events();
        }
      }
      drain_state_events();
    }

    if (mvs.empty()) {
      c.move_elapsed_ms = 0.0;
      c.move_wait_ms = 0.0;
      c.move_started = false;
    }
  }
}

void CharacterLogicSystem::RunOthersStateMachine() {
  for (auto& c : CharacterGameInstance::others_ | std::views::values) {
    auto& g_character = c.g_character;
    RunFaceAnimate(g_character);
    auto g_action = LoadActionType(g_character);
    // skill 现在跟 action 同段走 Movement.skill（ApplyServerMoveState），
    // 不再靠独立 ServerCharacterSkill 包与动作抢先后：动作不是攻击/技能时
    // 直接清 skill（无动作技能如 Teleport 走这里，不会再残留）。
    if (g_action != ActionEnum::kAttack && g_action != ActionEnum::kSkill) {
      g_character.skill = std::nullopt;
    }
    switch (g_action) {
      case ActionEnum::kStand:
      case ActionEnum::kAlert:
      case ActionEnum::kWalk:
      case ActionEnum::kClimb: {
        RunAnimate(g_character);
        break;
      }
      case ActionEnum::kAttack:
      case ActionEnum::kSkill: {
        auto action_index = g_character.action_index;
        auto action_time = g_character.action_time;
        if (RunAnimate(g_character)) {
          g_character.skill = std::nullopt;
          // 一次性动作,但是不知道后续是什么动作,保留动作
          g_character.action_index = action_index;
          g_character.action_time = action_time;
          g_character.action_animate = false;
        } else {
          g_character.action_animate = true;
        }
        break;
      }
      case ActionEnum::kDead: {
        RunTomb(g_character);
        break;
      }
      case ActionEnum::kSit: {
        RunAnimateChair(g_character);
        break;
      }
      default: {
        break;
      }
    }
  }
}

void CharacterLogicSystem::RunOthers() {
  RunOthersMv();
  // 先应用收到的 MovePath（可能切换动作），再推进动作动画。否则命令包和携带
  // 新动作的 MovePath 同批到达时，本帧会先按旧动作跑一次动画，新动作要晚一帧
  // 才开始，弹道等按动作起点算的延迟就会和动作错开一帧。
  RunOthersStateMachine();
}

void CharacterLogicSystem::RunColor() {
  auto g_character = &CharacterGameInstance::self_;
  auto cooldown = CharacterLogicSystem::self_invincible_cooldown_;
  if (cooldown >= Window::dt_now_) {
    auto delta = cooldown - Window::dt_now_;
    bool dark = (delta % 200) > 100;
    Uint8 color = dark ? 128 : 255;
    g_character->color = {color, color, color, 255};
  } else {
    g_character->color = {255, 255, 255, 255};
  }
}

// 人物状态机
bool CharacterLogicSystem::Run() {
  // 音效距离衰减以本地角色为听点（maplegd Sfx.get_listener）。
  AudioGameInstance::SetListener(CharacterGameInstance::self_.pos);
  RunOthers();
  RunStateMachine();
  RunRecovery(CharacterGameInstance::self_);

  // 地图附加规则（095 服务端字段，本地数据驱动）：
  // decHP 每 10 秒扣血；timeLimit 到期后强制返回 forcedReturn/returnMap。
  const auto map_id = SceneSystemInstance::map_id_;
  const auto now = Window::dt_now_;
  static uint32_t dec_hp_map = 0;
  static uint64_t dec_hp_time = 0;
  if (map_id != dec_hp_map) {
    dec_hp_map = map_id;
    dec_hp_time = now + 10000;
  }
  if (auto dec_hp = MapInfoGameInstance::LoadDecHP(map_id);
      dec_hp > 0 && now >= dec_hp_time) {
    dec_hp_time = now + 10000;
    auto hp = CharacterStatGameInstance::GetHp();
    auto new_hp = std::max(0, hp - dec_hp);
    if (new_hp < hp) {
      CharacterStatGameInstance::SetHp(new_hp);
      auto& self = CharacterGameInstance::self_;
      fbs::AttackT at;
      at.x = self.pos.x;
      at.y = self.pos.y - 30;
      // 人物受伤统一用紫色数字。
      at.type = static_cast<uint8_t>(DamageData::DamageColor::kPurple);
      at.num = static_cast<uint64_t>(hp - new_hp);
      ServerMobInstance::HandleSAttack(0, at);
      // 广播给同地图其他玩家。
      fbs::ClientMobAttackT cma;
      cma.map_id = SceneSystemInstance::map_id_;
      cma.payload = std::make_unique<fbs::AttackT>(at);
      ClientRequest::SendToHost(cma);
      if (new_hp == 0) {
        RunDieAction(self);
      }
    }
  }

  static uint32_t tl_map = 0;
  static uint64_t tl_end = 0;
  if (map_id != tl_map) {
    tl_map = map_id;
    auto limit = MapInfoGameInstance::LoadTimeLimit(map_id);
    tl_end = limit != 0 ? now + static_cast<uint64_t>(limit) * 1000 : 0;
  }
  if (tl_end != 0 && now >= tl_end) {
    tl_end = 0;
    auto target = MapInfoGameInstance::LoadForcedReturn(map_id);
    if (target == 0) {
      target = MapInfoGameInstance::LoadReturnMap(map_id);
    }
    if (target != 0 && target != map_id) {
      SceneSystemInstance::EnterPrepare(target, u"sp", 0);
    }
  }

  RunColor();
  // 怪物/技能挂的 debuff：持续伤害（中毒/灼烧）。
  RunDebuffDamage();
  // 角色状态（怪物技能等挂的 debuff）到期清理
  std::erase_if(CharacterGameInstance::self_.debuffs, [](const auto& kv) {
    return kv.second.destroy != 0 && kv.second.destroy <= Window::dt_time_;
  });
  for (auto& c : CharacterGameInstance::others_ | std::views::values) {
    std::erase_if(c.g_character.debuffs, [](const auto& kv) {
      return kv.second.destroy != 0 && kv.second.destroy <= Window::dt_time_;
    });
  }
  return true;
}

void CharacterLogicSystem::RunDebuffDamage() {
  auto& sf = CharacterGameInstance::self_;
  if (sf.action == u"dead") {
    self_poison_next_ = 0;
    self_burn_next_ = 0;
    return;
  }
  const auto now = Window::dt_now_;
  const auto now_ms = Window::dt_time_;

  // 095 CMob::Update：中毒每 1000ms 扣一次 nPoison；灼烧按 2000ms 结算。
  // 持续伤害不吃受击无敌期，也不触发受击动作/击退。
  const auto tick = [&](GameDebuff::DebuffType type, uint64_t interval,
                        uint64_t& next, bool floor_one) {
    auto it = sf.debuffs.find(type);
    if (it == sf.debuffs.end()) {
      next = 0;
      return;
    }
    const auto& db = it->second;
    if (db.destroy != 0 && db.destroy <= now_ms) {
      next = 0;
      return;
    }
    if (next == 0) {
      next = now + interval;
      return;
    }
    if (now < next) {
      return;
    }
    next = now + interval;

    const auto damage = std::max<int32_t>(1, static_cast<int32_t>(db.val));
    const auto hp = CharacterStatGameInstance::GetHp();
    // maplegd _drain_poison：中毒每 1000ms 扣 n HP，但不会低于 1 HP（不会毒死）。
    if (floor_one && hp <= 1) {
      return;
    }
    const auto new_hp = std::max<int32_t>(floor_one ? 1 : 0, hp - damage);
    if (new_hp >= hp) {
      return;
    }
    CharacterStatGameInstance::SetHp(new_hp);

    fbs::AttackT at;
    at.x = sf.pos.x;
    at.y = sf.pos.y - 30;
    // 人物受伤统一用紫色数字。
    at.type = static_cast<uint8_t>(DamageData::DamageColor::kPurple);
    at.num = static_cast<uint64_t>(hp - new_hp);
    ServerMobInstance::HandleSAttack(0, at);

    // 广播给同地图其他玩家（服务端 HandleAttack 转发）。
    fbs::ClientMobAttackT cma;
    cma.map_id = SceneSystemInstance::map_id_;
    cma.payload = std::make_unique<fbs::AttackT>(at);
    ClientRequest::SendToHost(cma);

    if (new_hp == 0) {
      RunDieAction(sf);
    }
  };

  tick(GameDebuff::DebuffType::kPoison, 1000, self_poison_next_, true);
  tick(GameDebuff::DebuffType::kBurn, 2000, self_burn_next_, false);
}

void CharacterLogicSystem::RunDieAction(GameCharacter& g_character) {
  RunAction(g_character, u"dead");

  // 095 playerDead：死亡瞬间取消全部技能效果并驱散 debuff
  //（cancelAllBuffs + dispelDebuffs；原来在复活按钮里的技能结束提前到这里）。
  {
    auto& v = SkillGameInstance::ski_;
    std::vector<std::function<void()>> ends;
    for (const auto& sk : v) {
      ends.push_back(sk.end);
    }
    for (auto fn : ends) {
      fn();
    }
    g_character.debuffs.clear();
  }

  // 095 playerDead：非初心者死亡扣经验——城里 1%，野外 LUK<50 扣 10%、
  // LUK>=50 扣 5%（基数 = 升本级所需经验，HeavenMS XPdummy /100|/10|/20，
  // 只扣到当前经验为止）；安全护符本地无道具数据不做；
  // fieldLimit 0x80000（NO_EXP_DECREASE）地图免疫。
  {
    const auto& job = CharacterGameInstance::self_.job;
    const bool beginner = job.empty() || job == u"0" || job == u"000";
    const auto map_id = SceneSystemInstance::map_id_;
    if (!beginner &&
        (MapInfoGameInstance::LoadFieldLimit(map_id) & 0x80000) == 0) {
      const auto exp_max = CharacterStatGameInstance::GetExpMax();
      uint64_t loss = exp_max / 20;
      if (MapInfoGameInstance::LoadIsTown(map_id)) {
        loss = exp_max / 100;
      } else if (CharacterStatGameInstance::GetLukPoint() < 50) {
        loss = exp_max / 10;
      }
      loss = std::min(loss, CharacterStatGameInstance::GetExp());
      CharacterStatGameInstance::LoseExp(static_cast<uint32_t>(loss));
    }
  }

  if (self_fh_ == 0 || self_lr_ == 0) {
    auto o_character = g_character;
    // 空中
    self_hspeed_ = 0;
    self_vspeed_ = CharacterStatGameInstance::GetVspeedMax();
    //
    auto map_id = SceneSystemInstance::map_id_;
    auto border = MapInfoGameInstance::LoadMrBorder(map_id);

    SDL_FPoint new_pos{
        .x = g_character.pos.x,
        .y = border.h,
    };
    auto inter_pos = Physic::FallIntersectPos(g_character.pos, new_pos,
                                              FootholdGameInstance::data_);
    g_character.pos = inter_pos.begin()->second.pos;
  }
  // maplegd Tombstone：落点按 find_landing 的三级搜索决定，落下从落点正上方
  // 600 px 开始（FALL_HEIGHT）；搜不到地面的（墓碑落到地图外）直接不显示。
  g_character.tomb = MakeTomb(g_character.pos.x, g_character.pos.y, false);

  self_invincible_cooldown_ = 0;
  self_hit_invincible_cooldown_ = 0;
  self_miss_invincible_cooldown_ = 0;
  self_fall_fast_ms_ = 0;
  self_vspeed_ = 0;
  self_hspeed_ = 0;
  self_alert_cooldown_ = 0;

  RunNetworkDieSync(g_character);

  AudioGameInstance::PlayNow(u"Game.img/Tombstone");

  ReviveUiSystem::Toggle();
}

void CharacterLogicSystem::LoadSfx(GameCharacter& g_character) {
  if (!g_character.weapon.has_value()) {
    return;
  }
  auto delay = AfterimageGameInstance::LoadBeatTime(g_character);
  auto g_weapon = g_character.weapon->id;
  auto g_weapon_info = EquipGameInstance::LoadEquipInfo(g_weapon);
  auto sfx = static_cast<wz::Property<std::u16string>*>(
                 g_weapon_info->get_child(u"sfx"))
                 ->get();
  auto WeaponType = EquipGameInstance::LoadWeaponType(g_character);
  auto action_type = LoadActionType(g_character);
  if (!(action_type == CharacterLogicSystem::ActionEnum::kSkill ||
        action_type == CharacterLogicSystem::ActionEnum::kAttack)) {
    return;
  }
  if (g_character.skill.has_value() &&
      WeaponType == EquipGameInstance::WeaponType::kWand) {
    return;
  }
  if (weapon_attack_action2.contains(WeaponType)) {
    auto actions = &weapon_attack_action2.at(WeaponType);
    if (actions->contains(g_character.action) ||
        g_character.action == u"proneStab") {
      sfx = sfx + u"/Attack";
    } else {
      actions = &weapon_attack_action.at(WeaponType);
      if (actions->contains(g_character.action)) {
        sfx = sfx + u"/Attack2";
      } else {
        return;
      }
    }
  } else {
    auto actions = &weapon_attack_action.at(WeaponType);
    if (actions->contains(g_character.action) ||
        g_character.action == u"proneStab") {
      sfx = sfx + u"/Attack";
    } else {
      return;
    }
  }
  AudioGameInstance::Play(u"Weapon.img/" + sfx, delay, g_character.pos);
  if (g_character.skill.has_value()) {
    // hard code
    if (g_character.skill == u"4001003") {
      AudioGameInstance::Play(u"Weapon.img/" + sfx, delay + 120,
                              g_character.pos);
    }
  }
}

float CharacterLogicSystem::LoadAttackSpeed(GameCharacter& g_character) {
  if (!g_character.weapon.has_value()) {
    return 1.0;
  }
  auto w_speed = EquipGameInstance::LoadEquipInc(g_character.weapon->id)
                     .at(EquipGameInstance::IncType::kWeaponSpeed);
  // maplegd weapon_attack.gd:272-276 get_delay_scale：
  //   speed = DEFAULT_SPEED if job % 1000 / 100 == 2 else 武器 attackSpeed
  // 法师（2xx）无论拿什么武器都按默认攻速 6 出手，武器的 attackSpeed 不参与；
  // Booster 的加成（下面那个 bonus）照旧叠上去。以前这里直接用武器的
  // attackSpeed，法师挥杖/法杖的速度就跟着武器数值走了。
  {
    const auto jobs =
        JobSkillGameInstance::LoadSkiTree(g_character.job);
    if (jobs.size() >= 2 && jobs[1] == JobType::kMagician) {
      w_speed = 6;  // DEFAULT_SPEED
    }
  }
  // MeowDB「Animation timing」：帧时长按 (10 + timingTier) / 16 缩放，
  // tier = clamp(武器攻速度数 + Booster 加成, 0, 10)（越小越快；
  // Weapon Booster 移 2 档 = 度数 -2）。
  // 本函数的返回值是“时间流速倍率”（action_time += delta × speed），
  // 所以取时长缩放的倒数：speed = 16 / (10 + tier)。
  // 四个 Booster helper 在对应武器不匹配时各自还原到施法前攻速；同一
  // 角色只会有一个生效，取 max 即可得到 maplegd _get_booster_bonus 的结果。
  // 剑/斧 Booster（1101002/1101003）以前没有 helper，靠"无条件返回
  // g_character.attack_speed"侥幸生效，武器不匹配时也不会掉加成；准骑士的
  // 剑/锤 Booster（1201002/1201003）与枪战士的长枪/戟 Booster
  //（1301002/1301003）同理，一并补上。
  const int booster_speed =
      std::max({ClawBoosterAttackSpeed(g_character),
                DaggerBoosterAttackSpeed(g_character),
                BowBoosterAttackSpeed(g_character),
                CrossbowBoosterAttackSpeed(g_character),
                FighterBoosterAttackSpeed(g_character),
                PageBoosterAttackSpeed(g_character),
                SpearmanBoosterAttackSpeed(g_character)});
  const int tier = std::clamp(
      static_cast<int>(w_speed + booster_speed), 0, 10);
  return 16.0f / (10.0f + static_cast<float>(tier));
}

void CharacterLogicSystem::RunSitChair(GameCharacter& g_character,
                                       const std::u16string& id) {
  if (IsAlert()) {
    return;
  }
  RunAction(g_character, u"sit");
  g_character.chair = GameChair{};
  g_character.chair->id = id;
  if (&g_character == &CharacterGameInstance::self_) {
    fbs::StateT st;
    st.state = fbs::StateEnum_BUFF_ITEM;
    st.val = std::stoi(std::string{id.begin(), id.end()});
    st.sub_val = 1;
    ccs_.payload.push_back(std::make_unique<fbs::StateT>(st));
  }

  return;
}

void CharacterLogicSystem::RunUnsitChair(GameCharacter& g_character) {
  if (g_character.chair.has_value()) {
    RunStandAction(g_character);
    if (&g_character == &CharacterGameInstance::self_) {
      fbs::StateT st;
      st.state = fbs::StateEnum_BUFF_ITEM;
      auto tmp = std::string{
          g_character.chair->id.begin(),
          g_character.chair->id.end(),
      };
      st.val = std::stoi(tmp);
      st.sub_val = 0;
      ccs_.payload.push_back(std::make_unique<fbs::StateT>(st));
    }
  }
  g_character.chair = std::nullopt;
  return;
}

void CharacterLogicSystem::RunMount(GameCharacter& g_character,
                                    const std::u16string& mount_id) {
  // 095：骑乘与椅子/变身互斥（alert 检查在使用入口做，这里服务端
  // 同步远程玩家时不能再依赖本地 self 的状态）。
  if (!g_character.morph.empty() || !g_character.mount.empty()) {
    return;
  }
  RunUnsitChair(g_character);

  // 形态 id：坐骑道具 → TamingMob 形态；本项目精简客户端的
  // TamingMob_000.wz 只有 0001~0025/1000（无 0190xxxx 完整贴图），
  // 找不到时回退 1000（speed=200 / jump=120 / fatigue=5）。
  std::u16string form = mount_id.size() >= 8 ? mount_id.substr(4) : u"1000";
  auto* info = WzResource::taming_mob_->find(form + u".img/info");
  if (info == nullptr || info->get_child(u"speed") == nullptr) {
    form = u"1000";
    info = WzResource::taming_mob_->find(form + u".img/info");
  }
  if (info == nullptr || info->get_child(u"speed") == nullptr) {
    return;  // 形态数据缺失，不上骑。
  }
  g_character.mount = form;
  g_character.mount_item = mount_id;
  g_character.action_index = 0;
  g_character.action_time = 0;
  g_character.action_step = 1;

  if (&g_character == &CharacterGameInstance::self_) {
    // 095：骑乘特效（Skill/35001002 的 special/effect）；本项目无该素材，
    // 用音效代替。状态广播走 BUFF_ITEM（同椅子/变身模式）。
    AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
    CharacterStatGameInstance::Update();

    fbs::StateT st;
    st.state = fbs::StateEnum_BUFF_ITEM;
    st.val = std::stoi(std::string{mount_id.begin(), mount_id.end()});
    st.sub_val = 1;
    ccs_.payload.push_back(std::make_unique<fbs::StateT>(st));

    st.state = fbs::StateEnum_ITEM_USE;
    st.sub_val = 1;
    ccs_.payload.push_back(std::make_unique<fbs::StateT>(st));
  }
  return;
}

void CharacterLogicSystem::RunUnmount(GameCharacter& g_character) {
  if (g_character.mount.empty()) {
    return;
  }
  // 先保存坐骑道具 id 再清（下骑回执要用）。
  std::u16string mount_id = g_character.mount_item;
  g_character.mount = u"";
  g_character.mount_item = u"";
  self_fly_ = false;
  g_character.action_index = 0;
  g_character.action_time = 0;
  g_character.action_step = 1;

  if (&g_character == &CharacterGameInstance::self_) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
    CharacterStatGameInstance::Update();

    // 下骑状态：回执坐骑道具 id + sub_val=0（同椅子解除模式），
    // 远程端才能正确走 TamingMob 分支清除。
    fbs::StateT st;
    st.state = fbs::StateEnum_BUFF_ITEM;
    st.val = std::stoi(std::string{mount_id.begin(), mount_id.end()});
    st.sub_val = 0;
    ccs_.payload.push_back(std::make_unique<fbs::StateT>(st));

    st.state = fbs::StateEnum_ITEM_USE;
    st.sub_val = 0;
    ccs_.payload.push_back(std::make_unique<fbs::StateT>(st));
  }
  return;
}

void CharacterLogicSystem::RunRecovery(GameCharacter& g_character) {
  if (&g_character != &CharacterGameInstance::self_ ||
      g_character.action == u"dead") {
    self_recovery_time_ = 0;
    self_mp_recovery_time_ = 0;
    return;
  }
  const uint64_t now = Window::dt_now_;

  // 095 CWvsContext::TryRecovery 的恢复倍率：地图 recovery ×（>1 时）披风
  // recovery。maplegd game_server._regenerate 只有地图那层，披风是 095 的额外项。
  const auto recovery_rate = [&]() {
    double rate = std::max(
        0.0, MapInfoGameInstance::LoadRecovery(SceneSystemInstance::map_id_));
    if (rate > 1.0 && g_character.cape.has_value()) {
      auto* equip_info = EquipGameInstance::LoadEquipInfo(g_character.cape->id);
      if (equip_info != nullptr) {
        auto* node = equip_info->get_child(u"recovery");
        if (node != nullptr && node->type == wz::Type::Double) {
          rate *= static_cast<wz::Property<double>*>(node)->get();
        } else if (node != nullptr && node->type == wz::Type::Int) {
          rate *=
              static_cast<double>(static_cast<wz::Property<int>*>(node)->get());
        }
      }
    }
    return rate;
  };
  const auto chair_recovery = [&](const char16_t* key) -> int32_t {
    if (!g_character.chair.has_value()) {
      return 0;
    }
    auto* info = ItemGameInstance::LoadItemInfo(g_character.chair->id, 0);
    if (info == nullptr) {
      return 0;
    }
    auto* node = info->get_child(key);
    if (node == nullptr || node->type != wz::Type::Int) {
      return 0;
    }
    return static_cast<wz::Property<int>*>(node)->get();
  };
  auto action = LoadActionType(g_character);
  const bool sitting = action == ActionEnum::kSit;

  // ---- MP 自然恢复（maplegd RegenRequests 的 MP 请求 / game_server._regenerate）----
  // 条件只有"活着 + MP 不满"，**没有站立判定**；每 10 秒一次：
  //   amount = MP_REGEN_AMOUNT(3) + max_mp × 2000000.x / 100
  //   mp += int(amount × rate) + 椅子的 recoveryMP
  // 以前 2000000 的 x 挂在另一条独立的 10 秒计时器上：不吃地图倍率、也不含
  // 基础那 3 点，两份回蓝的节奏还会互相错开；而且它给 MP 飘了个蓝色数字，
  // maplegd 的 "MP shows none"（HP 才发 heal 数字）。
  {
    const auto mp = CharacterStatGameInstance::GetMp();
    const auto mp_max = CharacterStatGameInstance::GetMpMax();
    if (mp >= mp_max) {
      // 满了就重新计时（maplegd 只在 mp < max 时发起恢复请求）。
      self_mp_recovery_time_ = 0;
    } else if (self_mp_recovery_time_ == 0) {
      self_mp_recovery_time_ = now + 10000;
    } else if (now >= self_mp_recovery_time_) {
      self_mp_recovery_time_ = now + 10000;
      int32_t amount = 3;  // maplegd MP_REGEN_AMOUNT
      const int mp_recovery_lv = JobSkillGameInstance::LoadSkiLevel(u"2000000");
      if (mp_recovery_lv > 0) {
        const int percent = std::clamp(
            SkillGameInstance::LoadSkiLevelInt(
                u"2000000", static_cast<uint8_t>(mp_recovery_lv), u"x", 1),
            0, 100);
        amount += static_cast<int32_t>(
            static_cast<int64_t>(mp_max) * percent / 100);
      }
      // 095 CWvsContext::TryRecovery：椅子自带 recoveryMP 时用椅子数值
      // **替代**基础量（不是叠加），和下面 HP 的 recoveryHP 同一套写法；
      // maplegd 的 game_server._regenerate 是"基础量 + 椅子"，这里跟 095。
      int32_t mp_gain = sitting ? chair_recovery(u"recoveryMP") : 0;
      if (mp_gain <= 0) {
        mp_gain = static_cast<int32_t>(
            std::trunc(static_cast<double>(amount) * recovery_rate()));
      }
      const auto new_mp = std::min(mp_max, mp + mp_gain);
      if (new_mp > mp) {
        CharacterStatGameInstance::SetMp(new_mp);
      }
    }
  }

  // ---- HP 自然恢复 ----
  // 095 is_stand_action：stand1/stand2 算站立；sit / ladder / rope 由下面两个
  // 变量覆盖。**alert 不算**（095 的 is_stand_action 只有 2/3、48..54、125，
  // maplegd regen_requests.ACTION_IDS 也只是 stand1/stand2/sit）。
  const bool standing = action == ActionEnum::kStand;
  // 095 is_stand_action 包含绳/梯上的静止动作，绳子上也允许自然恢复。
  const bool climbing = action == ActionEnum::kClimb;
  // maplegd regen_requests._has_warrior_exception：战士系职业（100/110/111/112/
  // 120/121/122/130/131/132）且 Improved HP Recovery（1000000）≥ 1 级——学了以后
  // 连"站立不动"的判定一起跳过，走动中也能自然恢复。
  const bool improved_hp_recovery = [&] {
    if (JobSkillGameInstance::LoadSkiLevel(u"1000000") <= 0) {
      return false;
    }
    static const std::flat_set<std::u16string> kWarriorJobs = {
        u"100", u"110", u"111", u"112", u"120",
        u"121", u"122", u"130", u"131", u"132"};
    return kWarriorJobs.contains(g_character.job);
  }();
  if (!standing && !sitting && !climbing && !improved_hp_recovery) {
    self_recovery_time_ = 0;
    return;
  }
  // 满血就停表（095 TryRecovery 在 HP >= MHP 时把 m_tRestForHPDuration 归零，
  // maplegd 的客户端也一样停表）；否则满血期间计时照跑，掉血后几秒内就会补一次。
  auto hp = CharacterStatGameInstance::GetHp();
  if (hp >= CharacterStatGameInstance::GetHpMax()) {
    self_recovery_time_ = 0;
    return;
  }
  // 095 TryRecovery：位置变化的帧不恢复，重新累计 10 秒。
  // 战士例外（Improved HP Recovery）连这条一起跳过，所以位置每帧都要记。
  const bool moved = self_recovery_pos_.x != g_character.pos.x ||
                     self_recovery_pos_.y != g_character.pos.y;
  self_recovery_pos_ = g_character.pos;
  if (moved && !improved_hp_recovery) {
    self_recovery_time_ = now + 10000;
    return;
  }
  if (self_recovery_time_ == 0) {
    self_recovery_time_ = now + 10000;
    return;
  }
  if (now < self_recovery_time_) {
    return;
  }
  self_recovery_time_ = now + 10000;

  // 095 CWvsContext::TryRecovery：地图 recovery 倍率 × 站立 10 HP；坐下 ×1.5。
  // 椅子自带 recoveryHP 时直接使用椅子数值。
  int32_t hp_gain = sitting ? chair_recovery(u"recoveryHP") : 0;
  if (hp_gain <= 0) {
    hp_gain = static_cast<int32_t>(
        std::trunc(recovery_rate() * (sitting ? 15.0 : 10.0)));
  }
  const auto new_hp =
      std::min(CharacterStatGameInstance::GetHpMax(), hp + hp_gain);
  CharacterStatGameInstance::SetHp(new_hp);

  // 095 CUser::MakeIncDecHPEffect：头顶蓝色恢复数字。
  if (new_hp > hp) {
    fbs::AttackT at;
    // 095 CUser::MakeIncDecHPEffect -> Effect_HP：按 GetPos().x 居中，
    // 不读取 flip（左右朝向都使用同一 x，不做偏移）。
    at.x = g_character.pos.x;
    at.y = g_character.pos.y - 30;
    at.type = static_cast<uint8_t>(DamageData::DamageColor::kBlue);
    at.num = static_cast<uint64_t>(new_hp - hp);
    ServerMobInstance::HandleSAttack(0, at);
  }
}


void CharacterLogicSystem::ShowHealNumber(int32_t amount) {
  if (amount <= 0) {
    return;
  }
  const auto& sf = CharacterGameInstance::self_;
  fbs::AttackT at;
  // 同 MakeIncDecHPEffect：蓝字固定在角色 GetPos().x，不随 flip 右移。
  at.x = sf.pos.x;
  at.y = sf.pos.y - 30;
  at.type = static_cast<uint8_t>(DamageData::DamageColor::kBlue);
  at.num = static_cast<uint64_t>(amount);
  ServerMobInstance::HandleSAttack(0, at);
}

void CharacterLogicSystem::RunItem(GameCharacter& g_character) {
  if (character_item_input_.empty()) {
    return;
  }
  for (const auto& input : character_item_input_) {
    auto item_id = input.val;
    std::u16string item_id2{item_id.begin(), item_id.end()};
    auto itm = PackageGameInstance::LoadItem(item_id2);
    if (itm == nullptr) {
      continue;
    }
    // 095 SendStatChangeItemUseRequest：alert 期间不能用 236 类属性道具。
    if (IsAlert() && item_id2.starts_with(u"0236")) {
      continue;
    }
    // 冷却统一由 ItemGameInstance::UseItem 管理。
    ItemGameInstance::UseItem(*itm);
  }
}

std::u16string CharacterLogicSystem::LoadMorphType(GameCharacter& g_character) {
  auto action_type = LoadActionType(g_character);
  switch (action_type) {
    case ActionEnum::kStand: {
      return u"stand";
    }
    case ActionEnum::kAlert: {
      return u"stand";
    }
    case ActionEnum::kWalk: {
      return u"walk";
    }
    case ActionEnum::kProne: {
      return u"prone";
    }
    case ActionEnum::kJump: {
      return u"jump";
    }
    case ActionEnum::kClimb: {
      return g_character.action;
    }
    default: {
      return u"jump";
      break;
    }
  }
  return u"";
}

void CharacterLogicSystem::RunBeingHit(
    float x, uint64_t num, std::optional<uint32_t> attacker_mob_index) {
  auto& sf = CharacterGameInstance::self_;
  // 4110000 爪之守护：y% 概率格挡物理攻击。伤害已由服务端事件扣过，
  // 这里把这次伤害补回，并跳过受击动作/击退。
  if (num > 0 && SkillGameInstance::claw_guard_chance_ > 0) {
    std::uniform_int_distribution<int> roll(0, 99);
    if (roll(RandomGameInstance::gen_) <
        SkillGameInstance::claw_guard_chance_) {
      // Guarded: the hit deals no damage at all (the HP subtraction further
      // down is not reached).
      // maplegd player_hits.gd：格挡成功播 Game/Guard。
      AudioGameInstance::PlayNow(u"Game.img/Guard", sf.pos);
      // A guarded hit must still consume the 1500 ms invulnerable window,
      // otherwise the touch check re-rolls every frame.
      self_invincible_cooldown_ = Window::dt_now_ + 1500;
      self_hit_invincible_cooldown_ = self_invincible_cooldown_;
      return;
    }
  }
  sf.action_animate = true;
  auto action_type = CharacterLogicSystem::LoadActionType(sf);
  switch (action_type) {
    case CharacterLogicSystem::ActionEnum::kStand:
    case CharacterLogicSystem::ActionEnum::kAlert:
    case CharacterLogicSystem::ActionEnum::kWalk:
    case CharacterLogicSystem::ActionEnum::kClimb:
    case CharacterLogicSystem::ActionEnum::kProne: {
      CharacterLogicSystem::RunAction(sf, u"jump");
      self_fall_fh_ = self_fh_;
      break;
    }
    case CharacterLogicSystem::ActionEnum::kSit: {
      CharacterLogicSystem::RunUnsitChair(sf);
      CharacterLogicSystem::RunAction(sf, u"jump");
      self_fall_fh_ = self_fh_;
      break;
    }
    default: {
      break;
    }
  }
  CharacterLogicSystem::self_fh_ = 0;
  CharacterLogicSystem::self_lr_ = 0;
  // 命中后的无敌 1500ms（maplegd BodyAttack.INVULNERABLE_MS，CWvsContext
  // +0x33B8 的默认值）。
  CharacterLogicSystem::self_invincible_cooldown_ = Window::dt_now_ + 1500;
  CharacterLogicSystem::self_hit_invincible_cooldown_ =
      CharacterLogicSystem::self_invincible_cooldown_;
  CharacterLogicSystem::self_alert_cooldown_ = Window::dt_now_ + 5000;

  // Stance（免疫击退）：1301004 Iron Will buff 生效期间的 prop，或 4200000
  // Dagger Mastery 装备短刀时的 prop（WZ，单位 %）。命中时只取消位移，
  // 伤害和受击动作照常。
  bool knockback_immune = false;
  {
    int chance = 0;
    for (const auto& s : SkillGameInstance::ski_) {
      if (s.id == u"1301004" && s.lv > 0) {
        chance = std::max(
            chance, static_cast<int>(SkillGameInstance::LoadSkiLevelInt(
                        u"1301004", s.lv, u"prop", 0)));
        break;
      }
    }
    const auto& sf_job = CharacterGameInstance::self_;
    if (JobSkillGameInstance::IsSameJobLine(sf_job.job, u"420") &&
        sf_job.weapon.has_value() &&
        EquipGameInstance::LoadWeaponEnum(sf_job.weapon->id) ==
            EquipGameInstance::WeaponEnum::kDagger) {
      const int mastery_lv = JobSkillGameInstance::LoadSkiLevel(u"4200000");
      if (mastery_lv > 0) {
        chance = std::max(
            chance, static_cast<int>(SkillGameInstance::LoadSkiLevelInt(
                        u"4200000",
                        static_cast<uint8_t>(std::clamp(mastery_lv, 1, 20)),
                        u"prop", 0)));
      }
    }
    if (chance > 0) {
      std::uniform_int_distribution<int> stance_roll(0, 99);
      knockback_immune =
          stance_roll(RandomGameInstance::gen_) < std::clamp(chance, 0, 100);
    }
  }
  if (!knockback_immune) {
    const auto speed = 270.0f;
    if (sf.pos.x > x) {
      if (CharacterLogicSystem::self_hspeed_ > 0 &&
          CharacterLogicSystem::self_hspeed_ <= speed) {
        CharacterLogicSystem::self_hspeed_ = speed;
      } else {
        CharacterLogicSystem::self_hspeed_ += speed;
      }
    } else {
      if (CharacterLogicSystem::self_hspeed_ <= 0 &&
          CharacterLogicSystem::self_hspeed_ > -speed) {
        CharacterLogicSystem::self_hspeed_ = -speed;
      } else {
        CharacterLogicSystem::self_hspeed_ -= speed;
      }
    }
    if (CharacterLogicSystem::self_vspeed_ < 0) {
      if (CharacterLogicSystem::self_vspeed_ > -speed) {
        CharacterLogicSystem::self_vspeed_ = -speed;
      }
    } else {
      CharacterLogicSystem::self_vspeed_ -= speed;
    }
  }
  // Weapon reflect buff: the hit was not guarded, so the attacking monster can
  // be frozen.  This runs before HP is deducted so a lethal hit still counts.
  if (num > 0 && attacker_mob_index.has_value()) {
    SkillGameInstance::ApplyWeaponReflectBuffs(*attacker_mob_index,
                                               Window::dt_time_);
  }
  auto sf_hp = CharacterStatGameInstance::GetHp();
  sf_hp -= num;
  if (sf_hp <= 0) {
    CharacterStatGameInstance::SetHp(0);
    CharacterLogicSystem::RunDieAction(sf);
  } else {
    CharacterStatGameInstance::SetHp(sf_hp);
    CharacterLogicSystem::ShowHitFace(sf, kHitInvulnerableMs);
  }
  return;
}

std::vector<uint64_t> CharacterLogicSystem::RunBuffCheck(
    GameCharacter& g_character, SDL_FRect g_r) {
  // 095 组队增益技能：作用对象是"队伍成员"，不是同地图所有玩家。
  //   - 施放者自己始终受益（party buff 对施放者本人也生效）；
  //   - 队友在技能范围内才生效；技能没有范围数据（LoadSkiR 返回空矩形）
  //     时按全队生效，避免精简包缺 Skill.wz 时组队技能完全失效。
  std::vector<uint64_t> r;
  const uint64_t self_id = ServerMain::local_addr_;
  const bool has_range = g_r.w > 0.0f && g_r.h > 0.0f;

  r.push_back(self_id);

  if (!PartyGameInstance::data_.has_value()) {
    return r;
  }
  for (const auto& m : PartyGameInstance::data_->members) {
    const uint64_t cid = m.player.client_id;
    if (cid == 0 || cid == self_id) {
      continue;
    }
    // 不在当前地图的队友拿不到 buff（095 队伍跨地图不共享范围增益）。
    auto it = CharacterGameInstance::others_.find(cid);
    if (it == CharacterGameInstance::others_.end()) {
      continue;
    }
    if (!has_range) {
      // 没有 lt/rb = 自身增益，不能扩散给队友（Iron Will 1301004
      // 就是这种情况）。
      return r;
    }
    const auto& other = it->second.g_character;
    // maplegd get_party_mask：坐标点落在技能框内（左闭右开），且跳过死亡队友。
    if (other.action == u"dead") {
      continue;
    }
    if (other.pos.x >= g_r.x && other.pos.x < g_r.x + g_r.w &&
        other.pos.y >= g_r.y && other.pos.y < g_r.y + g_r.h) {
      r.push_back(cid);
    }
  }
  return r;
}

}  // namespace sdlms
