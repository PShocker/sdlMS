#pragma once

#include "src/client/game/game_character.h"
#include "src/client/game/game_skill.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/common/flatbuffers/client.h"

#include <SDL3/SDL_rect.h>
#include <wz/Node.h>

#include <cstdint>
#include <flat_map>
#include <string>
#include <utility>
#include <vector>

namespace sdlms {

class SkillGameInstance {
 public:
  static inline std::vector<GameSkill> ski_;  // buff
  // 正在释放的技能 id：RunSkill 在调用 use 前后设置/清空。
  // CreateAttackPayload 用它把 Skill.wz 的 elemAttr/elemAttr2 自动套到命中上，
  // 避免每个技能各写一遍元素（与 maplegd 的 skill elemAttr 读取一致）。
  static inline std::u16string current_skill_id_;
  // 1111000 连击：当前连击数 / 上限。Combo Attack 开启时由攻击累积，
  // Panic/Coma 消耗；仅十字军使用，但状态放在共享层便于攻击包统一处理。
  static inline int combo_count_ = 0;
  static inline int combo_max_ = 0;
  // 4110000 爪之守护：格挡物理攻击的概率（%）。
  static inline int claw_guard_chance_ = 0;
  static bool IsComboActive();
  static void AddCombo(int amount);
  static void ResetCombo();
  static auto& Skis() {
    static std::flat_map<std::u16string, GameSkill> instance;
    return instance;
  }
  // 正在跑的技能冷却还剩多久（毫秒）与总时长：没有冷却时返回 false。
  // 快捷栏据此画冷却遮罩（maplegd KeySlot.cooldowns 的 [end, length]）。
  static bool LoadSkillCooldown(const std::u16string& id, int64_t* left_ms,
                                int64_t* total_ms);
  // 清掉所有技能的运行时状态（冷却/动画），但保留技能定义本身。
  // Skis() 是各 game_skill/*.cpp 在静态初始化时写入的技能表（use/passive
  // 回调都在里面），不是"当前角色已学技能"列表，因此不能 clear。
  static void ResetRuntime();

  static wz::Node* LoadSkiNode(uint32_t id);
  static wz::Node* LoadSkiNode(const std::string& id);
  static wz::Node* LoadSkiNode(const std::u16string& id);
  static wz::Node* LoadSkiLevelNode(const std::u16string& id, uint8_t l);
  // 怪物技能 level 节点：Skill.wz/MobSkill/<id>.img/level/<lv>
  // （玩家技能走 <id>.img/skill/<id>，两者布局不同）。
  static wz::Node* LoadMobSkillLevelNode(uint32_t id, uint8_t lv);
  // 从 level 节点解析这个技能 buff 提供哪些属性
  static SkillBuffStat LoadSkiBuffStat(const std::u16string& id, uint8_t lv);
  // 读 level 节点里的 int 字段 (字符串数字也解析), 取不到返回 def
  static int32_t LoadSkiLevelInt(const std::u16string& id, uint8_t lv,
                                 const char16_t* key, int32_t def);
  // 读取 top-level common 节点里的 int 字段（maplegd SkillData.common）。
  static int32_t LoadSkiCommonInt(const std::u16string& id,
                                  const char16_t* key, int32_t def);
  // Skill.wz 的 elemAttr / elemAttr2（小写字母），转成游戏内大写元素码。
  // 返回 {element, element2}；没有元素时对应项为 0。
  static std::pair<char16_t, char16_t> LoadSkiElements(
      const std::u16string& id);
  // 把技能自身的元素写到命中数据上（仅当尚未指定时）。
  static void ApplySkillElement(const std::u16string& id, CheckMobs& cm);
  // extraSkillInfo/0/skill：两段式技能的隐藏子技能 id（没有返回空串）。
  // 对齐 maplegd SkillData.get_sub_skill()。
  static std::u16string LoadSubSkillId(const std::u16string& id);

