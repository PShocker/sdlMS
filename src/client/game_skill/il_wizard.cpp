#include "src/client/game/game_debuff.h"
#include "src/client/game/game_effect.h"
#include "src/client/game/game_skill.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/foothold_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/keyboard_game_instance.h"
#include "src/client/game_instance/map_info_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/logic/effect_logic_system.h"
#include "src/client/system/render/effect_render_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/physic/physic.h"
#include "src/common/request/client_request.h"
#include "src/server/server_instance/server_character_instance.h"
#include "src/server/server_instance/server_mob_instance.h"

#include <SDL3/SDL_rect.h>

#include <algorithm>
#include <any>
#include <array>
#include <cstdint>
#include <flat_map>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace sdlms {

namespace {

int SkillInt(const std::u16string& id, int lv, const char16_t* key,
             int32_t def) {
  return SkillGameInstance::LoadSkiLevelInt(
      id, static_cast<uint8_t>(std::max(1, lv)), key, def);
}

bool IsMagicWeapon(const GameCharacter& c) {
  auto weapon = EquipGameInstance::LoadWeaponType(c);
  return weapon == EquipGameInstance::WeaponType::kWand;
}

void SendBuffState(int ski_id, int sub_val) {
  fbs::StateT st;
  st.state = fbs::StateEnum_BUFF_SKILL;
  st.val = ski_id;
  st.sub_val = sub_val;
  CharacterLogicSystem::ccs_.payload.push_back(
      std::make_unique<fbs::StateT>(st));
}

void SendSkill(uint32_t id, int lv, const fbs::ClientCharacterAttackT& cat) {
  auto ckt = SkillGameInstance::CreateSkillPayload(cat, id, lv);
  ServerCharacterInstance::HandleSki(ckt.ski_id, lv, ckt.payload, 0);
  ClientRequest::SendToHost(ckt);
}

void ApplyMobDebuff(GameDebuff::DebuffType type, CheckMobs& cm,
                    uint64_t delay, uint64_t duration, int64_t sub_val = 0) {
  fbs::ClientMobDebuffT cmb;
  cmb.map_id = SceneSystemInstance::map_id_;
  for (auto& mob : cm.data) {
    auto it = MobGameInstance::data_.find(mob.mob.index);
    if (it == MobGameInstance::data_.end()) {
      continue;
    }
    if (!SkillGameInstance::MobDebuffAllowed(mob.mob, type)) {
      continue;
    }
    auto md = std::make_unique<fbs::MobDebuffT>();
    md->mob_index = mob.mob.index;
    md->payload = std::make_unique<fbs::StateT>();
    md->payload->val = static_cast<int64_t>(type);
    SkillGameInstance::TagMobDebuff(*md->payload);
    md->payload->sub_val = sub_val;
    const uint64_t target_delay = delay + mob.delay;
    md->payload->delay = target_delay;
    md->payload->time = target_delay + duration;
    cmb.payload.push_back(std::move(md));
  }
  if (!cmb.payload.empty()) {
    ClientRequest::SendToHost(cmb);
  }
}

struct HitTarget {
  CheckMobs::Mobs mob;
  bool hit = true;
};

// maplegd CharacterAttack._find_nearest：在范围内按与角色的距离取最近 count
// 只，保留命中/未命中标记（命中判定由调用方决定如何使用）。
std::vector<HitTarget> SelectNearestTargets(const CheckMobs& scanned,
                                            SDL_FPoint origin, int count) {
  std::vector<HitTarget> targets;
  targets.reserve(scanned.data.size() + scanned.miss.size());
  for (const auto& mob : scanned.data) {
    targets.push_back({mob, true});
  }
  for (const auto& mob : scanned.miss) {
    targets.push_back({mob, false});
  }
  std::stable_sort(targets.begin(), targets.end(),
                   [&](const HitTarget& a, const HitTarget& b) {
                     const float ax = a.mob.mob.pos.x - origin.x;
                     const float ay = a.mob.mob.pos.y - origin.y;
                     const float bx = b.mob.mob.pos.x - origin.x;
                     const float by = b.mob.mob.pos.y - origin.y;
                     return ax * ax + ay * ay < bx * bx + by * by;
                   });
  if (static_cast<int>(targets.size()) > count) {
    targets.resize(static_cast<size_t>(std::max(0, count)));
  }
  return targets;
}

int64_t SumAttackDamageByMob(const fbs::ClientCharacterAttackT& cat,
                             uint32_t mob_index) {
  int64_t dealt = 0;
  for (const auto& attack : cat.payload) {
    if (attack != nullptr && attack->attack != nullptr &&
        attack->mob_index == mob_index) {
      dealt += static_cast<int64_t>(attack->attack->num);
    }
  }
  return dealt;
}

bool IsSlowedBySlowSkill(const GameMob& mob) {
  return mob.slows.contains(2101002u) || mob.slows.contains(2201002u);
}

void MpEaterPassive() {
  GameSkill g_skill;
  g_skill.id = u"2200000";
  g_skill.passive = [](int) {};
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 2201000 Meditation：范围内队员魔法攻击力 +indieMad，持续 time 秒。
void Meditation() {
  GameSkill g_skill;
  g_skill.id = u"2201000";
  g_skill.climb = true;
  g_skill.fall = true;
  g_skill.can_use = [](int) {
    // 前置（MP Eater 3 级）走本地 WZ req 表（RunSkill 统一判定）。
    return true;
  };
  // indieMad 由 SkillGameInstance::LoadSkiBuffStat 通用读取，不能再在这里
  // 累加一次，否则 Meditation 的魔法攻击加成会翻倍。
  g_skill.end = []() {
    std::erase_if(SkillGameInstance::ski_,
                  [](const GameSkill& s) { return s.id == u"2201000"; });
    CharacterStatGameInstance::Update();
  };
  g_skill.use = [g_skill](uint64_t client_id, int ski_lv) mutable {
    g_skill.end();
    g_skill.lv = static_cast<uint8_t>(std::clamp(ski_lv, 1, 20));
    const auto duration =
        static_cast<uint64_t>(std::max(
            1, SkillInt(u"2201000", g_skill.lv, u"time", 1))) *
        1000;
    g_skill.destroy = Window::dt_now_ + duration;
    SkillGameInstance::ski_.push_back(g_skill);
    CharacterStatGameInstance::Update();
    SendBuffState(2201000, 1);
    if (client_id != 0) {
      return;
    }
    auto& sf = CharacterGameInstance::self_;
    CharacterLogicSystem::RunAction(sf, u"alert2");
    auto g_r = SkillGameInstance::LoadSkiR(u"2201000");
    auto players = CharacterLogicSystem::RunBuffCheck(sf, g_r);
    auto ckt =
        SkillGameInstance::CreateSkillPayload(players, 2201000, g_skill.lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, g_skill.lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

struct FloorHit {
  uint32_t id = 0;
  uint32_t page = 0;
  float y = 0;
  int32_t x1 = 0;
  int32_t x2 = 0;
};

struct TeleportLanding {
  SDL_FPoint pos;
  int32_t fh = 0;
  uint32_t page = 0;
  // maplegd 向上 Teleport 的 IsLineClear 取消分支：原地落点（仍算一次
  // 有效目标；斜向组合时则退回水平分支）。
  bool in_place = false;
};

// maplegd PhysicalSpace.floor_below / floor_at_or_above：只看真正的平台
// foothold（x1 < x2、有斜率/截距），不把墙、梯子等竖直线段当成落点。
std::optional<FloorHit> FindFloorDown(float x, float y, float max_y) {
  std::optional<FloorHit> best;
  for (const auto& [key, fh] : FootholdGameInstance::data_) {
    if (fh.x1 >= fh.x2 || x < static_cast<float>(fh.x1) ||
        x > static_cast<float>(fh.x2) || !fh.k.has_value() ||
        !fh.intercept.has_value()) {
      continue;
    }
    const float height = *fh.k * x + *fh.intercept;
    if (height < y || height > max_y) {
      continue;
    }
    if (!best.has_value() || height < best->y ||
        (height == best->y && fh.id < best->id)) {
      best = FloorHit{fh.id, fh.page, height, fh.x1, fh.x2};
    }
  }
  return best;
}

std::optional<FloorHit> FindFloorUp(float x, float y, float min_y) {
  std::optional<FloorHit> best;
  for (const auto& [key, fh] : FootholdGameInstance::data_) {
    if (fh.x1 >= fh.x2 || x < static_cast<float>(fh.x1) ||
        x > static_cast<float>(fh.x2) || !fh.k.has_value() ||
        !fh.intercept.has_value()) {
      continue;
    }
    const float height = *fh.k * x + *fh.intercept;
    if (height > y || height < min_y) {
      continue;
    }
    if (!best.has_value() || height > best->y ||
        (height == best->y && fh.id < best->id)) {
      best = FloorHit{fh.id, fh.page, height, fh.x1, fh.x2};
    }
  }
  return best;
}

std::optional<TeleportLanding> FindTeleportTarget(GameCharacter& sf, int range,
                                                  float x, float y, int dx,
                                                  int dy) {
  if (dx != 0) {
    float tx = x + static_cast<float>(range * dx);
    auto below = FindFloorDown(tx, y, y + 80.0f);
    auto above = FindFloorUp(tx, y, y - 80.0f);
    if (below || above) {
      const bool use_below =
          below && (!above || (below->y - y <= y - above->y));
      const auto& hit = use_below ? *below : *above;
      return TeleportLanding{{tx, hit.y}, static_cast<int32_t>(hit.id),
                             hit.page};
    }
    // maplegd：水平方向没有平台时按 2、4、6…px 往回走找下方平台，
    // 靠近平台端点 5px 内时往内挪 10px 再查一次。
    float step = 2.0f;
    for (;;) {
      tx -= step * dx;
      step += 2.0f;
      if ((tx - x) * dx < 0) {
        return std::nullopt;
      }
      auto below2 = FindFloorDown(tx, y, y + 80.0f);
      if (!below2) {
        continue;
      }
      float nx = tx;
      if (dx > 0 && static_cast<float>(below2->x2) - tx <= 5.0f) {
        nx -= 10.0f;
      } else if (dx < 0 && tx - static_cast<float>(below2->x1) <= 5.0f) {
        nx += 10.0f;
      } else {
        return TeleportLanding{{tx, below2->y},
                               static_cast<int32_t>(below2->id), below2->page};
      }
      auto nudged = FindFloorDown(nx, y, y + 80.0f);
      if (!nudged) {
        return std::nullopt;
      }
      return TeleportLanding{{nx, nudged->y},
                             static_cast<int32_t>(nudged->id), nudged->page};
    }
  }
  if (dy < 0) {
    auto up = FindFloorDown(x, y - static_cast<float>(range),
                            std::numeric_limits<float>::max());
    if (!up || static_cast<int32_t>(up->id) == CharacterLogicSystem::self_fh_ ||
        up->y >= y) {
      return std::nullopt;
    }
    int32_t group = 0;
    if (const auto fh =
            FootholdGameInstance::data_.find(CharacterLogicSystem::self_fh_);
        fh != FootholdGameInstance::data_.end()) {
      group = static_cast<int32_t>(fh->second.zmass);
    }
    // maplegd：向上找平台后若落点到角色的竖直线没有阻挡（IsLineClear），
    // 则取消上升、原地生效；斜向组合键时由 PlanTeleport 退回水平分支。
    if (!Physic::LineBlock({x, up->y - 1.0f}, {x, y - 1.0f}, group,
                           FootholdGameInstance::data_)
             .has_value()) {
      return TeleportLanding{{x, y}, CharacterLogicSystem::self_fh_, sf.page,
                             true};
    }
    return TeleportLanding{{x, up->y}, static_cast<int32_t>(up->id), up->page};
  }
  auto down = FindFloorUp(x, y + static_cast<float>(range),
                          -std::numeric_limits<float>::max());
  if (!down || static_cast<int32_t>(down->id) == CharacterLogicSystem::self_fh_ ||
      down->y < y) {
    return std::nullopt;
  }
  return TeleportLanding{{x, down->y}, static_cast<int32_t>(down->id),
                         down->page};
}

std::optional<TeleportLanding> PlanTeleport(GameCharacter& sf, int range) {
  auto up = KeyboardGameInstance::FindKeyByVal("up");
  auto down = KeyboardGameInstance::FindKeyByVal("down");
  auto left = KeyboardGameInstance::FindKeyByVal("left");
  auto right = KeyboardGameInstance::FindKeyByVal("right");
  const int dx = (Window::keyboard_state_[right] ? 1 : 0) -
                 (Window::keyboard_state_[left] ? 1 : 0);
  const int dy = (Window::keyboard_state_[down] ? 1 : 0) -
                 (Window::keyboard_state_[up] ? 1 : 0);
  if (dx == 0 && dy == 0) {
    return std::nullopt;
  }
  if (dx != 0 && dy != 0) {
    // maplegd：同时按水平/垂直时，垂直有真实落点就优先垂直；被 IsLineClear
    // 取消的原地落点不算，退回水平分支。
    auto vertical = FindTeleportTarget(sf, range, sf.pos.x, sf.pos.y, 0, dy);
    if (vertical && !vertical->in_place) {
      return vertical;
    }
  }
  return FindTeleportTarget(sf, range, sf.pos.x, sf.pos.y, dx, dy);
}

// 2201001 Teleport：按方向键瞬移 range 距离（与 2101001 对齐的实现）。
void Teleport() {
  GameSkill g_skill;
  g_skill.id = u"2201001";
  g_skill.fall = true;
  g_skill.climb = true;
  g_skill.can_use = [](int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    if (CharacterLogicSystem::IsTeleportLocked()) {
      return false;
    }
    const int range =
        std::max(1, SkillInt(u"2201001", ski_lv, u"range", 110));
    return PlanTeleport(sf, range).has_value();
  };
  g_skill.effect = [](SDL_FPoint p, GameEffect* e, bool f) {
    e->id = u"BasicEff.img/Teleport";
    e->lv = 1;
    e->pos = SDL_FPoint{0, 0};
    if (EffectLogicSystem::RunEffect(*e)) {
      return false;
    }
    auto g_character = std::any_cast<GameCharacter*>(e->data);
    EffectRenderSystem::RenderEffect(g_character->pos, *e);
    e->id = u"2201001";
    return true;
  };
  g_skill.use = [g_skill](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    if (CharacterLogicSystem::IsTeleportLocked()) {
      return;
    }
    // 095：Teleport 无 cooltime（WZ 2201001 无该字段）。
    const int range = std::max(
        1, SkillInt(u"2201001", ski_lv, u"range", 110));
    auto landing = PlanTeleport(sf, range);
    if (!landing) {
      return;
    }
    const bool was_climbing =
        CharacterLogicSystem::self_lr_ != 0 || sf.action == u"ladder" ||
        sf.action == u"rope";
    // 空中 Teleport 落到地面：把动作切回站立，避免下一帧状态机仍从
    // jump 分支落地。
    const bool was_airborne = CharacterLogicSystem::self_fh_ == 0;
    CharacterLogicSystem::self_lr_ = 0;
    sf.pos = landing->pos;
    sf.page = landing->page;
    CharacterLogicSystem::self_fh_ = landing->fh;
    CharacterLogicSystem::self_fall_fh_ = landing->fh;
    CharacterLogicSystem::self_hspeed_ = 0;
    CharacterLogicSystem::self_vspeed_ = 0;
    if (was_climbing || (was_airborne && landing->fh != 0)) {
      CharacterLogicSystem::RunStandAction(sf);
    }
    CharacterLogicSystem::StartTeleportLockout();
    SendSkill(2201001, ski_lv, fbs::ClientCharacterAttackT{});
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 2201002 Slow：范围内最多 6 个怪物减速。
void Slow() {
  GameSkill g_skill;
  g_skill.id = u"2201002";
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    CharacterLogicSystem::RunAction(sf, u"alert2");
    const int mob_count =
        SkillGameInstance::LoadSkiMobCount(u"2201002", ski_lv);
    const int speed =
        std::max(0, SkillInt(u"2201002", ski_lv, u"speed", 0));
    const int time_sec =
        std::max(1, SkillInt(u"2201002", ski_lv, u"time", 10));
    auto rect = SkillGameInstance::LoadSkiR(u"2201002");
    // maplegd 的 2201002 带 always-hit marker 128：Slow 不掷命中。这里仍用
    // RunAttackCheck 取范围内目标，合并 data/miss 后按距离取最近 mob_count
    // 只（现在选怪阶段不再掷命中，miss 通常为空）。
    auto scanned = CharacterLogicSystem::RunAttackCheck(
        sf, rect, std::numeric_limits<int>::max());
    auto picked = SelectNearestTargets(scanned, sf.pos, mob_count);
    for (auto& target : picked) {
      target.hit = true;
    }
    std::shuffle(picked.begin(), picked.end(), RandomGameInstance::gen_);
    auto delay = SkillGameInstance::LoadSkiTime(sf);
    for (size_t i = 0; i < picked.size(); ++i) {
      picked[i].mob.delay = static_cast<uint64_t>(90 * i);
    }
    // maplegd slow 技能的目标列表先洗牌，再按每只 90ms 命中；用 skill
    // 包携带 targets，让命中表现/远端也能看到攻击目标。
    fbs::ClientCharacterAttackT cat;
    for (const auto& target : picked) {
      fbs::CharacterAttackT ct;
      ct.mob_index = target.mob.mob.index;
      ct.attack = std::make_unique<fbs::AttackT>();
      ct.attack->delay = delay + target.mob.delay;
      ct.attack->x = target.mob.x;
      ct.attack->y = target.mob.y;
      ct.left = sf.pos.x < target.mob.mob.pos.x;
      cat.payload.push_back(std::make_unique<fbs::CharacterAttackT>(std::move(ct)));
    }
    // maplegd SLOW_SKILLS=[2101002,2201002]：目标已被任一 Slow 时整个
    // entry 不生效（减速和降回避都不再施加）。客户端权威下在这里过滤，
    // 避免只发 kSlow 被服务端挡住、kAvoidDown 却单独落下。
    CheckMobs affected;
    for (const auto& target : picked) {
      if (IsSlowedBySlowSkill(target.mob.mob)) {
        continue;
      }
      affected.data.push_back(target.mob);
    }
    ApplyMobDebuff(GameDebuff::DebuffType::kSlow, affected, delay,
                   static_cast<uint64_t>(time_sec) * 1000, speed);
    // h1：「敌人移动速度-10、回避值-1」——x 是回避降低值，以前只处理了 speed。
    const int avoid_down =
        std::max(0, SkillInt(u"2201002", ski_lv, u"x", 0));
    if (avoid_down > 0) {
      ApplyMobDebuff(GameDebuff::DebuffType::kAvoidDown, affected, delay,
                     static_cast<uint64_t>(time_sec) * 1000, avoid_down);
    }
    SendSkill(2201002, ski_lv, cat);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 2201003 Cold Beam：单目标冰属性伤害，命中后短暂减速。
void ColdBeam() {
  GameSkill g_skill;
  g_skill.id = u"2201003";
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    const std::array actions = {u"swingO1", u"swingO2", u"swingO3"};
    std::uniform_int_distribution<> dis(0, actions.size() - 1);
    CharacterLogicSystem::RunAction(sf,
                                    actions[dis(RandomGameInstance::gen_)]);

    const int mad =
        std::max(0, SkillInt(u"2201003", ski_lv, u"mad", 0));
    const int mastery =
        std::clamp(SkillInt(u"2201003", ski_lv, u"mastery", 1), 1, 10);
    const int attack_count =
        std::max(1, SkillInt(u"2201003", ski_lv, u"attackCount", 1));
    const int time_ms =
        std::max(0, SkillInt(u"2201003", ski_lv, u"time", 0)) * 1000;
    const int speed =
        std::max(0, SkillInt(u"2201003", ski_lv, u"speed", 0));

    // maplegd：2201003 带 BAND_LINE_PROCESS=119，默认射程 300，从角色前方
    // 50px 起、y=feet-28 按 20px 分带选怪；没有地形遮挡，也没有飞行延迟。
    int spell_range = SkillInt(u"2201003", ski_lv, u"range", 0);
    if (spell_range <= 0) {
      spell_range = 300;
    }
    const int mob_count =
        SkillGameInstance::LoadSkiMobCount(u"2201003", ski_lv);
    const int direction = sf.flip ? 1 : -1;
    const int origin_x = static_cast<int>(sf.pos.x);
    const SDL_FPoint origin{sf.pos.x, sf.pos.y - 28.0f};
    const int near_x = origin_x + direction * 50;
    const int far_x = origin_x + direction * spell_range;
    auto cm = CharacterLogicSystem::RunBandLineAttackCheck(
        sf, origin, near_x, far_x, mob_count, 0, false, false);
    cm.element = u'I';
    for (auto& mob : cm.data) {
      mob.hits.assign(static_cast<size_t>(attack_count), mad);
      mob.magic_mastery = mastery;
    }
    auto delay = SkillGameInstance::LoadSkiTime(sf);
    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty() || !cm.miss.empty()) {
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, delay);
      // 全 Miss 时 cm.data 会在 CreateAttackPayload 末尾清空，但 cat 里已经有
      // 逐条 Miss 线，仍要发出去。
      ClientRequest::SendToHost(cat);
    }
    if (!cm.data.empty() && time_ms > 0) {
      // maplegd：本次攻击击杀的怪不再进入 MobDebuffs.apply；客户端按本次
      // 伤害与当前 HP 近似判断（为保持 2201003 的 kFreeze 状态）。
      CheckMobs freeze_cm;
      for (const auto& mob : cm.data) {
        const int64_t dealt = SumAttackDamageByMob(cat, mob.mob.index);
        if (dealt > 0 && dealt < mob.mob.hp) {
          freeze_cm.data.push_back(mob);
        }
      }
      if (!freeze_cm.data.empty()) {
        ApplyMobDebuff(GameDebuff::DebuffType::kFreeze, freeze_cm, delay,
                       static_cast<uint64_t>(time_ms), speed);
      }
    }
    SendSkill(2201003, ski_lv, cat);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 2201004 Thunder Bolt：范围最多 6 个目标，按 prop 概率眩晕。
void ThunderBolt() {
  GameSkill g_skill;
  g_skill.id = u"2201004";
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    const std::array actions = {u"swingO1", u"swingO2", u"swingO3"};
    std::uniform_int_distribution<> dis(0, actions.size() - 1);
    CharacterLogicSystem::RunAction(sf,
                                    actions[dis(RandomGameInstance::gen_)]);

    const int mad =
        std::max(0, SkillInt(u"2201004", ski_lv, u"mad", 0));
    const int mastery =
        std::clamp(SkillInt(u"2201004", ski_lv, u"mastery", 1), 1, 10);
    const int attack_count =
        std::max(1, SkillInt(u"2201004", ski_lv, u"attackCount", 1));
    const int mob_count =
        std::max(1, SkillInt(u"2201004", ski_lv, u"mobCount", 6));
    const int prop =
        std::clamp(SkillInt(u"2201004", ski_lv, u"prop", 0), 0, 100);
    const int stun_ms =
        std::max(0, SkillInt(u"2201004", ski_lv, u"time", 0));

    auto g_r = SkillGameInstance::LoadSkiR(u"2201004");
    // maplegd cast_area：先在 lt/rb 盒内取最近的 mobCount 只（命中与否
    // 不改变入选名额），再 shuffle；命中掷骰已改到 CreateAttackPayload 逐条
    // 伤害线处理，这里仍取完整的最近 N 只。
    auto scanned = CharacterLogicSystem::RunAttackCheck(
        sf, g_r, std::numeric_limits<int>::max());
    auto picked = SelectNearestTargets(scanned, sf.pos, mob_count);
    std::shuffle(picked.begin(), picked.end(), RandomGameInstance::gen_);
    CheckMobs cm;
    cm.element = u'L';
    for (size_t i = 0; i < picked.size(); ++i) {
      picked[i].mob.delay = static_cast<uint64_t>(90 * i);
      if (picked[i].hit) {
        cm.data.push_back(picked[i].mob);
      } else {
        cm.miss.push_back(picked[i].mob);
      }
    }
    for (int i = 0; i < static_cast<int>(cm.data.size()); ++i) {
      cm.data[i].hits.assign(static_cast<size_t>(attack_count), mad);
      cm.data[i].magic_mastery = mastery;
    }
    auto delay = SkillGameInstance::LoadSkiTime(sf);
    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty() || !cm.miss.empty()) {
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, delay);
      // 全 Miss 时 cm.data 会在 CreateAttackPayload 末尾清空，但 cat 里已经有
      // 逐条 Miss 线，仍要发出去。
      ClientRequest::SendToHost(cat);
    }
    if (!cm.data.empty() && stun_ms > 0) {
      // 095：debuff 按目标逐个判定（prop 每只怪独立 roll）；
      // maplegd：本次攻击击杀的怪不再进入 MobDebuffs.apply。
      std::uniform_int_distribution<int> roll(0, 99);
      for (const auto& m : cm.data) {
        const int64_t dealt = SumAttackDamageByMob(cat, m.mob.index);
        if (dealt <= 0 || dealt >= m.mob.hp) {
          continue;
        }
        if (roll(RandomGameInstance::gen_) >= prop) {
          continue;
        }
        CheckMobs one;
        one.data.push_back(m);
        ApplyMobDebuff(GameDebuff::DebuffType::kDizz, one, delay,
                       static_cast<uint64_t>(stun_ms));
      }
    }
    SendSkill(2201004, ski_lv, cat);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

}  // namespace

// ---------------------------------------------------------------------------
// 三转冰雷巫师（221）：元素抗性 / 魔力激化 / 冰咆哮 / 雷电枪 / 元素组合 /
// 封印 / 法术加速。数值读 Skill.wz/221.img。
// ---------------------------------------------------------------------------

namespace {

void IlElementalResistance() {
  GameSkill g_skill;
  g_skill.id = u"2210000";
  g_skill.passive = [](int lv) {
    const int res = std::max(
        {SkillInt(u"2210000", lv, u"resF", 0),
         SkillInt(u"2210000", lv, u"resI", 0),
         SkillInt(u"2210000", lv, u"resL", 0)});
    CharacterStatGameInstance::SetSkiMdef(res);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 元素增幅（2211000）：开关型；MP 消耗 +x%，魔法伤害 +y%。
void IlElementAmplification() {
  GameSkill g_skill;
  g_skill.id = u"2211000";
  g_skill.climb = true;
  g_skill.buff_stat = [](int lv, SkillBuffStat& stat) {
    stat.damage_rate += std::max(0, SkillInt(u"2211000", lv, u"y", 5));
    stat.mp_cost_rate += std::max(0, SkillInt(u"2211000", lv, u"x", 20));
  };
  g_skill.use = [g_skill](uint64_t, int lv) mutable {
    auto& ski = SkillGameInstance::ski_;
    const bool active = std::ranges::any_of(
        ski, [](const GameSkill& s) { return s.id == u"2211000"; });
    if (active) {
      std::erase_if(ski, [](const GameSkill& s) {
        return s.id == u"2211000";
      });
      SendBuffState(2211000, 0);
      CharacterStatGameInstance::Update();
      return;
    }
    g_skill.lv = static_cast<uint8_t>(lv);
    g_skill.duration = 0;
    g_skill.destroy = 0;
    g_skill.end = [] {
      std::erase_if(SkillGameInstance::ski_,
                    [](const GameSkill& s) { return s.id == u"2211000"; });
      SendBuffState(2211000, 0);
      CharacterStatGameInstance::Update();
    };
    SkillGameInstance::ski_.push_back(g_skill);
    SendBuffState(2211000, 1);
    CharacterStatGameInstance::Update();
    CharacterLogicSystem::RunAction(CharacterGameInstance::self_, u"alert2");
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 冰咆哮：4 目标魔法 + 减速。
void IceStrike() {
  GameSkill g_skill;
  g_skill.id = u"2211001";
  g_skill.can_use = [](int) {
    return IsMagicWeapon(CharacterGameInstance::self_);
  };
  g_skill.use = [](uint64_t, int lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsMagicWeapon(sf)) {
      return;
    }
    CharacterLogicSystem::RunAction(sf, u"alert2");
    auto g_r = SkillGameInstance::LoadSkiR(u"2211001");
    auto cm = CharacterLogicSystem::RunAttackCheck(
        sf, g_r,
        std::max(1, SkillGameInstance::LoadSkiMobCount(u"2211001", lv)));
    cm.element = u'I';
    const int mad = std::max(0, SkillInt(u"2211001", lv, u"mad", 60));
    const int mastery =
        std::clamp(SkillInt(u"2211001", lv, u"mastery", 1), 1, 10);
    for (auto& mob : cm.data) {
      mob.hits = {mad};
      mob.magic_mastery = mastery;
    }
    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty()) {
      const auto delay = SkillGameInstance::LoadSkiTime(sf);
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, delay);
      ClientRequest::SendToHost(cat);
      const int speed = std::max(0, SkillInt(u"2211001", lv, u"speed", 50));
      const int time_s = std::max(1, SkillInt(u"2211001", lv, u"time", 2));
      ApplyMobDebuff(GameDebuff::DebuffType::kSlow, cm, delay,
                     static_cast<uint64_t>(time_s) * 1000, speed);
    } else {
      SkillGameInstance::HandleMisses(cm, sf.pos,
                                      SkillGameInstance::LoadSkiTime(sf));
    }
    SendSkill(2211001, lv, cat);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 雷电枪：2 目标魔法 + 眩晕。
void ThunderSpear() {
  GameSkill g_skill;
  g_skill.id = u"2211002";
  g_skill.can_use = [](int) {
    return IsMagicWeapon(CharacterGameInstance::self_);
  };
  g_skill.use = [](uint64_t, int lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsMagicWeapon(sf)) {
      return;
    }
    CharacterLogicSystem::RunAction(sf, u"alert2");
    auto g_r = SkillGameInstance::LoadSkiR(u"2211002");
    auto cm = CharacterLogicSystem::RunAttackCheck(
        sf, g_r,
        std::max(1, SkillGameInstance::LoadSkiMobCount(u"2211002", lv)));
    cm.element = u'L';
    const int mad = std::max(0, SkillInt(u"2211002", lv, u"mad", 150));
    const int mastery =
        std::clamp(SkillInt(u"2211002", lv, u"mastery", 1), 1, 10);
    for (auto& mob : cm.data) {
      mob.hits = {mad};
      mob.magic_mastery = mastery;
    }
    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty()) {
      const auto delay = SkillGameInstance::LoadSkiTime(sf);
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, delay);
      ClientRequest::SendToHost(cat);
      const int prop = std::clamp(SkillInt(u"2211002", lv, u"prop", 0), 0, 100);
      std::uniform_int_distribution<int> roll(0, 99);
      if (roll(RandomGameInstance::gen_) < prop) {
        const int time_s = std::max(1, SkillInt(u"2211002", lv, u"time", 2));
        ApplyMobDebuff(GameDebuff::DebuffType::kDizz, cm, delay,
                       static_cast<uint64_t>(time_s) * 1000);
      }
    } else {
      SkillGameInstance::HandleMisses(cm, sf.pos,
                                      SkillGameInstance::LoadSkiTime(sf));
    }
    SendSkill(2211002, lv, cat);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

void IlElementComposition() {
  GameSkill g_skill;
  g_skill.id = u"2211003";
  g_skill.can_use = [](int) {
    return IsMagicWeapon(CharacterGameInstance::self_);
  };
  g_skill.use = [](uint64_t, int lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsMagicWeapon(sf)) {
      return;
    }
    CharacterLogicSystem::RunAction(sf, u"alert2");
    auto g_r = SkillGameInstance::LoadSkiR(u"2211003");
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, g_r, 1);
    // 2211003 elemAttr=il：冰+雷双属性，交给 CreateAttackPayload 自动读取。
    const int mad = std::max(0, SkillInt(u"2211003", lv, u"mad", 160));
    const int mastery =
        std::clamp(SkillInt(u"2211003", lv, u"mastery", 1), 1, 10);
    for (auto& mob : cm.data) {
      mob.hits = {mad};
      mob.magic_mastery = mastery;
    }
    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty()) {
      auto delay = SkillGameInstance::LoadSkiTime(sf);
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, delay);
      ClientRequest::SendToHost(cat);
    } else {
      SkillGameInstance::HandleMisses(cm, sf.pos,
                                      SkillGameInstance::LoadSkiTime(sf));
    }
    SendSkill(2211003, lv, cat);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

void IlSeal() {
  GameSkill g_skill;
  g_skill.id = u"2211004";
  g_skill.can_use = [](int) {
    return IsMagicWeapon(CharacterGameInstance::self_);
  };
  g_skill.use = [](uint64_t, int lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsMagicWeapon(sf)) {
      return;
    }
    CharacterLogicSystem::RunAction(sf, u"alert2");
    auto g_r = SkillGameInstance::LoadSkiR(u"2211004");
    auto cm = CharacterLogicSystem::RunAttackCheck(
        sf, g_r,
        std::max(1, SkillGameInstance::LoadSkiMobCount(u"2211004", lv)));
    SkillGameInstance::HandleMisses(cm, sf.pos,
                                    SkillGameInstance::LoadSkiTime(sf));
    const int prop = std::clamp(SkillInt(u"2211004", lv, u"prop", 0), 0, 100);
    std::uniform_int_distribution<int> roll(0, 99);
    if (!cm.data.empty() && roll(RandomGameInstance::gen_) < prop) {
      const auto delay = SkillGameInstance::LoadSkiTime(sf);
      const int time_s = std::max(1, SkillInt(u"2211004", lv, u"time", 10));
      ApplyMobDebuff(GameDebuff::DebuffType::kSeal, cm, delay,
                     static_cast<uint64_t>(time_s) * 1000);
    }
    SendSkill(2211004, lv, fbs::ClientCharacterAttackT{});
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

int il_booster_base_speed = -1;

void IlSpellBooster() {
  GameSkill g_skill;
  g_skill.id = u"2211005";
  g_skill.climb = true;
  // 三转技能不再消耗魔法石。
  g_skill.use = [](uint64_t, int lv) {
    auto& sf = CharacterGameInstance::self_;
    std::erase_if(SkillGameInstance::ski_,
                  [](const GameSkill& s) { return s.id == u"2211005"; });
    if (il_booster_base_speed < 0) {
      il_booster_base_speed = sf.attack_speed;
    }
    const int speed_up =
        std::clamp(SkillInt(u"2211005", lv, u"x", -2), -2, -1);
    sf.attack_speed = il_booster_base_speed + speed_up;
    GameSkill buff;
    buff.id = u"2211005";
    buff.lv = static_cast<uint8_t>(lv);
    const int time_s = std::max(1, SkillInt(u"2211005", lv, u"time", 100));
    buff.duration = static_cast<uint64_t>(time_s) * 1000;
    buff.destroy = Window::dt_now_ + buff.duration;
    buff.end = [] {
      std::erase_if(SkillGameInstance::ski_,
                    [](const GameSkill& s) { return s.id == u"2211005"; });
      if (il_booster_base_speed >= 0) {
        CharacterGameInstance::self_.attack_speed = il_booster_base_speed;
        il_booster_base_speed = -1;
      }
      SendBuffState(2211005, 0);
    };
    SkillGameInstance::ski_.push_back(buff);
    SendBuffState(2211005, 1);
    CharacterLogicSystem::RunAction(sf, u"alert2");
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

}  // namespace

[[maybe_unused]] static const bool r = [] {
  MpEaterPassive();
  Meditation();
  Teleport();
  Slow();
  ColdBeam();
  ThunderBolt();
  IlElementalResistance();
  IlElementAmplification();
  IceStrike();
  ThunderSpear();
  IlElementComposition();
  IlSeal();
  IlSpellBooster();
  return true;
}();

}  // namespace sdlms
