#pragma once

#include "src/client/game/game_character.h"
#include "src/client/game/game_effect.h"
#include "src/client/game/game_mob.h"
#include "src/client/game/game_region_skill.h"
#include "src/server/server/server_region_skill.h"

#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <functional>
#include <string>

namespace sdlms {

// 主动技能持续期间提供的属性加成 (由 Skill.wz 的 level 节点解析,
// 个别技能可用 GameSkill::buff_stat 覆盖/补充)
struct SkillBuffStat {
  int32_t hp = 0;
  int32_t mp = 0;
  // 最大 HP / MP 百分比（Hyper Body 的 indieMhpR 等）。
  int32_t hp_rate = 0;
  int32_t mp_rate = 0;
  // 经验值加成百分比（Holy Symbol 的 x）。
  int32_t exp_rate = 0;
  int32_t pad = 0;    // 物理攻击
  int32_t mad = 0;    // 魔法攻击
  int32_t acc = 0;    // 命中
  int32_t eva = 0;    // 回避
  int32_t pdd = 0;       // 物理防御
  int32_t pdd_rate = 0;  // 物理防御百分比 (Iron Body)
  int32_t mdd = 0;       // 魔法防御
  int32_t speed = 0;  // 移动速度
  int32_t jump = 0;   // 跳跃力
  // 095 nInvincible：直接按百分比削减最终物理伤害（Invincible），
  // 与防御值换算无关（MeowDB Incoming hits 之外的独立减伤层）。
  int32_t damage_reduce = 0;
  // 2301003 Bless 的 y：按百分比削减"所有"受到的伤害（maplegd get_bless_absorbed，
  // 物/魔/触碰/陷阱都吃，减伤后仍至少 1 点）。
  int32_t damage_absorb = 0;
  // 伤害百分比（蓄力/元素增幅等）：与道具的 damage% 同一层，
  // 在防御/等级差之后、暴击之前乘算（对齐 maplegd 的 damage 临时属性）。
  int32_t damage_rate = 0;
  // MP 消耗百分比（元素增幅）：正数表示额外消耗，例如 20 = 消耗增至 120%。
  int32_t mp_cost_rate = 0;
};

struct GameSkill {
  std::u16string id;
  std::function<void(uint64_t, int)> use;
  // 释放前的额外条件（道具、状态等）；返回 false 时不扣 MP、不进冷却。
  std::function<bool(int)> can_use;
  // 返回 true 时本次释放不扣 MP（例如 Magic Guard 关闭）。
  std::function<bool()> skip_mp;
  std::function<void()> frame;
  std::function<void(int)> passive;
  std::function<void()> end;
  std::function<bool(SDL_FPoint, GameEffect*, bool)> effect;
  std::function<void(GameSkill*, std::u16string)>
      action;                                       // 斗气集中,终极攻击,影分身
  std::function<uint64_t(GameMob*, uint64_t)> hit;  // 魔法盾，金钱护盾
  std::function<void(GameCharacter*, int)> state;
  // 覆盖/补充 buff 属性 (参数: 技能等级, 待填的属性)
  std::function<void(int, SkillBuffStat&)> buff_stat;

  std::function<void(GameRegionSkill*)> client_region;
  std::function<void(ServerRegionSkill*)> server_region;

  bool fall = false;
  bool climb = false;

  uint64_t destroy = 0;
  uint64_t duration = 0;
  uint64_t cd = 0;
  // cd 的总时长（毫秒）：快捷栏按这个画冷却扇形（maplegd KeySlot 的 [end, length]）。
  uint64_t cd_length = 0;
  uint64_t start = 0;
  uint8_t lv = 0;
};

}  // namespace sdlms
