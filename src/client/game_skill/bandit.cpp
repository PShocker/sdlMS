#include "src/client/game/game_ball.h"
#include "src/client/game/game_debuff.h"
#include "src/client/game/game_mob.h"
#include "src/client/game/game_skill.h"
#include "src/client/game_skill/bandit_attack.h"
#include "src/client/game_instance/afterimage_game_instance.h"
#include "src/client/game_instance/ball_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/request/client_request.h"
#include "src/server/server_instance/server_character_instance.h"
#include "src/server/server_instance/server_drop_instance.h"
#include "src/server/server_instance/server_mob_instance.h"
#include "src/server/server_main.h"

#include <SDL3/SDL_rect.h>

#include <algorithm>
#include <cstdint>
#include <flat_map>
#include <flat_set>
#include <memory>
#include <random>
#include <string>

namespace sdlms {

namespace {

int SkillInt(const std::u16string& id, int lv, const char16_t* key,
             int32_t def) {
  return SkillGameInstance::LoadSkiLevelInt(
      id, static_cast<uint8_t>(std::max(1, lv)), key, def);
}

bool IsDagger(const GameCharacter& c) {
  if (!c.weapon.has_value()) {
    return false;
  }
  return EquipGameInstance::LoadWeaponEnum(c.weapon->id) ==
         EquipGameInstance::WeaponEnum::kDagger;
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
    ckt.payload.clear();
  }
  ServerCharacterInstance::HandleSki(ckt.ski_id, lv, ckt.payload, 0);
  ClientRequest::SendToHost(ckt);
}

void StunMob(uint32_t mob_index, uint64_t delay, uint64_t duration) {
  if (auto it = MobGameInstance::data_.find(mob_index);
      it != MobGameInstance::data_.end() &&
      !SkillGameInstance::MobDebuffAllowed(
          it->second.mob, GameDebuff::DebuffType::kDizz)) {
    return;
  }
  fbs::ClientMobDebuffT cmb;
  cmb.map_id = SceneSystemInstance::map_id_;
  auto md = std::make_unique<fbs::MobDebuffT>();
  md->mob_index = mob_index;
  md->payload = std::make_unique<fbs::StateT>();
  md->payload->val = static_cast<int64_t>(GameDebuff::DebuffType::kDizz);
  SkillGameInstance::TagMobDebuff(*md->payload);
  md->payload->delay = delay;
  md->payload->time = delay + duration;
  cmb.payload.push_back(std::move(md));
  ClientRequest::SendToHost(cmb);
}

// 095 Steal：偷取成功时从怪物掉落表中掉出一件物品。
// maplegd ServerField._drop_stolen：按掉落行的 chance 加权选一件，不含金币，
// 数量为 1；任务道具只在任务还需要时出现，only 道具持有中不再掉。
void DropStolenItem(const GameMob& mob, uint64_t delay) {
  auto dts = ServerMobInstance::CreateStolenDrop(
      mob.id, mob.pos.x, mob.pos.y, mob.page, ServerMain::local_addr_);
  if (dts.empty()) {
    return;
  }
  const uint32_t map_id = SceneSystemInstance::map_id_;
  auto drops = ServerDropInstance::CreateDts(dts, map_id);
  if (drops.empty()) {
    return;
  }
  // 偷取物品在攻击命中 delay 后才掉落。
  for (const auto& dt : drops) {
    // maplegd _set_owner：偷取物先给盗贼，组队时同队可拾取。
    ServerDropInstance::SaveDelayDrop(map_id, delay, *dt,
                                      ServerMain::local_addr_, true);
  }
}

// 4200000 Dagger Mastery
void DaggerMastery() {
  GameSkill g_skill;
  g_skill.id = u"4200000";
  g_skill.passive = [](int ski_lv) {
    const auto& sf = CharacterGameInstance::self_;
    if (!IsDagger(sf)) {
      return;
    }
    const int lv = std::clamp(ski_lv, 1, 20);
    CharacterStatGameInstance::SetSkiPro(
        SkillInt(u"4200000", lv, u"mastery", 0));
    // CW 文案（h1）：「短刀熟练度等级1，暴击率+1%，1%概率免疫击退」
    // → x（1~20）是暴击率（maplegd Passives.MASTERIES 把 4200000 的 x 映射到
    //   critical_rate），prop（1~20）是免疫击退概率（Stance，由
    //   RunBeingHit 消费）。
    CharacterStatGameInstance::ApplyPassiveCritRate(static_cast<uint32_t>(
        std::max(0, SkillInt(u"4200000", lv, u"x", 0))));
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 4200001 Nimble Recovery（被动）：095 在闪避成功时触发。
void NimbleRecovery() {
  GameSkill g_skill;
  g_skill.id = u"4200001";
  g_skill.passive = [](int) {};
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 4201000 Dagger Booster
int booster_base_speed = 0;
bool booster_active = false;

void EndBooster() {
  if (!booster_active) {
    return;
  }
  booster_active = false;
  CharacterGameInstance::self_.attack_speed = booster_base_speed;
}

void DaggerBooster() {
  GameSkill g_skill;
  g_skill.id = u"4201000";
  g_skill.fall = true;
  g_skill.climb = true;
  g_skill.can_use = [](int ski_lv) {
    const auto& sf = CharacterGameInstance::self_;
    // 前置（短刀精通 5 级）走本地 WZ req 表（RunSkill 统一判定）。
    return IsDagger(sf) &&
           CharacterStatGameInstance::GetHp() >
               SkillInt(u"4201000", ski_lv, u"hpCon", 0);
  };
  g_skill.use = [g_skill](uint64_t, int ski_lv) mutable {
    auto& sf = CharacterGameInstance::self_;
    if (!IsDagger(sf)) {
      return;
    }
    const int lv = std::clamp(ski_lv, 1, 20);
    const int hp_con = SkillInt(u"4201000", lv, u"hpCon", 0);
    if (CharacterStatGameInstance::GetHp() <= hp_con) {
      return;
    }
    CharacterLogicSystem::RunAction(sf, u"alert2");
    EndBooster();
    std::erase_if(SkillGameInstance::ski_,
                  [](const GameSkill& s) { return s.id == u"4201000"; });
    CharacterStatGameInstance::SetHp(
        CharacterStatGameInstance::GetHp() - hp_con);
    booster_base_speed = sf.attack_speed;
    booster_active = true;
    sf.attack_speed += SkillInt(u"4201000", lv, u"x", -2);

    const int time_sec =
        std::max(1, SkillInt(u"4201000", lv, u"time", 1));
    g_skill.lv = static_cast<uint8_t>(lv);
    g_skill.duration = static_cast<uint64_t>(time_sec) * 1000;
    g_skill.destroy = Window::dt_now_ + g_skill.duration;
    g_skill.end = []() {
      std::erase_if(SkillGameInstance::ski_,
                    [](const GameSkill& s) { return s.id == u"4201000"; });
      EndBooster();
      SendBuffState(4201000, 0);
      CharacterStatGameInstance::Update();
    };
    SkillGameInstance::ski_.push_back(g_skill);
    SendBuffState(4201000, 1);
    SendSkill(4201000, lv, fbs::ClientCharacterAttackT{});
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 4201001 Haste
void Haste() {
  GameSkill g_skill;
  g_skill.fall = true;
  g_skill.climb = true;
  g_skill.id = u"4201001";
  g_skill.buff_stat = [](int lv, SkillBuffStat& stat) {
    stat.speed = std::max(0, SkillInt(u"4201001", lv, u"indieSpeed", 0));
    stat.jump = std::max(0, SkillInt(u"4201001", lv, u"indieJump", 0));
  };
  g_skill.end = []() {
    std::erase_if(SkillGameInstance::ski_,
                  [](const GameSkill& s) { return s.id == u"4201001"; });
    CharacterStatGameInstance::Update();
    SendBuffState(4201001, 0);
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
            1, SkillInt(u"4201001", g_skill.lv, u"time", 100))) *
        1000;
    g_skill.destroy = Window::dt_now_ + g_skill.duration;
    SkillGameInstance::ski_.push_back(g_skill);
    CharacterStatGameInstance::Update();
    SendBuffState(4201001, 1);
    if (client_id != 0) {
      return;
    }
    auto r = SkillGameInstance::LoadSkiR(u"4201001");
    auto players = CharacterLogicSystem::RunBuffCheck(sf, r);
    auto ckt =
        SkillGameInstance::CreateSkillPayload(players, 4201001, g_skill.lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, g_skill.lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 4201002 Steal
// Steal marks the mob itself (GameMob::stolen) instead of a global index set:
// scene indexes are reused after a map change, which used to make Steal fail
// on mobs it had never touched.

void Steal() {
  GameSkill g_skill;
  g_skill.id = u"4201002";
  g_skill.fall = true;
  g_skill.use = [](uint64_t, int ski_lv) {
    static bool in_use = false;
    if (in_use) {
      return;
    }
    in_use = true;
    struct Guard {
      bool& flag;
      ~Guard() { flag = false; }
    } guard{in_use};

    auto& sf = CharacterGameInstance::self_;
    CharacterLogicSystem::RunAction(sf, u"swingO2");

    // 095：Steal 出手时无论是否偷到，都会在人物处释放影子特效 effect0。
    const int damage =
        std::max(0, SkillInt(u"4201002", ski_lv, u"damage", 120));
    const int mob_count =
        std::max(1, SkillInt(u"4201002", ski_lv, u"mobCount", 2));
    const int prop =
        std::clamp(SkillInt(u"4201002", ski_lv, u"prop", 30), 0, 100);
    const int stun_ms =
        std::max(0, SkillInt(u"4201002", ski_lv, u"subTime", 1500));
    const int time_sec =
        std::max(1, SkillInt(u"4201002", ski_lv, u"time", 30));
    const int pad =
        std::max(0, SkillInt(u"4201002", ski_lv, u"indiePad", 5));

    auto rect = SkillGameInstance::LoadSkiR(u"4201002");
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, rect, mob_count);
    for (auto& mob : cm.data) {
      mob.hits = {damage};
    }

    const auto delay = SkillGameInstance::LoadSkiTime(sf);
    fbs::ClientCharacterAttackT cat;
    bool stole = false;
    if (!cm.data.empty()) {
      // 095：攻击命中默认使用 Afterimage 的 hit 特效。
      auto hit_type = AfterimageGameInstance::LoadHitType(sf);
      const std::string hit_effect =
          "Afterimage/hit.img/" +
          std::string(hit_type.begin(), hit_type.end());
      cat = SkillGameInstance::CreateAttackPayload(
          cm, sf.pos, delay, 0, hit_effect, "");
      ClientRequest::SendToHost(cat);

      // maplegd server_field.gd：本包伤害打死怪物时，走 kill 分支，
      // 不会调用 _debuff，因此这一击不偷取、不眩晕、不加攻。
      for (auto& mob : cm.data) {
        int64_t dealt = 0;
        for (const auto& attack : cat.payload) {
          if (attack != nullptr && attack->attack != nullptr &&
              attack->mob_index == mob.mob.index) {
            dealt += static_cast<int64_t>(attack->attack->num);
          }
        }
        if (mob.mob.stolen || dealt <= 0 || dealt >= mob.mob.hp) {
          continue;
        }
        std::uniform_int_distribution<int> roll(0, 99);
        if (roll(RandomGameInstance::gen_) < prop) {
          mob.mob.stolen = true;
          stole = true;
          if (stun_ms > 0) {
            StunMob(mob.mob.index, delay,
                    static_cast<uint64_t>(stun_ms));
          }
          DropStolenItem(mob.mob, delay);
        }
      }

      if (stole) {
        // 095：affected 通过技能包同步给地图内所有玩家。
        std::vector<uint64_t> affected{ServerMain::local_addr_};
        auto ckt = SkillGameInstance::CreateSkillPayload(
            affected, 4201002, static_cast<uint8_t>(ski_lv));
        ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
        ClientRequest::SendToHost(ckt);
        if (pad > 0) {
          GameSkill buff;
          buff.id = u"4201002";
          buff.lv = static_cast<uint8_t>(std::clamp(ski_lv, 1, 30));
          buff.duration = static_cast<uint64_t>(time_sec) * 1000;
          buff.destroy = Window::dt_now_ + buff.duration;
          // indiePad 由 LoadSkiBuffStat 读取；不要再在这里 += 一次，
          // 否则 Steal 的攻击力加成会翻倍（maplegd 只加一次 IndiePAD）。
          buff.end = []() {
            std::erase_if(SkillGameInstance::ski_,
                          [](const GameSkill& s) {
                            return s.id == u"4201002";
                          });
            CharacterStatGameInstance::Update();
            SendBuffState(4201002, 0);
          };
          std::erase_if(SkillGameInstance::ski_,
                        [](const GameSkill& s) { return s.id == u"4201002"; });
          SkillGameInstance::ski_.push_back(buff);
          CharacterStatGameInstance::Update();
          SendBuffState(4201002, 1);
        }
      }
    } else {
      SkillGameInstance::HandleMisses(cm, sf.pos, delay);
    }
    SendSkill(4201002, ski_lv, cat, false);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 4201003 Savage Blow
void SavageBlow() {
  GameSkill g_skill;
  g_skill.id = u"4201003";
  g_skill.fall = true;
  g_skill.can_use = [](int) { return IsDagger(CharacterGameInstance::self_); };
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsDagger(sf)) {
      return;
    }
    CharacterLogicSystem::RunAction(sf, u"savage");

    const int attack_count =
        std::max(1, SkillGameInstance::LoadSkiAtkCount(
                        u"4201003", static_cast<uint8_t>(ski_lv)));
    const int damage =
        std::max(1, SkillInt(u"4201003", ski_lv, u"damage", 65));
    const int mob_count =
        std::max(1, SkillInt(u"4201003", ski_lv, u"mobCount", 1));

    auto rect = SkillGameInstance::LoadSkiR(u"4201003");
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, rect, mob_count);
    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty()) {
      const auto delay = SkillGameInstance::LoadSkiTime(sf);
      for (auto& mob : cm.data) {
        mob.hits.assign(static_cast<size_t>(attack_count), damage);
      }
      cat = SkillGameInstance::CreateAttackPayload(
          cm, sf.pos, delay, 120, "", "Skill.img/4201003/Hit");
      // 095 TryDoingMeleeAttack：所有连击放在同一个攻击包内，
      size_t index = 0;
      for (const auto& mob : cm.data) {
        for (int i = 0; i < attack_count && index < cat.payload.size();
             ++i, ++index) {
          cat.payload[index]->attack->delay =
              delay + 120 * i;
          cat.payload[index]->effect = "420.img/skill/4201003/hit/" +
                                       std::to_string(i % 2);
        }
      }
      ClientRequest::SendToHost(cat);
    } else {
      SkillGameInstance::HandleMisses(cm, sf.pos,
                                      SkillGameInstance::LoadSkiTime(sf));
    }
    SendSkill(4201003, ski_lv, cat, false);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

}  // namespace

[[maybe_unused]] static const bool r = [] {
  DaggerMastery();
  NimbleRecovery();
  DaggerBooster();
  Haste();
  Steal();
  SavageBlow();
  return true;
}();

// 4200001 灵巧恢复（被动）：闪避成功时按 WZ prop%（20→100）概率回复
// x% HP / y% MP，cooltime 30 秒冷却（maplegd server_passives.on_avoid 的
// _recover 语义）。由 mob_logic_system 的回避判定成功后调用。
void ApplyNimbleRecovery() {
  const auto& sf = CharacterGameInstance::self_;
  if (!JobSkillGameInstance::IsSameJobLine(sf.job, u"420")) {
    return;
  }
  const int lv = JobSkillGameInstance::LoadSkiLevel(u"4200001");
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
      std::clamp(SkillInt(u"4200001", lv, u"prop", 0), 0, 100);
  std::uniform_int_distribution<int> roll(0, 99);
  if (roll(RandomGameInstance::gen_) >= prop) {
    return;
  }
  const int cool_sec =
      std::max(1, SkillInt(u"4200001", lv, u"cooltime", 30));
  next_recovery = Window::dt_now_ + static_cast<uint64_t>(cool_sec) * 1000;
  const int hp_rate = std::max(0, SkillInt(u"4200001", lv, u"x", 1));
  // maplegd ServerPassives._recover：y 缺失时按 0（只回 HP）。
  const int mp_rate = std::max(0, SkillInt(u"4200001", lv, u"y", 0));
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

int DaggerBoosterAttackSpeed(const GameCharacter& g_character) {
  if (&g_character == &CharacterGameInstance::self_ && booster_active &&
      !IsDagger(g_character)) {
    return booster_base_speed;
  }
  return g_character.attack_speed;
}

}  // namespace sdlms
