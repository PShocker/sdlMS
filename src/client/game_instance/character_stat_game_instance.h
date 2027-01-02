#pragma once

#include "src/client/game/game_save.h"

#include <cstdint>

namespace sdlms {

struct GameMob;

// 属性面板 Detail 的对比基准（maplegd CharacterStats.unbuffed）：同一批数值
// "去掉 Buff / 药水加成"后的样子。面板把高出来的值画红 (+n)、低下去的画蓝
// (-n)，装备与被动技能不算 Buff。
struct PanelUnbuffStat {
  int32_t attack_def = 0;  // 物防
  int32_t magic_def = 0;   // 魔防
  int32_t magic = 0;       // 魔攻
  uint32_t accuracy = 0;   // 命中
  uint32_t avoid = 0;      // 回避
  int32_t speed = 100;     // 移速 %（100 = 标准）
  int32_t jump = 100;      // 跳跃 %（100 = 标准）
};

class CharacterStatGameInstance {
 private:
  // ============ 私有静态方法 ============
  static uint32_t GetBaseHpMax();
  static uint32_t GetBaseMpMax();

  static int LoadPrimaryStat();
  static int LoadSecondaryStat();

  static bool Upgrade();

  // ============ 基础战斗资源 ============
  static inline int32_t hp_point_ = INT32_MAX;
  static inline int32_t hp_point_max_ = INT32_MAX;
  static inline int32_t mp_point_ = INT32_MAX;
  static inline int32_t mp_point_max_ = INT32_MAX;
  static inline uint64_t exp_point_ = 0;
  static inline uint64_t exp_point_max_ = UINT64_MAX;

  // ============ 主属性 ============
  static inline uint32_t str_point_ = 0;
  static inline uint32_t dex_point_ = 0;
  static inline uint32_t int_point_ = 0;
  static inline uint32_t luk_point_ = 0;

  // ============ 攻击相关 ============
  static inline uint32_t min_atk_ = 0;
  static inline uint32_t max_atk_ = 0;
  static inline uint32_t crit_rate_ = 0;
  static inline uint32_t crit_damage_ = 0;

  // ============ 命中 / 回避 ============
  static inline uint32_t accuracy_ = 0;  // 命中
  static inline uint32_t avoid_ = 0;     // 回避

  // ============ 防御 ============
  static inline int32_t attack_def_ = 0;
  static inline int32_t magic_def_ = 0;

  // ============ 攻击 / 魔法 ============
  static inline int32_t attack_ = 0;
  static inline int32_t magic_ = 0;

  // ============ AP 加点 ============
  static inline uint32_t hp_ap_ = 0;
  static inline uint32_t mp_ap_ = 0;
  static inline uint32_t str_ap_ = 0;
  static inline uint32_t dex_ap_ = 0;
  static inline uint32_t int_ap_ = 0;
  static inline uint32_t luk_ap_ = 0;

  // ============ 技能加成 (ski_) ============
  static inline int64_t ski_hp_ = 0;
  static inline int64_t ski_hp_rate_ = 0;       // Max HP Increase (%)
  static inline uint32_t ski_crit_rate_ = 0;    // Precise Strikes / Critical Shot
  static inline uint32_t ski_crit_damage_ = 0;  // Critical Shot
  static inline uint32_t ski_attack_range_ = 0; // The Eye of Amazon
  static inline uint32_t ski_throw_range_ = 0;  // Keen Eyes
  static inline uint32_t ski_hp_recovery_ = 0;  // Improved HP Recovery (%)
  static inline int64_t ski_mp_rate_ = 0;        // Max MP Increase (%)
  static inline uint32_t ski_mp_recovery_ = 0;  // Improved MP Recovery item rate (%)
  static inline int64_t ski_mp_ = 0;
  static inline int64_t ski_str_ = 0;
  static inline int64_t ski_dex_ = 0;
  static inline int64_t ski_int_ = 0;
  static inline int64_t ski_luk_ = 0;
  static inline int64_t ski_pro_ = 0;  // 熟练度
  // 4100000 精准拳套的 x：攻击力加成（maplegd Passives MASTERIES 的
  // attack_power；本地 h1「拳套熟练度等级1，攻击力+1」）。
  static inline int32_t ski_pad_ = 0;
  // 1200001 Blunt Weapon Mastery：攻击时无视怪物物理防御力的概率（%）。
  static inline uint32_t ski_ignore_def_ = 0;

