#include "src/client/system/logic/effect_logic_system.h"

#include "src/client/game/game_effect.h"
#include "src/client/game/game_region_skill.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/effect_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/pet_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/ui/option_ui_system.h"
#include "src/client/window/window.h"
#include "src/common/wz/wz_resource.h"

#include <wz/Node.h>
#include <wz/Property.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <flat_map>
#include <optional>
#include <ranges>
#include <string>

namespace sdlms {

namespace {

// affected 节点下的纯数字帧数：affected 里除了 "0".."N" 还可能有 pos/repeat 等
// 配置项，直接 children_count() 会把它们算成帧。
int32_t CountFrameChildren(wz::Node* node) {
  if (node == nullptr) {
    return 0;
  }
  int32_t count = 0;
  for (auto&& [name, nodes] : node->children) {
    (void)nodes;
    if (!name.empty() && name[0] >= u'0' && name[0] <= u'9') {
      ++count;
    }
  }
  return count;
}

int32_t LoadFrameDelay(wz::Node* frame) {
  if (frame == nullptr) {
    return 100;
  }
  auto* delay_node = frame->get_child(u"delay");
  if (delay_node == nullptr || delay_node->type != wz::Type::Int) {
    return 100;
  }
  return static_cast<wz::Property<int32_t>*>(delay_node)->get();
}

// mob skill id -> 对应的 disease 类型（与服务端 RunSkillHit 的映射一致）。
// 095 的 affected 图层挂在状态上：状态结束才移除，动画循环播放。
std::optional<GameDebuff::DebuffType> MobSkillDebuffType(uint32_t id) {
  switch (id) {
    case 120:
      return GameDebuff::DebuffType::kSeal;
    case 121:
      return GameDebuff::DebuffType::kDarkness;
    case 122:
      return GameDebuff::DebuffType::kWeaken;
    case 123:
      return GameDebuff::DebuffType::kDizz;
    case 124:
      return GameDebuff::DebuffType::kCurse;
    case 125:
      return GameDebuff::DebuffType::kPoison;
    case 126:
      return GameDebuff::DebuffType::kSlow;
    default:
      return std::nullopt;
  }
}

// 同一只怪、同一次攻击的多段伤害数字共用同一个竖直基准。
// 怪物在空中下落时，两段伤害之间（120ms）能掉 60~95px，而阶梯只有
// index×30，落点又跟着怪物走 ⇒ 下落量把阶梯吃掉，几个数字叠成一堆。
// 这里在本次攻击第 1 段落地那一刻记下怪物的 y，后面各段仍按 index×30
// 往上排，但不再叠加怪物之后的竖直位移（等价于把这段下落从数字里减掉）。
// 纯客户端表现，不动怪物物理；x 照旧跟随怪物。
//
// “同一次攻击”靠 GameEffect::group 判定：一个 ClientCharacterAttack 包里
// 的伤害线共用一个组号（ServerCharacterInstance::HandleServerAtk 发号），
// 所以一次攻击有多少段、属于谁，包里就写清楚了，不需要任何时间/线号推断。
struct DamageLadder {
  uint32_t group = 0;   // 这条基准属于哪个攻击包
  float base_y = 0.0f;  // 那个包里第 1 段落地那一刻怪物的 y
};

// 按怪物 index 记；组号对不上就是新的一次攻击，直接换掉基准（旧条目原地
// 覆盖，表的大小不超过会话里见过的怪物 index 个数）。
// 用 flat_map（与全仓一致）：只在取到引用后立刻用完，中间不会插入，
// 所以它「插入即失效全部引用」的脾性在这里碰不到。
std::flat_map<uint32_t, DamageLadder> damage_ladders;

}  // namespace

bool EffectLogicSystem::RunMobSkillAffected(GameEffect& g_effect) {
  // 怪物技能给玩家挂 debuff 时受害者头顶的 affected 动画：
  // Skill.wz/MobSkill/<id>.img/level/<lv>/affected/<0..N>
  uint32_t skill_id = 0;
  for (char16_t c : g_effect.id) {
    if (c < u'0' || c > u'9') {
      return true;
    }
    skill_id = skill_id * 10 + static_cast<uint32_t>(c - u'0');
  }
  auto* level = SkillGameInstance::LoadMobSkillLevelNode(skill_id, g_effect.lv);
  if (level == nullptr) {
    return true;
  }
  // 095 CUser::ShowAffectedSkillAni：affected 图层用 Animate(GA_REPEAT)
  // 循环播放，生命期跟着状态走（状态被清掉/到期才移除图层）。
  auto debuff_type = MobSkillDebuffType(skill_id);
  auto* character_pp = std::any_cast<GameCharacter*>(&g_effect.data);
  auto* character = character_pp == nullptr ? nullptr : *character_pp;
  if (!debuff_type.has_value() || character == nullptr ||
      !character->debuffs.contains(*debuff_type)) {
    return true;
  }
  auto* affected = level->get_child(u"affected");
  if (affected == nullptr) {
    return true;
  }
  const int32_t count = CountFrameChildren(affected);
  if (count <= 0) {
    return true;
  }
  auto* frame = affected->get_child(std::to_string(g_effect.index));
  if (frame == nullptr) {
    return true;
  }
  g_effect.time += Window::delta_time_;
  const uint32_t delay =
      static_cast<uint32_t>(std::max<int32_t>(1, LoadFrameDelay(frame)));
  if (g_effect.time >= delay) {
    g_effect.time = 0;
    // 循环播放（095 GA_REPEAT），不是播完就删。
    g_effect.index = (g_effect.index + 1) % static_cast<uint32_t>(count);
  }
  return false;
}

bool EffectLogicSystem::RunDamage(GameEffect& g_effect) {
  bool r = false;
  auto current_time = Window::dt_time_;
  if (g_effect.delay >= current_time) {
    return r;
  }
  if (g_effect.z == false) {
    auto& Mobs = MobGameInstance::data_;
    auto& mob = Mobs.at(g_effect.time).mob;
    // 组号变了 ⇒ 这是另一个攻击包的第一条伤害线，用当前怪物 y 开一条新
    // 基准；同组的其余段沿用基准，不再叠加怪物之后的下落。
    auto& ladder = damage_ladders[g_effect.time];
    if (ladder.group != g_effect.group) {
      ladder.group = g_effect.group;
      ladder.base_y = mob.pos.y;
    }
    g_effect.pos = SDL_FPoint{
        g_effect.pos->x + mob.pos.x,
        g_effect.pos->y + ladder.base_y,
    };
    g_effect.z = true;
    g_effect.time = 0;  // 接下来 time 当伤害数字已显示的毫秒数
  }
  g_effect.time +=
      static_cast<uint32_t>(std::max<int32_t>(0, Window::delta_time_));

  // Options → Damage Skin Effects（graphic/damage 0~5）。套用规则同 maplegd
  // DamageNumber.setup：角色自己的回复（kBlue）与人物 Miss 不套用。
  const auto& damage = std::any_cast<const DamageData&>(g_effect.data);
  int effect = 0;
  if (damage.type != DamageData::DamageColor::kBlue) {
    effect = OptionUiSystem::AppliedValue(
        static_cast<uint8_t>(OptionUiSystem::TabEnum::kGraphic), u"damage");
  }
  effect = std::clamp(effect, 0, 5);
  const bool miss = damage.num == 0;
  const bool dealt =
      damage.type == DamageData::DamageColor::kRed ||
      damage.type == DamageData::DamageColor::kCrit ||
      damage.type == DamageData::DamageColor::kFinalAttack ||
      damage.type == DamageData::DamageColor::kMiss;
  if (miss && !dealt) {
    effect = 0;
  }
  // 火山 / 刀刃（含 Mini）是 600ms 的独立动作；其余仍用原来的数值动画。
  if (effect % 3 != 0 && !miss) {
    return g_effect.time >= 600;
  }

  int32_t a = g_effect.alpha - Window::delta_time_ / 3.5f;
  if (a <= 0) {
    r = true;
  } else {
    g_effect.alpha = a;
  }
  return r;
}

bool EffectLogicSystem::RunEffect(GameEffect& g_effect) {
  bool r = false;
  auto current_time = Window::dt_time_;
  if (g_effect.delay >= current_time) {
    return r;
  }
  g_effect.time += Window::delta_time_;
  // 攻击/受击特效的 id 可能在该 WZ 里根本不存在，或者 lv 是非法枚举；
  // 之前 node 未初始化会直接 node->type 崩溃（攻击闪退）。
  wz::Node* node = nullptr;
  switch ((GameEffect::EffectSubType)g_effect.lv) {
    case GameEffect::EffectSubType::kCharacter: {
      if (WzResource::character_ != nullptr) {
        node = WzResource::character_->find(g_effect.id);
      }
      break;
    }
    case GameEffect::EffectSubType::kEffect: {
      if (WzResource::effect_ != nullptr) {
        node = WzResource::effect_->find(g_effect.id);
      }
      // 组队任务的 clear/wrong 全屏特效在 Map.wz 的 Effect.img 下。
      if (node == nullptr && WzResource::map_ != nullptr &&
          g_effect.id.starts_with(u"Effect.img/")) {
        node = WzResource::map_->find(g_effect.id);
      }
      break;
    }
    case GameEffect::EffectSubType::kItem: {
      if (WzResource::item_ != nullptr) {
        node = WzResource::item_->find(g_effect.id);
      }
      break;
    }
    case GameEffect::EffectSubType::kSkill: {
      if (WzResource::skill_ != nullptr) {
        node = WzResource::skill_->find(g_effect.id);
      }
      break;
    }
    default:
      return true;  // 未知类型，直接结束
  }
  if (node == nullptr) {
    return true;  // 资源缺失：结束这个特效，交给渲染端跳过
  }
  auto index = std::to_string(g_effect.index);
  wz::Node* texture_node = node;
  const bool single_frame = node->type == wz::Type::Canvas;
  if (!single_frame) {
    texture_node = node->get_child(index);
  }
  if (texture_node == nullptr) {
    return true;
  }
  uint32_t delay = 120;
  if (texture_node->get_child(u"delay")) {
    delay =
        static_cast<wz::Property<int32_t>*>(texture_node->get_child(u"delay"))
            ->get();
  }
  if (g_effect.time > delay) {
    if (single_frame) {
      r = true;
    } else {
      g_effect.index += 1;
      g_effect.time = 0;
      if (g_effect.index >= node->children_count()) {
        r = true;
      }
    }
  }
  return r;
}

bool EffectLogicSystem::RunSkillUse(GameEffect& g_effect) {
  bool r = false;
  auto ski_node = SkillGameInstance::LoadSkiNode(g_effect.id);
  if (g_effect.order.has_value()) {
    ski_node =
        ski_node->get_child("effect" + std::to_string(g_effect.order.value()));
  } else {
    ski_node = ski_node->get_child(u"effect");
  }
  auto index = std::to_string(g_effect.index);
  auto texture_node = ski_node->get_child(index);
  auto delay_node = texture_node->get_child(u"delay");
  int32_t delay = 100;
  if (delay_node) {
    delay = static_cast<wz::Property<std::int32_t>*>(delay_node)->get();
  }
  auto g_character = std::any_cast<GameCharacter*>(g_effect.data);
  auto action_type = CharacterLogicSystem::LoadActionType(*g_character);
  float speed = 1;
  switch (action_type) {
    case CharacterLogicSystem::ActionEnum::kAttack:
    case CharacterLogicSystem::ActionEnum::kSkill: {
      speed = CharacterLogicSystem::LoadAttackSpeed(*g_character);
      break;
    }
    default: {
      break;
    }
  }
  g_effect.time += Window::delta_time_ * speed;
  if (g_effect.time >= delay) {
    g_effect.time = 0;
    g_effect.index += 1;
    auto keys = ski_node->children;
    keys.erase(u"z");
    auto count = keys.size();
    r = g_effect.index >= count;
    g_effect.index = g_effect.index % count;
  }
  return r;
}

bool EffectLogicSystem::RunSkillAffected(GameEffect& g_effect) {
  bool r = false;
  auto ski_node = SkillGameInstance::LoadSkiNode(g_effect.id);
  ski_node = ski_node->get_child(u"affected");
  if (ski_node == nullptr) {
    return true;
  }
  auto index = std::to_string(g_effect.index);
  auto texture_node = ski_node->get_child(index);
  auto delay_node = texture_node->get_child(u"delay");
  int32_t delay = 100;
  if (delay_node) {
    delay = static_cast<wz::Property<std::int32_t>*>(delay_node)->get();
  }
  g_effect.time += Window::delta_time_;
  if (g_effect.time >= delay) {
    g_effect.time = 0;
    g_effect.index += 1;
    auto count = ski_node->children_count();
    r = g_effect.index >= count;
    g_effect.index = g_effect.index % count;
  }
  return r;
}

bool EffectLogicSystem::RunSkillHit(GameEffect& g_effect) {
  auto now = Window::dt_time_;
  if (g_effect.delay >= now) {
    return false;
  }
  bool r = false;
  auto ski_node = SkillGameInstance::LoadSkiNode(g_effect.id);
  if (ski_node->find(u"hit/0")) {
    ski_node = ski_node->find(u"hit/0");
  } else {
    ski_node = SkillGameInstance::LoadSkiLevelNode(g_effect.id, g_effect.lv);
    if (ski_node == nullptr) {
      return true;
    }
    ski_node = ski_node->find(u"hit/0");
  }
  if (ski_node == nullptr) {
    return true;
  }
  auto index = std::to_string(g_effect.index);
  auto texture_node = ski_node->get_child(index);
  if (texture_node == nullptr) {
    return true;
  }
  auto delay_node = texture_node->get_child(u"delay");
  int delay = 100;
  if (delay_node) {
    delay = static_cast<wz::Property<int>*>(delay_node)->get();
  }
  g_effect.time += Window::delta_time_;
  if (g_effect.time >= delay) {
    g_effect.time = 0;
    g_effect.index += 1;
    auto count = ski_node->children_count();
    r = g_effect.index >= count;
    g_effect.index = g_effect.index % count;
  }
  return r;
}

bool EffectLogicSystem::RunSkillRegion(GameEffect& g_effect) {
  auto rski = std::any_cast<GameRegionSkill>(&g_effect.data);
  if (rski->end <= Window::dt_time_) {
    return true;
  }
  return false;
}

void EffectLogicSystem::RunAnimate(std::vector<GameEffect>& v) {
  for (auto it = v.begin(); it != v.end();) {
    bool remove = false;
    auto& g_effect = *it;
    switch (g_effect.type) {
      case GameEffect::EffectType::kEffect: {
        remove = RunEffect(g_effect);
        break;
      }
      case GameEffect::EffectType::kSkillUse: {
        remove = RunSkillUse(g_effect);
        break;
      }
      case GameEffect::EffectType::kSkillAffected: {
        remove = RunSkillAffected(g_effect);
        break;
      }
      case GameEffect::EffectType::kMobSkillAffected: {
        remove = RunMobSkillAffected(g_effect);
        break;
      }
      case GameEffect::EffectType::kSkillHit: {
        remove = RunSkillHit(g_effect);
        break;
      }
      case GameEffect::EffectType::kDamage: {
        remove = RunDamage(g_effect);
        break;
      }
      case GameEffect::EffectType::kSkillRegion: {
        remove = RunSkillRegion(g_effect);
        break;
      }
      default: {
        break;
      }
    }

    if (remove) {        // 需要删除
      it = v.erase(it);  // erase 返回下一个有效的迭代器
    } else {
      ++it;  // 只有在不删除时才前进
    }
  }
}

bool EffectLogicSystem::Run() {
  RunAnimate(CharacterGameInstance::self_.effect);
  for (auto& o : CharacterGameInstance::others_ | std::views::values) {
    RunAnimate(o.g_character.effect);
  }
  for (auto& m : MobGameInstance::data_ | std::views::values) {
    RunAnimate(m.mob.effect);
  }
  // 宠物特效（095 CPet::ShowEffect：跟丢拉回的 PetEff warp 等），
  // 与角色特效同一套推进。
  for (auto& pet : PetGameInstance::data_) {
    RunAnimate(pet.effect);
  }
  for (auto& pet : PetGameInstance::others_ | std::views::values) {
    RunAnimate(pet.effect);
  }
  for (auto& de : EffectGameInstance::data_) {
    RunAnimate(de);
  }
  return true;
}

}  // namespace sdlms