  static uint64_t LoadSkiTime(GameCharacter& g_character);
  static SDL_FRect LoadR(SDL_FPoint lt, SDL_FPoint rb, SDL_FPoint pos,
                         bool flip);

  struct SkillName {
    std::u16string name;
    std::u16string desc;
    std::vector<std::u16string> level;
  };
  static SkillName LoadSkiName(const std::u16string& id);
  static int LoadSkiMaxLvl(const std::u16string& id);
  static bool LoadSkiActive(const std::u16string& id);

  static SDL_FRect LoadSkiR(const std::u16string& id);
  static SDL_FRect LoadSkiR(const std::u16string& id, SDL_FPoint pos,
                            bool flip);
  static int LoadSkiBallNum(const std::u16string& id, uint8_t lv);
  static int LoadSkiMobCount(const std::u16string& id, uint8_t lv);
  static int LoadSkiAtkCount(const std::u16string& id, uint8_t lv);
  // 弓箭/飞镖技能每发消耗的弹药数（WZ bulletConsume；缺省回退 bulletCount，
  // 二者都没有时为 1，对齐 maplegd find_bullet 的 needed 规则）。
  static int LoadSkiBulletConsume(const std::u16string& id, uint8_t lv);
  // 4100000 Claw Mastery: weapon claw + throwing stars (207xxxx), one prop
  // roll per shot; success consumes none (maplegd retrieves_stars).
  static bool ClawMasteryRetrieves(const std::u16string& item_id);
  // 当前弹药是否足够释放该技能（无弹药道具时 false）。
  static bool HasAmmo(const std::u16string& id, int lv);
  // 扣除弹药（bulletConsume 发）；返回是否成功。
  static bool ConsumeAmmo(const std::u16string& id, int lv);
  // 主动技能 MP 消耗（Skill.wz level/<lv>/mpCon）。
  static int LoadSkiMpCost(const std::u16string& id, uint8_t lv);
  // 主动技能冷却（毫秒；Skill.wz level/<lv>/cooltimeMS，缺省 1000×cooltime）。
  static int LoadSkiCooldown(const std::u16string& id, uint8_t lv);
  // maplegd SkillData.get_reuse_delay：同一技能的"最短再使用间隔"（毫秒），
  // 与 cooltime 不同——它是最小连发间隔。规则：
  //   2301001 Heal → 0；
  //   有 cooltime → max(cooltimeMS − 300, 120)；
  //   1111005 / 1211005 / 4001001 → 1000；
  //   1101005 / 1201005 / 1301005（rush）→ 1700；
  //   process 含 6/17/113（buff、toggle、组队 buff）→ 600；
  //   process 含 27 → 120；其余 300。
  static uint64_t LoadSkiReuseDelay(const std::u16string& id, int level);
  // Skill.wz 的 processtype（单值）+ additional_process（多个）合并结果。
  static std::vector<int> LoadSkiProcessTypes(const std::u16string& id);
  // Skill.wz 技能根节点的 weapon / weapon2 … weapon19（SkillEntry::
  // IsCorrectWeapon 0x1407FC540）；空表表示任何武器都能用。
  static std::vector<int> LoadSkiWeapons(const std::u16string& id);
  // maplegd SkillData.fits_weapon：空表放行，否则 weapon_type 必须在表里。
  // weapon_type 是武器大类码（道具 id / 10000 % 100），空手计 39。
  static bool SkillFitsWeapon(const std::u16string& id, int weapon_type);
  // 技能本身要不要挥动/射出武器（maplegd SkillData.get_attack_kind 的
  // MELEE / SHOOT）：魔法、buff、没有 processtype 的技能都不要，近战 / 射击 /
  // Final Attack 要。空手时这类技能不能释放（maplegd 靠技能自带的 weapon 表
  // 拒绝，本地精简 WZ 的 1/2 转技能往往没有这张表）。
  static bool SkiNeedsWeapon(const std::u16string& id);
  // 095 CheckConsumeForActiveSkill：咏唱（keydown）技能 MP 免费。
  static bool IsKeydownSkill(const std::u16string& id, uint8_t lv);
  // 095 CheckConsumeForActiveSkill：Infinity buff 激活时 MP 消耗为 0。
  static bool IsInfinityActive();

