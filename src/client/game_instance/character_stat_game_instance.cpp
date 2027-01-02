#include "src/client/game_instance/character_stat_game_instance.h"

#include "src/client/game/game_mob.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/map_info_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/pet_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/ui/quest_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/request/client_request.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_character_instance.h"

#include <wz/Property.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <flat_map>
#include <flat_set>
#include <optional>
#include <string>
#include <utility>


namespace sdlms {

namespace {

// maplegd CharacterGrowth.RESET_STAT_FLOOR：创建时的每项基础 4 点不参与 AP 重置。
constexpr uint32_t kBasicStatFloor = 4;

}  // namespace

// ============================================================
// load
// ============================================================
void CharacterStatGameInstance::Load(const CharacterSaveData& cs) {
  // 道具临时加成（item_*）不被存档。正常换角色时已由 ItemGameInstance 逐个
  // UnuseBuffItem 还原；这里再归零一次兜底（WZ 数据缺失等异常路径），
  // 避免上一角色未过期的药水 buff 残留到新角色属性上。
  item_hp_ = 0;
  item_mp_ = 0;
  item_str_ = 0;
  item_dex_ = 0;
  item_int_ = 0;
  item_luk_ = 0;
  item_pro_ = 0;
  item_accuracy_ = 0;
  item_avoid_ = 0;
  item_attack_ = 0;
  item_magic_ = 0;
  item_exp_ = 0;
  item_attack_def_ = 0;
  item_magic_def_ = 0;
  item_speed_ = 0;
  item_jump_ = 0;
  item_damage_ = 0;

  hp_ap_ = cs.ap.hp_ap;
  mp_ap_ = cs.ap.mp_ap;
  str_ap_ = cs.ap.str_ap;
  dex_ap_ = cs.ap.dex_ap;
  int_ap_ = cs.ap.int_ap;
  luk_ap_ = cs.ap.luk_ap;
  exp_point_ = cs.exp;

  remain_ap_ = cs.remain_ap;

  // 旧版 AP 重置卷轴会把基础 4 点也清掉，使 STR/DEX/INT/LUK 低于 4。
  // maplegd 的基础值恒为 4；读档时修复这类旧档并保持总 AP 不变：
  // 先用剩余 AP 补足基础值，不够时从超过 4 的属性（再不够则从 HP/MP
  // 加点）里扣回。
  {
    uint32_t missing = 0;
    auto restore_floor = [&](uint32_t& value) {
      if (value < kBasicStatFloor) {
        missing += kBasicStatFloor - value;
        value = kBasicStatFloor;
      }
    };
    restore_floor(str_ap_);
    restore_floor(dex_ap_);
    restore_floor(int_ap_);
    restore_floor(luk_ap_);
    if (missing > 0) {
      const uint32_t level =
          std::max<uint32_t>(1, CharacterGameInstance::self_.level);
      const uint32_t total_ap = 25 + 5 * (level - 1);
      const uint32_t used_ap =
          hp_ap_ + mp_ap_ + str_ap_ + dex_ap_ + int_ap_ + luk_ap_;
      uint32_t excess = used_ap > total_ap ? used_ap - total_ap : 0;
      auto trim = [&](uint32_t& value, uint32_t floor) {
        if (excess == 0 || value <= floor) {
          return;
        }
        const uint32_t take = std::min<uint32_t>(value - floor, excess);
        value -= take;
        excess -= take;
      };
      trim(str_ap_, kBasicStatFloor);
      trim(dex_ap_, kBasicStatFloor);
      trim(int_ap_, kBasicStatFloor);
      trim(luk_ap_, kBasicStatFloor);
      trim(hp_ap_, 0);
      trim(mp_ap_, 0);
    }
  }

  // JobSkillGameInstance::remain_point_ = {100, 100, 100, 100};

  Update();
  // MeowDB：总 AP = 25 + 5 × (level - 1)。
  const uint32_t total_ap =
      25 + 5 * (std::max<uint32_t>(1, CharacterGameInstance::self_.level) - 1);
  const uint32_t used_ap =
      hp_ap_ + mp_ap_ + str_ap_ + dex_ap_ + int_ap_ + luk_ap_;
  remain_ap_ = total_ap > used_ap ? total_ap - used_ap : 0;
  hp_point_ = std::clamp<int32_t>(
      static_cast<int32_t>(std::min<uint32_t>(cs.hp, INT32_MAX)), 1,
      hp_point_max_);
  mp_point_ = std::clamp<int32_t>(
      static_cast<int32_t>(std::min<uint32_t>(cs.mp, INT32_MAX)), 1,
      mp_point_max_);
}

namespace {

struct HpMpCurve {
  int hp_per_level;
  int mp_per_level;
  int hp_advance;
  int mp_advance;
};

// MeowDB「Weapon actions and multipliers」：各武器的 swing / stab 倍率与
// 远程射击 shoot。近战普通动作池按 60% swing / 40% stab 继承（见
// RollAttackDamage）；弓/弩/拳套的射击恒用 shoot（本地不建模近战挥击）。
struct WeaponActionMults {
  float swing = 1.0f;
  float stab = 1.0f;
  float shoot = 1.0f;
  bool ranged = false;
};

WeaponActionMults LoadWeaponActionMults() {
  WeaponActionMults r;
  if (!CharacterGameInstance::self_.weapon.has_value()) {
    return r;
  }
  switch (EquipGameInstance::LoadWeaponEnum(
      CharacterGameInstance::self_.weapon->id)) {
    case EquipGameInstance::WeaponEnum::kSword1H:
      r.swing = r.stab = 1.8f;
      break;
    case EquipGameInstance::WeaponEnum::kAxe1H:
    case EquipGameInstance::WeaponEnum::kMace1H:
      r.swing = 2.4f;
      r.stab = 1.2f;
      break;
    case EquipGameInstance::WeaponEnum::kDagger:
      r.swing = 1.0f;
      r.stab = 2.0f;
      break;
    case EquipGameInstance::WeaponEnum::kSword2H:
      r.swing = r.stab = 2.5f;
      break;
    case EquipGameInstance::WeaponEnum::kAxe2H:
    case EquipGameInstance::WeaponEnum::kMace2H:
      r.swing = 3.0f;
      r.stab = 2.0f;
      break;
    case EquipGameInstance::WeaponEnum::kSpear:
      r.swing = 1.5f;
      r.stab = 3.5f;
      break;
    case EquipGameInstance::WeaponEnum::kPolearm:
      r.swing = 3.5f;
      r.stab = 1.5f;
      break;
    case EquipGameInstance::WeaponEnum::kBow:
    case EquipGameInstance::WeaponEnum::kCrossbow:
    case EquipGameInstance::WeaponEnum::kClaw:
      r.ranged = true;
      r.shoot = 2.5f;
      break;
    case EquipGameInstance::WeaponEnum::kWand:
    case EquipGameInstance::WeaponEnum::kStaff:
      r.swing = r.stab = 1.8f;
      break;
    default:
      break;
  }
  return r;
}

// MeowDB HP/MP 表：10 级转职后的每级成长与转职奖励。
HpMpCurve LoadHpMpCurve(JobType job) {
  switch (job) {
    case JobType::kWarrior:
      return {28, 12, 350, 150};
    case JobType::kBowman:
    case JobType::kThief:
      return {22, 17, 250, 250};
    case JobType::kMagician:
      return {16, 22, 150, 350};
    default:
      return {16, 12, 0, 0};
  }
}

}  // namespace

uint32_t CharacterStatGameInstance::GetBaseHpMax() {
  auto& sf = CharacterGameInstance::self_;
  auto jobs = JobSkillGameInstance::LoadSkiTree(sf.job);
  const int level = std::max(1, static_cast<int>(sf.level));
  if (jobs.size() == 1 || level < 10) {
    return static_cast<uint32_t>(50 + (level - 1) * 16 + hp_ap_ * 16);
  }
  const auto curve = LoadHpMpCurve(jobs[1]);
  // 10 级转职前按 9 级的 Beginner 基础值。
  const int base_hp = 50 + 8 * 16;
  const bool second_advance = jobs.size() >= 3 && level >= 30;
  const int advance_mul = 1 + (second_advance ? 1 : 0);
  return static_cast<uint32_t>(base_hp + curve.hp_advance * advance_mul +
                               (level - 10) * curve.hp_per_level +
                               hp_ap_ * curve.hp_per_level);
}

uint32_t CharacterStatGameInstance::GetBaseMpMax() {
  auto& sf = CharacterGameInstance::self_;
  auto jobs = JobSkillGameInstance::LoadSkiTree(sf.job);
  const int level = std::max(1, static_cast<int>(sf.level));
  if (jobs.size() == 1 || level < 10) {
    return static_cast<uint32_t>(5 + (level - 1) * 12 + mp_ap_ * 12);
  }
  const auto curve = LoadHpMpCurve(jobs[1]);
  const int base_mp = 5 + 8 * 12;
  const bool second_advance = jobs.size() >= 3 && level >= 30;
  const int advance_mul = 1 + (second_advance ? 1 : 0);
  return static_cast<uint32_t>(base_mp + curve.mp_advance * advance_mul +
                               (level - 10) * curve.mp_per_level +
                               mp_ap_ * curve.mp_per_level);
}

// ============================================================
// 主 / 副属性
// ============================================================
// maplegd DamageFormulas.get_weapon_formula（0x1402A5440）：物理公式的主 /
// 副属性是**按武器**定的，不是按职业 ——
//   单手剑 / 魔杖 / 法杖 / 空手(伪武器 1392000) / 双手剑 / 斧 / 钝器 / 长枪 / 戟
//       → 主 STR、副 DEX（倍率按动作分档，见 LoadWeaponActionMults）
//   匕首 / 拳套  → 主 LUK、副 STR + DEX
//   弓 / 弩      → 主 DEX、副 STR
// 以前这里是按职业树取「本职主属性」，于是法师拿到 INT / LUK：法师的普通攻击
// （挥杖，走的是 RollAttackDamage 的物理公式）被几十点 INT 乘 1.8 的武器倍率
// 放大成一份"魔法伤害"。maplegd 里魔杖 / 法杖和单手剑是同一条 STR / DEX 公式，
// 法师平A就该是物理伤害（且因为法师 STR 很低，伤害很低）。
int CharacterStatGameInstance::LoadPrimaryStat() {
  const auto str =
      static_cast<int>(str_ap_ + equip_str_ + item_str_ + ski_str_);
  const auto dex =
      static_cast<int>(dex_ap_ + equip_dex_ + item_dex_ + ski_dex_);
  const auto luk =
      static_cast<int>(luk_ap_ + equip_luk_ + item_luk_ + ski_luk_);
  if (!CharacterGameInstance::self_.weapon.has_value()) {
    // 空手 = 伪武器 1392000（type 39）：STR / DEX。
    return str;
  }
  switch (EquipGameInstance::LoadWeaponEnum(
      CharacterGameInstance::self_.weapon->id)) {
    case EquipGameInstance::WeaponEnum::kDagger:
    case EquipGameInstance::WeaponEnum::kClaw:
      return luk;
    case EquipGameInstance::WeaponEnum::kBow:
    case EquipGameInstance::WeaponEnum::kCrossbow:
      return dex;
    default:
      // 剑 / 斧 / 钝器 / 长枪 / 戟 / 魔杖 / 法杖：STR。
      return str;
  }
}

int CharacterStatGameInstance::LoadSecondaryStat() {
  const auto str =
      static_cast<int>(str_ap_ + equip_str_ + item_str_ + ski_str_);
  const auto dex =
      static_cast<int>(dex_ap_ + equip_dex_ + item_dex_ + ski_dex_);
  if (!CharacterGameInstance::self_.weapon.has_value()) {
    return dex;
  }
  switch (EquipGameInstance::LoadWeaponEnum(
      CharacterGameInstance::self_.weapon->id)) {
    case EquipGameInstance::WeaponEnum::kDagger:
    case EquipGameInstance::WeaponEnum::kClaw:
      // 匕首 / 拳套：Secondary = STR + DEX。
      return str + dex;
    case EquipGameInstance::WeaponEnum::kBow:
    case EquipGameInstance::WeaponEnum::kCrossbow:
      return str;
    default:
      // 剑 / 斧 / 钝器 / 长枪 / 戟 / 魔杖 / 法杖：DEX。
      return dex;
  }
}

void CharacterStatGameInstance::UpdateSfSkillStat() {
  ski_hp_ = 0;
  ski_hp_rate_ = 0;
  ski_crit_rate_ = 0;
  ski_crit_damage_ = 0;
  ski_attack_range_ = 0;
  ski_throw_range_ = 0;
  ski_hp_recovery_ = 0;
  ski_mp_rate_ = 0;
  ski_mp_recovery_ = 0;
  ski_mp_ = 0;
  ski_str_ = 0;
  ski_dex_ = 0;
  ski_int_ = 0;
  ski_luk_ = 0;
  ski_pro_ = 0;  // 熟练度
  ski_ignore_def_ = 0;  // 无视物理防御概率（1200001）
  ski_pad_ = 0;         // 攻击力加成（4100000）

  ski_accuracy_ = 0;  // 命中
  ski_avoid_ = 0;     // 回避
  ski_exp_ = 0;

  ski_attack_def_ = 0;
  ski_magic_def_ = 0;
  ski_speed_ = 0;

  auto job_id = CharacterGameInstance::self_.job;
  auto ski_tree = JobSkillGameInstance::LoadSkiTree(job_id);
  auto& skills = SkillGameInstance::Skis();
  for (auto ski_t : ski_tree) {
    auto job_skis = JobSkillGameInstance::LoadJobSkis(ski_t);
    for (auto [k, v] : job_skis) {
      auto ski_lv = JobSkillGameInstance::LoadSkiLevel(k);
      if (ski_lv == 0) {
        continue;
      }
      // maplegd Passives.is_active：被动重算时前置技能不满足就不生效。
      if (!JobSkillGameInstance::MeetsSkillReq(k)) {
        continue;
      }
      if (!skills.contains(k)) {
        continue;
      }
      auto& ski = skills.at(k);
      if (ski.passive) {
        ski.passive(ski_lv);
      }
    }
  }
}

// 主动技能 buff: 每次整体重算, 不做增量 (重复施放/漏调 end 都不会漂移)
void CharacterStatGameInstance::UpdateSfBuffStat() {
  buff_hp_ = 0;
  buff_mp_ = 0;
  buff_hp_rate_ = 0;
  buff_mp_rate_ = 0;
  buff_exp_rate_ = 0;
  buff_pad_ = 0;
  buff_mad_ = 0;
  buff_acc_ = 0;
  buff_avd_ = 0;
  buff_pdd_ = 0;
  buff_pdd_rate_ = 0;
  buff_mdd_ = 0;
  buff_speed_ = 0;
  speed_penalty_ = 0;
  buff_jump_ = 0;
  buff_damage_reduce_ = 0;
  buff_damage_absorb_ = 0;
  buff_damage_rate_ = 0;
  buff_mp_cost_rate_ = 0;
  std::flat_set<std::u16string> applied;  // 同一技能只算一次
  for (auto& buff : SkillGameInstance::ski_) {
    // 已经到期的 buff 不算加成：结算（SkillLogicSystem::Run 调 end()）每帧才
    // 跑一次，而商城里 logic_systems_ 里根本没有它，buff 只能等出商城后的第一
    // 帧才被收掉；那一帧 SceneSystemInstance::Enter 比 Run 更早调这里的
    // Update()，不过滤就会把过期 buff 的加成也算进去。destroy == 0 是无时限。
    if (buff.destroy != 0 && buff.destroy <= Window::dt_now_) {
      continue;
    }
    if (!applied.insert(buff.id).second) {
      continue;
    }
    auto stat = SkillGameInstance::LoadSkiBuffStat(buff.id, buff.lv);
    if (buff.buff_stat) {
      buff.buff_stat(buff.lv, stat);
    }
    // maplegd CharacterStats.speed_penalty：Dark Sight 的减速在总速度
    // clamp(30, 140) 之后再扣，不能像普通的速度 Buff 一样先加进 buff_speed_。
    if (buff.id == u"4001001") {
      speed_penalty_ = std::max(0, -stat.speed);
    }
    buff_hp_ += stat.hp;
    buff_mp_ += stat.mp;
    buff_hp_rate_ += stat.hp_rate;
    buff_mp_rate_ += stat.mp_rate;
    buff_exp_rate_ += stat.exp_rate;
    buff_pad_ += stat.pad;
    buff_mad_ += stat.mad;
    buff_acc_ += stat.acc;
    buff_avd_ += stat.eva;
    buff_pdd_ += stat.pdd;
    buff_pdd_rate_ += stat.pdd_rate;
    buff_mdd_ += stat.mdd;
    buff_speed_ += stat.speed;
    buff_jump_ += stat.jump;
    buff_damage_reduce_ += stat.damage_reduce;
    buff_damage_absorb_ += stat.damage_absorb;
    buff_damage_rate_ += stat.damage_rate;
    buff_mp_cost_rate_ += stat.mp_cost_rate;
  }
}

void CharacterStatGameInstance::UpdateSfEquipStat() {
  equip_hp_ = 0;
  equip_mp_ = 0;
  equip_str_ = 0;
  equip_dex_ = 0;
  equip_int_ = 0;
  equip_luk_ = 0;
  equip_pro_ = 0;  // 熟练度

  equip_accuracy_ = 0;  // 命中
  equip_avoid_ = 0;     // 回避

  equip_attack_ = 0;  // pad
  equip_magic_ = 0;

  equip_attack_def_ = 0;
  equip_magic_def_ = 0;

  equip_speed_ = 0;
  equip_jump_ = 0;

  equip_crit_rate_ = 0;
  equip_crit_damage_ = 0;

  equip_exp_ = 0;

  const auto& sf = CharacterGameInstance::self_;

  // 单个来源（装备本体 / 已成功卷轴）的固定加成累加
  auto add_inc =
      [&](const std::flat_map<EquipGameInstance::IncType, int>& inc) {
        for (auto [t, v] : inc) {
          switch (t) {
            case EquipGameInstance::IncType::kWeaponPad:
              equip_attack_ += static_cast<uint32_t>(v);
              break;
            case EquipGameInstance::IncType::kWeaponMad:
              equip_magic_ += static_cast<uint32_t>(v);
              break;
            case EquipGameInstance::IncType::kStr:
              equip_str_ += v;
              break;
            case EquipGameInstance::IncType::kDex:
              equip_dex_ += v;
              break;
            case EquipGameInstance::IncType::kInt:
              equip_int_ += v;
              break;
            case EquipGameInstance::IncType::kLuk:
              equip_luk_ += v;
              break;
            case EquipGameInstance::IncType::kPdd:
              equip_attack_def_ += v;
              break;
            case EquipGameInstance::IncType::kMdd:
              equip_magic_def_ += v;
              break;
            case EquipGameInstance::IncType::kAcc:
              equip_accuracy_ += static_cast<uint32_t>(v);
              break;
            case EquipGameInstance::IncType::kEva:
              equip_avoid_ += static_cast<uint32_t>(v);
              break;
            case EquipGameInstance::IncType::kMhp:
              equip_hp_ += v;
              break;
            case EquipGameInstance::IncType::kMmp:
              equip_mp_ += v;
              break;
            case EquipGameInstance::IncType::kSpeed:
              equip_speed_ += v;
              break;
            case EquipGameInstance::IncType::kJump:
              equip_jump_ += v;
              break;
            case EquipGameInstance::IncType::kCrtr:
              // incCRT：暴击率（%）。装备本体与已成功卷轴都从这里进来。
              equip_crit_rate_ += static_cast<uint32_t>(std::max(v, 0));
              break;
            case EquipGameInstance::IncType::kCrtd:
              // incCRD：暴击伤害（百分点，加到 120% 的基础倍率上）。
              equip_crit_damage_ += static_cast<uint32_t>(std::max(v, 0));
              break;
            default:  // 攻速（kWeaponSpeed）暂不进入面板数值
              break;
          }
        }
      };

  // 遍历所有已穿戴装备：本体 inc + 每个成功卷轴的 inc
  for (const auto& opt :
       {sf.weapon, sf.cap, sf.cape, sf.coat, sf.glove, sf.longcoat, sf.pant,
        sf.shoes, sf.shield, sf.ring0, sf.ring1, sf.ring2, sf.ring3,
        sf.accessory, sf.eye_accessory, sf.face_accessory}) {
    if (!opt.has_value()) {
      continue;
    }
    const auto& eq = opt.value();
    add_inc(EquipGameInstance::LoadEquipInc(eq.id));
    for (const auto& scroll : eq.scroll) {
      if (!scroll.success) {
        continue;
      }
      add_inc(EquipGameInstance::LoadScrollInc(scroll.id));
    }
  }

  // maplegd CharacterStats.compute_worn：宠物装备的加成只在**宠物在场**时计入
  // （收宠后装备窗口盖红罩、面板数值回到没有它的时候）。
  if (PetGameInstance::active_ && sf.pet_equip.has_value()) {
    const auto& eq = sf.pet_equip.value();
    add_inc(EquipGameInstance::LoadEquipInc(eq.id));
    for (const auto& scroll : eq.scroll) {
      if (!scroll.success) {
        continue;
      }
      add_inc(EquipGameInstance::LoadScrollInc(scroll.id));
    }
  }
}

// ============================================================
// update
// ============================================================
void CharacterStatGameInstance::UpdateHpMpMax(bool clamp_current) {
  const int64_t base_hp = GetBaseHpMax();
  const int64_t hp_with_rate =
      base_hp * (100 + std::max<int64_t>(0, ski_hp_rate_ + buff_hp_rate_)) /
      100;
  hp_point_max_ = static_cast<int32_t>(std::clamp<int64_t>(
      hp_with_rate + equip_hp_ + item_hp_ + ski_hp_ + buff_hp_, 1, INT32_MAX));
  const int64_t base_mp = GetBaseMpMax();
  const int64_t mp_with_rate =
      base_mp * (100 + std::max<int64_t>(0, ski_mp_rate_ + buff_mp_rate_)) /
      100;
  mp_point_max_ = static_cast<int32_t>(std::clamp<int64_t>(
      mp_with_rate + equip_mp_ + item_mp_ + ski_mp_ + buff_mp_, 1, INT32_MAX));
  if (clamp_current) {
    hp_point_ = std::min<int32_t>(hp_point_, hp_point_max_);
    mp_point_ = std::min<int32_t>(mp_point_, mp_point_max_);
  }
}

void CharacterStatGameInstance::Update() {
  UpdateSfEquipStat();
  UpdateSfSkillStat();
  UpdateSfBuffStat();

  // ---- 总属性（AP + 装备 + 道具/Buff + 技能被动）----
  str_point_ = static_cast<int64_t>(str_ap_) + equip_str_ + item_str_ + ski_str_;
  dex_point_ = static_cast<int64_t>(dex_ap_) + equip_dex_ + item_dex_ + ski_dex_;
  int_point_ = static_cast<int64_t>(int_ap_) + equip_int_ + item_int_ + ski_int_;
  luk_point_ = static_cast<int64_t>(luk_ap_) + equip_luk_ + item_luk_ + ski_luk_;

  // ---- HP / MP 上限 ----
  UpdateHpMpMax();

  // ---- 主属性 / 副属性（按职业树推导）----
  const auto primary_ap = LoadPrimaryStat();
  const auto secondary_ap = LoadSecondaryStat();

  // ---- 攻击力 ----
  // AttackPower：参与最终乘法的攻击力（装备 pad + 道具/Buff pad）
  const int64_t atk_power = static_cast<int64_t>(equip_attack_) +
                             item_attack_ + buff_pad_ + ski_pad_;
  // 魔法攻击力（法师公式的 MagicTotal 组成项）
  const int64_t mad_power = static_cast<int64_t>(equip_magic_) +
                            item_magic_ + buff_mad_;

  // ---- 武器动作倍率 W（MeowDB：面板取所有普通动作的 MIN 最低 / MAX 最高；
  //      近战 = swing/stab 包络，远程 = 近身 1.0 ~ 射击 2.5）----
  const auto wm = LoadWeaponActionMults();
  float weapon_mult_min = 1.0f;
  float weapon_mult_max = 1.0f;
  if (wm.ranged) {
    weapon_mult_min = 1.0f;
    weapon_mult_max = wm.shoot;
  } else {
    weapon_mult_min = std::min(wm.swing, wm.stab);
    weapon_mult_max = std::max(wm.swing, wm.stab);
  }

  // ---- 熟练度：m =（MasteryLevel / 10 + 0.1）× 0.7（物理/魔法共用）----
  const int mastery_lv = static_cast<int>(
      std::clamp<int64_t>(ski_pro_ + equip_pro_ + item_pro_, 0, 10));
  const float mastery = (static_cast<float>(mastery_lv) / 10.0f + 0.1f) * 0.7f;

  // ---- 物理武器攻击伤害（MeowDB「Physical / Weapon attacks」）----
  // K = SkillDamage / 100（面板按 K=1 显示）
  // MIN = K × TotalWATK × (0.8 + (P×m×Wmin + Q)/StatDiv + AttackPower/APDiv)
  // MAX = K × TotalWATK × (1.0 + (P×Wmax + Q)/StatDiv + AttackPower/APDiv)
  // 普通近战/射击：StatDiv = 100，APDiv = 50
  // TotalWATK = 全部装备提供的武器攻击力（equip_attack）
  // AttackPower = 道具/Buff 提供的攻击力加成（item_attack）
  constexpr float stat_div = 100.0f;
  constexpr float ap_div = 50.0f;
  const float total_watk = static_cast<float>(equip_attack_);
  const float attack_power =
      static_cast<float>(item_attack_ + buff_pad_ + ski_pad_);
  const float phys_max =
      total_watk * (1.0f +
                    (static_cast<float>(primary_ap) * weapon_mult_max +
                     static_cast<float>(secondary_ap)) /
                        stat_div +
                    attack_power / ap_div);
  const float phys_min =
      total_watk *
      (0.8f +
       (static_cast<float>(primary_ap) * mastery * weapon_mult_min +
        static_cast<float>(secondary_ap)) /
           stat_div +
       attack_power / ap_div);

  // ---- 法师魔法伤害（MeowDB「Magic / Spells」）----
  // K = SkillPower / 100（界面按 K=1 显示）
  // m =（SpellMastery / 10 + 0.1）× 0.7
  // MagicTotal = floor(TotalINT / 2) + EquipmentMATK + ScrollMATK + BuffMATK
  // MAX = K × MagicTotal × (1 + TotalINT / 125)
  // MIN = K × MagicTotal × (1 + TotalINT × m / 125)
  const uint32_t magic_total = static_cast<uint32_t>(int_point_ / 2) +
                               equip_magic_ + item_magic_ + buff_mad_;
  const float mage_max = static_cast<float>(magic_total) *
                         (1.0f + static_cast<float>(int_point_) / 125.0f);
  const float mage_min =
      static_cast<float>(magic_total) *
      (1.0f + static_cast<float>(int_point_) * mastery / 125.0f);

  const auto jobs =
      JobSkillGameInstance::LoadSkiTree(CharacterGameInstance::self_.job);
  const bool is_magician = jobs.size() >= 2 && jobs[1] == JobType::kMagician;

  // 面板取整按指南口径 trunc（直接截断，而非四舍五入）
  if (is_magician) {
    max_atk_ = static_cast<uint32_t>(mage_max);
    min_atk_ = static_cast<uint32_t>(mage_min);
  } else {
    max_atk_ = static_cast<uint32_t>(phys_max);
    min_atk_ = static_cast<uint32_t>(phys_min);
  }
  // 防御下限，避免 min > max 的显示异常
  if (min_atk_ > max_atk_) {
    min_atk_ = max_atk_;
  }

  // ---- 攻击力 / 魔法攻击力（界面展示值）----
  attack_ = static_cast<int32_t>(atk_power);
  magic_ = static_cast<int32_t>(mad_power);

  // ---- 命中 / 回避（MeowDB Derived combat stats）----
  // Common = 1.2×DEX + 2×Level + 0.6×LUK；
  //   初心者 floor(C/2.5+5)、战士 floor(C/2.5+10)、弓手 floor(C/4.8+20)、
  //   飞侠 floor(C/4+15)、法师 floor((1.2×INT+2×Level+0.6×LUK)/5.1+20)。
  // EVA = floor(LUK/3) + floor(DEX/6) + 5。
  {
    const double level_d = static_cast<double>(
        std::max<uint32_t>(1, CharacterGameInstance::self_.level));
    const double dex_d = static_cast<double>(dex_point_);
    const double luk_d = static_cast<double>(luk_point_);
    const double int_d = static_cast<double>(int_point_);
    const double common = 1.2 * dex_d + 2.0 * level_d + 0.6 * luk_d;
    uint32_t base_acc = 0;
    if (is_magician) {
      base_acc = static_cast<uint32_t>(
          std::floor((1.2 * int_d + 2.0 * level_d + 0.6 * luk_d) / 5.1 + 20.0));
    } else if (jobs.size() >= 2 && jobs[1] == JobType::kWarrior) {
      base_acc = static_cast<uint32_t>(std::floor(common / 2.5 + 10.0));
    } else if (jobs.size() >= 2 && jobs[1] == JobType::kBowman) {
      base_acc = static_cast<uint32_t>(std::floor(common / 4.8 + 20.0));
    } else if (jobs.size() >= 2 && jobs[1] == JobType::kThief) {
      base_acc = static_cast<uint32_t>(std::floor(common / 4.0 + 15.0));
    } else {
      base_acc = static_cast<uint32_t>(std::floor(common / 2.5 + 5.0));
    }
    accuracy_ =
        base_acc + ski_accuracy_ + equip_accuracy_ + item_accuracy_ + buff_acc_;
    avoid_ = luk_point_ / 3 + dex_point_ / 6 + 5 + ski_avoid_ + equip_avoid_ +
             item_avoid_ + buff_avd_;
  }

  // ---- 防御（MeowDB Derived combat stats / EffectiveDEF）----
  // Derived WDEF = floor(STR/4)、MDEF = floor(INT/4)；
  // EffectiveDEF = max(0, FlatBonus + trunc((1 + PercentBonus/100) ×
  // BaseDEF))， BaseDEF 取属性衍生部分，FlatBonus 为装备/技能/道具/Buff 加算。
  {
    const int32_t base_pdd = static_cast<int32_t>(str_point_ / 4);
    const int32_t flat_pdd =
        ski_attack_def_ + equip_attack_def_ + item_attack_def_ + buff_pdd_;
    attack_def_ = std::max<int32_t>(
        0, flat_pdd + static_cast<int32_t>(std::trunc(
                          (1.0 + std::max(0, buff_pdd_rate_) / 100.0) *
                          static_cast<double>(base_pdd))));
    magic_def_ = static_cast<int32_t>(int_point_ / 4) + ski_magic_def_ +
                 equip_magic_def_ + item_magic_def_ + buff_mdd_;
    // 面板对比基准（maplegd CharacterStats.unbuffed）：把 Buff / 药水那几项
    // 摘掉重算一遍，装备与被动技能照算。
    unbuff_.attack_def = std::max<int32_t>(
        0, ski_attack_def_ + equip_attack_def_ + base_pdd);
    unbuff_.magic_def = magic_def_ - buff_mdd_ - item_magic_def_;
    unbuff_.magic = magic_ - buff_mad_ - item_magic_;
    unbuff_.accuracy = accuracy_ - buff_acc_ - item_accuracy_;
    unbuff_.avoid = avoid_ - buff_avd_ - item_avoid_;
  }

  // ---- 暴击 ----
  // MeowDB：基础值 c = 0.05、d = 0.20，全员适用（装备/技能/被动再加成）。
  // crit_rate_ 每次整体重算，不能把上一轮结果继续叠加。
  // equip_crit_*_ 是装备本体 + 已成功卷轴的 incCRT/incCRD（暴击卷轴靠这个生效，
  // 以前漏掉 → 卷轴 tooltip 显示 +暴击率 但实际不生效）。
  crit_rate_ = 5 + ski_crit_rate_ + equip_crit_rate_;
  crit_damage_ =
      120 + ski_crit_damage_ + item_crit_damage_ + equip_crit_damage_;

  // 速度/跳跃上限只在属性变化时刷新 (技能 buff / 药水 / 装备都会走到这里)
  UpdateMoveLimits();
}

// ============================================================
// 移动上限
// ============================================================
// 速度 1 点约等于 1.25 px/s (与原 0001002 的换算一致)
void CharacterStatGameInstance::UpdateMoveLimits() {
  // 移速 = 装备(鞋/宠装 incSpeed) + 技能 buff(轻功/极速等) + 道具(药水等)
  auto speed = static_cast<float>(equip_speed_ + GetBuffSpeed() +
                                  std::max(GetItemSpeed(), 0) + ski_speed_);
  auto jump = static_cast<float>(equip_jump_ + GetBuffJump() +
                                 std::max(GetItemJump(), 0));
  // 骑宠（095 TamingMob info）：speed=200 表示 200% 移动速度，
  // 即 +100 速度点；jump=120 表示 120% 跳跃力，即 +20 跳跃点。
  const auto& mount = CharacterGameInstance::self_.mount;
  if (!mount.empty()) {
    auto* info = WzResource::taming_mob_->find(mount + u".img/info");
    if (info != nullptr && info->get_child(u"speed") != nullptr) {
      auto mount_speed =
          static_cast<wz::Property<int>*>(info->get_child(u"speed"))->get();
      speed += std::max(0, mount_speed - 100);
      if (info->get_child(u"jump") != nullptr) {
        auto mount_jump =
            static_cast<wz::Property<int>*>(info->get_child(u"jump"))->get();
        jump += std::max(0, mount_jump - 100);
      }
    }
  }
  // maplegd MovementAttributes.for_character：
  //   普通地图 = (clamp(总速度, 30, 140) - DarkSight 惩罚, 至少 0) + 20%
  //   limitSpeedAndJump=1 忽略属性用 100%，>=2 固定 150%。
  // 旧实现少了 +20%，且把 DarkSight 混在普通移速里一起 clamp，速度和上限
  // 都会偏低。Slow 也按 CharacterStats._apply_temporary 在 clamp 前改总速度。
  const int32_t raw_total_speed = 100 + static_cast<int32_t>(speed);
  int32_t move_total_speed = raw_total_speed + speed_penalty_;
  if (auto it = CharacterGameInstance::self_.debuffs.find(
          GameDebuff::DebuffType::kSlow);
      it != CharacterGameInstance::self_.debuffs.end()) {
    const int32_t slow = static_cast<int32_t>(it->second.val);
    move_total_speed =
        slow >= 0 ? slow : move_total_speed + slow;
  }
  const int32_t shown_speed = std::max(
      std::clamp(move_total_speed, 30, 140) - speed_penalty_, 0);
  const int32_t field_level = MapInfoGameInstance::LoadLimitSpeedAndJump(
      SceneSystemInstance::map_id_);
  float walk_speed = 1.0f;
  if (field_level == 1) {
    walk_speed = 1.0f;
  } else if (field_level >= 2) {
    walk_speed = 1.5f;
  } else {
    walk_speed = (static_cast<float>(shown_speed) + 20.0f) * 0.01f;
  }
  hspeed_max_ = 125.0f * walk_speed;
  hspeed_min_ = -hspeed_max_;
  // 跳跃: 每点约 +1% 初速度
  vspeed_max_ = 670.0f * (1.0f + 0.01f * jump);

  // 面板 Detail 的 Spd / Jmp 行显示速度 / 跳跃百分比（100 = 标准），不是上面
  // 的 px/s 上限（maplegd CharacterStats.total_speed / total_jump）；同一批
  // 数值去掉 Buff / 药水加成就是对比基准。
  total_speed_ = shown_speed;
  total_jump_ = 100 + static_cast<int32_t>(jump);
  unbuff_.speed =
      raw_total_speed - GetBuffSpeed() - std::max(GetItemSpeed(), 0);
  unbuff_.jump = total_jump_ - GetBuffJump() - std::max(GetItemJump(), 0);
}

float CharacterStatGameInstance::GetHspeedMin() {
  return hspeed_min_;
}
float CharacterStatGameInstance::GetHspeedMax() {
  return hspeed_max_;
}
float CharacterStatGameInstance::GetVspeedMin() {
  return vspeed_min_;
}
float CharacterStatGameInstance::GetVspeedMax() {
  return vspeed_max_;
}

int32_t CharacterStatGameInstance::GetTotalSpeed() {
  return total_speed_;
}
int32_t CharacterStatGameInstance::GetTotalJump() {
  return total_jump_;
}
const PanelUnbuffStat& CharacterStatGameInstance::GetUnbuffStat() {
  return unbuff_;
}

// ============================================================
// upgrade / exp
// ============================================================
bool CharacterStatGameInstance::Upgrade() {
  if (exp_point_ >= exp_point_max_) {
    exp_point_ -= exp_point_max_;
    auto& sf = CharacterGameInstance::self_;
    sf.level += 1;
    // 可接任务按等级过滤：升级后任务列表立即重建（不再等 500ms 的时间缓存）。
    QuestUiSystem::InvalidateRows();
    // 等级也是整份 Character 的一部分：发给服务端并广播给其他人，否则服务端
    // 保存的 player_t.character.level 和 party 数据仍是升级前的值。
    CharacterLogicSystem::cct_.map_id = SceneSystemInstance::map_id_;

    remain_ap_ += 5;
    JobSkillGameInstance::RecalculateRemainSp();

    fbs::ClientCharacterLvUpT ccl;
    ccl.map_id = SceneSystemInstance::map_id_;
    ClientRequest::SendToHost(ccl);

    ServerCharacterInstance::HandleLvUp(sf);
    Update();
    // 升级后按 MeowDB 的新 HP/MP 上限回满。
    hp_point_ = hp_point_max_;
    mp_point_ = mp_point_max_;
    // 095 CWvsContext::OnStatChanged：升级时宠物说话祝贺（golevelup）。
    PetGameInstance::AutoSpeakEvent(0);
    // 刷新经验上限，下次 AddExp 时用新阈值比较。
    GetExpMax();
    return true;
  }
  return false;
}

uint32_t CharacterStatGameInstance::ApplyExpRate(uint32_t num) {
  // 经验倍率按万分比一次整除：全局获取经验倍率
  // （sdlMS.wz/Game.img/experience_ac，基础值 100 = 1 倍、200 = 2 倍）×
  // 技能经验加成（Holy Symbol 的 buff + 被动 exp，+50% 即 150/100）。
  const int64_t exp_ac =
      std::max<int64_t>(0, WzResource::LoadGameInt(u"experience_ac", 100));
  const int64_t exp_rate = std::max<int64_t>(0, ski_exp_ + buff_exp_rate_);
  if (exp_ac == 100 && exp_rate == 0) {
    return num;
  }
  const int64_t scaled =
      static_cast<int64_t>(num) * exp_ac * (100 + exp_rate) / 10000;
  return static_cast<uint32_t>(std::clamp<int64_t>(scaled, 0, UINT32_MAX));
}

void CharacterStatGameInstance::AddExp(uint32_t num) {
  if (num == 0)
    return;
  // maplegd gain_exp：level >= get_max_level() 时不再获得经验（表里没有该等级的
  // 行 → GetExpMax() 返回 UINT64_MAX = 满级），经验清零。
  if (GetExpMax() == UINT64_MAX) {
    exp_point_ = 0;
    Update();
    return;
  }
  // 经验倍率：全局获取经验倍率 × 技能经验加成，见 ApplyExpRate。
  num = ApplyExpRate(num);
  exp_point_ += num;
  // 每次获得经验最多只升一级：多出来的经验保留在 exp_point_ 里，等下一条经验
  // 再判断（Upgrade() 末尾已按新等级刷新 exp_point_max_，比较的是新阈值）。
  Upgrade();
  Update();
  // 095 CWvsContext::OnStatChanged：EXP 达 90% 后宠物催升级（goprelevelup），
  // 7 分钟最多提醒一次（m_tNextUrgingForLevelUp）。台词数据缺失时静默。
  const auto exp_max = GetExpMax();
  if (exp_max > 0 && exp_point_ * 10 >= exp_max * 9 &&
      Window::dt_now_ >= next_urge_) {
    next_urge_ = Window::dt_now_ + 420000;
    PetGameInstance::AutoSpeakEvent(1);
  }
}

void CharacterStatGameInstance::LoseExp(uint32_t num) {
  // 095 loseExp：死亡扣经验，扣到 0 为止（HeavenMS min(curExp, loss)）。
  if (num == 0) {
    return;
  }
  exp_point_ = exp_point_ > num ? exp_point_ - num : 0;
  Update();
}

// ============================================================
// HP / MP
// ============================================================
void CharacterStatGameInstance::SetHp(int32_t n) {
  Update();
  hp_point_ = std::min<int32_t>(n, hp_point_max_);
  if (hp_point_ < 0)
    hp_point_ = 0;
}

void CharacterStatGameInstance::SetMp(int32_t n) {
  Update();
  mp_point_ = std::min<int32_t>(n, mp_point_max_);
  if (mp_point_ < 0)
    mp_point_ = 0;
}

void CharacterStatGameInstance::SetCritRate(uint32_t n) {
  crit_rate_ = n;
}
void CharacterStatGameInstance::SetCritDamage(uint32_t n) {
  crit_damage_ = n;
}

int32_t CharacterStatGameInstance::GetHp() {
  return hp_point_;
}
int32_t CharacterStatGameInstance::GetMp() {
  return mp_point_;
}
int32_t CharacterStatGameInstance::GetHpMax() {
  return hp_point_max_;
}
int32_t CharacterStatGameInstance::GetMpMax() {
  return mp_point_max_;
}
uint64_t CharacterStatGameInstance::GetExp() {
  return exp_point_;
}

uint64_t CharacterStatGameInstance::GetExpMax() {
  static std::flat_map<int, uint64_t> cache;
  auto& sf = CharacterGameInstance::self_;
  if (!cache.contains(sf.level)) {
    auto exp_node = WzResource::ms_->get_root()->find(u"LevelExp.img");
    if (exp_node == nullptr) {
      return UINT64_MAX;
    }
    exp_node = exp_node->get_child(std::to_string(sf.level));
    if (exp_node == nullptr) {
      return UINT64_MAX;
    }
    if (exp_node->type == wz::Type::Long) {
      exp_point_max_ = static_cast<wz::Property<int64_t>*>(exp_node)->get();
    } else {
      exp_point_max_ = static_cast<wz::Property<int>*>(exp_node)->get();
    }
    cache[sf.level] = exp_point_max_;
  }
  exp_point_max_ = cache.at(sf.level);
  return exp_point_max_;
}

// ============================================================
// 剩余 AP
// ============================================================
uint32_t CharacterStatGameInstance::GetRemainAp() {
  return remain_ap_;
}

void CharacterStatGameInstance::SetRemainAp(uint32_t n) {
  remain_ap_ = n;
}

// 重置 AP（AP 重置卷轴 / 一转）：对标 maplegd CharacterGrowth.reset_ap，
// 每项基础属性保留 RESET_STAT_FLOOR = 4（创建时的 4 点基础值不返还），
// 只返还超过 4 的 STR/DEX/INT/LUK 与 HP/MP 加点，剩余 AP 按等级重算
// （与 Load 的总 AP 公式保持一致）。
void CharacterStatGameInstance::ResetAp() {
  hp_ap_ = 0;
  mp_ap_ = 0;
  str_ap_ = std::min<uint32_t>(str_ap_, kBasicStatFloor);
  dex_ap_ = std::min<uint32_t>(dex_ap_, kBasicStatFloor);
  int_ap_ = std::min<uint32_t>(int_ap_, kBasicStatFloor);
  luk_ap_ = std::min<uint32_t>(luk_ap_, kBasicStatFloor);
  const uint32_t total_ap =
      25 + 5 * (std::max<uint32_t>(1, CharacterGameInstance::self_.level) - 1);
  const uint32_t used_ap =
      hp_ap_ + mp_ap_ + str_ap_ + dex_ap_ + int_ap_ + luk_ap_;
  remain_ap_ = total_ap > used_ap ? total_ap - used_ap : 0;
  Update();
}

void CharacterStatGameInstance::ResetCharacterState() {
  next_urge_ = 0;
}

// ============================================================
// AP 加点
// ============================================================
void CharacterStatGameInstance::SetStrAp(uint32_t n) {
  str_ap_ = n;
  Update();
}
uint32_t CharacterStatGameInstance::GetStrAp() {
  return str_ap_;
}

void CharacterStatGameInstance::SetDexAp(uint32_t n) {
  dex_ap_ = n;
  Update();
}
uint32_t CharacterStatGameInstance::GetDexAp() {
  return dex_ap_;
}

void CharacterStatGameInstance::SetIntAp(uint32_t n) {
  int_ap_ = n;
  Update();
}
uint32_t CharacterStatGameInstance::GetIntAp() {
  return int_ap_;
}  // 修复：原返回 dex_ap

void CharacterStatGameInstance::SetLukAp(uint32_t n) {
  luk_ap_ = n;
  Update();
}
uint32_t CharacterStatGameInstance::GetLukAp() {
  return luk_ap_;
}

void CharacterStatGameInstance::SetHpAp(uint32_t n) {
  hp_ap_ = n;
  Update();
}
uint32_t CharacterStatGameInstance::GetHpAp() {
  return hp_ap_;
}

void CharacterStatGameInstance::SetMpAp(uint32_t n) {
  mp_ap_ = n;
  Update();
}
uint32_t CharacterStatGameInstance::GetMpAp() {
  return mp_ap_;
}

// ============================================================
// 主属性 getter
// ============================================================
uint32_t CharacterStatGameInstance::GetStrPoint() {
  return str_point_;
}
uint32_t CharacterStatGameInstance::GetDexPoint() {
  return dex_point_;
}
uint32_t CharacterStatGameInstance::GetIntPoint() {
  return int_point_;
}
uint32_t CharacterStatGameInstance::GetLukPoint() {
  return luk_point_;
}

// ============================================================
// 最终战斗属性 getter
// ============================================================
uint32_t CharacterStatGameInstance::GetMinAtk() {
  return min_atk_;
}
uint32_t CharacterStatGameInstance::GetMaxAtk() {
  return max_atk_;
}

namespace {

int32_t ReadMobInfoInt(wz::Node* node, const char16_t* key, int32_t def) {
  if (node == nullptr) {
    return def;
  }
  auto* child = node->get_child(key);
  if (child == nullptr || child->type != wz::Type::Int) {
    return def;
  }
  return static_cast<wz::Property<int32_t>*>(child)->get();
}

// maplegd damage_formulas.gd MAX_DAMAGE：单行伤害上限 99999。
constexpr uint32_t kMaxDamage = 99999;

// MeowDB post-raw 修正（防御 → 元素 → 等级差；元素在本地数据中无
// elemAttr 字段，按中性 1.0 跳过）。返回修正后的伤害。
double ApplyMobModifiers(double damage, const GameMob& mob, bool magic) {
  auto* info = MobGameInstance::LoadMobInfo(mob.id);
  // 参考 Maple.GD damage_formulas.gd is_physically_immune：模板 info/PImmune
  // 或 MobSkill 140 的 Weapon Immunity 都算物理免疫；物理伤害固定为
  // PImmuneDamage（至少 1），魔法照常。
  if (!magic) {
    const bool immune = mob.pimmune_end > Window::dt_now_ ||
                        ReadMobInfoInt(info, u"PImmune", 0) != 0;
    if (immune) {
      return static_cast<double>(
          std::max<int32_t>(1, ReadMobInfoInt(info, u"PImmuneDamage", 1)));
    }
  }
  // 1) 防御：Raw × 100 / (EffectiveDEF + 100)。
  //    095 怪物防御只有基值（info/PDDamage、MDDamage），无 flat/% 附加。
  //    三转破甲（1111004）把怪物物理防御视为 0；元素崩溃只动元素抗性。
  const bool armor_crash =
      mob.debuffs.contains(GameDebuff::DebuffType::kArmorCrash);
  int32_t def =
      armor_crash
          ? 0
          : std::max(
                0, ReadMobInfoInt(info, magic ? u"MDDamage" : u"PDDamage", 0));
  // 1200001 Blunt Weapon Mastery：物理攻击按 prop% 概率无视怪物物理防御
  // （数据 prop 1→20，h1：「1%概率无视敌人物理防御力」）。
  if (!magic && def > 0) {
    const uint32_t ignore_chance =
        CharacterStatGameInstance::GetIgnoreDefChance();
    if (ignore_chance > 0) {
      std::uniform_int_distribution<uint32_t> roll(0, 99);
      if (roll(RandomGameInstance::gen_) < ignore_chance) {
        def = 0;
      }
    }
  }
  // 魔物的武器防御被技能削减（maplegd DamageFormulas.get_mob_defense：
  //   def = max(0, trunc((1 + IndiePDR/100) × base) + IndiePDD)）：
  //   1201004 Threaten → MOB_INDIE_PDD = "x"
  //   4001000 Disorder → MOB_INDIE_PDD = "-y"（同时 MOB_INDIE_PAD = "-x"）
  // 两边的客户端都把"物防降低量"打包在 debuff 的 val2 里，
  // 服务端解包后填进 GameDebuff.val2（server_mob_instance.cpp HandleSDebuff）。
  // 以前 val2 全工程只写不读 → 这两条物防削减一点没生效。
  // 只对物理攻击生效（两者都只动 MOB_INDIE_PDD，不动 MDD）。
  if (!magic) {
    for (const auto type : {GameDebuff::DebuffType::kThreaten,
                            GameDebuff::DebuffType::kDisorder}) {
      if (auto it = mob.debuffs.find(type); it != mob.debuffs.end()) {
        def = std::max(0, def - static_cast<int32_t>(
                                     std::max<int64_t>(0, it->second.val2)));
      }
    }
  }
  damage = damage * 100.0 / (static_cast<double>(def) + 100.0);

  // 2) 等级差：Gap = MobLevel - PlayerLevel（DoT 共用同一规则，
  //    见 CharacterStatGameInstance::GetLevelGapScale）。
  const auto mob_level =
      std::max<int32_t>(1, ReadMobInfoInt(info, u"level", 1));
  damage *= CharacterStatGameInstance::GetLevelGapScale(
      static_cast<uint32_t>(mob_level));
  return damage;
}

}  // namespace

uint32_t CharacterStatGameInstance::RollAttackDamage(uint32_t skill_percent,
                                                     const GameMob& mob,
                                                     bool* critical,
                                                     float weapon_mult,
                                                     float mastery_override,
                                                     double final_multiplier,
                                                     bool force_critical) {
  if (critical != nullptr) {
    *critical = false;
  }
  const double total_watk = static_cast<double>(equip_attack_);
  if (total_watk <= 0.0) {
    return 1;
  }
  const double attack_power =
      static_cast<double>(item_attack_ + buff_pad_ + ski_pad_);
  const double primary = static_cast<double>(LoadPrimaryStat());
  const double secondary = static_cast<double>(LoadSecondaryStat());

  // 熟练度 m =（MasteryLevel / 10 + 0.1）× 0.7（面板同源，0.07~0.77）。
  double m = mastery_override;
  if (m < 0.0) {
    const auto mastery_lv = static_cast<int>(
        std::clamp<int64_t>(ski_pro_ + equip_pro_ + item_pro_, 0, 10));
    m = (static_cast<double>(mastery_lv) / 10.0 + 0.1) * 0.7;
  }

  // 武器动作 W：显式覆盖（Lucky Seven 3.0）> 远程 shoot > 近战
  // 60% swing / 40% stab（MeowDB 普通近战动作继承池）。无武器按 1.0。
  double w = weapon_mult;
  if (w < 0.0) {
    const auto wm = LoadWeaponActionMults();
    if (wm.ranged) {
      w = wm.shoot;
    } else if (wm.swing == wm.stab) {
      w = wm.swing;
    } else {
      std::bernoulli_distribution swing(0.6);
      w = swing(RandomGameInstance::gen_) ? wm.swing : wm.stab;
    }
  }

  // MeowDB Physical：B ~ U(0.8, 1.0)、Q ~ U(P×m, P) 两次独立均匀 roll，
  // 分布集中在中间而不是在面板 MIN..MAX 上均匀取样。
  std::uniform_real_distribution<double> b_dist(0.8, 1.0);
  std::uniform_real_distribution<double> q_dist(primary * m, primary);
  double damage =
      total_watk * (b_dist(RandomGameInstance::gen_) +
                    (q_dist(RandomGameInstance::gen_) * w + secondary) / 100.0 +
                    attack_power / 50.0);

  // 防御 / 等级差（乘性因子与技能百分比可交换，先应用目标修正）。
  damage = ApplyMobModifiers(damage, mob, false);

  // 技能百分比 S/100 与 095 伤害百分比道具（spec/damage）。
  damage *= static_cast<double>(skill_percent) / 100.0;
  // 技能 buff 的伤害百分比（蓄力 / 元素增幅）与道具 damage% 同层相加。
  const int32_t damage_rate = item_damage_ + buff_damage_rate_;
  if (damage_rate != 0) {
    damage *= (100.0 + static_cast<double>(damage_rate)) / 100.0;
  }

  // 暴击（在防御/等级差之后）+ 最终下限 1（不设上限）。
  // force_critical：maplegd ALWAYS_CRITICAL_SKILLS（3001003 Power Knockback
  // 的 desc："This attack always hits as a critical"）——直接判定暴击，不掷骰。
  std::uniform_int_distribution<uint32_t> crit_roll(0, 99);
  const bool is_critical =
      force_critical || crit_roll(RandomGameInstance::gen_) < crit_rate_;
  if (is_critical) {
    damage *=
        static_cast<double>(std::max<uint32_t>(100, crit_damage_)) / 100.0;
  }
  // Iron Arrow 的 0.8^i 目标衰减在暴击之后、最终取整之前乘算。
  if (final_multiplier != 1.0) {
    damage *= final_multiplier;
  }
  if (critical != nullptr) {
    *critical = is_critical;
  }
  return static_cast<uint32_t>(std::clamp<int64_t>(
      std::max<int64_t>(1, static_cast<int64_t>(std::trunc(damage))), 1,
      static_cast<int64_t>(kMaxDamage)));
}

uint32_t CharacterStatGameInstance::RollMagicDamage(uint32_t skill_percent,
                                                    uint32_t mastery,
                                                    const GameMob& mob,
                                                    bool* critical) {
  if (critical != nullptr) {
    *critical = false;
  }
  const uint32_t magic_total = GetMagicTotal();
  if (magic_total == 0) {
    return 1;
  }

  // Skill.wz 的 mastery 是 1..10，越高伤害浮动越小。
  const uint32_t mastery_lv = std::clamp<uint32_t>(mastery, 1, 10);
  const double m = (static_cast<double>(mastery_lv) / 10.0 + 0.1) * 0.7;
  const double magic_max = static_cast<double>(magic_total) *
                           (1.0 + static_cast<double>(int_point_) / 125.0);
  const double magic_min = static_cast<double>(magic_total) *
                           (1.0 + static_cast<double>(int_point_) * m / 125.0);

  // MeowDB Magic：普通魔法在 MIN..MAX 之间一次均匀 roll。
  std::uniform_real_distribution<double> dist(magic_min, magic_max);
  double damage = dist(RandomGameInstance::gen_);

  // 防御 / 等级差。
  damage = ApplyMobModifiers(damage, mob, true);

  // 技能威力 S/100 与 095 伤害百分比道具（spec/damage）。
  damage *= static_cast<double>(skill_percent) / 100.0;
  // 技能 buff 的伤害百分比（元素增幅）与道具 damage% 同层相加。
  const int32_t damage_rate = item_damage_ + buff_damage_rate_;
  if (damage_rate != 0) {
    damage *= (100.0 + static_cast<double>(damage_rate)) / 100.0;
  }

  // 暴击 + 最终下限 1（不设上限）。
  std::uniform_int_distribution<uint32_t> crit_roll(0, 99);
  const bool is_critical = crit_roll(RandomGameInstance::gen_) < crit_rate_;
  if (is_critical) {
    damage *=
        static_cast<double>(std::max<uint32_t>(100, crit_damage_)) / 100.0;
  }
  if (critical != nullptr) {
    *critical = is_critical;
  }
  return static_cast<uint32_t>(std::clamp<int64_t>(
      std::max<int64_t>(1, static_cast<int64_t>(std::trunc(damage))), 1,
      static_cast<int64_t>(kMaxDamage)));
}

// 暴击尾段：和 RollMagicDamage 完全同一套（crit_rate_ 掷骰 + crit_damage_ 倍率）。
static bool RollCritTail(uint32_t crit_rate, uint32_t crit_damage,
                         double* damage) {
  std::uniform_int_distribution<uint32_t> crit_roll(0, 99);
  const bool is_critical = crit_roll(RandomGameInstance::gen_) < crit_rate;
  if (is_critical) {
    *damage *= static_cast<double>(std::max<uint32_t>(100, crit_damage)) / 100.0;
  }
  return is_critical;
}

uint32_t CharacterStatGameInstance::RollPrecomputedMagicDamage(
    double base, const GameMob& mob, bool* critical) {
  if (critical != nullptr) {
    *critical = false;
  }
  if (base <= 0.0) {
    return 1;
  }
  // maplegd roll_heal：基础值 → ×100/(MDD+100) → ÷ 等级差 → 暴击。
  // （元素倍率 Heal 恒为 1.0，因为它没有 elemAttr，所以这里不乘。）
  double damage = ApplyMobModifiers(base, mob, true);
  const bool is_critical =
      RollCritTail(crit_rate_, crit_damage_, &damage);
  if (critical != nullptr) {
    *critical = is_critical;
  }
  return static_cast<uint32_t>(std::clamp<int64_t>(
      std::max<int64_t>(1, static_cast<int64_t>(std::trunc(damage))), 1,
      static_cast<int64_t>(kMaxDamage)));
}

uint32_t CharacterStatGameInstance::RollDotDamage(int32_t dot_percent,
                                                  const GameMob& mob,
                                                  bool* critical) {
  if (critical != nullptr) {
    *critical = false;
  }
  if (dot_percent <= 0) {
    return 1;
  }
  auto* info = MobGameInstance::LoadMobInfo(mob.id);
  const auto mob_level =
      static_cast<uint32_t>(std::max<int32_t>(1, ReadMobInfoInt(info, u"level", 1)));
  // maplegd roll_dot：dot/100 × MAD × (INT/125 + 1) ÷ 等级差。
  // **不摇 mastery 浮动、不除魔防**（这是 DoT 公式，不是魔法攻击公式）。
  double damage = static_cast<double>(dot_percent) / 100.0 *
                  static_cast<double>(GetMagicTotal()) *
                  (static_cast<double>(int_point_) / 125.0 + 1.0);
  damage /= GetLevelGapScale(mob_level);
  const bool is_critical =
      RollCritTail(crit_rate_, crit_damage_, &damage);
  if (critical != nullptr) {
    *critical = is_critical;
  }
  return static_cast<uint32_t>(std::clamp<int64_t>(
      std::max<int64_t>(1, static_cast<int64_t>(std::trunc(damage))), 1,
      static_cast<int64_t>(kMaxDamage)));
}

uint32_t CharacterStatGameInstance::RollBleedDamage(int32_t dot_percent,
                                                    const GameMob& mob,
                                                    bool* critical) {
  if (critical != nullptr) {
    *critical = false;
  }
  if (dot_percent <= 0) {
    return 1;
  }
  // maplegd roll_bleed：dot/100 × (1 + (2·STR + DEX)/100 + AP/50) × WATK
  // ÷ 等级差 → 暴击。**不除物防、不摇 mastery 浮动、没有 MIN..MAX 区间**
  // （注释原文："no mastery, roll or defense"）。
  // WATK 取装备武器攻击（equip_attack_），AP 取道具/Buff 的攻击力加成，
  // 与 RollAttackDamage 的 total_watk / attack_power 同源。
  const double total_watk = static_cast<double>(equip_attack_);
  const double attack_power =
      static_cast<double>(item_attack_ + buff_pad_ + ski_pad_);
  const double strength = static_cast<double>(str_point_);
  const double dexterity = static_cast<double>(dex_point_);
  double damage =
      static_cast<double>(dot_percent) / 100.0 *
      (1.0 + (2.0 * strength + dexterity) / 100.0 + attack_power / 50.0) *
      total_watk;
  auto* info = MobGameInstance::LoadMobInfo(mob.id);
  const auto mob_level = static_cast<uint32_t>(
      std::max<int32_t>(1, ReadMobInfoInt(info, u"level", 1)));
  damage /= GetLevelGapScale(mob_level);
  const bool is_critical = RollCritTail(crit_rate_, crit_damage_, &damage);
  if (critical != nullptr) {
    *critical = is_critical;
  }
  return static_cast<uint32_t>(std::clamp<int64_t>(
      std::max<int64_t>(1, static_cast<int64_t>(std::trunc(damage))), 1,
      static_cast<int64_t>(kMaxDamage)));
}

uint64_t CharacterStatGameInstance::ApplyDamageAbsorb(uint64_t damage) {
  const int32_t absorb = std::clamp<int32_t>(buff_damage_absorb_, 0, 100);
  if (absorb <= 0 || damage == 0) {
    return damage;
  }
  // maplegd DamageFormulas.get_bless_absorbed → player_hits._take_damage：
  // max(1, damage - floor(damage * y / 100))。先算吸收量再减，不能把
  // (100 - y)% 先相乘后取整（例如 24 点伤害、5% 时结果是 23 而不是 22）。
  const uint64_t absorbed = damage * static_cast<uint64_t>(absorb) / 100;
  return std::max<uint64_t>(1, damage - absorbed);
}

uint32_t CharacterStatGameInstance::CalcHitChance(uint32_t mob_eva,
                                                  uint32_t mob_level) {
  const double acc = static_cast<double>(accuracy_);
  const double eva = static_cast<double>(mob_eva);
  const double player_level = static_cast<double>(
      std::max<uint32_t>(1, CharacterGameInstance::self_.level));
  const double level_gap =
      std::max(0.0, static_cast<double>(std::max<uint32_t>(1, mob_level)) -
                        player_level);
  const double roll_center = 100.0 * acc / (10.0 * level_gap + 255.0);
  double chance = 0.0;
  if (eva <= 0.0) {
    chance = 1.0;
  } else if (acc <= 0.0) {
    chance = 0.0;
  } else {
    const double diff = roll_center - eva;
    const double spread = 0.15 + 0.2 / (1.0 + std::exp(diff / 12.0));
    if (diff >= 25.0 + level_gap * (0.5 * player_level + 15.0)) {
      chance = 1.0;
    } else if (roll_center <= 0.0) {
      chance = eva <= 0.0 ? 1.0 : 0.0;
    } else {
      const double ratio = eva / roll_center;
      if (ratio <= 1.0 - spread) {
        chance = 1.0;
      } else if (ratio >= 1.0 + spread) {
        chance = 0.0;
      } else {
        chance = (1.0 + spread - ratio) / (2.0 * spread);
      }
    }
  }
  // MeowDB 命中判定无“最低保底命中率”规则：低命中角色对高回避怪物
  // 可以完全不命中（真实 095 行为）。
  return static_cast<uint32_t>(std::clamp<int32_t>(
      static_cast<int32_t>(std::lround(chance * 100.0)), 0, 100));
}

bool CharacterStatGameInstance::RollMobHitTaken(int32_t mob_acc,
                                                int32_t mob_level) {
  // maplegd DamageFormulas._roll_avoid（CalcDamage::MobAttackHitResult
  // 0x1402AF400）。draws 依次是 [0]=伤害 u、[1]=命中 roll、[2]=保底判定、
  // [3]=8% 救助、[4]=盾挡（本工程无盾，跳过）。
  const double player_level = static_cast<double>(
      std::max<uint32_t>(1, CharacterGameInstance::self_.level));
  const double level = static_cast<double>(std::max<int32_t>(1, mob_level));
  const double gap = std::max(0.0, player_level - level);
  const double accuracy =
      100.0 * static_cast<double>(std::max<int32_t>(0, mob_acc)) /
      (5.0 * (gap + 51.0));
  const double avd_raw = static_cast<double>(GetAvd());
  const double avoid =
      avd_raw / (1.0 + avd_raw / 80.0) / (1.0 + gap / 40.0);
  const double spread = 0.15 + 0.2 / (1.0 + std::exp((accuracy - avoid) / 12.0));
  std::uniform_real_distribution<double> roll_dist(1.0 - spread, 1.0 + spread);
  bool hits = roll_dist(RandomGameInstance::gen_) * accuracy >= avoid;
  if (!hits) {
    std::uniform_real_distribution<double> u01(0.0, 1.0);
    const double floor_chance =
        std::clamp(std::exp((accuracy - avoid) / 18.0) * 0.03, 0.02, 0.03);
    hits = (avoid > accuracy * (1.0 + spread) &&
            floor_chance > u01(RandomGameInstance::gen_)) ||
           u01(RandomGameInstance::gen_) < 0.08;
  }
  return hits;
}
uint32_t CharacterStatGameInstance::GetCritRate() {
  return crit_rate_;
}
void CharacterStatGameInstance::AddItemCritDamage(int32_t delta) {
  if (delta > 0) {
    item_crit_damage_ += static_cast<uint32_t>(delta);
  } else if (delta < 0) {
    const auto loss = static_cast<uint32_t>(-static_cast<int64_t>(delta));
    item_crit_damage_ =
        item_crit_damage_ > loss ? item_crit_damage_ - loss : 0;
  }
  crit_damage_ = 120 + ski_crit_damage_ + item_crit_damage_ +
                 equip_crit_damage_;
}

uint32_t CharacterStatGameInstance::GetCritDamage() {
  return crit_damage_;
}
uint32_t CharacterStatGameInstance::GetAcc() {
  return accuracy_;
}
uint32_t CharacterStatGameInstance::GetAvd() {
  return avoid_;
}
uint32_t CharacterStatGameInstance::GetMagicTotal() {
  return static_cast<uint32_t>(int_point_ / 2) + equip_magic_ + item_magic_ +
         buff_mad_;
}
double CharacterStatGameInstance::GetLevelGapScale(uint32_t mob_level) {
  // MeowDB：Gap 1..9 → 1/(1 + Gap²×0.005)；Gap ≥ 10 → 1/(1 + Gap×0.05)。
  const auto player_level = static_cast<int32_t>(
      std::max<uint32_t>(1, CharacterGameInstance::self_.level));
  const int gap =
      static_cast<int32_t>(std::max<uint32_t>(1, mob_level)) - player_level;
  if (gap >= 10) {
    return 1.0 / (1.0 + static_cast<double>(gap) * 0.05);
  }
  if (gap >= 1) {
    return 1.0 / (1.0 + static_cast<double>(gap * gap) * 0.005);
  }
  return 1.0;
}
int32_t CharacterStatGameInstance::GetDef() {
  // 095 SecondaryStat nThreaten（怪物技能"虚弱"）：防御按百分比下降。
  if (auto it = CharacterGameInstance::self_.debuffs.find(
          GameDebuff::DebuffType::kThreaten);
      it != CharacterGameInstance::self_.debuffs.end()) {
    const int64_t val = std::clamp<int64_t>(it->second.val, 0, 90);
    return static_cast<int32_t>(attack_def_ * (100 - val) / 100);
  }
  return attack_def_;
}
int32_t CharacterStatGameInstance::GetMdef() {
  return magic_def_;
}
int32_t CharacterStatGameInstance::GetAttack() {
  // 095 nThreaten 同时降低攻击力。
  if (auto it = CharacterGameInstance::self_.debuffs.find(
          GameDebuff::DebuffType::kThreaten);
      it != CharacterGameInstance::self_.debuffs.end()) {
    const int64_t val = std::clamp<int64_t>(it->second.val, 0, 90);
    return static_cast<int32_t>(attack_ * (100 - val) / 100);
  }
  return attack_;
}
int32_t CharacterStatGameInstance::GetMagic() {
  return magic_;
}

// ============================================================
// 技能加成 setter (ski_)
// ============================================================
void CharacterStatGameInstance::SetSkiHp(int64_t n) {
  ski_hp_ = n;
  Update();
}
void CharacterStatGameInstance::ApplyPassiveHpRate(int64_t n) {
  ski_hp_rate_ += std::max<int64_t>(0, n);
  // MaxHP Increase 这类被动只改百分比上限：立刻刷新 hp_point_max_，
  // 否则上限会停在旧值（百分比药水会按旧上限回，看起来只回了一半）。
  // 这里不压当前 HP：UpdateSfSkillStat() 跑到一半时 ski_hp_/buff 还没算完。
  UpdateHpMpMax(false);
}
void CharacterStatGameInstance::ApplyPassiveMpRate(int64_t n) {
  ski_mp_rate_ += std::max<int64_t>(0, n);
  // 同上：MaxMP Increase 只改百分比上限，立即刷新 mp_point_max_。
  UpdateHpMpMax(false);
}
void CharacterStatGameInstance::ApplyPassiveMpRecovery(uint32_t n) {
  ski_mp_recovery_ = std::max<uint32_t>(0, n);
}
uint32_t CharacterStatGameInstance::GetMpRecoveryRate() {
  return ski_mp_recovery_;
}
void CharacterStatGameInstance::ApplyPassiveCritRate(uint32_t n) {
  ski_crit_rate_ = n;
}
void CharacterStatGameInstance::ApplyPassiveSpeed(int32_t n) {
  ski_speed_ = n;
}
void CharacterStatGameInstance::ApplyPassiveCritDamage(uint32_t n) {
  ski_crit_damage_ = n;
}
void CharacterStatGameInstance::ApplyPassiveAttackRange(uint32_t n) {
  ski_attack_range_ = n;
}
void CharacterStatGameInstance::ApplyPassiveThrowRange(uint32_t n) {
  ski_throw_range_ = n;
}
uint32_t CharacterStatGameInstance::GetThrowRangeBonus() {
  return ski_throw_range_;
}
void CharacterStatGameInstance::ApplyPassiveAcc(uint32_t n) {
  ski_accuracy_ += n;
}
void CharacterStatGameInstance::ApplyPassiveAvoid(uint32_t n) {
  ski_avoid_ += n;
}
void CharacterStatGameInstance::ApplyPassiveHpRecovery(uint32_t n) {
  ski_hp_recovery_ = std::max<uint32_t>(0, n);
}
void CharacterStatGameInstance::ApplyPassiveIgnoreDef(uint32_t n) {
  ski_ignore_def_ = std::clamp<uint32_t>(n, 0, 100);
}
void CharacterStatGameInstance::ApplyPassivePad(int32_t n) {
  ski_pad_ = std::max(0, n);
}
uint32_t CharacterStatGameInstance::GetIgnoreDefChance() {
  return ski_ignore_def_;
}
uint32_t CharacterStatGameInstance::GetHpRecoveryRate() {
  return ski_hp_recovery_;
}
uint32_t CharacterStatGameInstance::GetAttackRangeBonus() {
  return ski_attack_range_;
}
void CharacterStatGameInstance::SetSkiMp(int64_t n) {
  ski_mp_ = n;
  Update();
}
void CharacterStatGameInstance::SetSkiStr(int64_t n) {
  ski_str_ = n;
  Update();
}
void CharacterStatGameInstance::SetSkiDex(int64_t n) {
  ski_dex_ = n;
  Update();
}
void CharacterStatGameInstance::SetSkiInt(int64_t n) {
  ski_int_ = n;
  Update();
}
void CharacterStatGameInstance::SetSkiLuk(int64_t n) {
  ski_luk_ = n;
  Update();
}
void CharacterStatGameInstance::SetSkiPro(int64_t n) {
  ski_pro_ = n;
}
void CharacterStatGameInstance::SetSkiAcc(uint32_t n) {
  ski_accuracy_ += n;
  Update();
}
void CharacterStatGameInstance::SetSkiAvd(uint32_t n) {
  ski_avoid_ += n;
  // 被动技能在 Update() 内部调用本函数，不能再递归 Update()。
}
void CharacterStatGameInstance::SetSkiDef(int32_t n) {
  ski_attack_def_ = n;
}
void CharacterStatGameInstance::SetSkiMdef(int32_t n) {
  ski_magic_def_ = n;
  // 与 SetSkiDef 一致：被动技能在 Update() 内部调用本函数，不能再递归
  // Update()。
}
void CharacterStatGameInstance::SetSkiExp(uint32_t n) {
  ski_exp_ = n;
  Update();
}

// ============================================================
// 技能加成 getter (ski_)
// ============================================================
int64_t CharacterStatGameInstance::GetSkiHp() {
  return ski_hp_;
}
int64_t CharacterStatGameInstance::GetSkiMp() {
  return ski_mp_;
}
int64_t CharacterStatGameInstance::GetSkiStr() {
  return ski_str_;
}
int64_t CharacterStatGameInstance::GetSkiDex() {
  return ski_dex_;
}
int64_t CharacterStatGameInstance::GetSkiInt() {
  return ski_int_;
}
int64_t CharacterStatGameInstance::GetSkiLuk() {
  return ski_luk_;
}
int64_t CharacterStatGameInstance::GetSkiPro() {
  return ski_pro_;
}
uint32_t CharacterStatGameInstance::GetSkiAcc() {
  return ski_accuracy_;
}
uint32_t CharacterStatGameInstance::GetSkiAvd() {
  return ski_avoid_;
}
int32_t CharacterStatGameInstance::GetSkiDef() {
  return ski_attack_def_;
}
int32_t CharacterStatGameInstance::GetSkiMdef() {
  return ski_magic_def_;
}
uint32_t CharacterStatGameInstance::GetSkiExp() {
  return ski_exp_;
}

// ============================================================
// 装备加成 setter (equip_)
// ============================================================
void CharacterStatGameInstance::SetEquipHp(int64_t n) {
  equip_hp_ = n;
  Update();
}
void CharacterStatGameInstance::SetEquipMp(int64_t n) {
  equip_mp_ = n;
  Update();
}
void CharacterStatGameInstance::SetEquipStr(int64_t n) {
  equip_str_ = n;
  Update();
}
void CharacterStatGameInstance::SetEquipDex(int64_t n) {
  equip_dex_ = n;
  Update();
}
void CharacterStatGameInstance::SetEquipInt(int64_t n) {
  equip_int_ = n;
  Update();
}
void CharacterStatGameInstance::SetEquipLuk(int64_t n) {
  equip_luk_ = n;
  Update();
}
void CharacterStatGameInstance::SetEquipPro(int64_t n) {
  equip_pro_ = n;
  Update();
}
void CharacterStatGameInstance::SetEquipAcc(uint32_t n) {
  equip_accuracy_ = n;
  Update();
}
void CharacterStatGameInstance::SetEquipAvd(uint32_t n) {
  equip_avoid_ = n;
  Update();
}
void CharacterStatGameInstance::SetEquipDef(int32_t n) {
  equip_attack_def_ = n;
  Update();
}
void CharacterStatGameInstance::SetEquipMdef(int32_t n) {
  equip_magic_def_ = n;
  Update();
}
void CharacterStatGameInstance::SetEquipExp(uint32_t n) {
  equip_exp_ = n;
  Update();
}
void CharacterStatGameInstance::SetEquipAttack(uint32_t n) {
  equip_attack_ = n;
  Update();
}
void CharacterStatGameInstance::SetEquipMagic(uint32_t n) {
  equip_magic_ = n;
  Update();
}
// ============================================================
// 装备加成 getter (equip_)
// ============================================================
int64_t CharacterStatGameInstance::GetEquipHp() {
  return equip_hp_;
}
int64_t CharacterStatGameInstance::GetEquipMp() {
  return equip_mp_;
}
int64_t CharacterStatGameInstance::GetEquipStr() {
  return equip_str_;
}
int64_t CharacterStatGameInstance::GetEquipDex() {
  return equip_dex_;
}
int64_t CharacterStatGameInstance::GetEquipInt() {
  return equip_int_;
}
int64_t CharacterStatGameInstance::GetEquipLuk() {
  return equip_luk_;
}
int64_t CharacterStatGameInstance::GetEquipPro() {
  return equip_pro_;
}
uint32_t CharacterStatGameInstance::GetEquipAcc() {
  return equip_accuracy_;
}
uint32_t CharacterStatGameInstance::GetEquipAvd() {
  return equip_avoid_;
}
int32_t CharacterStatGameInstance::GetEquipDef() {
  return equip_attack_def_;
}
int32_t CharacterStatGameInstance::GetEquipMdef() {
  return equip_magic_def_;
}
uint32_t CharacterStatGameInstance::GetEquipExp() {
  return equip_exp_;
}

// ============================================================
// 道具加成 setter (item_)
// ============================================================
void CharacterStatGameInstance::SetItemHp(int64_t n) {
  item_hp_ = n;
  Update();
}
void CharacterStatGameInstance::SetItemMp(int64_t n) {
  item_mp_ = n;
  Update();
}
void CharacterStatGameInstance::SetItemStr(int64_t n) {
  item_str_ = n;
  Update();
}
void CharacterStatGameInstance::SetItemDex(int64_t n) {
  item_dex_ = n;
  Update();
}
void CharacterStatGameInstance::SetItemInt(int64_t n) {
  item_int_ = n;
  Update();
}
void CharacterStatGameInstance::SetItemLuk(int64_t n) {
  item_luk_ = n;
  Update();
}
void CharacterStatGameInstance::SetItemPro(int64_t n) {
  item_pro_ = n;
  Update();
}
void CharacterStatGameInstance::SetItemAcc(uint32_t n) {
  item_accuracy_ = n;
  Update();
}
void CharacterStatGameInstance::SetItemAvd(uint32_t n) {
  item_avoid_ = n;
  Update();
}
void CharacterStatGameInstance::SetItemDef(int32_t n) {
  item_attack_def_ = n;
  Update();
}
void CharacterStatGameInstance::SetItemMdef(int32_t n) {
  item_magic_def_ = n;
  Update();
}
void CharacterStatGameInstance::SetItemExp(uint32_t n) {
  item_exp_ = n;
  Update();
}

void CharacterStatGameInstance::SetItemAttack(uint32_t n) {
  item_attack_ = n;
  Update();
}
void CharacterStatGameInstance::SetItemMagic(uint32_t n) {
  item_magic_ = n;
  Update();
}

// ============================================================
// 道具加成 getter (item_)
// ============================================================
int64_t CharacterStatGameInstance::GetItemHp() {
  return item_hp_;
}
int64_t CharacterStatGameInstance::GetItemMp() {
  return item_mp_;
}
int64_t CharacterStatGameInstance::GetItemStr() {
  return item_str_;
}
int64_t CharacterStatGameInstance::GetItemDex() {
  return item_dex_;
}
int64_t CharacterStatGameInstance::GetItemInt() {
  return item_int_;
}
int64_t CharacterStatGameInstance::GetItemLuk() {
  return item_luk_;
}
int64_t CharacterStatGameInstance::GetItemPro() {
  return item_pro_;
}
uint32_t CharacterStatGameInstance::GetItemAcc() {
  return item_accuracy_;
}
uint32_t CharacterStatGameInstance::GetItemAvd() {
  return item_avoid_;
}
uint32_t CharacterStatGameInstance::GetItemAttack() {
  return item_attack_;
}
uint32_t CharacterStatGameInstance::GetItemMagic() {
  return item_magic_;
}
uint32_t CharacterStatGameInstance::GetItemExp() {
  return item_exp_;
}
int32_t CharacterStatGameInstance::GetItemDef() {
  return item_attack_def_;
}
int32_t CharacterStatGameInstance::GetItemMdef() {
  return item_magic_def_;
}
void CharacterStatGameInstance::SetItemSpeed(int32_t n) {
  item_speed_ = std::max(n, 0);
  Update();
}
int32_t CharacterStatGameInstance::GetItemSpeed() {
  return item_speed_;
}
void CharacterStatGameInstance::SetItemJump(int32_t n) {
  item_jump_ = std::max(n, 0);
  Update();
}
int32_t CharacterStatGameInstance::GetItemJump() {
  return item_jump_;
}
void CharacterStatGameInstance::SetItemDamage(int32_t n) {
  item_damage_ = n;
  Update();
}
int32_t CharacterStatGameInstance::GetItemDamage() {
  return item_damage_;
}

// ============================================================
// buff 加成 getter (buff_)
// ============================================================
int64_t CharacterStatGameInstance::GetBuffHp() {
  return buff_hp_;
}
int64_t CharacterStatGameInstance::GetBuffMp() {
  return buff_mp_;
}
uint32_t CharacterStatGameInstance::GetBuffPad() {
  return buff_pad_;
}
uint32_t CharacterStatGameInstance::GetBuffMad() {
  return buff_mad_;
}
uint32_t CharacterStatGameInstance::GetBuffAcc() {
  return buff_acc_;
}
uint32_t CharacterStatGameInstance::GetBuffAvd() {
  return buff_avd_;
}
int32_t CharacterStatGameInstance::GetBuffPdd() {
  return buff_pdd_;
}
int32_t CharacterStatGameInstance::GetBuffMdd() {
  return buff_mdd_;
}
int32_t CharacterStatGameInstance::GetBuffSpeed() {
  return buff_speed_;
}
int32_t CharacterStatGameInstance::GetBuffJump() {
  return buff_jump_;
}

}  // namespace sdlms
