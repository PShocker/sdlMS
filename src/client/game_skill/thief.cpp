
#include "src/client/game/game_character.h"
#include "src/client/game/game_debuff.h"
#include "src/client/game/game_mob.h"
#include "src/client/game/game_skill.h"
#include "src/client/game_instance/ball_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/afterimage_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/request/client_request.h"
#include "src/client/game_skill/shadow_partner_ball.h"
#include "src/server/server_instance/server_ball_instance.h"
#include "src/server/server_instance/server_character_instance.h"
#include "src/server/server_instance/server_mob_instance.h"

#include <SDL3/SDL_rect.h>

#include <algorithm>
#include <cstdint>
#include <memory>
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

// 4210000 Chakra：隐身术期间 HP < y% 时，time 秒内恢复 z% 最大 HP，
// 触发后 60 秒冷却；隐身术结束即中断（描述见 4210000 h1）。
uint64_t chakra_end_ = 0;
uint64_t chakra_next_ = 0;
uint64_t chakra_cooldown_ = 0;
int chakra_per_tick_ = 0;

void ResetChakraHeal() {
  chakra_end_ = 0;
  chakra_next_ = 0;
  chakra_per_tick_ = 0;
}

void RunChakraTick() {
  const int lv = JobSkillGameInstance::LoadSkiLevel(u"4210000");
  if (lv <= 0) {
    return;
  }
  const auto now = Window::dt_now_;
  const int hp_max = std::max(1, CharacterStatGameInstance::GetHpMax());
  if (chakra_end_ == 0) {
    if (now < chakra_cooldown_) {
      return;
    }
    const int threshold =
        std::clamp(SkillInt(u"4210000", lv, u"y", 50), 1, 100);
    if (CharacterStatGameInstance::GetHp() >= hp_max * threshold / 100) {
      return;
    }
    const int heal_percent =
        std::clamp(SkillInt(u"4210000", lv, u"z", 15), 1, 100);
    const int time_s = std::max(1, SkillInt(u"4210000", lv, u"time", 3));
    chakra_end_ = now + static_cast<uint64_t>(time_s) * 1000;
    chakra_next_ = now;
    // 0.5 秒一跳，共 time_s*2 跳。
    chakra_per_tick_ =
        std::max(1, hp_max * heal_percent / 100 / std::max(1, time_s * 2));
    chakra_cooldown_ = now + 60000;
    return;
  }
  if (now >= chakra_end_) {
    ResetChakraHeal();
    return;
  }
  if (now < chakra_next_) {
    return;
  }
  chakra_next_ = now + 500;
  const int hp = CharacterStatGameInstance::GetHp();
  CharacterStatGameInstance::SetHp(
      std::min(hp_max, hp + chakra_per_tick_));
  if (CharacterStatGameInstance::GetHp() >= hp_max) {
    ResetChakraHeal();
  }
}

bool IsDagger(const GameCharacter& c) {
  if (!c.weapon.has_value()) {
    return false;
  }
  return EquipGameInstance::LoadWeaponEnum(c.weapon->id) ==
         EquipGameInstance::WeaponEnum::kDagger;
}

bool IsBuffActive(const char16_t* id) {
  const std::u16string skill_id(id);
  return std::ranges::any_of(SkillGameInstance::ski_, [&](const GameSkill& s) {
    return s.id == skill_id;
  });
}

void SendBuffState(int ski_id, int sub_val) {
  fbs::StateT st;
  st.state = fbs::StateEnum_BUFF_SKILL;
  st.val = ski_id;
  st.sub_val = sub_val;
  CharacterLogicSystem::ccs_.payload.push_back(
      std::make_unique<fbs::StateT>(st));
}