  static inline uint32_t ski_accuracy_ = 0;  // 命中
  static inline uint32_t ski_avoid_ = 0;     // 回避
  static inline uint32_t ski_exp_ = 0;

  static inline int32_t ski_attack_def_ = 0;
  static inline int32_t ski_magic_def_ = 0;

  // ============ 装备加成 (equip_) ============
  static inline int64_t equip_hp_ = 0;
  static inline int64_t equip_mp_ = 0;
  static inline int64_t equip_str_ = 0;
  static inline int64_t equip_dex_ = 0;
  static inline int64_t equip_int_ = 0;
  static inline int64_t equip_luk_ = 0;
  static inline int64_t equip_pro_ = 0;  // 熟练度

  static inline uint32_t equip_accuracy_ = 0;  // 命中
  static inline uint32_t equip_avoid_ = 0;     // 回避

  static inline uint32_t equip_attack_ = 0;  // pad
  static inline uint32_t equip_magic_ = 0;

  static inline int32_t equip_attack_def_ = 0;
  static inline int32_t equip_magic_def_ = 0;

  // 装备的移速/跳跃加成（095 incSpeed/incJump；计入 UpdateMoveLimits）
  static inline int32_t equip_speed_ = 0;
  static inline int32_t equip_jump_ = 0;

  // 装备本体 + 已成功卷轴带来的暴击率/暴击伤害（incCRT/incCRD）。
  // 这两项以前被 UpdateSfEquipStat 的 default 分支丢掉、也没进 crit_rate_ /
  // crit_damage_，于是暴击卷轴（2040800 段，实测 incCRT/incCRD）等于白砸。
  static inline uint32_t equip_crit_rate_ = 0;
  static inline uint32_t equip_crit_damage_ = 0;

  static inline uint32_t equip_exp_ = 0;

  // ============ 道具加成 (item_) ============
  static inline int64_t item_hp_ = 0;
  static inline int64_t item_mp_ = 0;
  static inline int64_t item_str_ = 0;
  static inline int64_t item_dex_ = 0;
  static inline int64_t item_int_ = 0;
  static inline int64_t item_luk_ = 0;
  static inline int64_t item_pro_ = 0;  // 熟练度

  static inline uint32_t item_accuracy_ = 0;  // 命中
  static inline uint32_t item_avoid_ = 0;     // 回避

  static inline uint32_t item_attack_ = 0;  // pad
  static inline uint32_t item_magic_ = 0;
  static inline uint32_t item_exp_ = 0;

  static inline int32_t item_attack_def_ = 0;
  static inline int32_t item_magic_def_ = 0;

  // ============ 主动技能 buff 加成 (buff_) ============
  static inline int64_t buff_hp_ = 0;
  static inline int64_t buff_mp_ = 0;
  static inline int64_t buff_hp_rate_ = 0;  // 最大 HP%（Hyper Body）
  static inline int64_t buff_mp_rate_ = 0;  // 最大 MP%
  static inline int64_t buff_exp_rate_ = 0;  // 经验加成%（Holy Symbol）
  static inline uint32_t buff_pad_ = 0;    // 物攻
  static inline uint32_t buff_mad_ = 0;    // 魔攻
  static inline uint32_t buff_acc_ = 0;    // 命中
  static inline uint32_t buff_avd_ = 0;    // 回避
  static inline int32_t buff_pdd_ = 0;     // 物防
  static inline int32_t buff_pdd_rate_ = 0;  // 物防百分比
  static inline int32_t buff_mdd_ = 0;     // 魔防
  static inline int32_t buff_speed_ = 0;  // 移速
  // Dark Sight 的移速惩罚。maplegd 在 clamp(total_speed, 30, 140) 之后才扣
  // 这一项（再 +20），所以不能只混在 buff_speed_ 里按普通 Buff 加算。
  static inline int32_t speed_penalty_ = 0;
  static inline int32_t buff_jump_ = 0;   // 跳跃
  // 095 nInvincible：百分比直接削减最终物理伤害（Invincible）
  static inline int32_t buff_damage_reduce_ = 0;
  // 2301003 Bless：按百分比削减一切受到的伤害（maplegd get_bless_absorbed）。
  static inline int32_t buff_damage_absorb_ = 0;
  // 技能给的伤害百分比（蓄力 / 元素增幅），与 item_damage_ 同层乘算。
  static inline int32_t buff_damage_rate_ = 0;
  // 技能给的 MP 消耗百分比（元素增幅），正数 = 额外消耗。
  static inline int32_t buff_mp_cost_rate_ = 0;
  static inline int32_t item_speed_ = 0;   // 道具(药水等)给的移速
  static inline int32_t item_jump_ = 0;    // 道具(药水等)给的跳跃
  static inline int32_t item_damage_ = 0;
  static inline uint32_t item_crit_damage_ = 0;  // item "crt" bonus
  static inline int32_t ski_speed_ = 0;    // 被动技能给的移速

