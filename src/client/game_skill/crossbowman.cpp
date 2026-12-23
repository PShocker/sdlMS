#include "src/client/game/game_character.h"
#include "src/client/game/game_debuff.h"
#include "src/client/game/game_skill.h"
#include "src/client/game_skill/crossbow_attack.h"
#include "src/client/game_instance/ball_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/foothold_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/logic/mob_logic_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/physic/physic.h"
#include "src/common/request/client_request.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_ball_instance.h"
#include "src/server/server_instance/server_character_instance.h"
#include "src/server/server_instance/server_mob_instance.h"

#include <SDL3/SDL_rect.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace sdlms {

namespace {

int SkillInt(const std::u16string& id, int lv, const char16_t* key,
             int32_t def) {
  return SkillGameInstance::LoadSkiLevelInt(
      id, static_cast<uint8_t>(std::max(1, lv)), key, def);
}

bool IsCrossbow(const GameCharacter& c) {
  return EquipGameInstance::LoadWeaponType(c) ==
         EquipGameInstance::WeaponType::kCrossbow;
}

SDL_FPoint ClosestPointOnRect(const SDL_FPoint& pos, const SDL_FRect& rect) {
  return {std::clamp(pos.x, rect.x, rect.x + rect.w),
          std::clamp(pos.y, rect.y, rect.y + rect.h)};
}

void SendBuffState(int ski_id, int sub_val) {
  fbs::StateT st;
  st.state = fbs::StateEnum_BUFF_SKILL;
  st.val = ski_id;
  st.sub_val = sub_val;
  CharacterLogicSystem::ccs_.payload.push_back(
      std::make_unique<fbs::StateT>(st));
}

void SendSkill(uint32_t id, int lv, const fbs::ClientCharacterAttackT& cat) {
  auto ckt = SkillGameInstance::CreateSkillPayload(cat, id, lv);
  ServerCharacterInstance::HandleSki(ckt.ski_id, lv, ckt.payload, 0);
  ClientRequest::SendToHost(ckt);
}

// 3200000 Crossbow Mastery
void CrossbowMastery() {
  GameSkill g_skill;
  g_skill.id = u"3200000";
  g_skill.passive = [](int ski_lv) {
    const auto& sf = CharacterGameInstance::self_;
    if (!IsCrossbow(sf)) {
      return;
    }
    const int lv = std::clamp(ski_lv, 1, 20);
    CharacterStatGameInstance::SetSkiPro(
        SkillInt(u"3200000", lv, u"mastery", 0));
    // maplegd Passives.MASTERIES：3200000 的 x 加暴击伤害
    //（h1：「Critical Damage +1%」）。
    CharacterStatGameInstance::ApplyPassiveCritDamage(static_cast<uint32_t>(
        std::max(0, SkillInt(u"3200000", lv, u"x", 0))));
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 3200001 Amazon's Judgement
void AmazonJudgement() {
  GameSkill g_skill;
  g_skill.id = u"3200001";
  g_skill.passive = [](int) {};
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 3201000 Final Attack: Crossbow（被动）
void FinalAttackCrossbow() {
  GameSkill g_skill;
  g_skill.id = u"3201000";
  g_skill.passive = [](int) {};
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 3201001 Crossbow Booster
int booster_base_speed = 0;
bool booster_active = false;

void EndBooster() {
  if (!booster_active) {
    return;
  }
  booster_active = false;
  CharacterGameInstance::self_.attack_speed = booster_base_speed;
}

void BowBooster() {
  GameSkill g_skill;
  g_skill.id = u"3201001";
  g_skill.fall = true;
  g_skill.climb = true;
  g_skill.can_use = [](int ski_lv) {
    const auto& sf = CharacterGameInstance::self_;
    // 前置（弩精通 5 级）走本地 WZ req 表（RunSkill 统一判定）。
    return IsCrossbow(sf) &&
           CharacterStatGameInstance::GetHp() >
               SkillInt(u"3201001", ski_lv, u"hpCon", 0);
  };
  g_skill.use = [g_skill](uint64_t, int ski_lv) mutable {
    auto& sf = CharacterGameInstance::self_;
    if (!IsCrossbow(sf)) {
      return;
    }
    const int lv = std::clamp(ski_lv, 1, 20);
    const int hp_con = SkillInt(u"3201001", lv, u"hpCon", 0);
    if (CharacterStatGameInstance::GetHp() <= hp_con) {
      return;
    }
    CharacterLogicSystem::RunAction(sf, u"alert2");
    EndBooster();
    std::erase_if(SkillGameInstance::ski_,
                  [](const GameSkill& s) { return s.id == u"3201001"; });
    CharacterStatGameInstance::SetHp(
        CharacterStatGameInstance::GetHp() - hp_con);
    booster_base_speed = sf.attack_speed;
    booster_active = true;
    sf.attack_speed += SkillInt(u"3201001", lv, u"x", -2);

    const int time_sec =
        std::max(1, SkillInt(u"3201001", lv, u"time", 1));
    g_skill.lv = static_cast<uint8_t>(lv);
    g_skill.duration = static_cast<uint64_t>(time_sec) * 1000;
    g_skill.destroy = Window::dt_now_ + g_skill.duration;
    g_skill.end = []() {
      std::erase_if(SkillGameInstance::ski_,
                    [](const GameSkill& s) { return s.id == u"3201001"; });
      EndBooster();
      SendBuffState(3201001, 0);
      CharacterStatGameInstance::Update();
    };
    SkillGameInstance::ski_.push_back(g_skill);
    SendBuffState(3201001, 1);
    SendSkill(3201001, lv, fbs::ClientCharacterAttackT{});
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 3201003 Soul Arrow: Crossbow
void SoulArrowCrossbow() {
  GameSkill g_skill;
  g_skill.climb = true;
  g_skill.fall = true;
  g_skill.id = u"3201003";
  g_skill.can_use = [](int) {
    // 前置（Crossbow Booster 5 级）走本地 WZ req 表（RunSkill 统一判定）。
    return IsCrossbow(CharacterGameInstance::self_);
  };
  g_skill.end = []() {
    std::erase_if(SkillGameInstance::ski_,
                  [](const GameSkill& s) { return s.id == u"3201003"; });
    SendBuffState(3201003, 0);
    CharacterStatGameInstance::Update();
  };
  g_skill.frame = []() { return; };
  g_skill.use = [g_skill](uint64_t, int ski_lv) mutable {
    auto& sf = CharacterGameInstance::self_;
    if (!IsCrossbow(sf)) {
      return;
    }
    if (CharacterLogicSystem::LoadActionType(sf) !=
        CharacterLogicSystem::ActionEnum::kClimb) {
      CharacterLogicSystem::RunAction(sf, u"alert2");
    } else {
      CharacterLogicSystem::self_climb_animate_cooldown_ =
          Window::dt_now_ + 700;
    }
    g_skill.end();
    g_skill.lv = static_cast<uint8_t>(std::clamp(ski_lv, 1, 20));
    g_skill.duration =
        static_cast<uint64_t>(std::max(
            1, SkillInt(u"3201003", g_skill.lv, u"time", 60))) *
        1000;
    g_skill.destroy = Window::dt_now_ + g_skill.duration;
    SkillGameInstance::ski_.push_back(g_skill);
    SendBuffState(3201003, 1);
    SendSkill(3201003, g_skill.lv, fbs::ClientCharacterAttackT{});
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 3201004 Iron Arrow: Crossbow，最多穿 WZ mobCount（6）个目标，伤害逐個衰减。
void IronArrowCrossbow() {
  GameSkill g_skill;
  g_skill.id = u"3201004";
  g_skill.can_use = [](int lv) {
    return IsCrossbow(CharacterGameInstance::self_) &&
           SkillGameInstance::HasAmmo(u"3201004", lv);
  };
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsCrossbow(sf)) {
      return;
    }
    // maplegd 把 Iron Arrow 当射击技能：消耗一支箭（无形箭时不消耗）。
    if (!SkillGameInstance::ConsumeAmmo(u"3201004", ski_lv)) {
      return;
    }
    CharacterLogicSystem::RunAttackAction(sf, true);

    const int mob_count =
        std::max(1, SkillInt(u"3201004", ski_lv, u"mobCount", 6));
    const auto cast_delay = SkillGameInstance::LoadSkiTime(sf);
    // maplegd player_combat.try_skill / _get_shoot_range_bonus：3201004 没有
    // range 字段，射程 = 十字弩 300 + The Eye of Amazon。
    const int shot_range =
        300 + static_cast<int>(CharacterStatGameInstance::GetAttackRangeBonus());
    const int direction = sf.flip ? 1 : -1;
    const SDL_FPoint origin{sf.pos.x, sf.pos.y - 28.0f};
    const int near_x = static_cast<int>(sf.pos.x) + direction * 65;
    const int far_x = static_cast<int>(sf.pos.x) + direction * shot_range;
    int32_t group = 0;
    if (const auto fh =
            FootholdGameInstance::data_.find(CharacterLogicSystem::self_fh_);
        fh != FootholdGameInstance::data_.end()) {
      group = static_cast<int32_t>(fh->second.zmass);
    }
    // maplegd CharacterAttack.shoot_skill：3201004 的 additional_process 是
    // 109 / 133 / 134 —— 没有 119（band-line），选怪改成 20px 高的方框
    // （SHOT_BOX_REACH 10，origin.y ± 10）里离原点最近的 mobCount 个。地形
    // 遮挡、按距离的命中延迟与 0.8^i 衰减都照旧带上。命中延迟用旧版
    // 800px/s 的 1.25ms/px（地图箭矢视觉速度同步），比 maplegd 的 1.5
    // 略快，按需求保留。
    auto cm = CharacterLogicSystem::RunShotBoxAttackCheck(
        sf, origin, near_x, far_x, mob_count, group, true, true, 0.8f, 1.25f);
    const int base_damage =
        std::max(0, SkillInt(u"3201004", ski_lv, u"damage", 0));
    for (auto& mob : cm.data) {
      mob.hits = {base_damage};
    }

    // maplegd shoot_skill：箭矢终点是满射程上的地形墙，不足 mobCount 时
    // 有被挡住的候选则停在其挡住点；选满 mobCount 时停在第 mobCount 个目标。
    SDL_FPoint goal{static_cast<float>(far_x), origin.y};
    if (const auto wall =
            Physic::LineBlock(origin, goal, group, FootholdGameInstance::data_);
        wall.has_value()) {
      goal = *wall;
    }
    if (cm.block_end.has_value()) {
      goal = *cm.block_end;
    }
    const int selected =
        static_cast<int>(cm.data.size() + cm.miss.size());
    if (selected >= mob_count) {
      auto find_last = [&](const std::vector<CheckMobs::Mobs>& list)
          -> std::optional<SDL_FPoint> {
        for (const auto& mob : list) {
          if (mob.target_order == mob_count - 1) {
            return SDL_FPoint{mob.mob.pos.x + mob.x, mob.mob.pos.y + mob.y};
          }
        }
        return std::optional<SDL_FPoint>{};
      };
      if (auto end = find_last(cm.data); end.has_value()) {
        goal = *end;
      } else if (auto end = find_last(cm.miss); end.has_value()) {
        goal = *end;
      }
    }

    CheckMobs visual_cm;
    auto cct = BallGameInstance::CreateBallPayload(
        visual_cm, origin, goal, cast_delay, sf.page, 800.0f,
        u"320.img/skill/3201004/ball");
    ClientRequest::SendToHost(cct);
    ServerBallInstance::HandleServerB(cct.payload);

    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty()) {
      const uint64_t first_hit_delay = cm.data[0].delay;
      cat = SkillGameInstance::CreateAttackPayload(
          cm, sf.pos, cast_delay, 0, "320.img/skill/3201004/hit/0", "");
      ClientRequest::SendToHost(cat);
      // 终极攻击在箭矢命中后 60ms 触发（TriggerCrossbowFinalAttack 内 +60）。
      TriggerCrossbowFinalAttack(cm, cast_delay + first_hit_delay);
    } else {
      SkillGameInstance::HandleMisses(cm, sf.pos, cast_delay);
    }
    SendSkill(3201004, ski_lv, cat);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

}  // namespace

void ApplyCrossbowAmazonJudgement(GameMob& mob, uint64_t delay) {
  const auto& sf = CharacterGameInstance::self_;
  if (!JobSkillGameInstance::IsSameJobLine(sf.job, u"320")) {
    return;
  }
  const int lv = JobSkillGameInstance::LoadSkiLevel(u"3200001");
  if (lv <= 0) {
    return;
  }
  const int prop =
      std::clamp(SkillInt(u"3200001", lv, u"prop", 0), 0, 100);
  std::uniform_int_distribution<int> roll(0, 99);
  if (roll(RandomGameInstance::gen_) >= prop) {
    return;
  }
  auto it = MobGameInstance::data_.find(mob.index);
  if (it == MobGameInstance::data_.end()) {
    return;
  }
  if (!SkillGameInstance::MobDebuffAllowed(
          it->second.mob, GameDebuff::DebuffType::kSlow)) {
    return;
  }
  const int speed = std::max(0, SkillInt(u"3200001", lv, u"speed", 0));
  const int time_ms =
      std::max(0, SkillInt(u"3200001", lv, u"time", 0)) * 1000;
  fbs::ClientMobDebuffT cmb;
  cmb.map_id = SceneSystemInstance::map_id_;
  auto md = std::make_unique<fbs::MobDebuffT>();
  md->mob_index = mob.index;
  md->payload = std::make_unique<fbs::StateT>();
  md->payload->val = static_cast<int64_t>(GameDebuff::DebuffType::kSlow);
  md->payload->src_skill = 3200001;
  md->payload->src_lv = static_cast<uint8_t>(lv);
  md->payload->sub_val = speed;
  md->payload->delay = delay;
  md->payload->time = delay + time_ms;
  cmb.payload.push_back(std::move(md));
  ClientRequest::SendToHost(cmb);
}

void TriggerCrossbowFinalAttack(CheckMobs& cm, uint64_t delay) {
  static bool in_progress = false;
  if (in_progress || cm.data.empty()) {
    return;
  }
  auto& sf = CharacterGameInstance::self_;
  if (!IsCrossbow(sf)) {
    return;
  }
  // 武器 info/skill 的 {id,prop[,damage]} 可直接授予 Final Attack：未学习时
  // 按技能 1 级的 mobCount 执行并跳过技能前置；触发率取武器与已学技能中
  // 较大的值。
  int item_damage = -1;
  const int item_prop =
      SkillGameInstance::LoadWeaponSkillProp(3201000, &item_damage);
  const bool item_granted = item_prop > 0;
  int lv = JobSkillGameInstance::LoadSkiLevel(u"3201000");
  if (item_granted) {
    if (lv <= 0) {
      lv = 1;
    }
  } else {
    if (!JobSkillGameInstance::IsSameJobLine(sf.job, u"320") ||
        lv <= 0 || JobSkillGameInstance::LoadSkiLevel(u"3200000") < 3) {
      return;
    }
  }
  const int learned_prop =
      std::clamp(SkillInt(u"3201000", lv, u"prop", 0), 0, 100);
  const int prop = item_granted ? std::max(learned_prop, item_prop)
                                : learned_prop;
  std::uniform_int_distribution<int> roll(0, 99);
  if (roll(RandomGameInstance::gen_) >= prop) {
    return;
  }

  in_progress = true;
  // 武器 info/skill 条目的 damage 是终极攻击的伤害百分比，存在时优先于
  // Skill.wz 中按已学等级/1 级读取的 damage。
  const int damage =
      item_granted && item_damage >= 0
          ? item_damage
          : std::max(0, SkillInt(u"3201000", lv, u"damage", 0));
  // maplegd CharacterAttack.shoot_skill：3201000 是 SHOOT 技能且带 process 119，
  // 从身前 65px 起、y = feet - 28 按 20px 分带扫到射程（弩 300 + The Eye of
  // Amazon），只取 1 个目标。
  // 以本次攻击第一个命中的怪物为基准：若攻击技能射程超过弩的基础 300，
  // 终极攻击扫描范围至少延伸到该怪物，避免远处目标落在范围外而不触发。
  const int base_range =
      300 + static_cast<int>(CharacterStatGameInstance::GetAttackRangeBonus());
  const float first_hit_dx = cm.data.front().mob.pos.x - sf.pos.x;
  const int first_hit_distance =
      static_cast<int>(first_hit_dx < 0.0f ? -first_hit_dx : first_hit_dx);
  const int fa_range = std::max(base_range, first_hit_distance + 20);
  const int direction = sf.flip ? 1 : -1;
  const SDL_FPoint fa_origin{sf.pos.x, sf.pos.y - 28.0f};
  const int near_x = static_cast<int>(sf.pos.x) + direction * 65;
  const int far_x = static_cast<int>(sf.pos.x) + direction * fa_range;
  auto fa_cm = CharacterLogicSystem::RunBandLineAttackCheck(
      sf, fa_origin, near_x, far_x, 1, 0, false, false);
  for (auto& mob : fa_cm.data) {
    mob.hits = {damage};
    if (auto rect = MobLogicSystem::LoadRect(mob.mob); rect.has_value()) {
      auto hit_pos = ClosestPointOnRect(sf.pos, rect.value());
      mob.x = hit_pos.x - mob.mob.pos.x;
      mob.y = (rect->y + rect->h * 0.5f) - mob.mob.pos.y;
    }
  }
  if (!fa_cm.data.empty()) {
    auto cat = SkillGameInstance::CreateAttackPayload(
        fa_cm, sf.pos, delay + 60, 0, "320.img/skill/3201000/hit/0", "");
    ClientRequest::SendToHost(cat);
  } else {
    SkillGameInstance::HandleMisses(fa_cm, sf.pos, delay + 60);
  }
  in_progress = false;
}

int CrossbowBoosterAttackSpeed(const GameCharacter& g_character) {
  // maplegd player_combat._get_booster_bonus：BOOSTER 的 reason 仍是
  // 3201001，且当前武器必须 fits_weapon；换到非弩后 Booster 仍存在但不再
  // 贡献攻速，换回弩又恢复。
  if (&g_character == &CharacterGameInstance::self_ && booster_active &&
      !IsCrossbow(g_character)) {
    return booster_base_speed;
  }
  return g_character.attack_speed;
}

[[maybe_unused]] static const bool r = [] {
  CrossbowMastery();
  AmazonJudgement();
  FinalAttackCrossbow();
  BowBooster();
  SoulArrowCrossbow();
  IronArrowCrossbow();
  return true;
}();

}  // namespace sdlms
