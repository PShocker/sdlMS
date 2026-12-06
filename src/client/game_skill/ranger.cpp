#include "src/client/game/game_skill.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/game_skill/puppet.h"
#include "src/client/game_skill/summon_attack.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/request/client_request.h"
#include "src/server/server_instance/server_character_instance.h"

#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <vector>

namespace sdlms {

namespace {

bool IsBow(const GameCharacter& c) {
  return EquipGameInstance::LoadWeaponType(c) ==
         EquipGameInstance::WeaponType::kBow;
}

int SkillValue(const char16_t* id, int lv, const char16_t* key, int def) {
  return static_cast<int>(SkillGameInstance::LoadSkiLevelInt(
      id, static_cast<uint8_t>(std::max(1, lv)), key, def));
}

// 3111001 Inferno：单目标火焰箭。
void Inferno() {
  GameSkill g_skill;
  g_skill.id = u"3111001";
  g_skill.can_use = [](int) { return IsBow(CharacterGameInstance::self_); };
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsBow(sf)) {
      return;
    }
    CharacterLogicSystem::RunAttackAction(sf, true);
    auto const id = u"3111001";
    auto g_r = SkillGameInstance::LoadSkiR(id);
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, g_r, 1);
    cm.element = u'F';  // Inferno：火焰箭
    const int damage = std::max(100, SkillValue(id, ski_lv, u"damage", 100));
    for (auto& mob : cm.data) {
      mob.hits = {damage};
    }
    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty()) {
      auto delay = SkillGameInstance::LoadSkiTime(sf);
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, delay);
      ClientRequest::SendToHost(cat);
    }
    auto ckt = SkillGameInstance::CreateSkillPayload(cat, 3111001, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 3111002 Arrow Rain：范围箭雨（WZ mobCount 4 / attackCount 2）。
void ArrowRain() {
  GameSkill g_skill;
  g_skill.id = u"3111002";
  g_skill.can_use = [](int) { return IsBow(CharacterGameInstance::self_); };
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsBow(sf)) {
      return;
    }
    CharacterLogicSystem::RunAttackAction(sf, true);
    auto const id = u"3111002";
    const int mob_count =
        std::max(1, SkillGameInstance::LoadSkiMobCount(id, ski_lv));
    auto g_r = SkillGameInstance::LoadSkiR(id);
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, g_r, mob_count);
    const int damage = std::max(0, SkillValue(id, ski_lv, u"damage", 60));
    const int hits = std::max(1, SkillValue(id, ski_lv, u"attackCount", 2));
    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty()) {
      auto delay = SkillGameInstance::LoadSkiTime(sf);
      for (size_t i = 0; i < cm.data.size(); ++i) {
        cm.data[i].hits.assign(hits, damage);
        cm.data[i].delay += 120 * static_cast<uint64_t>(i);
      }
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, delay);
      ClientRequest::SendToHost(cat);
    }
    auto ckt = SkillGameInstance::CreateSkillPayload(cat, 3111002, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 3111003 Strafe：三连箭（bulletCount 3）。
void Strafe() {
  GameSkill g_skill;
  g_skill.id = u"3111003";
  g_skill.can_use = [](int) { return IsBow(CharacterGameInstance::self_); };
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsBow(sf)) {
      return;
    }
    CharacterLogicSystem::RunAttackAction(sf, true);
    auto const id = u"3111003";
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
    }
    auto ckt = SkillGameInstance::CreateSkillPayload(cat, 3111003, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 3111005 Wind Step：空中向前的冲刺（WZ x/y 提供水平/垂直初速）。
void WindStep() {
  GameSkill g_skill;
  g_skill.id = u"3111005";
  g_skill.fall = true;
  g_skill.end = []() {};
  g_skill.frame = []() { return; };
  g_skill.use = [g_skill](uint64_t, int ski_lv) mutable {
    auto& sf = CharacterGameInstance::self_;
    const auto id = u"3111005";
    const int x = SkillValue(id, ski_lv, u"x", 304);
    const int y = SkillValue(id, ski_lv, u"y", 300);
    CharacterLogicSystem::self_vspeed_ -= static_cast<float>(y) * 1.4f;
    if (sf.flip == 1) {
      CharacterLogicSystem::self_hspeed_ += static_cast<float>(x);
    } else {
      CharacterLogicSystem::self_hspeed_ -= static_cast<float>(x);
    }
    CharacterLogicSystem::self_two_jump_cooldown_ = UINT64_MAX;
    auto ckt = SkillGameInstance::CreateSkillPayload(3111005, ski_lv);
    ckt.x = sf.pos.x;
    ckt.y = sf.pos.y;
    ckt.flip = sf.flip;
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0,
                                       ckt.x, ckt.y, ckt.flip);
    ClientRequest::SendToHost(ckt);
    SkillGameInstance::Skis()[u"3111005"].cd = Window::dt_now_ + 100;
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

}  // namespace

// 3110000 致命打击（被动）：实际触发在 CreateAttackPayload 的
// TriggerMortalBlow 里，这里注册空被动让技能登记完整。
void RangerMortalBlow() {
  GameSkill g_skill;
  g_skill.id = u"3110000";
  g_skill.passive = [](int) {};
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

[[maybe_unused]] static const bool r = [] {
  RangerMortalBlow();
  Inferno();
  ArrowRain();
  Strafe();
  WindStep();
  // 3111004 银鹰：消耗召唤石，每 1.5 秒自动攻击附近一只怪物。
  RegisterSummonAttack(u"3111004", u"04006001", u"damage", false, 1500);
  // 3111000 傀儡：有独立血量的替身，替玩家吸收伤害。
  RegisterPuppet(u"3111000");
  return true;
}();

}  // namespace sdlms