  // ============ 移动上限 (由移速 / 跳跃属性推导) ============
  // 水平：maplegd MovementAttributes.for_character，基础 125 px/s、
  // clamp(总速度, 30, 140) 后先扣 Dark Sight 再 +20%；受地图 limitSpeedAndJump 影响。
  static inline float hspeed_min_ = -125.0f;
  static inline float hspeed_max_ = 125.0f;
  // 竖直：vspeed_min_ 是下落极速，vspeed_max_ 是跳跃初速度
  static inline float vspeed_min_ = -5550.0f;
  static inline float vspeed_max_ = 670.0f;

  // ============ 剩余 AP ============
  static inline uint32_t remain_ap_ = 100;

  // ============ 属性面板 Detail 的对比基准 ============
  // maplegd CharacterStats.unbuffed：同一批数值"去掉 Buff / 药水加成"后的样子。
  // 面板据此把高出来的值画红 (+n)、低下去的画蓝 (-n)，装备/被动不算 Buff。
  static inline PanelUnbuffStat unbuff_;
  // 面板 Detail 的 Spd / Jmp 行显示的速度 / 跳跃百分比（100 = 标准），
  // 与上面两项一起在 UpdateMoveLimits() 里算好。
  static inline int32_t total_speed_ = 100;
  static inline int32_t total_jump_ = 100;
  // 宠物催升级提醒的节流时间（毫秒时间戳）。
  static inline uint64_t next_urge_ = 0;

  static void UpdateSfSkillStat();
  static void UpdateSfEquipStat();
  static void UpdateSfBuffStat();
  // 按当前移速 / 跳跃属性刷新移动上限，属性变化时由 Update() 调用
  static void UpdateMoveLimits();

 public:
  // Item-provided crit damage is kept out of crit_damage_ so that Update()
  // (which recomputes the panel from ski_*) does not erase it.
  static void AddItemCritDamage(int32_t delta);
  // ============================================================
  // 经验 / 更新 / 加载
  // ============================================================
  // 受伤侧读取（Invincible 减伤层）。095：物理伤害百分比直接削减。
  static int32_t GetBuffDamageReduce() { return buff_damage_reduce_; }
  // 受伤侧读取（Bless 的 y：全伤害百分比削减）。
  static int32_t GetBuffDamageAbsorb() { return buff_damage_absorb_; }
  // 把 Bless 的 y% 从一次伤害里扣掉，至少留 1 点（maplegd get_bless_absorbed
  // + player_hits 的 maxi(damage - absorbed, 1)）。所有受伤路径的最后一步。
  static uint64_t ApplyDamageAbsorb(uint64_t damage);
  // 攻击侧读取（蓄力 / 元素增幅的伤害百分比）。
  static int32_t GetBuffDamageRate() { return buff_damage_rate_; }
  // 释放技能时读取（元素增幅的 MP 额外消耗百分比）。
  static int32_t GetBuffMpCostRate() { return buff_mp_cost_rate_; }
  static void AddExp(uint32_t num);
  // 经验倍率换算：全局获取经验倍率（sdlMS.wz/Game.img/experience_ac，基础值
  // 100 = 1 倍）× 技能经验加成（ski_exp_ + buff_exp_rate_）。AddExp 入账和
  // 屏幕上的获取经验提示共用，提示显示的才是真正入账的数值。
  static uint32_t ApplyExpRate(uint32_t num);
  // 095 loseExp：死亡扣经验（下穿到 0 为止，不触发升级判断）。
  static void LoseExp(uint32_t num);
  static void Update();
  // 只刷新移速/跳跃上限（SLOW 等状态变化后调用，不重算整张属性表）。
  static void RefreshMoveLimits() { UpdateMoveLimits(); }
  // 只重算 HP/MP 上限（基础值 × 百分比 + 装备/道具/技能/buff 的固定值），
  // 不重跑装备/技能/buff 的整轮计算 —— 所以可以安全地在技能被动里调用，
  // 不会和 UpdateSfSkillStat() 形成递归。
  // clamp_current=false 时不把当前 HP/MP 压到上限（Update() 中途状态是半成品，
  // 直接压会把满血角色永久扣血），最终压血由 Update() 末尾那次负责。
  static void UpdateHpMpMax(bool clamp_current = true);
  static void Load(const CharacterSaveData& cs);
  // 选角进入游戏时清掉跨角色保留的提醒节流状态。
  static void ResetCharacterState();

