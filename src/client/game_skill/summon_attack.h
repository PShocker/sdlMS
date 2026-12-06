#pragma once

// 简化的"召唤物自动攻击"实现，供三转的银鹰 / 金鹰 / 召唤神龙共用。
//
// 本地没有服务端的玩家召唤物实体（没有召唤物血量、仇恨与渲染数据），所以
// 这里把召唤物近似成"持续时间内每 interval 毫秒自动攻击附近一只怪物"的
// 增益：伤害百分比读 Skill.wz 的 damage / mad，攻击走玩家自己的
// CreateAttackPayload，因此伤害计算（暴击、防御、等级差）与普通攻击一致。

#include "src/client/game/game_skill.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/game_instance/summon_entity_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/request/client_request.h"

#include <SDL3/SDL_rect.h>

#include <algorithm>
#include <cstdint>
#include <flat_map>
#include <memory>
#include <string>

namespace sdlms {

// 每个召唤技能各自的下一次攻击时间。
inline std::flat_map<std::u16string, uint64_t> g_summon_next_attack;

inline void PushSummonBuffState(int id, int sub_val) {
  fbs::StateT st;
  st.state = fbs::StateEnum_BUFF_SKILL;
  st.val = id;
  st.sub_val = sub_val;
  CharacterLogicSystem::ccs_.payload.push_back(
      std::make_unique<fbs::StateT>(st));
}

// id：技能 id；item_id：召唤消耗道具（召唤石）；damage_key：WZ 里伤害字段
// （"damage" 或 "mad"）；magic：是否按魔法伤害结算；interval_ms：攻击间隔。
inline void RegisterSummonAttack(const char16_t* id, const char16_t* item_id,
                                 const char16_t* damage_key, bool magic,
                                 uint64_t interval_ms) {
  const std::u16string skill_id(id);
  const std::u16string summon_item(item_id);
  const std::u16string dmg_key(damage_key);
  GameSkill g_skill;
  g_skill.id = skill_id;
  g_skill.can_use = [summon_item](int) {
    return PackageGameInstance::LoadItemNum(summon_item) > 0;
  };
  g_skill.use = [g_skill, skill_id, summon_item, dmg_key, magic,
                 interval_ms](uint64_t, int ski_lv) mutable {
    if (PackageGameInstance::LoadItemNum(summon_item) == 0) {
      return;
    }
    if (auto* item = PackageGameInstance::LoadItem(summon_item);
        item != nullptr) {
      ItemGameInstance::DecItemNum(*item, 1);
    }
    std::erase_if(SkillGameInstance::ski_,
                  [&skill_id](const GameSkill& s) { return s.id == skill_id; });
    auto buff = g_skill;
    buff.lv = static_cast<uint8_t>(ski_lv);
    const int time_s = std::max(
        1, static_cast<int>(SkillGameInstance::LoadSkiLevelInt(
               skill_id, static_cast<uint8_t>(std::max(1, ski_lv)), u"time",
               150)));
    buff.duration = static_cast<uint64_t>(time_s) * 1000;
    buff.destroy = Window::dt_now_ + buff.duration;
    const int numeric_id = std::stoi(std::string(skill_id.begin() + 3,
                                                 skill_id.end()));
    buff.end = [skill_id, numeric_id] {
      std::erase_if(SkillGameInstance::ski_,
                    [&skill_id](const GameSkill& s) { return s.id == skill_id; });
      g_summon_next_attack.erase(skill_id);
      SummonEntityGameInstance::Remove(static_cast<uint32_t>(numeric_id));
      PushSummonBuffState(numeric_id, 0);
    };
    buff.frame = [skill_id, dmg_key, magic, interval_ms] {
      auto& next = g_summon_next_attack[skill_id];
      if (Window::dt_now_ < next) {
        return;
      }
      next = Window::dt_now_ + interval_ms;
      auto& sf = CharacterGameInstance::self_;
      const int ski_lv = JobSkillGameInstance::LoadSkiLevel(skill_id);
      const int percent = std::max(
          1, static_cast<int>(SkillGameInstance::LoadSkiLevelInt(
                 skill_id, static_cast<uint8_t>(std::max(1, ski_lv)),
                 dmg_key.c_str(), 50)));
      // 召唤物只打最近的一只：矩形覆盖玩家周围，取 RunAttackCheck 的第一个。
      SDL_FRect range{sf.pos.x - 400, sf.pos.y - 300, 800, 600};
      auto cm = CharacterLogicSystem::RunAttackCheck(sf, range, 1);
      if (cm.data.empty()) {
        return;
      }
      for (auto& mob : cm.data) {
        mob.hits = {percent};
        mob.magic_mastery = magic ? 1 : -1;
      }
      auto cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, 0);
      ClientRequest::SendToHost(cat);
    };
    SkillGameInstance::ski_.push_back(std::move(buff));
    // 客户端实体：银鹰/金鹰/神龙显示在玩家前上方。
    SummonEntityGameInstance::Spawn(
        static_cast<uint32_t>(numeric_id),
        SDL_FPoint{CharacterGameInstance::self_.pos.x +
                       (CharacterGameInstance::self_.flip == 1 ? -40.0f : 40.0f),
                   CharacterGameInstance::self_.pos.y - 90.0f},
        time_s, CharacterGameInstance::self_.flip == 1);
    PushSummonBuffState(numeric_id, 1);
    CharacterStatGameInstance::Update();
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

}  // namespace sdlms
