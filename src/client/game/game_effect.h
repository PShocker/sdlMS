#pragma once

#include <SDL3/SDL_rect.h>

#include <any>
#include <cstdint>
#include <optional>
#include <string>

namespace sdlms {

struct DamageData {
  uint64_t num;
  // kPurple 追加在末尾：人物受伤专用（095 玩家受伤数字为紫色，
  // 资源 BasicEff.img/NoViolet0）。kWhite 历史上也映射到同一套紫色资源。
  enum class DamageColor {
    kRed,
    kBlue,
    kWhite,
    kCrit,
    kFinalAttack,
    kMiss,
    kPurple,
    // 人物被闪避：紫色 MISS（BasicEff.img/NoViolet0/Miss）。
    // kMiss 是玩家打怪 miss 用的红色 MISS（NoRed0）。
    kMissViolet,
  };
  DamageColor type;
};

struct GameEffect {
  std::u16string id;

  uint32_t index = 0;
  uint32_t time = 0;
  uint8_t alpha = 255;

  uint64_t delay;
  uint8_t lv = 0;

  enum class EffectType {
    kEffect,
    kDamage,
    kSkillUse,
    kSkillAffected,
    // 怪物技能给玩家挂 debuff 时，受害者头顶播的
    // MobSkill/<id>.img/level/<lv>/affected（id 存不带前导零的技能 id）
    kMobSkillAffected,
    kSkillHit,
    kSkillCustom,
    kSkillRegion,
  };

  enum class EffectSubType : uint8_t {
    kCharacter,
    kEffect,
    kItem,
    kSkill,
  };

  EffectType type;

  std::optional<SDL_FPoint> pos;
  std::optional<bool> z;
  std::optional<bool> flip;
  std::optional<uint8_t> order;
  std::any data;
  // 一次攻击（一个 ClientCharacterAttack 包）里的伤害数字共用一个组号：
  // 同组的多段数字钉在同一个竖直基准上，不各自跟着怪物走（见
  // EffectLogicSystem::RunDamage 的 damage_ladders）。0 = 不属于任何一次攻击。
  uint32_t group = 0;
};

}  // namespace sdlms