  static void AddMissEffect(const CheckMobs::Mobs& mob, uint64_t delay);
  // 把 miss（num = 0）上报给服务端：怪要因此拉仇恨（maplegd 的 miss 也会
  // provoke）。本地 MISS 表现仍由 AddMissEffect 负责。
  static void ReportMisses(const CheckMobs& cm, SDL_FPoint pos, uint64_t delay);
  // 统一处理一次判定里的全部 miss：上报服务端广播，并生成本地 MISS 飘字。
  // 技能在“没有任何命中”的分支里也必须调用它，否则 miss 不会广播/显示。
  static void HandleMisses(const CheckMobs& cm, SDL_FPoint pos,
                           uint64_t delay);
  // 按本次攻击包的实际伤害，给命中怪物挂"累计 dot% 伤害"的持续伤害。
  // 服务端 RunDot 读 db.val=每跳伤害、db.val2=间隔毫秒，因此打包到 sub_val。
  static void ApplyDotFromPayload(CheckMobs& cm,
                                  const fbs::ClientCharacterAttackT& cat,
                                  uint64_t delay, int dot_percent,
                                  int duration_ms, int interval_ms,
                                  GameDebuff::DebuffType type =
                                      GameDebuff::DebuffType::kPoison);
  // 固定每跳伤害的 DoT（毒雾等 WZ dot 直接是伤害值而非百分比）。
  static void ApplyFlatDot(CheckMobs& cm, uint64_t delay, int64_t per_tick,
                           int duration_ms, int interval_ms,
                           GameDebuff::DebuffType type =
                               GameDebuff::DebuffType::kPoison);
  // 每跳伤害已由调用方算好（按 cm.data 下标一一对应），并且**显式指定归属
  // 技能**的 DoT。maplegd MobDebuffs.apply_bleed 的 reason 固定是技能自己的
  // id；普通攻击没有 CurrentSkillReason，走旧接口会把 skill_id 写成 0。
  // skill_id == 0 时退回 CurrentSkillReason。
  static void ApplyDotPerMob(CheckMobs& cm, uint64_t delay,
                             const std::vector<int64_t>& per_tick,
                             int duration_ms, int interval_ms,
                             uint32_t skill_id, uint8_t skill_lv,
                             GameDebuff::DebuffType type =
                                 GameDebuff::DebuffType::kPoison);
  // 给命中的怪物施加减益（多次实现合并到一处）。
  static void ApplyMobDebuff(GameDebuff::DebuffType type, CheckMobs& cm,
                             uint64_t delay, uint64_t duration,
                             int64_t sub_val = 0);
  // maplegd MobDebuffs：boss 免疫 stun / slow / freeze 与所有 DoT。
  static bool MobDebuffAllowed(const GameMob& mob,
                               GameDebuff::DebuffType type);
  // maplegd MobData.is_boss：模板 info/boss 非 0。Threaten 的减速对 boss 不生效
  //（但物防那半仍然生效），需要单独判一次。
  static bool IsBossMob(const GameMob& mob);
  // maplegd SkillData.ALWAYS_HIT_PROCESS = 128：带这个 process 的技能必中
  //（连 boss 也必中，命中掷骰与黑暗都跳过）。本地 1201004 Threaten 有。
  static bool SkiAlwaysHits(const std::u16string& id);
  // 给 mob debuff 包写 reason（skill id | level<<16），服务端据此改用服务端
  // 权威数值，并忽略客户端重复上报的同一技能。
  static void TagMobDebuff(fbs::StateT& st);
  // 当前正在释放的技能 id / 等级（0 表示不在技能里）。
  static std::pair<uint32_t, uint8_t> CurrentSkillReason();
  // 往 ClientMobDebuff 里追加一条 DoT（caster=本机角色，skill=当前技能）。
  static void AddMobDot(fbs::ClientMobDebuffT& cmb, uint32_t mob_index,
                        int64_t per_tick, uint32_t interval_ms,
                        int32_t ticks);
  // 发送区域技能（RSkill）：神秘之门 / 毒雾等留在场上的实体。
  static void SendRegionSkill(uint32_t ski_id, uint8_t ski_lv,
                              SDL_FPoint pos, uint8_t page, bool flip,
                              uint64_t duration_ms, int64_t val = 0,
                              uint64_t goal_map = 0,
                              SDL_FPoint goal_pos = {0.0f, 0.0f});
  static fbs::ClientCharacterAttackT CreateAttackPayload(CheckMobs& cm,
                                                         SDL_FPoint pos,
                                                         uint64_t delay);
  static fbs::ClientCharacterAttackT CreateAttackPayload(
      CheckMobs& cm, SDL_FPoint pos, uint64_t delay, uint32_t interval,
      std::string effect, std::string sound, float knockback = 0.0f);

