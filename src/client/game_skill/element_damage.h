#pragma once

// 怪物元素属性（Mob.wz info/elemAttr）。
//
// 本地数据确实带 elemAttr（例如训练场怪物是 "F2I3"）：字符串按"元素字母 +
// 等级"成对出现，1 = 弱点、2 = 抗性、3 = 免疫。之前代码注释里写的"本地
// 没有 elemAttr"是错的，这里补上倍率计算。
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
inline double SingleElementMultiplier(const GameMob& mob, char16_t element) {
  if (element == 0) {
    return 1.0;
  }
  // 元素崩溃：火/冰/雷的弱点/抗性/免疫都按中性处理（F/I/L 不享受加成，
  // 也不被免疫）；毒/圣不受影响。
  if (mob.debuffs.contains(GameDebuff::DebuffType::kElementCrash) &&
      (element == u'F' || element == u'I' || element == u'L')) {
    return 1.0;
  }
  auto* info = MobGameInstance::LoadMobInfo(mob.id);
  if (info == nullptr) {
    return 1.0;
  }
  auto* node = info->get_child(u"elemAttr");
  if (node == nullptr || node->type != wz::Type::String) {
    return 1.0;
  }
  const auto& text =
      static_cast<wz::Property<std::u16string>*>(node)->get();
  for (size_t i = 0; i + 1 < text.size(); i += 2) {
    if (text[i] != element) {
      continue;
    }
    switch (text[i + 1]) {
      case u'1':
        return 0.0;  // immune
      case u'2':
        return 0.5;  // resistant
      case u'3':
        return 1.5;  // weak
      default:
        return 1.0;
    }
  }
  return 1.0;
}

// 单/双元素倍率。element2 为 0 时等价于单元素。
inline double ElementMultiplier(const GameMob& mob, char16_t element,
                                char16_t element2 = 0) {
  if (element2 == 0) {
    return SingleElementMultiplier(mob, element);
  }
  return (SingleElementMultiplier(mob, element) +
          SingleElementMultiplier(mob, element2)) /
         2.0;
}

}  // namespace sdlms