  // ============================================================
  // HP / MP
  // ============================================================
  static void SetHp(int32_t n);
  static void SetMp(int32_t n);

  static void SetCritRate(uint32_t n);
  static void SetCritDamage(uint32_t n);

  static int32_t GetHp();
  static int32_t GetMp();
  static int32_t GetHpMax();
  static int32_t GetMpMax();
  static uint64_t GetExp();
  static uint64_t GetExpMax();

  // ============================================================
  // 剩余 AP
  // ============================================================
  static uint32_t GetRemainAp();
  // 重置 AP（AP 重置卷轴 / 一转）：每项基础 4 点保留，其余已分配 AP 返还。
  static void ResetAp();

  // ============================================================
  // AP 加点 setter / getter
  // ============================================================
  static void SetStrAp(uint32_t n);
  static void SetDexAp(uint32_t n);
  static void SetIntAp(uint32_t n);
  static void SetLukAp(uint32_t n);
  static void SetHpAp(uint32_t n);
  static void SetMpAp(uint32_t n);

  static void SetRemainAp(uint32_t n);

  static uint32_t GetStrAp();
  static uint32_t GetDexAp();
  static uint32_t GetIntAp();
  static uint32_t GetLukAp();
  static uint32_t GetHpAp();
  static uint32_t GetMpAp();

  // ============================================================
  // 主属性 getter
  // ============================================================
  static uint32_t GetStrPoint();
  static uint32_t GetDexPoint();
  static uint32_t GetIntPoint();
  static uint32_t GetLukPoint();

