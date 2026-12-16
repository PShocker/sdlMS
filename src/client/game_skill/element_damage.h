#pragma once

// 怪物元素属性（Mob.wz info/elemAttr）。
//
// 本地数据确实带 elemAttr（例如训练场怪物是 "F2I3"）：字符串按"元素字母 +
// 等级"成对出现，1 = 免疫、2 = 抗性、3 = 弱点（maplegd DamageFormulas）。
//
// 双属性技能（2111003 火+毒、2211003 冰+雷）按 maplegd 的规则取两个元素
// 倍率的平均；元素崩溃（1211004）把火/冰/雷的抗性/免疫临时视为中性。

#include "src/client/game/game_mob.h"
#include "src/client/game_instance/mob_game_instance.h"

#include <wz/Property.h>

#include <cstddef>
#include <string>

namespace sdlms {

// element：u'F' 火 / u'I' 冰 / u'L' 雷 / u'S' 毒 / u'P' 圣；0 表示无属性。
// maplegd DamageFormulas.get_element_rate：免疫 0、抗性 1、中性 2、弱点 3。
inline int ElementCode(const GameMob& mob, char16_t element) {
  if (element == 0) {
    return 2;
  }
  int code = 2;  // 没有该元素 / 无属性 = 中性
  auto* info = MobGameInstance::LoadMobInfo(mob.id);
  if (info == nullptr) {
    return code;
  }
  auto* node = info->get_child(u"elemAttr");
  if (node == nullptr || node->type != wz::Type::String) {
    return code;
  }
  const auto& text =
      static_cast<wz::Property<std::u16string>*>(node)->get();
  if (const auto pos = text.find(element);
      pos != std::u16string::npos && pos + 1 < text.size()) {
    switch (text[pos + 1]) {
      case u'1':
        code = 0;  // immune
        break;
      case u'2':
        code = 1;  // resistant
        break;
      case u'3':
        code = 3;  // weak
        break;
      default:
        code = 2;
        break;
    }
  }
  // 元素崩溃：火/冰/雷的免疫/抗性按中性处理，弱点不受影响（maplegd）。
  if (mob.debuffs.contains(GameDebuff::DebuffType::kElementCrash) &&
      (element == u'F' || element == u'I' || element == u'L') && code < 2) {
    code = 2;
  }
  return code;
}

inline double SingleElementMultiplier(const GameMob& mob, char16_t element) {
  if (element == 0) {
    return 1.0;
  }
  static constexpr double kElementRates[] = {0.0, 0.75, 1.0, 1.25};
  return kElementRates[ElementCode(mob, element)];
}

// 单/双元素倍率。element2 为 0 时等价于单元素。
inline double ElementMultiplier(const GameMob& mob, char16_t element,
                                char16_t element2 = 0) {
  if (element == 0) {
    return 1.0;
  }
  if (element2 == 0) {
    return SingleElementMultiplier(mob, element);
  }
  // maplegd：双属性按 0.25 × (code1 + code2) 平均，不是两个单元素倍率
  // 直接平均（免疫/抗性/弱点的映射不是线性的）。
  return 0.25 * (ElementCode(mob, element) + ElementCode(mob, element2));
}

}  // namespace sdlms
