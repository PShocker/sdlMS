#include "src/client/game_skill/mp_eater.h"

#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/request/client_request.h"
#include "src/server/server_instance/server_character_instance.h"

#include <wz/Property.h>

#include <algorithm>
#include <cstdint>
#include <flat_map>
#include <random>
#include <string>

namespace sdlms {

namespace {

int SkillInt(const std::u16string& id, int lv, const char16_t* key,
             int32_t def) {
  return SkillGameInstance::LoadSkiLevelInt(
      id, static_cast<uint8_t>(std::max(1, lv)), key, def);
}

void SendMpEaterEffect(uint32_t skill_num, int lv) {
  fbs::ClientCharacterAttackT cat;
  auto ckt = SkillGameInstance::CreateSkillPayload(cat, skill_num, lv);
  ServerCharacterInstance::HandleSki(ckt.ski_id, lv, ckt.payload, 0);
  ClientRequest::SendToHost(ckt);
}

void TryMpEater(CheckMobs& cm, int ski_lv, const std::u16string& skill_id,
                uint32_t skill_num) {
  if (cm.data.empty() || ski_lv <= 0) {
    return;
  }
  static std::flat_map<uint32_t, uint64_t> next;
  const uint64_t now = Window::dt_now_;
  if (now < next[skill_num]) {
    return;
  }
  if (CharacterStatGameInstance::GetHp() <= 0) {
    return;
  }
  const int prop = SkillInt(skill_id, ski_lv, u"prop", 0);
  std::uniform_int_distribution<int> roll(0, 99);
  const int x = std::max(0, SkillInt(skill_id, ski_lv, u"x", 0));
  // Reference (maplegd ServerPassives.on_magic_hit): take x% of the MOB's
  // max MP, never more than it currently has.
  // maplegd 对每次魔法攻击命中的每只怪各掷一次 prop，直到有一只成功后才
  // 进入 5 秒冷却；这里必须逐目标尝试，不能只看 cm.data[0]。
  for (auto& target : cm.data) {
    if (target.magic_mastery < 0) {
      continue;  // 只有魔法攻击命中才触发（maplegd handle_attack 的 magic）
    }
    auto it = MobGameInstance::data_.find(target.mob.index);
    if (it == MobGameInstance::data_.end() || it->second.mob.mp <= 0) {
      continue;
    }
    if (roll(RandomGameInstance::gen_) >= prop) {
      continue;
    }
    int64_t mob_max_mp = 0;
    if (auto* info = MobGameInstance::LoadMobInfo(it->second.mob.id);
        info != nullptr) {
      if (auto* node = info->get_child(u"maxMP");
          node != nullptr && node->type == wz::Type::Int) {
        mob_max_mp = static_cast<wz::Property<int32_t>*>(node)->get();
      }
    }
    if (mob_max_mp <= 0) {
      continue;
    }
    const int64_t drain =
        std::min<int64_t>(mob_max_mp * x / 100, it->second.mob.mp);
    if (drain <= 0) {
      continue;
    }
    it->second.mob.mp = std::max<int64_t>(0, it->second.mob.mp - drain);
    target.mob.mp = it->second.mob.mp;
    CharacterStatGameInstance::SetMp(std::min(
        CharacterStatGameInstance::GetMpMax(),
        CharacterStatGameInstance::GetMp() + static_cast<int32_t>(drain)));
    next[skill_num] = now + 5000;
    SendMpEaterEffect(skill_num, std::max(1, ski_lv));
    return;
  }
}

}  // namespace

void TriggerMpEater(CheckMobs& cm) {
  const auto& sf = CharacterGameInstance::self_;
  if (JobSkillGameInstance::IsSameJobLine(sf.job, u"210")) {
    const int lv = JobSkillGameInstance::LoadSkiLevel(u"2100000");
    if (lv > 0) {
      TryMpEater(cm, lv, u"2100000", 2100000);
    }
  } else if (JobSkillGameInstance::IsSameJobLine(sf.job, u"220")) {
    const int lv = JobSkillGameInstance::LoadSkiLevel(u"2200000");
    if (lv > 0) {
      TryMpEater(cm, lv, u"2200000", 2200000);
    }
  } else if (JobSkillGameInstance::IsSameJobLine(sf.job, u"230")) {
    const int lv = JobSkillGameInstance::LoadSkiLevel(u"2300000");
    if (lv > 0) {
      TryMpEater(cm, lv, u"2300000", 2300000);
    }
  }
}

}  // namespace sdlms
