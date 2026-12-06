
#include "src/client/game/game_skill.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/request/client_request.h"
#include "src/server/server_instance/server_character_instance.h"
#include "src/server/server_instance/server_mob_instance.h"

#include <SDL3/SDL_rect.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <wz/Property.h>

namespace sdlms {

namespace {

int SkillValue(const char16_t* id, int lv, const char16_t* key, int def) {
  return static_cast<int>(SkillGameInstance::LoadSkiLevelInt(
      id, static_cast<uint8_t>(std::max(1, lv)), key, def));
}

void PushBuffState(int id, int sub) {
  fbs::StateT st;
  st.state = fbs::StateEnum_BUFF_SKILL;
  st.val = id;
  st.sub_val = sub;
  CharacterLogicSystem::ccs_.payload.push_back(
      std::make_unique<fbs::StateT>(st));
}

void EraseBuff(const std::u16string& id) {
  std::erase_if(SkillGameInstance::ski_,
                [&id](const GameSkill& s) { return s.id == id; });
}

void StartBuff(GameSkill buff, int lv, int seconds, int id,
               const std::u16string& skill_id) {
  EraseBuff(skill_id);
  buff.lv = static_cast<uint8_t>(lv);
  buff.duration = static_cast<uint64_t>(std::max(1, seconds)) * 1000;
  buff.destroy = Window::dt_now_ + buff.duration;
  buff.end = [skill_id, id] {
    EraseBuff(skill_id);
    PushBuffState(id, 0);
    CharacterStatGameInstance::Update();
  };
  SkillGameInstance::ski_.push_back(std::move(buff));
  PushBuffState(id, 1);
  CharacterStatGameInstance::Update();
}

void ApplyMobDebuff(GameDebuff::DebuffType type, CheckMobs& cm,
                    uint64_t delay, uint64_t duration, int64_t sub_val = 0) {
  fbs::ClientMobDebuffT cmb;
  cmb.map_id = SceneSystemInstance::map_id_;
  for (auto& mob : cm.data) {
    auto it = MobGameInstance::data_.find(mob.mob.index);
    if (it == MobGameInstance::data_.end() ||
        it->second.mob.debuffs.contains(type)) {
      continue;
    }
    auto md = std::make_unique<fbs::MobDebuffT>();
    md->mob_index = mob.mob.index;
    md->payload = std::make_unique<fbs::StateT>();
    md->payload->val = static_cast<int64_t>(type);
    md->payload->sub_val = sub_val;
    md->payload->delay = delay;
    md->payload->time = delay + duration;
    cmb.payload.push_back(std::move(md));
  }
  if (!cmb.payload.empty()) {
    ServerMobInstance::HandleDebuff(0, cmb);
  }
}

// 1310000 Partial Resistance：本地没有元素抗性模型，按魔法防御近似。
void PartialResistance() {
  GameSkill g_skill;
  g_skill.id = u"1310000";
  g_skill.passive = [](int ski_lv) {
    const int res = std::max(
        {SkillValue(u"1310000", ski_lv, u"resF", 0),
         SkillValue(u"1310000", ski_lv, u"resI", 0),
         SkillValue(u"1310000", ski_lv, u"resL", 0)});
    CharacterStatGameInstance::SetSkiMdef(res);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 1311000 枪连击（Spear Crusher）。
void SpearCrusher() {
  GameSkill g_skill;
  g_skill.id = u"1311000";
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    CharacterLogicSystem::RunAttackAction(sf, false);
    const auto id = u"1311000";
    const int mob_count =
        std::max(1, SkillGameInstance::LoadSkiMobCount(id, ski_lv));
    auto g_r = SkillGameInstance::LoadSkiR(id);
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, g_r, mob_count);
    const int damage = std::max(0, SkillValue(id, ski_lv, u"damage", 170));
    const int hits = std::max(1, SkillValue(id, ski_lv, u"attackCount", 2));
    for (auto& mob : cm.data) {
      mob.hits.assign(hits, damage);
    }
    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty()) {
      auto delay = SkillGameInstance::LoadSkiTime(sf);
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, delay);
      ClientRequest::SendToHost(cat);
    }
    auto ckt = SkillGameInstance::CreateSkillPayload(cat, 1311000, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 1311001 Dragon Fury：消耗 HP 的范围攻击。
void DragonFury() {
  GameSkill g_skill;
  g_skill.id = u"1311001";
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    const auto id = u"1311001";
    const int hp_con = std::max(0, SkillValue(id, ski_lv, u"hpCon", 0));
    if (CharacterStatGameInstance::GetHp() <= hp_con) {
      return;
    }
    CharacterStatGameInstance::SetHp(CharacterStatGameInstance::GetHp() -
                                     hp_con);
    CharacterLogicSystem::RunAttackAction(sf, false);
    const int mob_count =
        std::max(1, SkillGameInstance::LoadSkiMobCount(id, ski_lv));
    auto g_r = SkillGameInstance::LoadSkiR(id);
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, g_r, mob_count);
    const int damage = std::max(0, SkillValue(id, ski_lv, u"damage", 150));
    for (auto& mob : cm.data) {
      mob.hits = {damage};
    }
    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty()) {
      auto delay = SkillGameInstance::LoadSkiTime(sf);
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, delay);
      ClientRequest::SendToHost(cat);
    }
    auto ckt = SkillGameInstance::CreateSkillPayload(cat, 1311001, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 1311002 Dragon Roar：大范围咆哮，消耗大量 HP。
void DragonRoar() {
  GameSkill g_skill;
  g_skill.id = u"1311002";
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    const auto id = u"1311002";
    const int hp_con = std::max(0, SkillValue(id, ski_lv, u"hpCon", 1500));
    if (CharacterStatGameInstance::GetHp() <= hp_con) {
      return;
    }
    CharacterStatGameInstance::SetHp(CharacterStatGameInstance::GetHp() -
                                     hp_con);
    CharacterLogicSystem::RunAttackAction(sf, false);
    const int mob_count =
        std::max(1, SkillGameInstance::LoadSkiMobCount(id, ski_lv));
    auto g_r = SkillGameInstance::LoadSkiR(id);
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, g_r, mob_count);
    const int damage = std::max(0, SkillValue(id, ski_lv, u"damage", 120));
    const int hits = std::max(1, SkillValue(id, ski_lv, u"x", 4));
    for (auto& mob : cm.data) {
      mob.hits.assign(hits, damage);
    }
    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty()) {
      auto delay = SkillGameInstance::LoadSkiTime(sf);
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, delay);
      ClientRequest::SendToHost(cat);
    }
    auto ckt = SkillGameInstance::CreateSkillPayload(cat, 1311002, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 1311003 Power Crash：无伤害破防，x 为负表示降低攻/防。
void PowerCrash() {
  GameSkill g_skill;
  g_skill.id = u"1311003";
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    CharacterLogicSystem::RunAttackAction(sf, false);
    const auto id = u"1311003";
    const int mob_count =
        std::max(1, SkillGameInstance::LoadSkiMobCount(id, ski_lv));
    auto g_r = SkillGameInstance::LoadSkiR(id);
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, g_r, mob_count);
    if (!cm.data.empty()) {
      const auto delay = SkillGameInstance::LoadSkiTime(sf);
      const int time_s = std::max(1, SkillValue(id, ski_lv, u"time", 8));
      const int val = std::abs(SkillValue(id, ski_lv, u"x", 15));
      ApplyMobDebuff(GameDebuff::DebuffType::kDisorder, cm, delay,
                     static_cast<uint64_t>(time_s) * 1000, val);
    }
    auto ckt = SkillGameInstance::CreateSkillPayload(1311003, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 1311004 Dragon Blood：按 indiePad 提升物攻（WZ 无 time，按 30 秒）。
void DragonBlood() {
  GameSkill g_skill;
  g_skill.id = u"1311004";
  g_skill.buff_stat = [](int lv, SkillBuffStat& stat) {
    stat.pad += std::max(0, SkillValue(u"1311004", lv, u"indiePad", 0));
  };
  g_skill.use = [g_skill](uint64_t, int ski_lv) mutable {
    StartBuff(g_skill, ski_lv, 30, 1311004, u"1311004");
    CharacterLogicSystem::RunAction(CharacterGameInstance::self_, u"alert2");
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 1311005 Hyper Body：组队最大 HP/MP 提升（indieMhpR%）。
void HyperBody() {
  GameSkill g_skill;
  g_skill.id = u"1311005";
  g_skill.buff_stat = [](int lv, SkillBuffStat& stat) {
    const int rate = std::max(0, SkillValue(u"1311005", lv, u"indieMhpR", 0));
    stat.hp_rate += rate;
    stat.mp_rate += rate;
  };
  g_skill.use = [g_skill](uint64_t client_id, int ski_lv) mutable {
    StartBuff(g_skill, ski_lv, SkillValue(u"1311005", ski_lv, u"time", 100),
              1311005, u"1311005");
    if (client_id != 0) {
      return;
    }
    auto& sf = CharacterGameInstance::self_;
    CharacterLogicSystem::RunAction(sf, u"alert2");
    auto g_r = SkillGameInstance::LoadSkiR(u"1311005");
    auto players = CharacterLogicSystem::RunBuffCheck(sf, g_r);
    auto ckt =
        SkillGameInstance::CreateSkillPayload(players, 1311005, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

}  // namespace

[[maybe_unused]] static const bool r = [] {
  PartialResistance();
  SpearCrusher();
  DragonFury();
  DragonRoar();
  PowerCrash();
  DragonBlood();
  HyperBody();
  return true;
}();

}  // namespace sdlms
