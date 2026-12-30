#pragma once

#include "src/client/game/game_debuff.h"
#include "src/client/game/game_effect.h"
#include "src/client/game/game_gauge.h"

#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <flat_map>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

// 怪物身上的 DoT（maplegd MOB_STAT_SET.dots）：客户端只保存用于表现/提示，
// 结算在服务端。
struct GameMobDot {
  uint64_t caster_id = 0;
  int32_t skill_id = 0;
  uint8_t skill_lv = 0;
  int64_t damage = 0;
  uint64_t interval = 1000;
  int32_t ticks = 0;
  uint64_t end = 0;
};

// 怪物技能给自己加的增益（ServerMobState BUFF_SKILL）：
// 只保存表现需要的技能 id / 等级和起止时刻，用于在头顶绘制
// MobSkill/<id>.img/level/<lv>/mob 的图标；数值结算由服务端负责。
struct GameMobBuff {
  uint32_t skill_id = 0;
  uint8_t skill_lv = 0;
  uint64_t start = 0;
  uint64_t end = 0;
};

// 原版 MobStat 中同一个增益槽位只会保留一个来源（PAD/MAD…）：
// 同族技能重复施放会覆盖旧图标，不同族可以同时显示。
inline int32_t MobSelfBuffSlot(uint32_t skill_id) {
  switch (skill_id) {
    case 100:
    case 110:
    case 160:
    case 164:
      return 0;  // PAD
    case 101:
    case 111:
    case 161:
    case 165:
      return 1;  // MAD
    case 102:
    case 112:
    case 162:
    case 166:
      return 2;  // PDR
    case 103:
    case 113:
    case 163:
    case 167:
      return 3;  // MDR
    case 140:
      return 4;  // PImmune
    default:
      return 1000 + static_cast<int32_t>(skill_id);
  }
}

struct GameMob {
  uint32_t index = 0;
  std::u16string id;

  SDL_FPoint pos = {0.0f, 0.0f};

  std::u16string action;

  // 2311004 末日：临时替换外观的怪物 id（本地可用的 0000003）与结束时刻。
  // 只影响渲染，逻辑/数值仍按原 id 结算。
  std::u16string morph_id;
  uint64_t morph_end = 0;

  uint8_t alpha = 255;
  // 复活开始时刻；非 0 时 alpha 在 1 秒内由 0 渐显到 255。
  uint64_t revive_time = 0;

  // 召唤出场（095 CMob::Init / maplegd _summon）：这只怪是被召出来的时，
  // 到这一刻才现身；在此之前完全不画、不动（Effect/Summon.img/<type> 在
  // 出生点播一次）。0 = 已经现身。
  uint64_t appear_at = 0;

  uint32_t ani_index = 0;
  uint32_t ani_time = 0;
  bool ani_animate = true;

  int64_t hp = 0;
  int64_t mp = 0;

  int64_t max_hp = 0;

  // maplegd Mob._killed：服务端已判定这只怪会死（还在等飞行中的命中落地），
  // 之后的命中不再演出；复活时清掉。
  bool killed = false;
  // 服务端生命周期版本：每次死亡/复活递增。可靠死亡/复活通知按它去重，
  // 旧版本包不能覆盖新的存活状态。
  uint64_t life_version = 0;
  // 服务端已经执行 RunDie，死亡动画期间（或动画播完 action 被清空后）为
  // true；用于把可靠复活通知与“从未收到死亡”的情况区分开。
  bool dead = false;

  uint8_t page = 0;
  bool flip = false;
  // A thief's Steal already landed on this mob (reference: ServerMob.stolen).
  // Kept on the instance, so a map change or an index reused by a respawn
  // cannot make an old flag apply to a different mob.
  bool stolen = false;

  std::vector<GameEffect> effect;

  std::optional<GameGauge> gauge;
  // 本地玩家最近一次打中它的时刻（客户端自己判断血条要不要显示）：
  // 095 的 m_tLastHitted 只在本地命中时续时，别人打的怪不显示血条。
  uint64_t own_hit = 0;

  std::flat_map<GameDebuff::DebuffType, GameDebuff> debuffs;
  // maplegd MOB_INDIE_SLOW：按来源技能 id 保存多条减速（速度取最大值，
  // 美术按每个来源分别播放）。
  std::flat_map<uint32_t, GameDebuff> slows;

  // DoT 列表：按 (caster, skill) 唯一；ticks == 0 表示已移除。
  std::vector<GameMobDot> dots;

  // 武器免疫（MobSkill 140 PImmune）到期时刻：期间物理伤害固定为 1。
  uint64_t pimmune_end = 0;

  // 怪物自身增益（ServerMobState BUFF_SKILL）：槽位 → 技能/等级/到期时刻。
  std::flat_map<int32_t, GameMobBuff> self_buffs;

  // 最近一个带 head 的帧的头部锚点（WZ 坐标，面朝左）。maplegd 的
  // Mob.head_point 在没有 head 的帧会沿用上一帧，不回到脚底。
  SDL_FPoint head_point{0.0f, 0.0f};
  bool head_point_valid = false;
};

}  // namespace sdlms
