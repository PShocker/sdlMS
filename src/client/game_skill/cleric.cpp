#include "src/client/game/game_effect.h"
#include "src/client/game/game_skill.h"
#include "src/client/game/game_triangle.h"
#include "src/client/game_instance/ball_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/foothold_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/keyboard_game_instance.h"
#include "src/client/game_instance/map_info_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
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
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_ball_instance.h"
#include "src/server/server_instance/server_character_instance.h"

#include <SDL3/SDL_rect.h>
#include <wz/Node.h>
#include <wz/Property.h>
#include <algorithm>
#include <cmath>
#include <random>
#include <any>
#include <cstdint>
#include <memory>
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

void MpEaterPassive() {
  GameSkill g_skill;
  g_skill.id = u"2300000";
  g_skill.passive = [](int) {};
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 2301000 Teleport：按方向键瞬移 WZ range。
void Teleport() {
  GameSkill g_skill;
  g_skill.id = u"2301000";
  g_skill.can_use = [](int) {
    return !CharacterLogicSystem::IsTeleportLocked() &&
           IsMagicWeapon(CharacterGameInstance::self_);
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
    e->id = u"2301000";
    return true;
  };
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    if (CharacterLogicSystem::IsTeleportLocked() || !IsMagicWeapon(sf)) {
      return;
    }
    // 095：Teleport 无 cooltime（WZ 2301000 无该字段），连发频率由
    // 传送动作的动画时延自然限制；原先的 500ms 自创冷却已去掉。
    const int range = std::max(1, SkillInt(u"2301000", ski_lv, u"range", 110));
    auto up = KeyboardGameInstance::FindKeyByVal("up");
    auto down = KeyboardGameInstance::FindKeyByVal("down");
    auto left = KeyboardGameInstance::FindKeyByVal("left");
    auto right = KeyboardGameInstance::FindKeyByVal("right");

    auto x = sf.pos.x;
    auto y = sf.pos.y;
    if (Window::keyboard_state_[right]) {
      x += range;
    } else if (Window::keyboard_state_[left]) {
      x -= range;
    } else if (Window::keyboard_state_[down]) {
      y += range;
    } else if (Window::keyboard_state_[up]) {
      y -= range;
    }

    const auto& fhs = FootholdGameInstance::data_;
    auto border =
        MapInfoGameInstance::LoadMrBorder(SceneSystemInstance::map_id_);
    auto [l, t, r, b] = border;
    x = std::clamp(x, l, r);
    y = std::clamp(y, t, b);
    if (y != sf.pos.y) {
      auto ins = Physic::FallIntersectPos(sf.pos, {x, y}, fhs);
      if (!ins.empty()) {
        if (sf.pos.y < y) {
          sf.pos = ins.rbegin()->second.pos;
          CharacterLogicSystem::self_fh_ = ins.rbegin()->second.fh.id;
        } else {
          sf.pos = ins.begin()->second.pos;
          CharacterLogicSystem::self_fh_ = ins.begin()->second.fh.id;
        }
      }
    } else if (x != sf.pos.x) {
      auto ins = Physic::FallIntersectPos({x, y}, {x, y + 70}, fhs);
      if (!ins.empty()) {
        sf.pos = ins.begin()->second.pos;
        CharacterLogicSystem::self_fh_ = ins.begin()->second.fh.id;
      } else {
        auto ins2 = Physic::FallIntersectPos({x, y}, {x, y - 70}, fhs);
        if (!ins2.empty()) {
          sf.pos = ins2.rbegin()->second.pos;
          CharacterLogicSystem::self_fh_ = ins2.begin()->second.fh.id;
        }
      }
    }
    CharacterLogicSystem::self_hspeed_ = 0;
    CharacterLogicSystem::self_vspeed_ = 0;
    CharacterLogicSystem::StartTeleportLockout();
    SendSkill(2301000, ski_lv, fbs::ClientCharacterAttackT{});
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 2301001 Heal：范围恢复队伍 HP，并对范围内 undead 怪物造成治疗量伤害。
// maplegd player_combat._try_heal：绳/梯上不能用（climb 保持 false），
// 所以在绳子上按 Heal 会被 RunSkill 直接拒绝。
void Heal() {
  GameSkill g_skill;
  g_skill.id = u"2301001";
  g_skill.can_use = [](int) {
    return IsMagicWeapon(CharacterGameInstance::self_);
  };
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsMagicWeapon(sf)) {
      return;
    }
    auto action_type = CharacterLogicSystem::LoadActionType(sf);
    if (action_type != CharacterLogicSystem::ActionEnum::kClimb) {
      CharacterLogicSystem::RunAction(sf, u"alert2");
    } else {
      CharacterLogicSystem::self_climb_animate_cooldown_ =
          Window::dt_now_ + 700;
    }

    // maplegd DamageFormulas.get_heal_pool：治疗量 =
    //   ((INT×r + LUK) / 1000 + 2.5) × MagicTotal × (x/100) × ((t-1)×0.5 + 1) / t
    // 其中 r ~ U(0.1, 1.2)、x 是 WZ 的治愈率（40→100）、t 是被治疗人数。
    // 以前这里是 x + 魔法力/2 的本地近似，和 095 的公式不一致。
    const int heal_base = std::max(1, SkillInt(u"2301001", ski_lv, u"x", 40));
    std::uniform_real_distribution<double> heal_roll(0.1, 1.2);
    const int healed = 1;  // 单机只治疗自己（组队治疗暂未实现）
    const double heal_pool =
        ((static_cast<double>(CharacterStatGameInstance::GetIntPoint()) *
              heal_roll(RandomGameInstance::gen_) +
          static_cast<double>(CharacterStatGameInstance::GetLukPoint())) /
             1000.0 +
         2.5) *
        static_cast<double>(CharacterStatGameInstance::GetMagicTotal()) *
        (static_cast<double>(heal_base) / 100.0) *
        ((static_cast<double>(healed) - 1.0) * 0.5 + 1.0);
    const int heal =
        static_cast<int>(std::max(1.0, std::trunc(heal_pool / healed)));
    CharacterStatGameInstance::SetHp(
        std::min(CharacterStatGameInstance::GetHpMax(),
                 CharacterStatGameInstance::GetHp() + heal));

    const int mob_count =
        std::max(1, SkillInt(u"2301001", ski_lv, u"mobCount", 6));
    auto rect = SkillGameInstance::LoadSkiR(u"2301001");
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, rect, mob_count);
    CheckMobs damage_cm;
    for (auto& mob : cm.data) {
      auto* info = MobGameInstance::LoadMobInfo(mob.mob.id);
      auto* undead = info == nullptr ? nullptr : info->get_child(u"undead");
      if (undead == nullptr || undead->type != wz::Type::Int ||
          static_cast<wz::Property<int>*>(undead)->get() == 0) {
        continue;
      }
      damage_cm.data.push_back(std::move(mob));
    }
    if (!damage_cm.data.empty()) {
      // MeowDB Heal（对不死怪伤害分支）：
      //   Pool = ((INT×r + LUK) / 1000 + 2.5) × MagicTotal × S，
      //   r ~ U(0.1, 1.2)，S = 治愈率 x / 100；
      //   t = max(2, 人物 + 不死怪数)，每只伤害 = Pool×(1+0.5×(t-1))/t/1.5。
      //   注：+1 为施法者自己；组队时范围内队友也应计入 t（当前未检测队友）。
      // 治疗量本身（对自己/队友）保持本地现有规则（指南未确认 receiver 侧）。
      std::uniform_real_distribution<double> r_dist(0.1, 1.2);
      const double r = r_dist(RandomGameInstance::gen_);
      const double pool =
          ((static_cast<double>(CharacterStatGameInstance::GetIntPoint()) * r +
            static_cast<double>(CharacterStatGameInstance::GetLukPoint())) /
               1000.0 +
           2.5) *
          static_cast<double>(CharacterStatGameInstance::GetMagicTotal()) *
          (static_cast<double>(heal_base) / 100.0);
      const int t = std::max(2, static_cast<int>(damage_cm.data.size()) + 1);
      const auto damage = static_cast<uint32_t>(std::max<int64_t>(
          1, static_cast<int64_t>(
                 std::trunc(pool * (1.0 + 0.5 * (t - 1)) / t / 1.5))));
      for (auto& mob : damage_cm.data) {
        mob.hits = {damage};
        mob.raw_damage = true;
      }
    }
    auto delay = SkillGameInstance::LoadSkiTime(sf);
    fbs::ClientCharacterAttackT cat;
    if (!damage_cm.data.empty()) {
      cat = SkillGameInstance::CreateAttackPayload(damage_cm, sf.pos, delay);
      ClientRequest::SendToHost(cat);
    }
    SendSkill(2301001, ski_lv, cat);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 2301002 Invincible：减少物理伤害，并让接触伤害来源受到无属性魔法伤害。
void Invincible() {
  GameSkill g_skill;
  g_skill.id = u"2301002";
  g_skill.climb = true;
  g_skill.can_use = [](int) {
    // 前置（Heal 5 级）走本地 WZ req 表（RunSkill 统一判定）。
    return IsMagicWeapon(CharacterGameInstance::self_);
  };
  g_skill.buff_stat = [](int lv, SkillBuffStat& stat) {
    // 095 nInvincible：x% 直接削减最终物理伤害（不是加防）。
    stat.damage_reduce += SkillInt(u"2301002", lv, u"x", 0);
  };
  // h1：「受到的物理伤害-10%，以基础攻击力10造成无属性魔法伤害，持续100秒」
  // → 被击时按 WZ 的 dot% 用魔法公式反弹一次无属性伤害（和 Power Guard
  // 1111005 同一套回包方式）。以前只做了减伤，dot 部分没实现。
  g_skill.hit = [](GameMob* mob, uint64_t damage) -> uint64_t {
    const uint8_t lv = JobSkillGameInstance::LoadSkiLevel(u"2301002");
    if (lv == 0 || mob == nullptr) {
      return damage;
    }
    const int dot = std::max(0, SkillInt(u"2301002", lv, u"dot", 0));
    if (dot <= 0) {
      return damage;
    }
    const uint32_t reflect = CharacterStatGameInstance::RollMagicDamage(
        static_cast<uint32_t>(dot), 1, *mob, nullptr);
    fbs::ClientCharacterAttackT cat;
    fbs::CharacterAttackT ct;
    ct.mob_index = mob->index;
    ct.attack = std::make_unique<fbs::AttackT>();
    ct.attack->num = std::max<uint64_t>(1, reflect);
    ct.attack->delay = 0;
    ct.left = CharacterGameInstance::self_.pos.x < mob->pos.x;
    cat.payload.push_back(
        std::make_unique<fbs::CharacterAttackT>(std::move(ct)));
    ClientRequest::SendToHost(cat);
    return damage;
  };
  g_skill.end = []() {
    std::erase_if(SkillGameInstance::ski_,
                  [](const GameSkill& s) { return s.id == u"2301002"; });
    CharacterStatGameInstance::Update();
  };
  g_skill.use = [g_skill](uint64_t client_id, int ski_lv) mutable {
    g_skill.end();
    g_skill.lv = static_cast<uint8_t>(std::clamp(ski_lv, 1, 20));
    const uint64_t duration =
        static_cast<uint64_t>(
            std::max(1, SkillInt(u"2301002", g_skill.lv, u"time", 100))) *
        1000;
    g_skill.duration = duration;
    g_skill.destroy = Window::dt_now_ + duration;
    SkillGameInstance::ski_.push_back(g_skill);
    CharacterStatGameInstance::Update();
    SendBuffState(2301002, 1);
    if (client_id == 0) {
      auto& sf = CharacterGameInstance::self_;
      auto action_type = CharacterLogicSystem::LoadActionType(sf);
      if (action_type != CharacterLogicSystem::ActionEnum::kClimb) {
        CharacterLogicSystem::RunAction(sf, u"alert2");
      } else {
        CharacterLogicSystem::self_climb_animate_cooldown_ =
            Window::dt_now_ + 700;
      }
      SendSkill(2301002, g_skill.lv, fbs::ClientCharacterAttackT{});
    }
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 2301003 Bless：提升队伍命中/回避。
void Bless() {
  GameSkill g_skill;
  g_skill.id = u"2301003";
  g_skill.climb = true;
  g_skill.can_use = [](int) {
    // 前置（Invincible 5 级）走本地 WZ req 表（RunSkill 统一判定）。
    return IsMagicWeapon(CharacterGameInstance::self_);
  };
  g_skill.buff_stat = [](int lv, SkillBuffStat& stat) {
    stat.acc += SkillInt(u"2301003", lv, u"indieAcc", 0);
    stat.eva += SkillInt(u"2301003", lv, u"indieEva", 0);
  };
  g_skill.end = []() {
    std::erase_if(SkillGameInstance::ski_,
                  [](const GameSkill& s) { return s.id == u"2301003"; });
    CharacterStatGameInstance::Update();
  };
  g_skill.use = [g_skill](uint64_t client_id, int ski_lv) mutable {
    g_skill.end();
    g_skill.lv = static_cast<uint8_t>(std::clamp(ski_lv, 1, 20));
    const uint64_t duration =
        static_cast<uint64_t>(
            std::max(1, SkillInt(u"2301003", g_skill.lv, u"time", 100))) *
        1000;
    g_skill.duration = duration;
    g_skill.destroy = Window::dt_now_ + duration;
    SkillGameInstance::ski_.push_back(g_skill);
    CharacterStatGameInstance::Update();
    SendBuffState(2301003, 1);
    if (client_id != 0) {
      return;
    }
    auto& sf = CharacterGameInstance::self_;
    auto action_type = CharacterLogicSystem::LoadActionType(sf);
    if (action_type != CharacterLogicSystem::ActionEnum::kClimb) {
      CharacterLogicSystem::RunAction(sf, u"alert2");
    } else {
      CharacterLogicSystem::self_climb_animate_cooldown_ =
          Window::dt_now_ + 700;
    }
    auto g_r = SkillGameInstance::LoadSkiR(u"2301003");
    auto players = CharacterLogicSystem::RunBuffCheck(sf, g_r);
    auto ckt =
        SkillGameInstance::CreateSkillPayload(players, 2301003, g_skill.lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, g_skill.lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 2301004 Holy Arrow：发射 3 支圣箭，最多命中 3 个目标。
void HolyArrow() {
  GameSkill g_skill;
  g_skill.id = u"2301004";
  g_skill.can_use = [](int) {
    return IsMagicWeapon(CharacterGameInstance::self_);
  };
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsMagicWeapon(sf)) {
      return;
    }
    CharacterLogicSystem::RunAction(sf, u"shoot1");

    const int mad = std::max(0, SkillInt(u"2301004", ski_lv, u"mad", 0));
    const int mastery =
        std::clamp(SkillInt(u"2301004", ski_lv, u"mastery", 1), 1, 10);
    const int attack_count =
        std::max(1, SkillInt(u"2301004", ski_lv, u"attackCount", 1));
    const int bullet_count =
        std::max(1, SkillInt(u"2301004", ski_lv, u"bulletCount", 3));
    // 095：弹道穿透型技能，目标数取 WZ mobCount（本地 2301004 = 3）。
    const int target_count =
        std::max(1, SkillInt(u"2301004", ski_lv, u"mobCount", 1));

    GameTriangle tri = {{
        SDL_FPoint{-400, -100},
        SDL_FPoint{-400, 100},
        SDL_FPoint{0, -30},
    }};
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, tri, target_count);
    // 2301004 elemAttr is read from WZ by CreateAttackPayload; do not force 'P'.
    for (auto& mob : cm.data) {
      // One damage packet for all three arrows: 3 hits, 120ms apart.
      mob.hits.assign(static_cast<size_t>(attack_count * bullet_count), mad);
      mob.magic_mastery = mastery;
    }

    const auto delay = SkillGameInstance::LoadSkiTime(sf);
    const int ball_delay =
        std::max(0, SkillInt(u"2301004", ski_lv, u"ballDelay", 150));
    auto pos = sf.pos;
    pos.y -= 30;
    SDL_FPoint goal = pos;
    goal.x += sf.flip ? 400 : -400;

    uint64_t impact = delay;
    bool hit = false;
    const bool had_target = !cm.data.empty();
    bool blocked = false;
    SDL_FPoint shared_end = goal;
    for (int i = 0; i < bullet_count; ++i) {
      // All arrows share the first arrow's resolved target/terrain result.
      auto ball_cm = cm;
      SDL_FPoint arrow_goal = blocked ? shared_end : goal;
      auto cct = BallGameInstance::CreateBallPayload(
          ball_cm, pos, arrow_goal, delay + i * ball_delay, sf.page, 700,
          u"230.img/skill/2301004/ball");
      if (blocked) {
        // Terrain stopped the first arrow; later arrows stop at the same point.
        cct.payload->ball->x2 = shared_end.x;
        cct.payload->ball->y2 = shared_end.y;
      }
      ClientRequest::SendToHost(cct);
      ServerBallInstance::HandleServerB(cct.payload);
      if (i == 0) {
        cm = std::move(ball_cm);
        impact = BallGameInstance::LoadBallTime(cct);
        hit = !cm.data.empty();
        if (had_target && !hit) {
          blocked = true;
          shared_end = {cct.payload->ball->x2, cct.payload->ball->y2};
        }
      }
    }

    fbs::ClientCharacterAttackT cat;
    if (hit) {
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, impact, 120,
                                                  "", "");
      ClientRequest::SendToHost(cat);
    }
    SendSkill(2301004, ski_lv, cat);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

}  // namespace

[[maybe_unused]] static const bool r = [] {
  MpEaterPassive();
  Teleport();
  Heal();
  Invincible();
  Bless();
  HolyArrow();
  return true;
}();

}  // namespace sdlms
