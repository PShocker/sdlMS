#include "src/client/game/game_character.h"
#include "src/client/game/game_debuff.h"
#include "src/client/game/game_skill.h"
#include "src/client/game_skill/crossbow_attack.h"
#include "src/client/game_skill/hunter_attack.h"
#include "src/client/game_instance/ball_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/request/client_request.h"
#include "src/server/server_instance/server_ball_instance.h"
#include "src/server/server_instance/server_character_instance.h"
#include "src/server/server_instance/server_mob_instance.h"

#include <SDL3/SDL_rect.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <random>
#include <string>

namespace sdlms {

namespace {

int32_t SkillInt(const char16_t* id, int lv, const char16_t* key, int32_t def) {
  return SkillGameInstance::LoadSkiLevelInt(
      std::u16string(id), static_cast<uint8_t>(std::max(1, lv)), key, def);
}

bool IsBowWeapon(const GameCharacter& c) {
  auto weapon = EquipGameInstance::LoadWeaponType(c);
  return weapon == EquipGameInstance::WeaponType::kBow ||
         weapon == EquipGameInstance::WeaponType::kCrossbow;
}

int RangeWithEye(const char16_t* id, int lv, int fallback) {
  return SkillInt(id, lv, u"range", fallback) +
         static_cast<int>(CharacterStatGameInstance::GetAttackRangeBonus());
}

}  // namespace

// 3000000 Critical Shot：暴击率 crtX，暴击伤害 crdX。
static void CriticalShot() {
  GameSkill g_skill;
  g_skill.id = u"3000000";
  g_skill.passive = [](int ski_lv) {
    const int lv = std::clamp(ski_lv, 1, 15);
    CharacterStatGameInstance::ApplyPassiveCritRate(static_cast<uint32_t>(
        std::max(0, SkillInt(u"3000000", lv, u"crtX", 0))));
    CharacterStatGameInstance::ApplyPassiveCritDamage(static_cast<uint32_t>(
        std::max(0, SkillInt(u"3000000", lv, u"crdX", 0))));
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 3000001 The Eye of Amazon：增加射程 range。
static void EyeOfAmazon() {
  GameSkill g_skill;
  g_skill.id = u"3000001";
  g_skill.passive = [](int ski_lv) {
    const int lv = std::clamp(ski_lv, 1, 15);
    CharacterStatGameInstance::ApplyPassiveAttackRange(static_cast<uint32_t>(
        std::max(0, SkillInt(u"3000001", lv, u"range", 0))));
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 3001000 Focus：短时间提高命中与回避。
static void Focus() {
  GameSkill g_skill;
  g_skill.id = u"3001000";
  g_skill.climb = true;
  // WZ level/N/indieAcc + indieEva：原来只压了 buff 图标，属性没生效。
  g_skill.buff_stat = [](int lv, SkillBuffStat& stat) {
    stat.acc += SkillInt(u"3001000", lv, u"indieAcc", 0);
    stat.eva += SkillInt(u"3001000", lv, u"indieEva", 0);
  };

  g_skill.end = []() {
    auto& ski = SkillGameInstance::ski_;
    auto it = std::ranges::find_if(
        ski, [](const GameSkill& s) { return s.id == u"3001000"; });
    if (it != ski.end()) {
      ski.erase(it);
      CharacterStatGameInstance::Update();
      fbs::StateT st;
      st.state = fbs::StateEnum_BUFF_SKILL;
      st.val = 3001000;
      st.sub_val = 0;
      CharacterLogicSystem::ccs_.payload.push_back(
          std::make_unique<fbs::StateT>(st));
    }
  };

  g_skill.use = [g_skill](uint64_t client_id, int ski_lv) mutable {
    auto& sf = CharacterGameInstance::self_;
    auto& ski = SkillGameInstance::ski_;
    g_skill.end();

    const int lv = std::clamp(ski_lv, 1, 20);
    int duration_sec = SkillInt(u"3001000", lv, u"time", 0);
    if (duration_sec <= 0) {
      duration_sec = 70;
    }
    g_skill.lv = static_cast<uint8_t>(lv);
    g_skill.duration = static_cast<uint64_t>(duration_sec) * 1000;
    g_skill.destroy = Window::dt_now_ + g_skill.duration;
    ski.push_back(g_skill);

    CharacterLogicSystem::RunAction(sf, u"alert2");
    CharacterStatGameInstance::Update();

    auto ckt = SkillGameInstance::CreateSkillPayload(3001000, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);

    fbs::StateT st;
    st.state = fbs::StateEnum_BUFF_SKILL;
    st.val = 3001000;
    st.sub_val = 1;
    CharacterLogicSystem::ccs_.payload.push_back(
        std::make_unique<fbs::StateT>(st));
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 3001001 Arrow Blow：单箭，160% -> 240%。
static void ArrowBlow() {
  GameSkill g_skill;
  g_skill.id = u"3001001";
  g_skill.can_use = [](int lv) {
    auto& sf = CharacterGameInstance::self_;
    // 无形箭下 HasAmmo 为 true：不消耗箭矢，无箭也能射。
    return IsBowWeapon(sf) && SkillGameInstance::HasAmmo(u"3001001", lv);
  };
  g_skill.use = [](uint64_t client_id, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsBowWeapon(sf)) {
      return;
    }
    if (!SkillGameInstance::ConsumeAmmo(u"3001001", ski_lv)) {
      return;
    }

    CharacterLogicSystem::RunAttackAction(sf, true);
    const int range = RangeWithEye(u"3001001", ski_lv, 350);
    // maplegd player_combat.try_skill：3001001 是 SHOOT 技能且带 process 119，
    // 走 shoot_skill 的 band-line —— 从身前 SHOT_START(65) 起、y = feet-28 按
    // 20px 分带扫到射程（技能自带 range 350 + The Eye of Amazon）。
    const int direction = sf.flip ? 1 : -1;
    const SDL_FPoint arrow_origin{sf.pos.x, sf.pos.y - 28.0f};
    const int near_x = static_cast<int>(sf.pos.x) + direction * 65;
    const int far_x = static_cast<int>(sf.pos.x) + direction * range;
    auto cm = CharacterLogicSystem::RunBandLineAttackCheck(
        sf, arrow_origin, near_x, far_x, 1, 0, false, false);

    const int32_t damage =
        std::max<int32_t>(0, SkillInt(u"3001001", ski_lv, u"damage", 0));
    auto delay = SkillGameInstance::LoadSkiTime(sf);
    auto pos = sf.pos;
    pos.y -= 28;
    auto page = sf.page;
    SDL_FPoint goal = pos;
    goal.x += sf.flip ? range : -range;

    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty()) {
      cm.data[0].y = 0;
      cm.data[0].hits = {damage};
    }
    auto cct = BallGameInstance::CreateBallPayload(
        cm, pos, goal, delay, page, 700, u"300.img/skill/3001001/ball");
    // Arrow Blow 即使没有命中，也要显示箭矢飞行。
    ClientRequest::SendToHost(cct);
    ServerBallInstance::HandleServerB(cct.payload);
    if (!cm.data.empty()) {
      auto d = BallGameInstance::LoadBallTime(cct);
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, d);
      ClientRequest::SendToHost(cat);
      TriggerBowFinalAttack(cm, d);
      TriggerCrossbowFinalAttack(cm, d);
    }

    auto ckt = SkillGameInstance::CreateSkillPayload(cat, 3001001, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 3001002 Double Shot：连续两支箭，每支 80% -> 120%。
static void DoubleShot() {
  GameSkill g_skill;
  g_skill.id = u"3001002";
  g_skill.can_use = [](int lv) {
    auto& sf = CharacterGameInstance::self_;
    return IsBowWeapon(sf) && SkillGameInstance::HasAmmo(u"3001002", lv);
  };
  g_skill.use = [](uint64_t client_id, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsBowWeapon(sf)) {
      return;
    }
    if (!SkillGameInstance::ConsumeAmmo(u"3001002", ski_lv)) {
      return;
    }

    CharacterLogicSystem::RunAttackAction(sf, true);
    // maplegd player_combat.try_skill：3001002 没有 range 字段，射程 = 弓 300 +
    // The Eye of Amazon；带 process 119 走 band-line（身前 65px 起、feet-28）。
    const int skill_range = SkillInt(u"3001002", ski_lv, u"range", 0);
    const int range =
        (skill_range > 0 ? skill_range : 300) +
        static_cast<int>(CharacterStatGameInstance::GetAttackRangeBonus());
    const int direction = sf.flip ? 1 : -1;
    const SDL_FPoint arrow_origin{sf.pos.x, sf.pos.y - 28.0f};
    const int near_x = static_cast<int>(sf.pos.x) + direction * 65;
    const int far_x = static_cast<int>(sf.pos.x) + direction * range;
    auto cm = CharacterLogicSystem::RunBandLineAttackCheck(
        sf, arrow_origin, near_x, far_x, 1, 0, false, false);

    const int32_t damage =
        std::max<int32_t>(0, SkillInt(u"3001002", ski_lv, u"damage", 0));
    auto delay = SkillGameInstance::LoadSkiTime(sf);
    auto pos = sf.pos;
    pos.y -= 32;
    auto page = sf.page;
    SDL_FPoint goal = pos;
    goal.x += sf.flip ? range : -range;
    auto ball = PackageGameInstance::LoadActiveBall();
    // 无形箭下没有箭矢：LoadBallPath 返回技能自己的 ball。
    auto arrow_path = BallGameInstance::LoadBallPath(
        ball != nullptr ? (*ball)->id : std::u16string{});

    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty()) {
      cm.data[0].hits = {damage, damage};
    }
    auto cct = BallGameInstance::CreateBallPayload(cm, pos, goal, delay, page,
                                                   750, arrow_path);
    if (!cm.data.empty() && cct.payload->ball->mob_index != UINT32_MAX &&
        cct.payload->ball->y2 >= -8) {
      cct.payload->ball->y2 -= 8;
    }
    if (!cm.data.empty()) {
      auto d = BallGameInstance::LoadBallTime(cct);
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, d, 120, "", "");
      ClientRequest::SendToHost(cat);
      TriggerBowFinalAttack(cm, d);
      TriggerCrossbowFinalAttack(cm, d);
    }

    // Double Shot 即使没有命中，也要显示两支箭的飞行。
    for (int i = 0; i < 2; ++i) {
      cct.payload->ball->y1 = sf.pos.y - 28;
      cct.payload->ball->y2 += i * 8;
      ClientRequest::SendToHost(cct);
      ServerBallInstance::HandleServerB(cct.payload);
    }

    auto ckt = SkillGameInstance::CreateSkillPayload(cat, 3001002, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 3001003 Power Knockback：把多个敌人向后击退，不造成眩晕。
// 本地数据：lt/rb 盒 (-130,-80)→(-150,-80) / rb (0,0)、mobCount 3→6、
// damage 105→180、**x 160→200 = 击退距离**、prop 100 = 击退成功率、
// mpCon 12→8。String h1：「MP -12; Damage 105%, Knockbacks up to 3 enemies by
// 160; Range 130」；desc：「This attack always hits as a critical」。
static void PowerKnockback() {
  GameSkill g_skill;
  g_skill.id = u"3001003";
  g_skill.fall = true;
  g_skill.can_use = [](int) {
    return IsBowWeapon(CharacterGameInstance::self_);
  };
  g_skill.use = [](uint64_t client_id, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsBowWeapon(sf)) {
      return;
    }

    CharacterLogicSystem::RunAttackAction(sf, false);
    const int mob_count = SkillGameInstance::LoadSkiMobCount(
        u"3001003", static_cast<uint8_t>(std::max(1, ski_lv)));
    const int attack_count = SkillGameInstance::LoadSkiAtkCount(
        u"3001003", static_cast<uint8_t>(std::max(1, ski_lv)));
    // maplegd CharacterAttack.start：有技能自带 lt/rb 盒就**只用盒子**
    //（不再走 afterimage 框，也不做 _stretch_front）。本地 3001003 有 lt/rb。
    auto g_r = SkillGameInstance::LoadSkiR(u"3001003");
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, g_r, mob_count);
    const int32_t damage =
        std::max<int32_t>(0, SkillInt(u"3001003", ski_lv, u"damage", 0));
    // maplegd player_combat._play_swing：Power Knockback 的 prop 每攻击掷一次
    // 决定这一击要不要击退（"Classic World rolls Power Knockback's prop once
    // per attack"）。本地 prop 恒 100，但数据一改就得跟着走。
    const int push_prop =
        std::clamp(SkillInt(u"3001003", ski_lv, u"prop", 0), 0, 100);
    bool push = false;
    {
      std::uniform_int_distribution<int> roll(0, 99);
      push = push_prop > 0 && roll(RandomGameInstance::gen_) < push_prop;
    }
    // 击退距离取自 WZ 的 x（160→200）。以前这里读一个本数据里不存在的
    // `range`（兜底 130）再套 "140/170/200" 的换算，恒得 140。
    const float knockback =
        push ? static_cast<float>(std::max(0, SkillInt(u"3001003", ski_lv, u"x", 0)))
             : 0.0f;

    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty()) {
      for (auto& mob : cm.data) {
        mob.hits.assign(static_cast<size_t>(attack_count), damage);
        // maplegd DamageFormulas.ALWAYS_CRITICAL_SKILLS = [3001003]。
        mob.force_critical = true;
      }
      auto delay = SkillGameInstance::LoadSkiTime(sf);
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, delay, 60, "",
                                                   "", knockback);
      ClientRequest::SendToHost(cat);
    } else {
      SkillGameInstance::HandleMisses(cm, sf.pos,
                                      SkillGameInstance::LoadSkiTime(sf));
    }

    auto ckt = SkillGameInstance::CreateSkillPayload(cat, 3001003, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

[[maybe_unused]] static const bool r = [] {
  CriticalShot();
  EyeOfAmazon();
  Focus();
  ArrowBlow();
  DoubleShot();
  PowerKnockback();
  return true;
}();

}  // namespace sdlms