  // ============================================================
  // 最终战斗属性 getter
  // ============================================================
  static uint32_t GetMinAtk();
  static uint32_t GetMaxAtk();
  // 按当前面板伤害和技能百分比掷出一次实际伤害。
  // MeowDB Physical：B/Q 两次独立均匀 roll，再按目标做 防御/等级差、
  // 暴击后取下限 1（伤害不设上限）。weapon_mult/mastery_override < 0 时
  // 用默认（武器动作表 60% swing / 40% stab；Lucky Seven 传 W=3.0、m=0.5）。
  // critical 非空时回传本次是否暴击。
  static uint32_t RollAttackDamage(uint32_t skill_percent, const GameMob& mob,
                                   bool* critical = nullptr,
                                   float weapon_mult = -1.0f,
                                   float mastery_override = -1.0f,
                                   double final_multiplier = 1.0,
                                   bool force_critical = false);
  // 按法师技能自带的 mastery 计算魔法伤害浮动（U(MIN,MAX) 均匀分布），
  // 同样应用目标防御/等级差，暴击后取下限 1（不设上限）。
  static uint32_t RollMagicDamage(uint32_t skill_percent, uint32_t mastery,
                                  const GameMob& mob,
                                  bool* critical = nullptr);
  // maplegd DamageFormulas.roll_heal 的尾部：基础伤害已经由技能自己算好，
  // 这里只补"魔防 → 等级差 → 暴击"三段（2301001 Heal 的不死伤害）。
  // 与 RollMagicDamage 的区别是**不再摇 mastery 浮动、不乘技能百分比**。
  static uint32_t RollPrecomputedMagicDamage(double base, const GameMob& mob,
                                             bool* critical = nullptr);
  // maplegd DamageFormulas.roll_dot：DoT 公式的点伤
  //   dot / 100 × MAD × (INT / 125 + 1) ÷ 等级差
  // **不除魔防**、不摇浮动（2301002 Invincible 的反伤与吸血类被动共用）。
  static uint32_t RollDotDamage(int32_t dot_percent, const GameMob& mob,
                                bool* critical = nullptr);
  // maplegd DamageFormulas.roll_bleed（1100001 Axe Mastery 的流血）：
  //   dot / 100 × (1 + (2·STR + DEX) / 100 + AP / 50) × WATK ÷ 等级差
  // **不除物防、不摇 mastery 浮动**，只补暴击；数值来源是角色属性而不是
  // "这一击打了多少"（以前这里按本次伤害的百分比摊，和 maplegd 差很远）。
  static uint32_t RollBleedDamage(int32_t dot_percent, const GameMob& mob,
                                  bool* critical = nullptr);
  // v95 calc_accr：返回 0..100 的命中率。
  static uint32_t CalcHitChance(uint32_t mob_eva, uint32_t mob_level);
  // maplegd DamageFormulas._roll_avoid（CalcDamage::MobAttackHitResult）：
  // 怪物攻击/触碰人物的命中判定。mob_acc / mob_level 由调用方从
  // Mob.wz/<id>.img/info 读。返回 true = 命中，false = 回避（人物头顶 MISS）。
  static bool RollMobHitTaken(int32_t mob_acc, int32_t mob_level);
  static uint32_t GetCritRate();
  static uint32_t GetCritDamage();
  static uint32_t GetAcc();
  static uint32_t GetAvd();
  // MeowDB：MagicTotal = floor(TotalINT / 2) + 装备/卷轴/Buff 魔法攻击。
  // 魔法伤害与 DoT / Heal 不死伤害公式共用。
  static uint32_t GetMagicTotal();
  // MeowDB 等级差缩放：Gap = MobLevel − PlayerLevel；Gap 1..9 为
  // 1/(1 + Gap²×0.005)，Gap ≥ 10 为 1/(1 + Gap×0.05)。普通命中与
  // DoT 共用同一条规则（DoT 在施加时按目标等级缩放每跳伤害）。
  static double GetLevelGapScale(uint32_t mob_level);
  static int32_t GetDef();
  static int32_t GetMdef();
  static int32_t GetAttack();
  static int32_t GetMagic();

  // ============================================================
  // 技能加成 setter (ski_)
  // ============================================================
  static void SetSkiHp(int64_t n);
  // 被动技能在 UpdateSfSkillStat 内调用；不要在这里再触发 Update。
  static void ApplyPassiveHpRate(int64_t n);
  static void ApplyPassiveMpRate(int64_t n);
  static void ApplyPassiveMpRecovery(uint32_t n);
  static uint32_t GetMpRecoveryRate();
  static void ApplyPassiveCritRate(uint32_t n);
  static void ApplyPassiveCritDamage(uint32_t n);
  static void ApplyPassiveSpeed(int32_t n);
  static void ApplyPassiveAttackRange(uint32_t n);
  static void ApplyPassiveThrowRange(uint32_t n);
  static void ApplyPassiveAcc(uint32_t n);
  static void ApplyPassiveAvoid(uint32_t n);
  // 1200001 Blunt Weapon Mastery：无视物理防御的概率（%），只增不减。
  static void ApplyPassiveIgnoreDef(uint32_t n);
  static uint32_t GetIgnoreDefChance();
  // 4100000 精准拳套：攻击力加成（WZ x）。
  static void ApplyPassivePad(int32_t n);
  static void ApplyPassiveHpRecovery(uint32_t n);
  static uint32_t GetHpRecoveryRate();
  static uint32_t GetAttackRangeBonus();
  static uint32_t GetThrowRangeBonus();
  static void SetSkiMp(int64_t n);
  static void SetSkiStr(int64_t n);
  static void SetSkiDex(int64_t n);
  static void SetSkiInt(int64_t n);
  static void SetSkiLuk(int64_t n);
  static void SetSkiPro(int64_t n);
  static void SetSkiAcc(uint32_t n);
  static void SetSkiAvd(uint32_t n);
  static void SetSkiDef(int32_t n);
  static void SetSkiMdef(int32_t n);
  static void SetSkiExp(uint32_t n);

  // ============================================================
  // 技能加成 getter (ski_)
  // ============================================================
  static int64_t GetSkiHp();
  static int64_t GetSkiMp();
  static int64_t GetSkiStr();
  static int64_t GetSkiDex();
  static int64_t GetSkiInt();
  static int64_t GetSkiLuk();
  static int64_t GetSkiPro();
  static uint32_t GetSkiAcc();
  static uint32_t GetSkiAvd();
  static int32_t GetSkiDef();
  static int32_t GetSkiMdef();
  static uint32_t GetSkiExp();

