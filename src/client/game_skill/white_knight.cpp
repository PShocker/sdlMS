
#include "src/client/game/game_skill.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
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

// 蓄力打击有 prop% 概率保持蓄力；失败时解除当前蓄力。
void ConsumeChargeOnChargedBlow(int keep_percent) {
  std::uniform_int_distribution<int> roll(0, 99);
  const bool keep = roll(RandomGameInstance::gen_) < keep_percent;
  if (keep) {
    return;
  }
  const std::pair<const char16_t*, int> charges[] = {
      {u"1211001", 1211001},
      {u"1211002", 1211002},
      {u"1211003", 1211003},
  };
  for (const auto& [charge_id, charge_num] : charges) {
    EraseBuff(charge_id);
    PushBuffState(charge_num, 0);
  }
  CharacterStatGameInstance::Update();
}

// 通用自增益：压入 ski_、同步 buff 状态、重算属性。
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

// 给命中怪物施加减益（同 fp_wizard.cpp 的实现）。
void ApplyMobDebuff(GameDebuff::DebuffType type, CheckMobs& cm,
                    uint64_t delay, uint64_t duration, int64_t sub_val = 0) {
  fbs::ClientMobDebuffT cmb;
  cmb.map_id = SceneSystemInstance::map_id_;
  for (auto& mob : cm.data) {
    auto it = MobGameInstance::data_.find(mob.mob.index);
    if (it == MobGameInstance::data_.end() ||
        !SkillGameInstance::MobDebuffAllowed(mob.mob, type)) {
      continue;
    }
    auto md = std::make_unique<fbs::MobDebuffT>();
    md->mob_index = mob.mob.index;
    md->payload = std::make_unique<fbs::StateT>();
    md->payload->val = static_cast<int64_t>(type);
    SkillGameInstance::TagMobDebuff(*md->payload);
    md->payload->sub_val = sub_val;
    md->payload->delay = delay;
    md->payload->time = delay + duration;
    cmb.payload.push_back(std::move(md));
  }
  if (!cmb.payload.empty()) {
    ClientRequest::SendToHost(cmb);
  }
}

