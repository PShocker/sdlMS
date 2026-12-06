#pragma once

// 傀儡（3111000 游侠 / 3211000 狙击手）。
//
// 本地没有服务端的玩家召唤物实体，也没有"怪物仇恨转到召唤物"的机制；
// 这里把傀儡做成"有独立血量的替身"：持续时间（WZ time）内，玩家受到的
// 伤害先扣傀儡的血量池（WZ x），池空后自动消失。效果上等价于一个会
// 替你挨打的诱饵，是目前没有召唤物实体时最接近原技能的近似。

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

#include <algorithm>
#include <cstdint>
#include <flat_map>
#include <memory>
#include <string>

namespace sdlms {

// 每个傀儡技能当前剩余血量。
inline std::flat_map<std::u16string, int64_t> g_puppet_hp;

inline void PushPuppetBuffState(int id, int sub_val) {
  fbs::StateT st;
  st.state = fbs::StateEnum_BUFF_SKILL;
  st.val = id;
  st.sub_val = sub_val;
  CharacterLogicSystem::ccs_.payload.push_back(
      std::make_unique<fbs::StateT>(st));
}

inline void RegisterPuppet(const char16_t* id) {
  const std::u16string skill_id(id);
  const int numeric_id =
      std::stoi(std::string(skill_id.begin() + 3, skill_id.end()));
  GameSkill g_skill;
  g_skill.id = skill_id;
  g_skill.can_use = [](int) {
    return PackageGameInstance::LoadItemNum(u"04006001") > 0;
  };
  g_skill.use = [g_skill, skill_id, numeric_id](uint64_t,
                                                int ski_lv) mutable {
    if (PackageGameInstance::LoadItemNum(u"04006001") == 0) {
      return;
    }
    if (auto* item = PackageGameInstance::LoadItem(u"04006001");
        item != nullptr) {
      ItemGameInstance::DecItemNum(*item, 1);
    }
    std::erase_if(SkillGameInstance::ski_,
                  [&skill_id](const GameSkill& s) { return s.id == skill_id; });
    const int hp = std::max(
        1, static_cast<int>(SkillGameInstance::LoadSkiLevelInt(
               skill_id, static_cast<uint8_t>(std::max(1, ski_lv)), u"x",
               2000)));
    const int time_s = std::max(
        1, static_cast<int>(SkillGameInstance::LoadSkiLevelInt(
               skill_id, static_cast<uint8_t>(std::max(1, ski_lv)), u"time",
               20)));
    g_puppet_hp[skill_id] = hp;
    GameSkill buff = g_skill;
    buff.lv = static_cast<uint8_t>(ski_lv);
    buff.duration = static_cast<uint64_t>(time_s) * 1000;
    buff.destroy = Window::dt_now_ + buff.duration;
    buff.hit = [skill_id](GameMob*, uint64_t damage) -> uint64_t {
      auto it = g_puppet_hp.find(skill_id);
      if (it == g_puppet_hp.end() || it->second <= 0) {
        return damage;
      }
      const uint64_t absorb = std::min<uint64_t>(
          damage, static_cast<uint64_t>(std::max<int64_t>(0, it->second)));
      it->second -= static_cast<int64_t>(absorb);
      return damage - absorb;
    };
    // 傀儡血量耗尽：在 frame 里清理（hit 调用发生在遍历 ski_ 的过程中，
    // 不能在那里 erase）。
    buff.frame = [skill_id, numeric_id] {
      auto it = g_puppet_hp.find(skill_id);
      if (it == g_puppet_hp.end() || it->second > 0) {
        return;
      }
      g_puppet_hp.erase(it);
      std::erase_if(SkillGameInstance::ski_,
                    [&skill_id](const GameSkill& s) {
                      return s.id == skill_id;
                    });
      SummonEntityGameInstance::Remove(static_cast<uint32_t>(numeric_id));
      PushPuppetBuffState(numeric_id, 0);
    };
    buff.end = [skill_id, numeric_id] {
      g_puppet_hp.erase(skill_id);
      std::erase_if(SkillGameInstance::ski_,
                    [&skill_id](const GameSkill& s) { return s.id == skill_id; });
      SummonEntityGameInstance::Remove(static_cast<uint32_t>(numeric_id));
      PushPuppetBuffState(numeric_id, 0);
    };
    SkillGameInstance::ski_.push_back(std::move(buff));
    // 客户端实体：在玩家面前放一个诱饵外观，随技能结束消失。
    SummonEntityGameInstance::Spawn(
        static_cast<uint32_t>(numeric_id),
        SDL_FPoint{
            CharacterGameInstance::self_.pos.x +
                (CharacterGameInstance::self_.flip == 1 ? -24.0f : 24.0f),
            CharacterGameInstance::self_.pos.y},
        time_s, CharacterGameInstance::self_.flip == 1);
    PushPuppetBuffState(numeric_id, 1);
    CharacterStatGameInstance::Update();
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

}  // namespace sdlms
