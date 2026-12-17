#include "src/client/game/game_character.h"
#include "src/client/game/game_skill.h"
#include "src/client/game_skill/assassin_attack.h"
#include "src/client/game_instance/ball_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/request/client_request.h"
#include "src/client/game_skill/shadow_partner_ball.h"
#include "src/server/server_instance/server_ball_instance.h"
#include "src/server/server_instance/server_character_instance.h"

#include <SDL3/SDL_rect.h>

#include <algorithm>
#include <cstdint>
#include <flat_map>
#include <memory>
#include <random>
#include <string>

namespace sdlms {

namespace {

int SkillInt(const char16_t* id, int lv, const char16_t* key, int32_t def) {
  return SkillGameInstance::LoadSkiLevelInt(
      std::u16string(id), static_cast<uint8_t>(std::max(1, lv)), key, def);
}

bool IsClaw(const GameCharacter& c) {
  return EquipGameInstance::LoadWeaponType(c) ==
         EquipGameInstance::WeaponType::kClaw;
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

// 4100000 Claw Mastery
static void ClawMastery() {
  GameSkill g_skill;
  g_skill.id = u"4100000";
  g_skill.passive = [](int ski_lv) {
    const auto& sf = CharacterGameInstance::self_;
    if (!IsClaw(sf)) {
      return;
    }
    const int lv = std::clamp(ski_lv, 1, 20);
    CharacterStatGameInstance::SetSkiPro(
        SkillInt(u"4100000", lv, u"mastery", 0));
    // CW 文案（h1）：「拳套熟练度等级1，攻击力+1，5%概率回收已使用的飞镖」
    // → x（1~20）是攻击力加成（maplegd Passives.MASTERIES 把 4100000 的 x
    //   映射到 attack_power），prop（5~25）是回收飞镖概率
    //   （由 SkillGameInstance::ClawMasteryRetrieves 消费）。
    CharacterStatGameInstance::ApplyPassivePad(
        std::max(0, SkillInt(u"4100000", lv, u"x", 0)));
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 4100001 Critical Throw
static void CriticalThrow() {
  GameSkill g_skill;
  g_skill.id = u"4100001";
  g_skill.passive = [](int ski_lv) {
    // maplegd 的 4100001 没有武器表（任意武器）；前置 Claw Mastery 3
    // 由 CharacterStatGameInstance 的被动重算统一检查。
    const int lv = std::clamp(ski_lv, 1, 30);
    CharacterStatGameInstance::ApplyPassiveCritRate(static_cast<uint32_t>(
        std::max(0, SkillInt(u"4100001", lv, u"crtX", 0))));
    CharacterStatGameInstance::ApplyPassiveCritDamage(static_cast<uint32_t>(
        std::max(0, SkillInt(u"4100001", lv, u"crdX", 0))));
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 4100002 Critical Recovery
static void CriticalRecoveryPassive() {
  GameSkill g_skill;
  g_skill.id = u"4100002";
  g_skill.passive = [](int) {};
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 4101000 Claw Booster
int claw_booster_base_speed = 0;
bool claw_booster_active = false;

void EndClawBooster() {
  if (!claw_booster_active) {
    return;
  }
  claw_booster_active = false;
  CharacterGameInstance::self_.attack_speed = claw_booster_base_speed;
}

static void ClawBooster() {
  GameSkill g_skill;
  g_skill.id = u"4101000";
  g_skill.fall = true;
  g_skill.climb = true;
  g_skill.can_use = [](int ski_lv) {
    const auto& sf = CharacterGameInstance::self_;
    // 前置（爪精通 5 级）走本地 WZ req 表（RunSkill 统一判定）。
    return IsClaw(sf) &&
           CharacterStatGameInstance::GetHp() >
               SkillInt(u"4101000", ski_lv, u"hpCon", 0);
  };
  g_skill.use = [g_skill](uint64_t, int ski_lv) mutable {
    auto& sf = CharacterGameInstance::self_;
    if (!IsClaw(sf)) {
      return;
    }
    const int lv = std::clamp(ski_lv, 1, 20);
    const int hp_con = SkillInt(u"4101000", lv, u"hpCon", 0);
    if (CharacterStatGameInstance::GetHp() <= hp_con) {
      return;
    }
    CharacterLogicSystem::RunAction(sf, u"alert2");
    EndClawBooster();
    std::erase_if(SkillGameInstance::ski_,
                  [](const GameSkill& s) { return s.id == u"4101000"; });
    CharacterStatGameInstance::SetHp(
        CharacterStatGameInstance::GetHp() - hp_con);
    claw_booster_base_speed = sf.attack_speed;
    claw_booster_active = true;
    sf.attack_speed += SkillInt(u"4101000", lv, u"x", -2);

    const int time_sec =
        std::max(1, SkillInt(u"4101000", lv, u"time", 1));
    g_skill.lv = static_cast<uint8_t>(lv);
    g_skill.duration = static_cast<uint64_t>(time_sec) * 1000;
    g_skill.destroy = Window::dt_now_ + g_skill.duration;
    g_skill.end = []() {
      std::erase_if(SkillGameInstance::ski_,
                    [](const GameSkill& s) { return s.id == u"4101000"; });
      EndClawBooster();
      SendBuffState(4101000, 0);
      CharacterStatGameInstance::Update();
    };
    SkillGameInstance::ski_.push_back(g_skill);
    SendBuffState(4101000, 1);
    SendSkill(4101000, lv, fbs::ClientCharacterAttackT{});
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 4101001 Haste
static void Haste() {
  GameSkill g_skill;
  g_skill.id = u"4101001";
  g_skill.fall = true;
  g_skill.climb = true;
  g_skill.buff_stat = [](int lv, SkillBuffStat& stat) {
    stat.speed = std::max(0, SkillInt(u"4101001", lv, u"indieSpeed", 0));
    stat.jump = std::max(0, SkillInt(u"4101001", lv, u"indieJump", 0));
  };
  g_skill.end = []() {
    std::erase_if(SkillGameInstance::ski_,
                  [](const GameSkill& s) { return s.id == u"4101001"; });
    CharacterStatGameInstance::Update();
    SendBuffState(4101001, 0);
  };
  g_skill.use = [g_skill](uint64_t client_id, int ski_lv) mutable {
    auto& sf = CharacterGameInstance::self_;
    // 只有本机真实施法才播放施法动作；被队友的 Haste 命中时（client_id
    // != 0）只需获得属性与 affected，不重播 alert2。
    if (client_id == 0) {
      CharacterLogicSystem::RunAction(sf, u"alert2");
    }
    g_skill.end();
    g_skill.lv = static_cast<uint8_t>(std::clamp(ski_lv, 1, 20));
    g_skill.duration =
        static_cast<uint64_t>(std::max(
            1, SkillInt(u"4101001", g_skill.lv, u"time", 100))) *
        1000;
    g_skill.destroy = Window::dt_now_ + g_skill.duration;
    SkillGameInstance::ski_.push_back(g_skill);
    CharacterStatGameInstance::Update();
    SendBuffState(4101001, 1);
    if (client_id != 0) {
      return;
    }
    auto r = SkillGameInstance::LoadSkiR(u"4101001");
    auto players = CharacterLogicSystem::RunBuffCheck(sf, r);
    auto ckt =
        SkillGameInstance::CreateSkillPayload(players, 4101001, g_skill.lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, g_skill.lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 4101002 Drain
static void Drain() {
  GameSkill g_skill;
  g_skill.id = u"4101002";
  g_skill.fall = true;
  g_skill.can_use = [](int) {
    return IsClaw(CharacterGameInstance::self_) &&
           PackageGameInstance::LoadActiveBall() != nullptr;
  };
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsClaw(sf)) {
      return;
    }
    auto ball = PackageGameInstance::LoadActiveBall();
    if (ball == nullptr) {
      return;
    }
    CharacterLogicSystem::RunAttackAction(sf, true);

    const int damage =
        std::max(0, SkillInt(u"4101002", ski_lv, u"damage", 180));
    const int absorb_rate =
        std::clamp(SkillInt(u"4101002", ski_lv, u"x", 5), 0, 100);
    // maplegd：技能没有 range 时用爪基础射程 200 + Keen Eyes(4000001)。
    const int range = 200 + static_cast<int>(
                                CharacterStatGameInstance::GetThrowRangeBonus());
    // 4101002 是 SHOOT 技能且带 process 119，走 shoot_skill 的 band-line ——
    // 从身前 SHOT_START(65) 起、y = feet - 28 按 20px 分带扫到射程，只取 1 个。
    const int direction = sf.flip ? 1 : -1;
    const SDL_FPoint star_origin{sf.pos.x, sf.pos.y - 28.0f};
    const int near_x = static_cast<int>(sf.pos.x) + direction * 65;
    const int far_x = static_cast<int>(sf.pos.x) + direction * range;
    auto cm = CharacterLogicSystem::RunBandLineAttackCheck(
        sf, star_origin, near_x, far_x, 1, 0, false, false);
    for (auto& mob : cm.data) {
      mob.hits = {damage};
    }

    const auto delay = SkillGameInstance::LoadSkiTime(sf);
    auto pos = sf.pos;
    pos.y -= 28;
    SDL_FPoint goal = pos;
    goal.x += sf.flip ? range : -range;
    auto cct = BallGameInstance::CreateBallPayload(
        cm, pos, goal, delay, sf.page, 700,
        u"410.img/skill/4101002/effect");
    // 4111001 影分身：吸血飞镖也由影分身补发一颗。
    SendBallWithShadow(cct);

    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty()) {
      const auto impact = BallGameInstance::LoadBallTime(cct);
      cat = SkillGameInstance::CreateAttackPayload(
          cm, sf.pos, impact, 0, "410.img/skill/4101002/effect/0", "");
      ClientRequest::SendToHost(cat);

      // h1：「伤害180%；2%概率将造成伤害的5%转化为HP」——prop（2→12）是
      // 触发概率，x（5→15）是转化比例。以前无条件转化，漏了概率判定。
      const int absorb_prop =
          std::clamp(SkillInt(u"4101002", ski_lv, u"prop", 0), 0, 100);
      std::uniform_int_distribution<int> absorb_roll(0, 99);
      if (absorb_roll(RandomGameInstance::gen_) < absorb_prop) {
        int64_t actual = 0;
        for (const auto& p : cat.payload) {
          if (p->attack != nullptr) {
            actual += static_cast<int64_t>(p->attack->num);
          }
        }
        const int max_hp = std::max(1, CharacterStatGameInstance::GetHpMax());
        // maplegd ServerPassives.on_drain：x% 伤害，同时不超过最大HP的
        // 1/4、目标怪最大HP和已损失HP。
        int64_t mob_max_hp = 0;
        if (!cm.data.empty()) {
          mob_max_hp = cm.data[0].mob.max_hp;
        }
        int64_t heal = std::max<int64_t>(0, actual * absorb_rate / 100);
        heal = std::min<int64_t>(heal, max_hp / 4);
        if (mob_max_hp > 0) {
          heal = std::min<int64_t>(heal, mob_max_hp);
        }
        heal = std::min<int64_t>(
            heal, std::max<int64_t>(0, max_hp - CharacterStatGameInstance::GetHp()));
        if (heal > 0) {
          const int old_hp = CharacterStatGameInstance::GetHp();
          const int new_hp =
              std::min(max_hp, old_hp + static_cast<int>(heal));
          CharacterStatGameInstance::SetHp(new_hp);
          CharacterLogicSystem::ShowHealNumber(new_hp - old_hp);
        }
      }
    }
    if (!SkillGameInstance::ConsumeAmmo(u"4101002", ski_lv)) {
      return;
    }
    SendSkill(4101002, ski_lv, cat);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}


}  // namespace

int ClawBoosterAttackSpeed(const GameCharacter& g_character) {
  if (&g_character == &CharacterGameInstance::self_ && claw_booster_active &&
      EquipGameInstance::LoadWeaponType(g_character) !=
          EquipGameInstance::WeaponType::kClaw) {
    return claw_booster_base_speed;
  }
  return g_character.attack_speed;
}

void ApplyCriticalRecovery() {
  const auto& sf = CharacterGameInstance::self_;
  if (!JobSkillGameInstance::IsSameJobLine(sf.job, u"410")) {
    return;
  }
  const int lv = JobSkillGameInstance::LoadSkiLevel(u"4100002");
  if (lv <= 0) {
    return;
  }
  // maplegd 的 recovery_until_ms 按角色保存；这里同样按角色 id 分开计时。
  static std::flat_map<uint64_t, uint64_t> next_recovery_by_character;
  auto& next_recovery = next_recovery_by_character[sf.id];
  if (CharacterStatGameInstance::GetHp() <= 0) {
    return;
  }
  if (Window::dt_now_ < next_recovery) {
    return;
  }
  const int prop =
      std::clamp(SkillInt(u"4100002", lv, u"prop", 0), 0, 100);
  std::uniform_int_distribution<int> roll(0, 99);
  if (roll(RandomGameInstance::gen_) >= prop) {
    return;
  }
  const int cool_sec =
      std::max(1, SkillInt(u"4100002", lv, u"cooltime", 30));
  next_recovery = Window::dt_now_ + static_cast<uint64_t>(cool_sec) * 1000;
  const int hp_rate =
      std::max(0, SkillInt(u"4100002", lv, u"x", 1));
  const int mp_rate =
      std::max(0, SkillInt(u"4100002", lv, u"y", 0));
  const int hp_max = std::max(1, CharacterStatGameInstance::GetHpMax());
  const int mp_max = std::max(1, CharacterStatGameInstance::GetMpMax());
  if (hp_rate > 0) {
    const int old_hp = CharacterStatGameInstance::GetHp();
    const int new_hp = std::min(hp_max, old_hp + hp_max * hp_rate / 100);
    CharacterStatGameInstance::SetHp(new_hp);
    CharacterLogicSystem::ShowHealNumber(new_hp - old_hp);
  }
  if (mp_rate > 0) {
    CharacterStatGameInstance::SetMp(std::min(
        mp_max, CharacterStatGameInstance::GetMp() + mp_max * mp_rate / 100));
  }
}

[[maybe_unused]] static const bool r = [] {
  ClawMastery();
  CriticalThrow();
  CriticalRecoveryPassive();
  ClawBooster();
  Haste();
  Drain();
  return true;
}();

}  // namespace sdlms
