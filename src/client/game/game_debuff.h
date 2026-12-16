#pragma once

#include <cstdint>
#include <string>

namespace sdlms {

struct GameDebuff {
  enum class DebuffType {
    kDizz,
    kSlow,
    kDisorder,
    kThreaten,
    kBurn,
    kPoison,
    kFreeze,
    // 被"迷惑"：怪物会攻击最近的未被迷惑的怪（v95 nDazzle_）
    kDazzle,
    // ---- 095 TemporaryStat disease（HeavenMS MapleDisease 同序）----
    // MobSkill 120~124 施加：服务端 RunSendPlayerDebuff 下发，
    // 执行端在 character_logic_system / RunAttackCheck。
    kSeal,      // 120 封印：禁用主动技能（095 nSeal）
    kDarkness,  // 121 黑暗：物理攻击 80% miss（095 Pdamage 独立 roll）
    kWeaken,    // 122 虚弱：禁跳（095 nWeaken，HeavenMS WEAKEN）
    kCurse,     // 124 诅咒：状态承载（095 nCurse，数值效果参考缺失）
    kWeb,       // 蛛网：阻止怪物攻击（095 nWeb_）
    // ---- 三转技能对怪物施加的减益（客户端判定用）----
    kAvoidDown,    // 1111003 呼喊：降低怪物回避
    kArmorCrash,   // 1111004 破甲：怪物物理防御视为 0
    kElementCrash  // 1211004 元素崩溃：火/冰/雷抗性视为中性
  };
  DebuffType type;
  int64_t val;
  int64_t val2 = 0;
  uint64_t delay = 0;
  uint64_t destroy = 0;
  // 客户端收到该状态、开始计时的时刻（mob/pre 只播一次的起始时间）。
  uint64_t start = 0;
  // 施加来源技能 id（服务端 State.src_skill）。怪物技能特效需要按来源
  // 技能的 "mob"/"pos"（0/1 怪物位置、2 头部、3 身体中心）定位。
  uint32_t src_skill = 0;
};

}  // namespace sdlms