  // 武器 IMG 的 info/skill 节点（例如 01402999.img）：
  // info/skill/<n>/{id,real_damage,prop}。每次攻击每个条目按 prop% 掷一次；
  // 触发后对本次攻击实际命中的每个目标在「该目标最早的原始命中 +120ms」追加
  // real_damage 固定伤害，并播放 Skill.wz 对应 id 的 hit/0 命中特效。2201004
  // 还会按技能 1 级的 prop/time 给目标附加眩晕 debuff。
  static void ApplyWeaponSkillProcs(fbs::ClientCharacterAttackT& attack_payload);
  // 派发已到时间的武器被动技能效果与追加伤害；由 SkillLogicSystem 每帧调用。
  static void UpdateWeaponSkillProcs();
  // Weapon info/skill/<n>/{buff:"freeze", attack|reflect, prop}:
  // attack  - on hitting a monster, roll prop% per hit target and freeze it.
  // reflect - on being hit by a monster, roll prop% and freeze the attacker.
  static void ApplyWeaponAttackBuffs(
      const fbs::ClientCharacterAttackT& attack_payload);
  static void ApplyWeaponReflectBuffs(uint32_t attacker_mob_index,
                                      uint64_t delay);
  // info/skill buff entries with fix_damage (percent, e.g. 150 = 1.5x): while
  // the target has the entry's buff debuff active, scale each damage line.
  static double WeaponBuffDamageMultiplier(const GameMob& mob);
  // 当前装备武器 IMG 的 info/skill 条目提供的技能触发概率（0-100）。
  // 兼容 info/skill/{id,prop} 与 info/skill/<n>/{id,prop}；缺失返回 0。
  // Final Attack 类条目（如 {id:3101000, prop:100, damage:480}）通常没有 dmg，
  // 由各职业的 Final Attack 触发流程读取这里的 prop / damage，而不是走固定
  // 伤害 proc。
  // damage 非空时返回同一条目可选的 damage 字段（技能百分比，-1 表示没有）。
  static int LoadWeaponSkillProp(uint32_t id, int* damage = nullptr);
  // 当前装备武器 IMG 的 info/skill 条目是否给 [param id] 标了 free
  // （例如 01332999.img 的 {id:4001001, free:1}：隐身期间攻击/放技能不打断
  // 4001001 Dark Sight）。兼容 info/skill/{id,free} 与
  // info/skill/<n>/{id,free}；缺失或 free 为 0 返回 false。
  static bool LoadWeaponSkillFree(uint32_t id);

  static fbs::ClientCharacterSkillT CreateSkillPayload(
      const fbs::ClientCharacterAttackT& attack_payload, int ski_id,
      uint8_t ski_lv);
  static fbs::ClientCharacterSkillT CreateSkillPayload(
      const std::vector<uint64_t>& buff_payload, int ski_id, uint8_t ski_lv);
  static fbs::ClientCharacterSkillT CreateSkillPayload(int ski_id,
                                                       uint8_t ski_lv);
};

}  // namespace sdlms
