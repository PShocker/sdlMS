#include "src/client/game/game_skill.h"
#include "src/client/game_instance/ball_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/game_skill/puppet.h"
#include "src/client/game_skill/summon_attack.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/request/client_request.h"
#include "src/server/server_instance/server_ball_instance.h"
#include "src/server/server_instance/server_character_instance.h"

#include <SDL3/SDL_rect.h>

#include <algorithm>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

namespace sdlms {

namespace {

bool IsCrossbow(const GameCharacter& c) {
  return EquipGameInstance::LoadWeaponType(c) ==
         EquipGameInstance::WeaponType::kCrossbow;
}

int SkillValue(const char16_t* id, int lv, const char16_t* key, int def) {
  return static_cast<int>(SkillGameInstance::LoadSkiLevelInt(
      id, static_cast<uint8_t>(std::max(1, lv)), key, def));
}

int SkillValue(const std::u16string& id, int lv, const char16_t* key,
               int def) {
  return static_cast<int>(SkillGameInstance::LoadSkiLevelInt(
      id, static_cast<uint8_t>(std::max(1, lv)), key, def));
}

bool RollPercent(int percent) {
  if (percent <= 0) {
    return false;
  }
  std::uniform_int_distribution<int> roll(0, 99);
  return roll(RandomGameInstance::gen_) < percent;
}

// 3211001 Blizzard：主技能 + 隐藏子技能 3211006（extraSkillInfo）。
// 伤害/减速数据在子技能里（130..190、45%..75%、2 秒）。
void Blizzard() {
  GameSkill g_skill;
  g_skill.id = u"3211001";
  g_skill.can_use = [](int lv) {
    return IsCrossbow(CharacterGameInstance::self_) &&
           SkillGameInstance::HasAmmo(u"3211001", lv);
  };
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsCrossbow(sf)) {
      return;
    }
    if (!SkillGameInstance::ConsumeAmmo(u"3211001", ski_lv)) {
      return;
    }
    CharacterLogicSystem::RunAttackAction(sf, true);
    auto const id = u"3211001";
    auto const sub = SkillGameInstance::LoadSubSkillId(id);
    const std::u16string data = sub.empty() ? id : sub;
    auto g_r = SkillGameInstance::LoadSkiR(id);
    const int mob_count =
        std::max(1, SkillGameInstance::LoadSkiMobCount(data, ski_lv));
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, g_r, mob_count);
    const int damage = std::max(0, SkillValue(data, ski_lv, u"damage", 100));
    const int attack_count =
        std::max(1, SkillGameInstance::LoadSkiAtkCount(data, ski_lv));
    for (auto& mob : cm.data) {
      mob.hits.assign(attack_count, damage);
    }
    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty()) {
      auto delay = SkillGameInstance::LoadSkiTime(sf);
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, delay);
      ClientRequest::SendToHost(cat);
      // 45%..75% 概率减速 time 秒（3211006 speed=50）。
      if (RollPercent(SkillValue(data, ski_lv, u"prop", 0))) {
        SkillGameInstance::ApplyMobDebuff(
            GameDebuff::DebuffType::kSlow, cm, delay,
            static_cast<uint64_t>(
                std::max(1, SkillValue(data, ski_lv, u"time", 2))) *
                1000,
            SkillValue(data, ski_lv, u"speed", 50));
      }
    } else {
      SkillGameInstance::HandleMisses(cm, sf.pos,
                                      SkillGameInstance::LoadSkiTime(sf));
    }
    auto ckt = SkillGameInstance::CreateSkillPayload(cat, 3211001, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 3211002 Arrow Eruption：范围 4 目标爆炸箭。
void ArrowEruption() {
  GameSkill g_skill;
  g_skill.id = u"3211002";
  g_skill.can_use = [](int lv) {
    return IsCrossbow(CharacterGameInstance::self_) &&
           SkillGameInstance::HasAmmo(u"3211002", lv);
  };
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsCrossbow(sf)) {
      return;
    }
    if (!SkillGameInstance::ConsumeAmmo(u"3211002", ski_lv)) {
      return;
    }
    CharacterLogicSystem::RunSkillAction(sf, u"3211002", ski_lv, true);
    auto const id = u"3211002";
    const int mob_count =
        std::max(1, SkillGameInstance::LoadSkiMobCount(id, ski_lv));
    auto g_r = SkillGameInstance::LoadSkiR(id);
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, g_r, mob_count);
    const int damage = std::max(0, SkillValue(id, ski_lv, u"damage", 130));
    const int hits = std::max(1, SkillValue(id, ski_lv, u"attackCount", 1));
    for (auto& mob : cm.data) {
      mob.hits.assign(hits, damage);
    }
    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty()) {
      auto delay = SkillGameInstance::LoadSkiTime(sf);
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, delay);
      ClientRequest::SendToHost(cat);
      // 箭爆发表现：从角色向每个目标射出一支会落地的箭。
      auto ball = PackageGameInstance::LoadActiveBall();
      if (ball != nullptr) {
        const auto path = BallGameInstance::LoadBallPath((*ball)->id);
        int index = 0;
        const auto mobs = cm.data;
        for (auto& mob : mobs) {
          auto ccb = BallGameInstance::CreateBallPayload(
              cm, sf.pos, mob.mob.pos, delay + index * 65, sf.page, 900,
              path);
          if (ccb.payload != nullptr && ccb.payload->ball != nullptr) {
            ccb.payload->ball->mob_index = mob.mob.index;
          }
          ClientRequest::SendToHost(ccb);
          ServerBallInstance::HandleServerB(ccb.payload);
          ++index;
        }
      }
    } else {
      SkillGameInstance::HandleMisses(cm, sf.pos,
                                      SkillGameInstance::LoadSkiTime(sf));
    }
    auto ckt = SkillGameInstance::CreateSkillPayload(cat, 3211002, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 3211003 Strafe：三连弩箭。
void Strafe() {
  GameSkill g_skill;
  g_skill.id = u"3211003";
  g_skill.can_use = [](int lv) {
    return IsCrossbow(CharacterGameInstance::self_) &&
           SkillGameInstance::HasAmmo(u"3211003", lv);
  };
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsCrossbow(sf)) {
      return;
    }
    if (!SkillGameInstance::ConsumeAmmo(u"3211003", ski_lv)) {
      return;
    }
    CharacterLogicSystem::RunAttackAction(sf, true);
    auto const id = u"3211003";
    auto g_r = SkillGameInstance::LoadSkiR(id);
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, g_r, 1);
    const int damage = std::max(0, SkillValue(id, ski_lv, u"damage", 80));
    const int count = std::max(1, SkillValue(id, ski_lv, u"bulletCount", 3));
    for (auto& mob : cm.data) {
      mob.hits.assign(count, damage);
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
    auto ckt = SkillGameInstance::CreateSkillPayload(cat, 3211003, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 3211005 Evasion Step：向后的空中闪避（x 为负，向后位移）。
void EvasionStep() {
  GameSkill g_skill;
  g_skill.id = u"3211005";
  g_skill.fall = true;
  g_skill.end = []() {};
  g_skill.frame = []() { return; };
  g_skill.use = [g_skill](uint64_t, int ski_lv) mutable {
    auto& sf = CharacterGameInstance::self_;
    const auto id = u"3211005";
    const int x = SkillValue(id, ski_lv, u"x", -304);
    const int y = SkillValue(id, ski_lv, u"y", 300);
    CharacterLogicSystem::self_vspeed_ -= static_cast<float>(y) * 1.4f;
    // x 为负：朝面向的反方向闪避。
    if (sf.flip == 1) {
      CharacterLogicSystem::self_hspeed_ += static_cast<float>(x);
    } else {
      CharacterLogicSystem::self_hspeed_ -= static_cast<float>(x);
    }
    CharacterLogicSystem::self_two_jump_cooldown_ = UINT64_MAX;
    auto ckt = SkillGameInstance::CreateSkillPayload(3211005, ski_lv);
    ckt.x = sf.pos.x;
    ckt.y = sf.pos.y;
    ckt.flip = sf.flip;
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0,
                                       ckt.x, ckt.y, ckt.flip);
    ClientRequest::SendToHost(ckt);
    SkillGameInstance::Skis()[u"3211005"].cd = Window::dt_now_ + 100;
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

}  // namespace

// 3210000 致命打击（被动）：触发在 CreateAttackPayload 的
// TriggerMortalBlow 里。
void SniperMortalBlow() {
  GameSkill g_skill;
  g_skill.id = u"3210000";
  g_skill.passive = [](int) {};
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

[[maybe_unused]] static const bool r = [] {
  SniperMortalBlow();
  Blizzard();
  ArrowEruption();
  Strafe();
  EvasionStep();
  // 3211004 金鹰：消耗召唤石，每 1.5 秒自动攻击附近一只怪物。
  RegisterSummonAttack(u"3211004", u"04006001", u"damage", false, 1500);
  // 3211000 傀儡：有独立血量的替身，替玩家吸收伤害。
  RegisterPuppet(u"3211000");
  return true;
}();

}  // namespace sdlms
