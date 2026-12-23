#include "src/client/game/game_character.h"
#include "src/client/game/game_effect.h"
#include "src/client/game/game_foothold.h"
#include "src/client/game/game_skill.h"
#include "src/client/game_instance/afterimage_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/foothold_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/game_skill/fighter_attack.h"
#include "src/client/game_skill/fighter_final_attack.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/request/client_request.h"
#include "src/server/server_instance/server_character_instance.h"

#include <SDL3/SDL_rect.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <random>
#include <string>

namespace sdlms {

namespace {

int SkillInt(const char16_t* id, int lv, const char16_t* key, int fallback) {
  return SkillGameInstance::LoadSkiLevelInt(
      std::u16string(id), static_cast<uint8_t>(std::max(1, lv)), key, fallback);
}

std::u16string U16(uint32_t id) {
  auto s = std::to_string(id);
  return std::u16string{s.begin(), s.end()};
}

int U16ToInt(const std::u16string& id) {
  try {
    return std::stoi(std::string{id.begin(), id.end()});
  } catch (...) {
    return 0;
  }
}

bool IsSword(const GameCharacter& c) {
  if (!c.weapon.has_value()) {
    return false;
  }
  auto w = EquipGameInstance::LoadWeaponEnum(c.weapon->id);
  return w == EquipGameInstance::WeaponEnum::kSword1H ||
         w == EquipGameInstance::WeaponEnum::kSword2H;
}

bool IsAxe(const GameCharacter& c) {
  if (!c.weapon.has_value()) {
    return false;
  }
  auto w = EquipGameInstance::LoadWeaponEnum(c.weapon->id);
  return w == EquipGameInstance::WeaponEnum::kAxe1H ||
         w == EquipGameInstance::WeaponEnum::kAxe2H;
}

void SendBuffState(int ski_id, int sub_val) {
  fbs::StateT st;
  st.state = fbs::StateEnum_BUFF_SKILL;
  st.val = ski_id;
  st.sub_val = sub_val;
  CharacterLogicSystem::ccs_.payload.push_back(
      std::make_unique<fbs::StateT>(st));
}

// 与 magician 的 SendSkill 一致：本地立即播放技能 effect，并广播给其他玩家。
void SendSkill(uint32_t id, int lv, const fbs::ClientCharacterAttackT& cat) {
  auto ckt = SkillGameInstance::CreateSkillPayload(cat, id, lv);
  ServerCharacterInstance::HandleSki(ckt.ski_id, lv, ckt.payload, 0);
  ClientRequest::SendToHost(ckt);
}

void EraseSkill(const std::u16string& id) {
  auto& ski = SkillGameInstance::ski_;
  auto it = std::ranges::find_if(
      ski, [&id](const GameSkill& s) { return s.id == id; });
  if (it != ski.end()) {
    ski.erase(it);
  }
}

void StopSkill(const std::u16string& id) {
  EraseSkill(id);
  CharacterStatGameInstance::Update();
  SendBuffState(U16ToInt(id), 0);
}

void SendAttack(uint32_t id, int lv, fbs::ClientCharacterAttackT& cat,
                bool send_hit_effects = true) {
  if (!cat.payload.empty()) {
    ClientRequest::SendToHost(cat);
  }
  auto ckt = SkillGameInstance::CreateSkillPayload(cat, id, lv);
  if (!send_hit_effects) {
    ckt.payload.clear();
  }
  ServerCharacterInstance::HandleSki(ckt.ski_id, lv, ckt.payload, 0);
  ClientRequest::SendToHost(ckt);
}

void ExtraHit(GameCharacter& sf, int percent, int mob_count) {
  auto rect = AfterimageGameInstance::LoadRect(sf);
  if (!rect.has_value() || percent <= 0) {
    return;
  }
  auto cm = CharacterLogicSystem::RunAttackCheck(sf, *rect, mob_count);
  if (cm.data.empty()) {
    SkillGameInstance::HandleMisses(cm, sf.pos,
                                    SkillGameInstance::LoadSkiTime(sf));
    return;
  }
  for (auto& mob : cm.data) {
    mob.hits = {percent};
  }
  auto delay = SkillGameInstance::LoadSkiTime(sf);
  auto cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, delay);
  ClientRequest::SendToHost(cat);
}

int booster_base_speed = 0;
bool booster_active = false;
// 当前在跑的 Booster 技能 id（1101002 剑 / 1101003 斧）：maplegd 用
// BOOSTER 临时属性的 reason 反查技能，再按 fits_weapon 决定是否计入攻速，
// 见 FighterBoosterAttackSpeed。
uint32_t booster_skill_id = 0;

void EndBooster() {
  if (!booster_active) {
    return;
  }
  booster_active = false;
  booster_skill_id = 0;
  CharacterGameInstance::self_.attack_speed = booster_base_speed;
}

void Booster(uint32_t id, bool sword) {
  GameSkill g_skill;
  g_skill.id = U16(id);
  g_skill.climb = true;
  // maplegd player_combat._try_buff：buff 路径没有任何空中 / 绳梯门禁
  //（"No action gate: only the skill's reuse delay and the request gate
  // limit buffs"），跳在空中也能上 Booster。
  g_skill.fall = true;
  g_skill.can_use = [sword](int ski_lv) {
    const auto& sf = CharacterGameInstance::self_;
    // 前置（剑/斧精通 5 级）走本地 WZ req 表（RunSkill 统一判定）。
    return (sword ? IsSword(sf) : IsAxe(sf)) &&
           CharacterStatGameInstance::GetHp() >
               SkillInt(sword ? u"1101002" : u"1101003", ski_lv, u"hpCon", 0);
  };
  g_skill.use = [g_skill, sword, id](uint64_t, int ski_lv) mutable {
    auto& sf = CharacterGameInstance::self_;
    if (sword ? !IsSword(sf) : !IsAxe(sf)) {
      return;
    }
    const int lv = std::clamp(ski_lv, 1, 20);
    const int hp_con =
        SkillInt(sword ? u"1101002" : u"1101003", lv, u"hpCon", 0);
    if (CharacterStatGameInstance::GetHp() <= hp_con) {
      return;
    }
    CharacterLogicSystem::RunAction(sf, u"alert2");
    // 关闭旧 Booster，避免叠加。
    EndBooster();
    StopSkill(U16(id));

    CharacterStatGameInstance::SetHp(CharacterStatGameInstance::GetHp() -
                                     hp_con);
    booster_base_speed = sf.attack_speed;
    booster_active = true;
    booster_skill_id = id;
    sf.attack_speed += SkillInt(sword ? u"1101002" : u"1101003", lv, u"x", -2);

    const int time_sec =
        std::max(1, SkillInt(sword ? u"1101002" : u"1101003", lv, u"time", 1));
    g_skill.lv = static_cast<uint8_t>(lv);
    g_skill.duration = static_cast<uint64_t>(time_sec) * 1000;
    g_skill.destroy = Window::dt_now_ + g_skill.duration;
    g_skill.end = [id]() {
      EraseSkill(U16(id));
      EndBooster();
      SendBuffState(static_cast<int>(id), 0);
      CharacterStatGameInstance::Update();
    };
    SkillGameInstance::ski_.push_back(g_skill);
    SendBuffState(static_cast<int>(id), 1);
    SendSkill(id, lv, fbs::ClientCharacterAttackT{});

    CharacterLogicSystem::RunAction(sf, u"alert2");
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

void FinalAttackPassive(uint32_t id) {
  GameSkill g_skill;
  g_skill.id = U16(id);
  g_skill.passive = [](int) {};
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

void Rage() {
  GameSkill g_skill;
  g_skill.id = u"1101004";
  g_skill.climb = true;
  // 同 Booster：maplegd 的 buff 路径没有空中门禁，Rage 跳在空中也能放。
  g_skill.fall = true;
  g_skill.buff_stat = [](int lv, SkillBuffStat& stat) {
    stat.pad += SkillInt(u"1101004", lv, u"indiePad", 0);
    stat.pdd += SkillInt(u"1101004", lv, u"indiePdd", 0);
  };
  // 其他玩家收到 Rage buff 状态时只处理结束清理；
  // 使用瞬间的 effect 由技能包播放一次，避免进入场景重放保存状态时再播放。
  g_skill.state = [](GameCharacter* c, int index) {
    if (c == nullptr || index != 0) {
      return;
    }
    auto& eff = c->effect;
    std::erase_if(eff, [](const GameEffect& e) { return e.id == u"1101004"; });
  };
  g_skill.use = [g_skill](uint64_t client_id, int ski_lv) mutable {
    const int lv = std::clamp(ski_lv, 1, 30);
    StopSkill(g_skill.id);
    g_skill.lv = static_cast<uint8_t>(lv);
    const int time_sec = std::max(1, SkillInt(u"1101004", lv, u"time", 1));
    g_skill.duration = static_cast<uint64_t>(time_sec) * 1000;
    g_skill.destroy = Window::dt_now_ + g_skill.duration;
    g_skill.end = []() {
      EraseSkill(u"1101004");
      SendBuffState(1101004, 0);
      CharacterStatGameInstance::Update();
    };
    SkillGameInstance::ski_.push_back(g_skill);
    SendBuffState(1101004, 1);
    CharacterStatGameInstance::Update();

    // 队友收到这条 buff 时只应用加成，不播动作、不再二次分发。
    if (client_id != 0) {
      return;
    }

    SendSkill(1101004, lv, fbs::ClientCharacterAttackT{});
    auto& sf = CharacterGameInstance::self_;
    CharacterLogicSystem::RunAction(sf, u"alert2");

    // 本地数据 1101004 带 lt/rb 范围 + indiePad/indiePdd：
    // 095 的组队增益，范围内队友一起获得攻击力加成。
    auto g_r = SkillGameInstance::LoadSkiR(u"1101004");
    auto players = CharacterLogicSystem::RunBuffCheck(sf, g_r);
    auto ckt =
        SkillGameInstance::CreateSkillPayload(players, 1101004, g_skill.lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, g_skill.lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

void Rush() {
  GameSkill g_skill;
  g_skill.id = u"1101005";
  g_skill.fall = false;
  g_skill.can_use = [](int) {
    const auto& sf = CharacterGameInstance::self_;
    return IsSword(sf) || IsAxe(sf);
  };
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsSword(sf) && !IsAxe(sf)) {
      return;
    }
    CharacterLogicSystem::RunAction(sf, u"rushO");
    const int mob_count =
        std::max(1, SkillInt(u"1101005", ski_lv, u"mobCount", 4));
    auto g_r = SkillGameInstance::LoadSkiR(u"1101005");
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, g_r, mob_count);
    const int damage = std::max(0, SkillInt(u"1101005", ski_lv, u"damage", 60));
    for (auto& mob : cm.data) {
      mob.hits = {damage};
    }
    fbs::ClientCharacterAttackT cat;
    const int range = std::max(0, SkillInt(u"1101005", ski_lv, u"range", 130));
    if (!cm.data.empty()) {
      auto delay = SkillGameInstance::LoadSkiTime(sf);
      auto hit_type = AfterimageGameInstance::LoadHitType(sf);
      std::string effect =
          "Afterimage/hit.img/" + std::string(hit_type.begin(), hit_type.end());
      cat = SkillGameInstance::CreateAttackPayload(
          cm, sf.pos, delay, 0, effect, "", static_cast<float>(range));
      for (auto& attack : cat.payload) {
        attack->attack->knockback_speed = 1.6f;
      }
      if (!cm.data.empty()) {
        RegisterFinalAttack(sf, delay, 1101005);
      }
    } else {
      SkillGameInstance::HandleMisses(cm, sf.pos,
                                      SkillGameInstance::LoadSkiTime(sf));
    }
    // 095：Rush 沿脚下 foothold 快速推进，而不是瞬移；
    // 到达当前 foothold 末端就停止，避免冲进空中。
    struct RushState {
      float remaining = 0.0f;
      float dir = 0.0f;
    };
    auto rush = std::make_shared<RushState>();
    rush->remaining = static_cast<float>(range);
    rush->dir = sf.flip ? 1.0f : -1.0f;
    // 095：Rush 突进期间人物不会被怪物攻击打断。
    CharacterLogicSystem::self_invincible_cooldown_ = std::max(
        CharacterLogicSystem::self_invincible_cooldown_, Window::dt_now_ + 100);

    GameSkill move;
    move.id = u"1101005";
    move.destroy = Window::dt_now_ + 1000;
    move.frame = [rush]() {
      if (rush->remaining > 0.0f) {
        CharacterLogicSystem::self_invincible_cooldown_ =
            std::max(CharacterLogicSystem::self_invincible_cooldown_,
                     Window::dt_now_ + 100);
      }
      auto& sf = CharacterGameInstance::self_;
      // 单帧最多跨越 8 个相连 foothold，避免异常连接导致死循环。
      for (int guard = 0; rush->remaining > 0.0f && guard < 8; ++guard) {
        const int32_t fh_id = CharacterLogicSystem::self_fh_;
        auto fh_it = FootholdGameInstance::data_.find(fh_id);
        if (fh_id == 0 || fh_it == FootholdGameInstance::data_.end()) {
          rush->remaining = 0.0f;
          return;
        }
        const auto& fh = fh_it->second;
        const float min_x = static_cast<float>(std::min(fh.x1, fh.x2));
        const float max_x = static_cast<float>(std::max(fh.x1, fh.x2));
        const float endpoint = rush->dir > 0.0f ? max_x : min_x;

        const float step =
            std::min(rush->remaining, 700.0f * Window::delta_time_ / 1000.0f);
        const float old_x = sf.pos.x;
        float target_x = std::clamp(old_x + rush->dir * step, min_x, max_x);
        const float moved = std::fabs(target_x - old_x);
        if (moved > 0.0f) {
          sf.pos.x = target_x;
          if (fh.k.has_value() && fh.intercept.has_value()) {
            sf.pos.y = target_x * fh.k.value() + fh.intercept.value();
          } else if (fh.x1 != fh.x2) {
            const float t =
                (target_x - fh.x1) / static_cast<float>(fh.x2 - fh.x1);
            sf.pos.y = static_cast<float>(fh.y1) +
                       (static_cast<float>(fh.y2 - fh.y1) * t);
          }
          rush->remaining -= moved;
        }
        if (rush->remaining <= 0.0f) {
          return;
        }
        // 还没走到当前 foothold 末端，下一帧继续。
        if (std::fabs(sf.pos.x - endpoint) > 0.01f) {
          return;
        }

        const int32_t next_id = rush->dir > 0.0f ? fh.next : fh.prev;
        if (next_id == 0 || next_id == fh_id) {
          rush->remaining = 0.0f;
          return;
        }
        // 同时检查 prev/next，选一个在前进方向延伸且距离最近的连接点。
        int32_t best_id = 0;
        SDL_FPoint best_entry{};
        float best_gap = std::numeric_limits<float>::max();
        for (const int32_t candidate_id : {fh.next, fh.prev}) {
          if (candidate_id == 0 || candidate_id == fh_id) {
            continue;
          }
          auto next_it = FootholdGameInstance::data_.find(candidate_id);
          if (next_it == FootholdGameInstance::data_.end()) {
            continue;
          }
          const auto& next = next_it->second;
          const float next_min = static_cast<float>(std::min(next.x1, next.x2));
          const float next_max = static_cast<float>(std::max(next.x1, next.x2));
          if (rush->dir > 0.0f && next_max <= sf.pos.x + 1.0f) {
            continue;
          }
          if (rush->dir < 0.0f && next_min >= sf.pos.x - 1.0f) {
            continue;
          }
          const SDL_FPoint a{static_cast<float>(next.x1),
                             static_cast<float>(next.y1)};
          const SDL_FPoint b{static_cast<float>(next.x2),
                             static_cast<float>(next.y2)};
          const auto dist2 = [](SDL_FPoint p) {
            const float dx = sf.pos.x - p.x;
            const float dy = sf.pos.y - p.y;
            return dx * dx + dy * dy;
          };
          const bool use_a = dist2(a) <= dist2(b);
          const SDL_FPoint entry = use_a ? a : b;
          const float gap = std::sqrt(dist2(entry));
          if (gap < best_gap) {
            best_gap = gap;
            best_id = candidate_id;
            best_entry = entry;
          }
        }
        if (best_id == 0) {
          rush->remaining = 0.0f;
          return;
        }
        CharacterLogicSystem::self_fh_ = best_id;
        sf.pos = best_entry;
        rush->remaining -= best_gap;
      }
    };
    move.end = []() { EraseSkill(u"1101005"); };
    SkillGameInstance::ski_.push_back(move);

    SendAttack(1101005, ski_lv, cat, false);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

void SwordMastery() {
  GameSkill g_skill;
  g_skill.id = u"1100000";
  g_skill.passive = [](int ski_lv) {
    const auto& sf = CharacterGameInstance::self_;
    if (!IsSword(sf)) {
      return;
    }
    const int lv = std::clamp(ski_lv, 1, 20);
    CharacterStatGameInstance::SetSkiPro(
        SkillInt(u"1100000", lv, u"mastery", 0));
    // maplegd Passives.MASTERIES：[[110, 111, 112], [30, 40], 1100000,
    // "accuracy", ""] —— 1100000 的 x 是**命中**（String h1..h20 逐级写
    // "Accuracy +1..+20"，desc 也写 "Increases Sword Mastery and Accuracy"），
    // mastery 才是武器熟练度。以前这里错写成 SetSkiDef（ski_attack_def_ →
    // 物理防御），剑客练满剑精通命中一点没加反而多 20 点物防。
    CharacterStatGameInstance::ApplyPassiveAcc(static_cast<uint32_t>(
        std::max(0, SkillInt(u"1100000", lv, u"x", 0))));
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

void AxeMastery() {
  GameSkill g_skill;
  g_skill.id = u"1100001";
  g_skill.passive = [](int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    const bool axe = IsAxe(sf);
    const int lv = std::clamp(ski_lv, 1, 20);
    auto& ski = SkillGameInstance::ski_;
    auto it = std::ranges::find_if(
        ski, [](const GameSkill& s) { return s.id == u"1100001"; });
    if (!axe) {
      if (it != ski.end()) {
        ski.erase(it);
      }
      return;
    }
    CharacterStatGameInstance::SetSkiPro(
        SkillInt(u"1100001", lv, u"mastery", 0));
    // 斧精通附带的流血已改到 CreateAttackPayload 统一处理（每次攻击按 WZ 的
    // prop% 概率挂 DoT，数值走 maplegd DamageFormulas.roll_bleed，
    // dotTime 秒内每 dotInterval 秒跳一次），这里不再注册 ExtraHit 的瞬发额外一击。
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

[[maybe_unused]] static const bool r = [] {
  SwordMastery();
  AxeMastery();
  FinalAttackPassive(1101000);
  FinalAttackPassive(1101001);
  Booster(1101002, true);
  Booster(1101003, false);
  Rage();
  Rush();
  return true;
}();

}  // namespace

namespace {

struct PendingFinalAttack {
  bool active = false;
  uint64_t due = 0;
  uint8_t lv = 0;
  bool sword = false;
  // 武器 info/skill 条目提供的 damage 百分比；-1 表示用技能等级数据。
  int damage_override = -1;
  // 触发动作没有 afterimage 框时（Rush 的 rushO），用这个技能的 lt/rb 框。
  uint32_t fallback_skill_id = 0;
};

PendingFinalAttack pending_final_attack;

}  // namespace

void RegisterFinalAttack(GameCharacter& g_character, uint64_t attack_delay,
                         uint32_t fallback_skill_id) {
  const bool sword = IsSword(g_character);
  const bool axe = IsAxe(g_character);
  if (!sword && !axe) {
    return;
  }
  const uint32_t id = sword ? 1101000 : 1101001;
  // 武器 info/skill 的 {id,prop[,damage]} 可直接授予 Final Attack；未学习时
  // 按 1 级的 mobCount 等执行并跳过精通前置。
  int item_damage = -1;
  const int item_prop =
      SkillGameInstance::LoadWeaponSkillProp(id, &item_damage);
  const bool item_granted = item_prop > 0;
  if (!item_granted) {
    // 095：终极攻击需要对应武器精通达到 3 级才会触发。
    // Page / Spearman 的同类实现都有这个前置，剑客这边之前漏了。
    const int mastery =
        JobSkillGameInstance::LoadSkiLevel(sword ? u"1100000" : u"1100001");
    if (mastery < 3) {
      return;
    }
  }
  int lv = JobSkillGameInstance::LoadSkiLevel(U16(id));
  if (lv <= 0) {
    if (!item_granted) {
      return;
    }
    lv = 1;
  }
  const int learned_prop =
      std::clamp(SkillInt(U16(id).c_str(), lv, u"prop", 0), 0, 100);
  const int prop = item_granted ? std::max(learned_prop, item_prop)
                                : learned_prop;
  std::uniform_int_distribution<int> roll(0, 99);
  if (roll(RandomGameInstance::gen_) >= prop) {
    return;
  }
  pending_final_attack.active = true;
  pending_final_attack.due = attack_delay + 150;
  pending_final_attack.lv = static_cast<uint8_t>(lv);
  pending_final_attack.sword = sword;
  pending_final_attack.damage_override = item_damage;
  pending_final_attack.fallback_skill_id = fallback_skill_id;
}

void UpdateFinalAttack() {
  if (!pending_final_attack.active ||
      Window::dt_time_ < pending_final_attack.due) {
    return;
  }
  pending_final_attack.active = false;

  auto& sf = CharacterGameInstance::self_;
  if (sf.action == u"dead") {
    return;
  }
  if (pending_final_attack.sword ? !IsSword(sf) : !IsAxe(sf)) {
    return;
  }
  auto rect = AfterimageGameInstance::LoadRect(sf);
  if (!rect.has_value() && pending_final_attack.fallback_skill_id != 0) {
    // swordOL/swordOS 等 afterimage 套装只有 swingO/stab 系列，没有
    // rushO；Rush 触发时改用技能自己的 lt/rb 框，位置和朝向取到期时的角色。
    auto box = SkillGameInstance::LoadSkiR(
        U16(pending_final_attack.fallback_skill_id));
    if (box.w > 0 && box.h > 0) {
      rect = box;
    }
  }
  if (!rect.has_value()) {
    return;
  }
  // 095：FA 是普通主动攻击技能，伤害/目标数取 WZ damage/mobCount
  //（1101000 剑 / 1101001 斧；数据缺失时按无伤害跳过，不做硬编码兜底）。
  const uint32_t fa_skill = pending_final_attack.sword ? 1101000 : 1101001;
  const int damage =
      pending_final_attack.damage_override >= 0
          ? pending_final_attack.damage_override
          : SkillInt(U16(fa_skill).c_str(), pending_final_attack.lv,
                     u"damage", 0);
  if (damage <= 0) {
    return;
  }
  const int mob_count = SkillInt(
      U16(fa_skill).c_str(), pending_final_attack.lv, u"mobCount", 3);
  auto cm = CharacterLogicSystem::RunAttackCheck(sf, *rect, mob_count);
  if (cm.data.empty()) {
    SkillGameInstance::HandleMisses(cm, sf.pos, Window::dt_time_);
    return;
  }
  for (auto& mob : cm.data) {
    mob.hits = {damage};
  }
  std::string effect = "110.img/skill/" + std::to_string(fa_skill) + "/hit/0";
  auto cat = SkillGameInstance::CreateAttackPayload(
      cm, sf.pos, Window::dt_time_, 0, effect, "");
  ClientRequest::SendToHost(cat);
}

int FighterBoosterAttackSpeed(const GameCharacter& g_character) {
  // maplegd player_combat._get_booster_bonus：BOOSTER 的 reason 仍是那个
  // booster 技能，且当前武器必须 fits_weapon；换到非剑/非斧后 Booster 还在，
  // 但不再贡献攻速，换回来又恢复。以前这里没有任何武器判断，拿剑开完 Sword
  // Booster 再换斧，−2 档会一直挂着。
  // 非剑客职业线（换角色后上面这些文件级标志还可能是旧值）直接放行。
  if (&g_character != &CharacterGameInstance::self_ ||
      !JobSkillGameInstance::IsSameJobLine(g_character.job, u"110") ||
      !booster_active) {
    return g_character.attack_speed;
  }
  // 1101002 的 weapon 表是 30/40（剑），1101003 是 31/41（斧）。
  bool fits = true;
  if (booster_skill_id == 1101002) {
    fits = IsSword(g_character);
  } else if (booster_skill_id == 1101003) {
    fits = IsAxe(g_character);
  }
  return fits ? g_character.attack_speed : booster_base_speed;
}

}  // namespace sdlms