void SendSkill(uint32_t id, int lv, const fbs::ClientCharacterAttackT& cat,
               bool send_hit_effects = true) {
  auto ckt = SkillGameInstance::CreateSkillPayload(cat, id, lv);
  if (!send_hit_effects) {
    // 由攻击 payload 自己指定 hit/0、hit/1，避免再生成通用 hit/0。
    ckt.payload.clear();
  }
  ServerCharacterInstance::HandleSki(ckt.ski_id, lv, ckt.payload, 0);
  ClientRequest::SendToHost(ckt);
}

}  // namespace

// 4000000 Nimble Body：WZ accX / evaX。
static void NimbleBody() {
  GameSkill g_skill;
  g_skill.id = u"4000000";
  g_skill.passive = [](int ski_lv) {
    const int lv = std::clamp(ski_lv, 1, 15);
    CharacterStatGameInstance::ApplyPassiveAcc(static_cast<uint32_t>(
        std::max(0, SkillInt(u"4000000", lv, u"accX", 0))));
    CharacterStatGameInstance::ApplyPassiveAvoid(static_cast<uint32_t>(
        std::max(0, SkillInt(u"4000000", lv, u"evaX", 0))));
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 4000001 Keen Eyes：WZ range，只增加飞镖类武器射程。
static void KeenEyes() {
  GameSkill g_skill;
  g_skill.id = u"4000001";
  g_skill.passive = [](int ski_lv) {
    const int lv = std::clamp(ski_lv, 1, 15);
    CharacterStatGameInstance::ApplyPassiveThrowRange(static_cast<uint32_t>(
        std::max(0, SkillInt(u"4000001", lv, u"range", 0))));
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 4001001 Dark Sight：WZ speed 为移动速度惩罚；开启/关闭切换。
// 武器 info/skill 条目 {id:4001001, free:1}（例如 01332999 隐身短刀）时，
// 隐身期间攻击/放技能不再打断隐身。
static void DarkSight() {
  GameSkill g_skill;
  g_skill.climb = true;
  g_skill.id = u"4001001";
  g_skill.skip_mp = []() { return IsBuffActive(u"4001001"); };
  // WZ 的 speed 是减速量（正值），Buff 表里移速是加成，需要取负。
  g_skill.buff_stat = [](int lv, SkillBuffStat& stat) {
    stat.speed = -std::max(0, SkillInt(u"4001001", lv, u"speed", 0));
  };

  g_skill.end = []() {
    auto& ski = SkillGameInstance::ski_;
    auto it = std::ranges::find_if(
        ski, [](const GameSkill& s) { return s.id == u"4001001"; });
    if (it != ski.end()) {
      ski.erase(it);
      CharacterStatGameInstance::Update();
      CharacterGameInstance::self_.color = {255, 255, 255, 255};
      SendBuffState(4001001, 0);
    }
    ResetChakraHeal();
  };

  g_skill.state = [](GameCharacter* c, int index) {
    if (index == 1) {
      c->color = {255, 255, 255, 128};
    } else {
      c->color = {255, 255, 255, 255};
    }
  };
  g_skill.frame = [g_skill]() {
    auto& self = CharacterGameInstance::self_;
    self.color = {255, 255, 255, 128};
    auto type = CharacterLogicSystem::LoadActionType(self);
    switch (type) {
      case CharacterLogicSystem::ActionEnum::kAttack:
      case CharacterLogicSystem::ActionEnum::kSkill: {
        if (SkillGameInstance::LoadWeaponSkillFree(4001001)) {
          CharacterLogicSystem::self_invincible_cooldown_ = std::max(
              CharacterLogicSystem::self_invincible_cooldown_,
              Window::dt_now_ + 100);
        } else {
          g_skill.end();
        }
        break;
      }
      default: {
        CharacterLogicSystem::self_invincible_cooldown_ = Window::dt_now_ + 100;
        break;
      }
    }
    // 4210000 Chakra：隐身术期间 HP 低于阈值时缓慢回血。
    RunChakraTick();
  };

  g_skill.use = [g_skill](uint64_t client_id, int ski_lv) mutable {
    auto& sf = CharacterGameInstance::self_;
    // 4001001 在 WZ 里没有 cooltime，这里手动补 100ms，
    // 避免按住/连点把开启和关闭在同一瞬间连续触发。
    SkillGameInstance::Skis()[u"4001001"].cd = Window::dt_now_ + 100;
    if (IsBuffActive(u"4001001")) {
      g_skill.end();
      g_skill.state(&sf, 0);
      return;
    }

    g_skill.lv = static_cast<uint8_t>(ski_lv);
    SkillGameInstance::ski_.push_back(g_skill);
    CharacterStatGameInstance::Update();

    SendSkill(4001001, ski_lv, fbs::ClientCharacterAttackT{});
    SendBuffState(4001001, 1);
    g_skill.state(&sf, 0);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 4001000 Disorder：伤害 100%，并降低怪物攻击力/物防。
static void Disorder() {
  GameSkill g_skill;
  g_skill.id = u"4001000";
  g_skill.fall = true;
  g_skill.use = [](uint64_t client_id, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    CharacterLogicSystem::RunAttackAction(sf, false);

    const int damage =
        std::max(0, SkillInt(u"4001000", ski_lv, u"damage", 100));
    const int time_sec = std::max(1, SkillInt(u"4001000", ski_lv, u"time", 10));
    const int atk_down = std::max(0, SkillInt(u"4001000", ski_lv, u"x", 0));
    const int def_down = std::max(0, SkillInt(u"4001000", ski_lv, u"y", 0));

    auto g_r = SkillGameInstance::LoadSkiR(u"4001000");
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, g_r, 1);
    if (!cm.data.empty()) {
      cm.data.resize(1);
      cm.data[0].hits = {damage};
    }

    fbs::ClientCharacterAttackT cat;
    const auto attack_delay = SkillGameInstance::LoadSkiTime(sf);
    if (!cm.data.empty()) {
      auto hit_type = AfterimageGameInstance::LoadHitType(sf);
      std::string effect = "Afterimage/hit.img/" +
                           std::string(hit_type.begin(), hit_type.end());
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, attack_delay, 0,
                                                   effect, "");
      ClientRequest::SendToHost(cat);
    } else {
      SkillGameInstance::HandleMisses(cm, sf.pos, attack_delay);
    }

    if (!cm.data.empty()) {
      const auto mob_index = cm.data[0].mob.index;
      {
        fbs::ClientMobDebuffT cmb;
        cmb.map_id = SceneSystemInstance::map_id_;
        auto md = std::make_unique<fbs::MobDebuffT>();
        md->mob_index = mob_index;
        md->payload = std::make_unique<fbs::StateT>();
        md->payload->val =
            static_cast<int64_t>(GameDebuff::DebuffType::kDisorder);
        SkillGameInstance::TagMobDebuff(*md->payload);
        // 低 16 位攻击力降低，高 16 位物防降低。
        md->payload->sub_val = static_cast<int64_t>(atk_down & 0xFFFF) |
                               (static_cast<int64_t>(def_down & 0xFFFF) << 16);
        md->payload->delay = attack_delay;
        md->payload->time =
            attack_delay + static_cast<uint64_t>(time_sec) * 1000;
        cmb.payload.push_back(std::move(md));
        ClientRequest::SendToHost(cmb);
      }
    }

    SendSkill(4001000, ski_lv, cat);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 4001002 Double Stab：WZ attackCount 次，damage 为每次伤害。
static void DoubleStab() {
  GameSkill g_skill;
  g_skill.id = u"4001002";
  g_skill.fall = true;
  g_skill.can_use = [](int) { return IsDagger(CharacterGameInstance::self_); };
  g_skill.use = [](uint64_t client_id, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsDagger(sf)) {
      return;
    }
    CharacterLogicSystem::RunAttackAction(sf, false);

    const int attack_count =
        std::max(1, SkillInt(u"4001002", ski_lv, u"attackCount", 2));
    const int mob_count =
        std::max(1, SkillInt(u"4001002", ski_lv, u"mobCount", 1));
    const int damage = std::max(0, SkillInt(u"4001002", ski_lv, u"damage", 80));

    auto g_r = SkillGameInstance::LoadSkiR(u"4001002");
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, g_r, mob_count);
    for (auto& mob : cm.data) {
      mob.hits.assign(static_cast<size_t>(attack_count), damage);
    }

    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty()) {
      auto delay = SkillGameInstance::LoadSkiTime(sf);
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, delay, 120, "",
                                                   "");
      // 095：DoubleStab 每一段命中分别播放 hit/0、hit/1。
      for (size_t i = 0; i < cat.payload.size(); ++i) {
        cat.payload[i]->effect = "400.img/skill/4001002/hit/" +
                                 std::to_string(i % 2);
      }
      ClientRequest::SendToHost(cat);
    } else {
      SkillGameInstance::HandleMisses(cm, sf.pos,
                                      SkillGameInstance::LoadSkiTime(sf));
    }
    SendSkill(4001002, ski_lv, cat, false);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 4001003 Lucky Seven：WZ bulletCount 个飞镖，每个 damage%。
static void LuckySeven() {
  GameSkill g_skill;
  g_skill.id = u"4001003";
  g_skill.fall = true;
  g_skill.can_use = [](int lv) {
    // HasAmmo() checks the real count (and doubles it while Shadow Partner is
    // up); merely having one star used to be enough to fire two.
    return IsClaw(CharacterGameInstance::self_) &&
           SkillGameInstance::HasAmmo(u"4001003", lv);
  };
  g_skill.use = [](uint64_t client_id, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsClaw(sf)) {
      return;
    }
    auto ball = PackageGameInstance::LoadActiveBall();
    if (ball == nullptr) {
      return;
    }

    // maplegd WeaponAttack.get_shoot_range + _get_shoot_range_bonus：爪 200 加
    // Keen Eyes 的 range（技能本身没有 range 字段）。
    const int range =
        200 + static_cast<int>(CharacterStatGameInstance::GetThrowRangeBonus());
    const int mob_count =
        std::max(1, SkillInt(u"4001003", ski_lv, u"mobCount", 1));
    const int bullet_count =
        std::max(1, SkillInt(u"4001003", ski_lv, u"bulletCount", 2));
    const int attack_count =
        std::max(1, SkillInt(u"4001003", ski_lv, u"attackCount", 1));
    const int hit_count = bullet_count * attack_count;
    const int damage = std::max(0, SkillInt(u"4001003", ski_lv, u"damage", 0));
    float mob_mastery_override = 0.5f;

    CharacterLogicSystem::RunAttackAction(sf, true);
    // maplegd player_combat.try_skill：4001003 是 SHOOT 技能且带 process 119，
    // 走 shoot_skill 的 band-line —— 从身前 SHOT_START(65) 起、y = feet - 28
    // 按 20px 分带扫到射程（爪 200 + Keen Eyes）。
    const int direction = sf.flip ? 1 : -1;
    const SDL_FPoint star_origin{sf.pos.x, sf.pos.y - 28.0f};
    const int near_x = static_cast<int>(sf.pos.x) + direction * 65;
    const int far_x = static_cast<int>(sf.pos.x) + direction * range;
    auto cm = CharacterLogicSystem::RunBandLineAttackCheck(
        sf, star_origin, near_x, far_x, mob_count, 0, false, false);
    // maplegd DamageFormulas.roll_attack（0x1402A5440）：
    //   if skill.id == LUCKY_SEVEN and 武器是爪:
    //       formula.multiplier = LUCKY_SEVEN_MULTIPLIER   # 3.0
    //       formula.primary    = stats.total_luck
    //       mastery            = skill.get_value(level, "z") / 1000   # z=500 → 0.5
    // 三项都是技能自带的覆盖，**不看武器精通**。以前这里只设了 weapon_mult，
    // 熟练度走的是角色的武器精通（二转爪精通会把它抬高），和 maplegd 相反。
    mob_mastery_override = 0.5f;
    {
      const auto z = SkillGameInstance::LoadSkiLevelInt(
          u"4001003", static_cast<uint8_t>(std::max(1, ski_lv)), u"z", 500);
      if (z > 0) {
        mob_mastery_override = static_cast<float>(z) / 1000.0f;
      }
    }
    for (auto& mob : cm.data) {
      mob.hits.assign(static_cast<size_t>(hit_count), damage);
      // MeowDB：Lucky Seven 强制 WeaponMult = 3.0。
      mob.weapon_mult = 3.0f;
      mob.mastery_override = mob_mastery_override;
    }

    auto delay = SkillGameInstance::LoadSkiTime(sf);
    auto pos = sf.pos;
    pos.y -= 28;
    SDL_FPoint goal = pos;
    goal.x += sf.flip ? range : -range;
    std::u16string path = u"Consume/0207.img/" + (*ball)->id + u"/bullet";
    auto cct = BallGameInstance::CreateBallPayload(cm, pos, goal, delay,
                                                   sf.page, 700, path);

    // 095：第二颗飞镖的打击点也要下移 10px。CreateAttackPayload 里同一条
    // mob 的所有伤害线共用 x/y，所以把每颗飞镖拆成独立的 mob 条目，
    // 让第 2 颗起的条目单独带下移和 120ms 延迟。
    if (bullet_count > 1 && !cm.data.empty()) {
      decltype(cm.data) split;
      for (const auto& mob : cm.data) {
        for (int b = 0; b < bullet_count; ++b) {
          auto copy = mob;
          std::vector<int64_t> hits;
          for (int k = 0; k < attack_count; ++k) {
            const size_t idx = static_cast<size_t>(b) * attack_count + k;
            if (idx < mob.hits.size()) {
              hits.push_back(mob.hits[idx]);
            }
          }
          if (hits.empty()) {
            continue;
          }
          copy.hits = std::move(hits);
          copy.delay += static_cast<uint64_t>(b) * 120;
          if (b > 0) {
            copy.y += 10.0f;  // 打击点下移 10px
          }
          split.push_back(std::move(copy));
        }
      }
      if (!split.empty()) {
        cm.data = std::move(split);
      }
    }

    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty()) {
      auto d = BallGameInstance::LoadBallTime(cct);
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, d, 120, "", "");
      ClientRequest::SendToHost(cat);
    }

    // 095：每颗飞镖从同一个出手点发射，第二颗延后 BulletDelay(120ms)。
    // 095：Lucky Seven 的第二颗飞镖比第一颗往下偏移 10px（整条弹道平行下移）。
    const float ball_goal_y = cct.payload->ball->y2;
    const uint64_t base_ball_delay = cct.payload->ball->delay;
    for (int i = 0; i < bullet_count; ++i) {
      const float y_offset = i > 0 ? 10.0f : 0.0f;
      cct.payload->ball->y1 = sf.pos.y - 28 + y_offset;
      cct.payload->ball->y2 = ball_goal_y + y_offset;
      cct.payload->ball->delay =
          base_ball_delay + static_cast<uint64_t>(i) * 120;
      // 4111001 影分身：每颗飞镖都由影分身再补发一颗。
      SendBallWithShadow(cct);
    }
    if (!SkillGameInstance::ConsumeAmmo(u"4001003", ski_lv)) {
      return;
    }
    SendSkill(4001003, ski_lv, cat);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

[[maybe_unused]] static const bool r = [] {
  NimbleBody();
  KeenEyes();
  Disorder();
  DarkSight();
  DoubleStab();
  LuckySeven();
  return true;
}();

}  // namespace sdlms