// 1210000 强化 MP 恢复（被动）。
void ImprovedMpRecovery() {
  GameSkill g_skill;
  g_skill.id = u"1210000";
  g_skill.passive = [](int ski_lv) {
    CharacterStatGameInstance::ApplyPassiveMpRecovery(
        static_cast<uint32_t>(
            std::max(0, SkillValue(u"1210000", ski_lv, u"x", 0))));
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 1211000 Charged Blow：范围 4 目标重击，消耗 HP。
void ChargedBlow() {
  GameSkill g_skill;
  g_skill.id = u"1211000";
  // Without can_use() the framework spends MP and starts the cooldown before
  // use() bails out on an unaffordable HP cost.
  g_skill.can_use = [](int ski_lv) {
    const int hp_con = std::max(0, SkillValue(u"1211000", ski_lv, u"hpCon", 0));
    return CharacterStatGameInstance::GetHp() > hp_con;
  };
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    const auto id = u"1211000";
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
    const int hits = std::max(1, SkillValue(id, ski_lv, u"attackCount", 1));
    for (auto& mob : cm.data) {
      mob.hits.assign(hits, damage);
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
    auto ckt = SkillGameInstance::CreateSkillPayload(cat, 1211000, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
    // 1211000：prop% 概率保持蓄力，否则解除（WZ prop 40..100）。
    ConsumeChargeOnChargedBlow(std::max(
        0, SkillValue(id, ski_lv, u"prop", 40)));
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 1211001-1211003 火/冰/雷蓄力：附加对应元素、伤害 +x%（不是 +x 点物攻），
// 持续 time 秒。元素由 ChargeElement()/ApplyElementToHits 读取；同一时间
// 只允许一个蓄力（切换蓄力会解除旧的）。
void ChargeSkill(const char16_t* id, int numeric_id) {
  GameSkill g_skill;
  g_skill.id = id;
  g_skill.climb = true;
  g_skill.buff_stat = [id](int lv, SkillBuffStat& stat) {
    // WZ x=2..20 是"伤害+2%..20%"（h1 明确写"伤害+2%"）。
    stat.damage_rate += std::max(0, SkillValue(id, lv, u"x", 0));
  };
  g_skill.use = [g_skill, id, numeric_id](uint64_t, int ski_lv) mutable {
    // 切到另一个蓄力：先结束其它蓄力 buff（含图标状态）。
    const std::pair<const char16_t*, int> others[] = {
        {u"1211001", 1211001},
        {u"1211002", 1211002},
        {u"1211003", 1211003},
    };
    for (const auto& [other_id, other_num] : others) {
      if (std::u16string(other_id) == std::u16string(id)) {
        continue;
      }
      std::erase_if(SkillGameInstance::ski_, [other_id](const GameSkill& s) {
        return s.id == other_id;
      });
      PushBuffState(other_num, 0);
    }
    StartBuff(g_skill, ski_lv, SkillValue(id, ski_lv, u"time", 90),
              numeric_id, std::u16string(id));
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 1211004 Elemental Crash：移除火/冰/雷抗性（不再降物防）。
// 伤害/元素计算侧 ElementMultiplier 会把 F/I/L 视为中性。
void ElementalCrash() {
  GameSkill g_skill;
  g_skill.id = u"1211004";
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    CharacterLogicSystem::RunAttackAction(sf, false);
    const auto id = u"1211004";
    const int mob_count =
        std::max(1, SkillGameInstance::LoadSkiMobCount(id, ski_lv));
    auto g_r = SkillGameInstance::LoadSkiR(id);
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, g_r, mob_count);
    SkillGameInstance::HandleMisses(cm, sf.pos,
                                    SkillGameInstance::LoadSkiTime(sf));
    if (!cm.data.empty()) {
      const auto delay = SkillGameInstance::LoadSkiTime(sf);
      const int time_s = std::max(1, SkillValue(id, ski_lv, u"time", 8));
      ApplyMobDebuff(GameDebuff::DebuffType::kElementCrash, cm, delay,
                     static_cast<uint64_t>(time_s) * 1000);
    }
    auto ckt = SkillGameInstance::CreateSkillPayload(1211004, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 1211005 Power Guard：反弹物理伤害的 x%（单次 ≤ 怪物最大 HP 10%）。
void SendReflectDamage(GameMob* mob, uint64_t damage) {
  if (mob == nullptr || damage == 0) {
    return;
  }
  fbs::ClientCharacterAttackT cat;
  fbs::CharacterAttackT ct;
  ct.mob_index = mob->index;
  ct.attack = std::make_unique<fbs::AttackT>();
  ct.attack->num = std::max<uint64_t>(1, damage);
  ct.attack->delay = 0;
  ct.left = CharacterGameInstance::self_.pos.x < mob->pos.x;
  cat.payload.push_back(
      std::make_unique<fbs::CharacterAttackT>(std::move(ct)));
  ClientRequest::SendToHost(cat);
}

void PowerGuard() {
  GameSkill g_skill;
  g_skill.id = u"1211005";
  g_skill.hit = [](GameMob* mob, uint64_t damage) -> uint64_t {
    const int lv = JobSkillGameInstance::LoadSkiLevel(u"1211005");
    if (lv <= 0 || damage == 0 || mob == nullptr) {
      return damage;
    }
    const int x =
        std::clamp(SkillValue(u"1211005", lv, u"x", 20), 0, 100);
    uint64_t reflect = damage * static_cast<uint64_t>(x) / 100;
    if (mob->max_hp > 0) {
      reflect = std::min<uint64_t>(
          reflect, std::max<uint64_t>(1, mob->max_hp / 10));
    }
    SendReflectDamage(mob, reflect);
    return damage;
  };
  g_skill.use = [g_skill](uint64_t, int ski_lv) mutable {
    StartBuff(g_skill, ski_lv, SkillValue(u"1211005", ski_lv, u"time", 80),
              1211005, u"1211005");
    CharacterLogicSystem::RunAction(CharacterGameInstance::self_, u"alert2");
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

}  // namespace

[[maybe_unused]] static const bool r = [] {
  ImprovedMpRecovery();
  ChargedBlow();
  ChargeSkill(u"1211001", 1211001);
  ChargeSkill(u"1211002", 1211002);
  ChargeSkill(u"1211003", 1211003);
  ElementalCrash();
  PowerGuard();
  return true;
}();

}  // namespace sdlms
