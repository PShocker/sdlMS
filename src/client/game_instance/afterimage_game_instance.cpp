#include "src/client/game_instance/afterimage_game_instance.h"

#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/effect_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/window/window.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <wz/Node.h>
#include <wz/Property.h>

#include <algorithm>
#include <cstdint>
#include <flat_map>
#include <optional>
#include <random>
#include <string>

namespace sdlms {

std::u16string AfterimageGameInstance::LoadHitType(GameCharacter& g_character) {
  // maplegd WeaponAttack.get_hit_effect_name（0x75A628）：命中特效按**武器**
  // 分 "sword" / "mace" 两系，不看 attack type ——
  //   sword：1H 剑、1H 斧、匕首、2H 剑、2H 斧、长枪、戟
  //   mace ：1H 钝器、魔杖、法杖、空手(type 39)、2H 钝器、弓、弩、拳套、指虎、枪
  // 以前这里把全部武器都映射成 "sword1"，于是法师挥杖、弓手射箭、钝器砸人
  // 全是剑砍的特效。
  bool mace = true;
  if (g_character.weapon.has_value()) {
    switch (EquipGameInstance::LoadWeaponEnum(g_character.weapon->id)) {
      case EquipGameInstance::WeaponEnum::kSword1H:
      case EquipGameInstance::WeaponEnum::kAxe1H:
      case EquipGameInstance::WeaponEnum::kDagger:
      case EquipGameInstance::WeaponEnum::kSword2H:
      case EquipGameInstance::WeaponEnum::kAxe2H:
      case EquipGameInstance::WeaponEnum::kSpear:
      case EquipGameInstance::WeaponEnum::kPolearm:
        mace = false;
        break;
      default:
        break;
    }
  }
  std::u16string base = mace ? u"mace" : u"sword";
  // 其余按一次掷骰取 "1" / "2"（maplegd：roll % 2 == 0 → "2"，否则 "1"；
  // 它在 character_attack.gd:849 是**每只怪各掷一次**，这里一次攻击只掷一次，
  // 因为本工程的攻击包对全部目标共用一个 effect 字符串）。
  // maplegd 还有一档 FINAL_ACTIONS（swingTF/swingPF/stabOF/stabTF/shootF）取
  // "...F"，但本工程目前没有任何路径会播这些 F 动作，等 FA 动作落地再说。
  std::uniform_int_distribution<int> roll(0, 1);
  return base + (roll(RandomGameInstance::gen_) == 0 ? u"2" : u"1");
}

wz::Node* AfterimageGameInstance::LoadAtfNodeCache(const std::u16string& i) {
  static std::flat_map<std::u16string, wz::Node*> cache;
  if (!cache.contains(i)) {
    cache[i] = WzResource::character_->find(u"Afterimage/" + i + u".img");
  }
  return cache.at(i);
}

wz::Node* AfterimageGameInstance::LoadAtfNode(GameCharacter& g_character) {
  if (!g_character.weapon.has_value()) {
    return nullptr;
  }
  auto action = g_character.action;
  auto weapon_info =
      EquipGameInstance::LoadEquipInfo(g_character.weapon.value().id);
  if (weapon_info == nullptr) {
    return nullptr;
  }
  auto aft_type = weapon_info->get_child(u"afterImage");
  if (aft_type == nullptr) {
    return nullptr;
  }
  auto aft_type2 = static_cast<wz::Property<std::u16string>*>(aft_type)->get();
  // maplegd 直接用武器 info.afterImage 的轨道和当前 action 查 trail：
  // 法杖/魔杖（weapon type kWand，含 staff）的 afterImage 是 mace，mace
  // 没有 shoot1，所以 Fire Arrow 走 shoot1 时不应再被替换成 swordTS 的
  // 残影（旧逻辑）。非魔法武器保留原来的 shoot1 -> swordTS 兼容分支。
  if (action == u"shoot1" &&
      EquipGameInstance::LoadWeaponType(g_character) !=
          EquipGameInstance::WeaponType::kWand) {
    aft_type2 = u"swordTS";
  }
  auto aft_node = LoadAtfNodeCache(aft_type2);
  if (aft_node == nullptr) {
    return nullptr;
  }
  // maplegd CharacterStats._apply_passives：Afterimage 套装按武器熟练度
  // （mastery 技能的 mastery 值，0 = 未学）选；远端角色用攻击包带上的值。
  const int mastery =
      &g_character == &CharacterGameInstance::self_
          ? static_cast<int>(std::clamp<int64_t>(
                CharacterStatGameInstance::GetSkiPro(), 0, 10))
          : static_cast<int>(g_character.weapon_mastery);
  aft_node = aft_node->get_child(std::to_string(mastery));
  if (aft_node == nullptr) {
    return nullptr;
  }
  if (auto r = aft_node->get_child(action)) {
    return r;
  }
  return nullptr;
}

std::optional<AfterimageData> AfterimageGameInstance::LoadData(
    GameCharacter& g_character) {
  if (auto data = LoadAtfNode(g_character)) {
    int32_t action_i = 0;
    wz::Node* n = nullptr;
    for (auto [k, v] : *data->get_children()) {
      if (!(k == u"lt" || k == u"rb")) {
        if (v.empty() || v[0] == nullptr) {
          break;
        }
        n = v[0];
        action_i = std::stoi(std::string{k.begin(), k.end()});
        break;
      }
    }
    if (action_i > g_character.action_index) {
      return std::nullopt;
    }
    // action_time 是按攻速缩放后的时间流；afterimage 的帧 delay 是原始时长，
    // 先换回原始时间尺度再累加，否则高速攻击时残影会错帧/拖拍。
    // 只有 kAttack/kSkill 的动作时间被 RunAnimate 按攻速缩放，其他动作保持
    // 原时间尺度；这里必须用与 RunAnimate 相同的判断。
    float attack_speed = 1.0f;
    switch (CharacterLogicSystem::LoadActionType(g_character)) {
      case CharacterLogicSystem::ActionEnum::kAttack:
      case CharacterLogicSystem::ActionEnum::kSkill:
        attack_speed = CharacterLogicSystem::LoadAttackSpeed(g_character);
        break;
      default:
        break;
    }
    int32_t character_time = static_cast<int32_t>(
        static_cast<float>(g_character.action_time) / attack_speed);
    for (uint8_t i = action_i; i < g_character.action_index; i++) {
      auto delay =
          CharacterGameInstance::bone_data_[g_character.action][i].delay;
      character_time += delay;
    }
    // 根据总时间判断是哪一帧
    int32_t afterimage_time = 0;
    if (n == nullptr) {
      return std::nullopt;
    }
    for (auto [k, v] : *n->get_children()) {
      if (v.empty() || v[0] == nullptr) {
        continue;
      }
      // std::flat是有序容器,所以遍历是顺序的
      auto delay =
          static_cast<wz::Property<int>*>(v[0]->get_child(u"delay"))->get();
      afterimage_time += delay;
      if (afterimage_time >= character_time) {
        AfterimageData r;
        // 判断帧内时间
        auto delta = delay - (afterimage_time - character_time);
        r.texture = WzResource::LoadTexture(v[0]);
        r.origin = WzResource::LoadFpoint(v[0]->get_child(u"origin"));
        int32_t a0 = 255;
        int32_t a1;
        if (v[0]->get_child(u"a1")) {
          a1 = static_cast<wz::Property<int>*>(v[0]->get_child(u"a1"))->get();
        } else {
          a1 = 255;
        }
        float t = (float)delta / (float)delay;
        r.alpha = a0 + (a1 - a0) * t;
        return r;
      }
    }
  }
  return std::nullopt;
}

std::optional<SDL_FRect> AfterimageGameInstance::LoadRect(
    GameCharacter& g_character) {
  if (auto data = LoadAtfNode(g_character);
      data != nullptr && data->get_child(u"lt")) {
    auto lt = WzResource::LoadFpoint(data->get_child(u"lt"));
    auto rb = WzResource::LoadFpoint(data->get_child(u"rb"));
    SDL_FRect rect{
        .x = lt.x,
        .y = lt.y,
        .w = rb.x - lt.x,
        .h = rb.y - lt.y,
    };
    rect.x += g_character.pos.x;
    rect.y += g_character.pos.y;
    if (g_character.flip == 1) {
      rect.x += 2 * (g_character.pos.x - rect.x) - rect.w;
    }
    return rect;
  }
  return std::nullopt;
}

uint64_t AfterimageGameInstance::LoadBeatTime(GameCharacter& g_character) {
  uint64_t time = 0;
  auto speed = CharacterLogicSystem::LoadAttackSpeed(g_character);
  speed = 1.0 / speed;
  const auto now = Window::dt_time_;
  if (auto data = LoadAtfNode(g_character)) {
    auto childs = *data->get_children();
    childs.erase(u"lt");
    childs.erase(u"rb");
    auto it = childs.begin();
    const auto& key = it->first;
    auto index = std::stoi(std::string{key.begin(), key.end()});
    const auto& bones =
        CharacterGameInstance::bone_data_.at(g_character.action);
    for (auto i = 0; i < index; i++) {
      time += bones[i].delay * speed;
    }
    time += now;
    return time;
  }
  // 没有 afterimage 轨（例如法杖 mace 没有 shoot1）时，不能因此把动作
  // 打成 0 延迟。按 maplegd WeaponAttack.get_hit_ms 的普通（非 pieced）
  // 动作算法，从身体帧时长算出手帧时间：hit = duration - 最后一帧时长。
  auto bones_it = CharacterGameInstance::bone_data_.find(g_character.action);
  if (bones_it == CharacterGameInstance::bone_data_.end() ||
      bones_it->second.empty()) {
    return now;
  }
  uint64_t duration = 0;
  for (const auto& bone : bones_it->second) {
    duration += bone.delay;
  }
  if (duration == 0) {
    return now;
  }
  const uint64_t last_delay =
      static_cast<uint64_t>(bones_it->second.back().delay);
  const uint64_t hit_time = duration > last_delay ? duration - last_delay : 0;
  return now + static_cast<uint64_t>(static_cast<double>(hit_time) * speed);
}

}  // namespace sdlms