  // ============================================================
  // 装备加成 setter (equip_)
  // ============================================================
  static void SetEquipHp(int64_t n);
  static void SetEquipMp(int64_t n);
  static void SetEquipStr(int64_t n);
  static void SetEquipDex(int64_t n);
  static void SetEquipInt(int64_t n);
  static void SetEquipLuk(int64_t n);
  static void SetEquipPro(int64_t n);
  static void SetEquipAcc(uint32_t n);
  static void SetEquipAvd(uint32_t n);
  static void SetEquipAttack(uint32_t n);
  static void SetEquipMagic(uint32_t n);
  static void SetEquipDef(int32_t n);
  static void SetEquipMdef(int32_t n);
  static void SetEquipExp(uint32_t n);

  // ============================================================
  // 装备加成 getter (equip_)
  // ============================================================
  static int64_t GetEquipHp();
  static int64_t GetEquipMp();
  static int64_t GetEquipStr();
  static int64_t GetEquipDex();
  static int64_t GetEquipInt();
  static int64_t GetEquipLuk();
  static int64_t GetEquipPro();
  static uint32_t GetEquipAcc();
  static uint32_t GetEquipAvd();
  static int32_t GetEquipDef();
  static int32_t GetEquipMdef();
  static uint32_t GetEquipExp();

  // ============================================================
  // 道具加成 setter (item_)
  // ============================================================
  static void SetItemHp(int64_t n);
  static void SetItemMp(int64_t n);
  static void SetItemStr(int64_t n);
  static void SetItemDex(int64_t n);
  static void SetItemInt(int64_t n);
  static void SetItemLuk(int64_t n);
  static void SetItemPro(int64_t n);
  static void SetItemAcc(uint32_t n);
  static void SetItemAvd(uint32_t n);
  static void SetItemAttack(uint32_t n);
  static void SetItemMagic(uint32_t n);
  static void SetItemDef(int32_t n);
  static void SetItemMdef(int32_t n);
  static void SetItemExp(uint32_t n);

  // ============================================================
  // 道具加成 getter (item_)
  // ============================================================
  static int64_t GetItemHp();
  static int64_t GetItemMp();
  static int64_t GetItemStr();
  static int64_t GetItemDex();
  static int64_t GetItemInt();
  static int64_t GetItemLuk();
  static int64_t GetItemPro();
  static uint32_t GetItemAcc();
  static uint32_t GetItemAvd();
  static uint32_t GetItemAttack();
  static uint32_t GetItemMagic();
  static uint32_t GetItemExp();
  static int32_t GetItemDef();
  static int32_t GetItemMdef();
  static void SetItemSpeed(int32_t n);
  static void SetItemJump(int32_t n);
  static void SetItemDamage(int32_t n);
  static int32_t GetItemSpeed();
  static int32_t GetItemJump();
  static int32_t GetItemDamage();

  // ============================================================
  // buff 加成 getter (buff_)
  // ============================================================
  static int64_t GetBuffHp();
  static int64_t GetBuffMp();
  static uint32_t GetBuffPad();
  static uint32_t GetBuffMad();
  static uint32_t GetBuffAcc();
  static uint32_t GetBuffAvd();
  static int32_t GetBuffPdd();
  static int32_t GetBuffMdd();
  static int32_t GetBuffSpeed();
  static int32_t GetBuffJump();

  // ============================================================
  // 移动上限 (随技能 buff / 道具 / 装备刷新)
  // ============================================================
  static float GetHspeedMin();
  static float GetHspeedMax();
  static float GetVspeedMin();
  static float GetVspeedMax();

  // ============================================================
  // 属性面板 Detail（maplegd StatWindow）
  // ============================================================
  // 移速 / 跳跃百分比（100 = 标准），面板 Spd / Jmp 行显示这个，
  // 不是上面的 px/s 移动上限。
  static int32_t GetTotalSpeed();
  static int32_t GetTotalJump();
  // 不含 Buff / 药水的同一批数值，面板用来做红 / 蓝对比。
  static const PanelUnbuffStat& GetUnbuffStat();
};

}  // namespace sdlms
