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
  };
  DebuffType type;
  int64_t val;
  int64_t val2 = 0;
  uint64_t delay = 0;
  uint64_t destroy = 0;
};

}  // namespace sdlms
