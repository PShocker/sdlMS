#include "src/client/game_instance/skill_game_instance.h"

#include "src/client/game/game_effect.h"
#include "src/client/game/game_gauge.h"
#include "src/client/game/game_debuff.h"
#include "src/client/game_instance/afterimage_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/effect_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/region_skill_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/game_instance/text_game_instance.h"
#include "src/client/game_skill/element_damage.h"
#include "src/client/game_skill/assassin_attack.h"
#include "src/client/game_skill/crossbow_attack.h"
#include "src/client/game_skill/hunter_attack.h"
#include "src/client/game_skill/mp_eater.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/request/client_request.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_mob_instance.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <wz/Node.h>
#include <wz/Property.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <flat_map>
#include <limits>
#include <memory>
#include <random>
#include <string>

namespace sdlms {

namespace {
void ClearPendingWeaponSkillProcs();
}

// 怪物技能 level 节点：Skill.wz/MobSkill/<id>.img/level/<lv>
// （玩家的主动技能在 <job>.img/skill/<id> 下，两种布局不能混用）。
wz::Node* SkillGameInstance::LoadMobSkillLevelNode(uint32_t id, uint8_t lv) {
  static std::flat_map<uint64_t, wz::Node*> cache;
  const uint64_t key = (static_cast<uint64_t>(id) << 8) | lv;
  if (!cache.contains(key)) {
    std::u16string id2;
    for (char c : std::to_string(id)) {
      id2.push_back(static_cast<char16_t>(c));
    }
    std::u16string lv2;
    for (char c : std::to_string(lv)) {
      lv2.push_back(static_cast<char16_t>(c));
    }
    auto* level = WzResource::skill_->find(u"MobSkill/" + id2 + u".img/level");
    cache[key] = level != nullptr ? level->get_child(lv2) : nullptr;
  }
  return cache.at(key);
}

wz::Node* SkillGameInstance::LoadSkiLevelNode(const std::u16string& id,
                                              uint8_t l) {
  auto skill_node = LoadSkiNode(id);
  if (skill_node == nullptr) {
    return nullptr;
  }
  auto* level = skill_node->get_child(u"level");
  if (level == nullptr) {
    return nullptr;
  }
  auto l2 = std::to_string(l);
  return level->get_child(l2);
}

namespace {

// 读节点里的整数（int/long/数字字符串）。返回是否读到。
bool ReadInt(wz::Node* node, const char16_t* key, int32_t* out) {
  if (node == nullptr) {
    return false;
  }
  auto* child = node->get_child(key);
  if (child == nullptr) {
    return false;
  }
  if (child->type == wz::Type::Int) {
    *out = static_cast<wz::Property<int32_t>*>(child)->get();
    return true;
  }
  if (child->type == wz::Type::Long) {
    *out = static_cast<int32_t>(std::clamp<int64_t>(
        static_cast<wz::Property<int64_t>*>(child)->get(), INT32_MIN,
        INT32_MAX));
    return true;
  }
  if (child->type == wz::Type::String) {
    auto text = static_cast<wz::Property<std::u16string>*>(child)->get();
    try {
      *out = std::stoi(std::string{text.begin(), text.end()});
      return true;
    } catch (...) {
      return false;
    }
  }
  return false;
}

}  // namespace

int32_t SkillGameInstance::LoadSkiLevelInt(const std::u16string& id,
                                           uint8_t lv,
                                           const char16_t* key, int32_t def) {
  auto* node = LoadSkiLevelNode(id, lv);
  if (node == nullptr) {
    // maplegd SkillData.get_value：等级越界按 1 级读，避免三转技能在
    // 未加点/等级数据缺失时整条公式落到默认值。
    if (lv != 1) {
      node = LoadSkiLevelNode(id, 1);
    }
    if (node == nullptr) {
      return def;
    }
  }
  int32_t value = 0;
  const bool present = ReadInt(node, key, &value);
  // maplegd SkillData.get_value：level 值为 0（或缺失）时用 top-level
  // "common"。本地三转有不少技能把 attackCount/mobCount/bulletCount 放在
  // common 里（如 2111002/2111003/2211003/4111003/4111004）。
  if ((!present || value == 0) && LoadSkiNode(id) != nullptr) {
    int32_t common_value = 0;
    if (ReadInt(LoadSkiNode(id)->get_child(u"common"), key, &common_value)) {
      value = common_value;
      return value;
    }
  }
  return present ? value : def;
}

int32_t SkillGameInstance::LoadSkiCommonInt(const std::u16string& id,
                                            const char16_t* key,
                                            int32_t def) {
  auto* node = LoadSkiNode(id);
  int32_t value = 0;
  if (node != nullptr && ReadInt(node->get_child(u"common"), key, &value)) {
    return value;
  }
  return def;
}

std::pair<char16_t, char16_t> SkillGameInstance::LoadSkiElements(
    const std::u16string& id) {
  auto* node = LoadSkiNode(id);
  auto read = [node](const char16_t* key) -> char16_t {
    if (node == nullptr) {
      return 0;
    }
    auto* child = node->get_child(key);
    if (child == nullptr || child->type != wz::Type::String) {
      return 0;
    }
    auto text = static_cast<wz::Property<std::u16string>*>(child)->get();
    if (text.empty()) {
      return 0;
    }
    // WZ 里是小写字母；怪物 elemAttr 与旧代码统一用大写。
    char16_t c = text[0];
    if (c >= u'a' && c <= u'z') {
      c = static_cast<char16_t>(c - u'a' + u'A');
    }
    return c;
  };
  return {read(u"elemAttr"), read(u"elemAttr2")};
}

void SkillGameInstance::ApplySkillElement(const std::u16string& id,
                                          CheckMobs& cm) {
  const auto [element, element2] = LoadSkiElements(id);
  if (cm.element == 0) {
    cm.element = element;
  }
  if (cm.element2 == 0) {
    cm.element2 = element2;
  }
}

// Skis() 是各技能文件静态初始化时写入的定义表（use/passive 回调都在里面），
// 不是"当前角色已学技能"列表：进图前只能重置运行时状态，不能 clear，
// 否则整张表被清空，RunSkill 找不到任何 id，所有技能按键都会静默失效。
void SkillGameInstance::ResetRuntime() {
  // std::flat_map 的迭代器解引用是 pair<const Key&, T&>，只能绑到 auto&&。
  for (auto&& [id, ski] : Skis()) {
    ski.cd = 0;
    ski.cd_length = 0;
    ski.start = 0;
    ski.duration = 0;
    ski.destroy = 0;
    ski.lv = 0;
  }
  ClearPendingWeaponSkillProcs();
  current_skill_id_.clear();
}

bool SkillGameInstance::LoadSkillCooldown(const std::u16string& id,
                                          int64_t* left_ms,
                                          int64_t* total_ms) {
  if (left_ms == nullptr || total_ms == nullptr) {
    return false;
  }
  auto& skills = Skis();
  auto it = skills.find(id);
  if (it == skills.end()) {
    return false;
  }
  const auto& ski = it->second;
  const uint64_t now = Window::dt_now_;
  if (ski.cd <= now || ski.cd_length == 0) {
    return false;
  }
  *left_ms = static_cast<int64_t>(ski.cd - now);
  *total_ms = static_cast<int64_t>(ski.cd_length);
  return true;
}

std::u16string SkillGameInstance::LoadSubSkillId(const std::u16string& id) {
  auto* node = LoadSkiNode(id);
  if (node == nullptr) {
    return u"";
  }
  auto* extra = node->get_child(u"extraSkillInfo");
  if (extra == nullptr) {
    return u"";
  }
  auto* first = extra->get_child(u"0");
  if (first == nullptr) {
    return u"";
  }
  auto* skill = first->get_child(u"skill");
  if (skill == nullptr) {
    return u"";
  }
  if (skill->type == wz::Type::Int) {
    const auto value = static_cast<wz::Property<int32_t>*>(skill)->get();
    const auto text = std::to_string(value);
    return std::u16string(text.begin(), text.end());
  }
  if (skill->type == wz::Type::String) {
    return static_cast<wz::Property<std::u16string>*>(skill)->get();
  }
  return u"";
}

namespace {

int64_t PayloadDamageForMob(const fbs::ClientCharacterAttackT& cat,
                            uint32_t mob_index) {  int64_t total = 0;
  for (const auto& attack : cat.payload) {
    if (attack != nullptr && attack->attack != nullptr &&
        attack->mob_index == mob_index) {
      total += static_cast<int64_t>(attack->attack->num);
    }
  }
  return total;
}

}  // namespace

void SkillGameInstance::ApplyDotFromPayload(
    CheckMobs& cm, const fbs::ClientCharacterAttackT& cat, uint64_t delay,
    int dot_percent, int duration_ms, int interval_ms,
    GameDebuff::DebuffType type) {
  if (dot_percent <= 0 || duration_ms <= 0 || interval_ms <= 0) {
    return;
  }
  const int ticks = std::max(1, duration_ms / interval_ms);
  fbs::ClientMobDebuffT cmb;
  cmb.map_id = SceneSystemInstance::map_id_;
  for (auto& mob : cm.data) {
    auto it = MobGameInstance::data_.find(mob.mob.index);
    if (it == MobGameInstance::data_.end() ||
        !MobDebuffAllowed(mob.mob, type)) {
      continue;
    }
    const int64_t total = PayloadDamageForMob(cat, mob.mob.index);
    const int64_t per_tick =
        std::clamp<int64_t>(total * dot_percent / 100 / ticks, 1, 0xFFFF);
    auto md = std::make_unique<fbs::MobDebuffT>();
    md->mob_index = mob.mob.index;
    md->payload = std::make_unique<fbs::StateT>();
    md->payload->val = static_cast<int64_t>(type);
    TagMobDebuff(*md->payload);
    // DoT 结算走 dots 列表；state 只保留表现（val 0 让旧式按 type 的 tick 跳过）。
    md->payload->sub_val = 0;
    md->payload->delay = delay;
    md->payload->time = delay + duration_ms;
    cmb.payload.push_back(std::move(md));

    auto [dot_skill, dot_lv] = CurrentSkillReason();
    auto set = std::make_unique<fbs::MobDotSetT>();
    set->mob_index = mob.mob.index;
    auto dot = std::make_unique<fbs::MobDotT>();
    dot->caster_id = CharacterGameInstance::self_.id;
    dot->skill_id = dot_skill;
    dot->skill_lv = dot_lv;
    dot->damage = per_tick;
    dot->interval_ms = static_cast<uint32_t>(interval_ms);
    dot->ticks = ticks;
    set->dots.push_back(std::move(dot));
    cmb.dots.push_back(std::move(set));
  }
  if (!cmb.payload.empty() || !cmb.dots.empty()) {
    ClientRequest::SendToHost(cmb);
  }
}

SkillBuffStat SkillGameInstance::LoadSkiBuffStat(const std::u16string& id,
                                                 uint8_t lv) {
  SkillBuffStat stat;
  auto node = LoadSkiLevelNode(id, lv);
  if (node == nullptr) {
    return stat;
  }
  // 依次尝试几个名字, 取第一个存在的 int 字段
  auto read = [node](std::initializer_list<const char16_t*> keys) -> int32_t {
    for (auto key : keys) {
      auto* child = node->get_child(key);
      if (child == nullptr) {
        continue;
      }
      if (child->type == wz::Type::Int) {
        return static_cast<wz::Property<int32_t>*>(child)->get();
      }
      if (child->type == wz::Type::Long) {
        return static_cast<int32_t>(std::clamp<int64_t>(
            static_cast<wz::Property<int64_t>*>(child)->get(), INT32_MIN,
            INT32_MAX));
      }
      if (child->type == wz::Type::String) {
        auto text = static_cast<wz::Property<std::u16string>*>(child)->get();
        try {
          return std::stoi(std::string{text.begin(), text.end()});
        } catch (...) {
          return 0;
        }
      }
    }
    return 0;
  };
  stat.hp = read({u"mhp", u"indieMhp"});
  stat.mp = read({u"mmp", u"indieMmp"});
  stat.pad = read({u"indiePad", u"pad"});
  stat.mad = read({u"indieMad", u"mad"});
  stat.acc = read({u"indieAcc", u"acc"});
  stat.eva = read({u"indieEva", u"eva"});
  stat.pdd = read({u"indiePdd", u"pdd", u"wdef"});
  stat.pdd_rate = read({u"indiePddR", u"pddR"});
  stat.mdd = read({u"indieMdd", u"mdd"});
  stat.speed = read({u"indieSpeed", u"speed"});
  stat.jump = read({u"indieJump", u"jump"});
  return stat;
}

wz::Node* SkillGameInstance::LoadSkiNode(uint32_t id) {
  auto tmp = std::format("{:07d}", id);
  std::u16string ski_id{tmp.begin(), tmp.end()};
  return LoadSkiNode(ski_id);
}

wz::Node* SkillGameInstance::LoadSkiNode(const std::string& id) {
  return LoadSkiNode(std::u16string{id.begin(), id.end()});
}

wz::Node* SkillGameInstance::LoadSkiNode(const std::u16string& id) {
  static std::flat_map<std::u16string, wz::Node*> cache;
  if (!cache.contains(id)) {
    auto id2 = id.substr(0, id.length() - 4);
    cache[id] = WzResource::skill_->find(id2 + u".img/skill/" + id);
  }
  return cache.at(id);
}

uint64_t SkillGameInstance::LoadSkiTime(GameCharacter& g_character) {
  uint64_t r = Window::dt_time_;
  if (CharacterGameInstance::bone_data_.contains(g_character.action)) {
    r = AfterimageGameInstance::LoadBeatTime(g_character);
  } else {
    // 组合动作的帧长在 RunAnimate 里同样按攻速缩放（abs(delay)）；
    // 这里的时间戳也按同一比例缩放，否则动画加速后伤害判定会按旧时序。
    const float duration_scale =
        1.0f / CharacterLogicSystem::LoadAttackSpeed(g_character);
    auto& externs =
        CharacterGameInstance::extern_action_.at(g_character.action);
    for (auto e : externs) {
      if (e.delay < 0) {
        r += static_cast<uint64_t>(static_cast<float>(-e.delay) *
                                   duration_scale);
      } else {
        break;
      }
    }
  }
  return r;
}

SDL_FRect SkillGameInstance::LoadR(SDL_FPoint lt, SDL_FPoint rb, SDL_FPoint pos,
                                   bool flip) {
  SDL_FRect rect{
      .x = lt.x,
      .y = lt.y,
      .w = rb.x - lt.x,
      .h = rb.y - lt.y,
  };
  rect.x += pos.x;
  rect.y += pos.y;
  if (flip == 1) {
    rect.x += 2 * (pos.x - rect.x) - rect.w;
  }
  return rect;
}

SkillGameInstance::SkillName SkillGameInstance::LoadSkiName(
    const std::u16string& id) {
  static std::flat_map<std::u16string, SkillName> cache;
  if (!cache.contains(id)) {
    static auto ski_node = WzResource::LoadStringNode(u"Skill.img");
    auto node = ski_node->get_child(id);
    SkillName ski_name;
    // 隐藏技能可能在 Skill.wz 有节点但 String.wz 没有文本；避免 UI 空指针。
    if (node == nullptr) {
      ski_name.name = id;
      cache[id] = ski_name;
      return cache.at(id);
    }
    ski_name.name =
        static_cast<wz::Property<std::u16string>*>(node->get_child(u"name"))
            ->get();
    ski_name.desc = TextGameInstance::LoadRstr(node->get_child(u"desc"));
    auto child = node->get_children();
    child->erase(u"name");
    child->erase(u"desc");
    // WZ 的键是 h1、h2、...、h10；flat_map 按字典序会得到 h1,h10,h2…，
    // 必须按 h 后的数字排序，否则 tooltip 会显示错等级的说明。
    std::flat_map<int, std::u16string> levels;
    for (auto [k, v] : *child) {
      if (k.size() < 2 || k[0] != u'h' || v.empty()) {
        continue;
      }
      try {
        const int index = std::stoi(std::string(k.begin() + 1, k.end()));
        levels[index] =
            static_cast<wz::Property<std::u16string>*>(v[0])->get();
      } catch (...) {
      }
    }
    for (const auto& entry : levels) {
      ski_name.level.push_back(entry.second);
    }
    cache[id] = ski_name;
  }
  return cache.at(id);
}

int SkillGameInstance::LoadSkiMaxLvl(const std::u16string& id) {
  auto ski_name = LoadSkiName(id);
  return ski_name.level.size();
}

bool SkillGameInstance::LoadSkiActive(const std::u16string& id) {
  auto ski_node = LoadSkiNode(id);
  // 095 SKILLENTRY::IsFinalAttack：skillType == 3 为 Final Attack，
  // 由普通攻击自动触发，不能作为主动技能选取。
  if (auto* skill_type = ski_node->get_child(u"skillType");
      skill_type != nullptr && skill_type->type == wz::Type::Int) {
    if (static_cast<wz::Property<int>*>(skill_type)->get() == 3) {
      // Final Attack 由攻击自动触发，不能作为主动技能拖到快捷键。
      return false;
    }
  }
  // 095 info/type == 50 是被动技能（例如 MP Eater）。被动技能即使带有
  // effect 节点也不能被 cursor_hand 选取。
  if (auto* info = ski_node->get_child(u"info")) {
    if (auto* type = info->get_child(u"type"); type != nullptr) {
      int t = -1;
      if (type->type == wz::Type::Int) {
        t = static_cast<wz::Property<int>*>(type)->get();
      } else if (type->type == wz::Type::String) {
        auto text = static_cast<wz::Property<std::u16string>*>(type)->get();
        try {
          t = std::stoi(std::string{text.begin(), text.end()});
        } catch (...) {
        }
      }
      if (t == 50) {
        return false;
      }
    }
  }
  if (ski_node->get_child(u"action")) {
    return true;
  }
  if (ski_node->get_child(u"hit")) {
    return true;
  }
  if (ski_node->get_child(u"effect")) {
    return true;
  }
  if (auto* info = ski_node->get_child(u"info")) {
    if (auto* type = info->get_child(u"type"); type != nullptr) {
      if (type->type == wz::Type::Int) {
        const int t = static_cast<wz::Property<int>*>(type)->get();
        // type 41 是 Teleport 这类没有 action/effect/hit 的移动技能；
        // 2201001 / 2301000 的 WZ 只有 type 41 + casterMove，不能因为
        // 缺少这些节点就被当作不可选取的被动技能。
        if (t == 2 || t == 10 || t == 41) {
          return true;
        }
      } else if (type->type == wz::Type::String) {
        auto text =
            static_cast<wz::Property<std::u16string>*>(type)->get();
        try {
          const int t = std::stoi(std::string{text.begin(), text.end()});
          if (t == 2 || t == 10 || t == 41) {
            return true;
          }
        } catch (...) {
        }
      }
    }
  }
  // 部分攻击技能没有 action/effect/hit/info，只在 level 里给出伤害字段。
  if (auto* level = ski_node->get_child(u"level")) {
    if (auto* first = level->get_child(u"1"); first != nullptr) {
      if (first->get_child(u"damage") || first->get_child(u"hpCon") ||
          first->get_child(u"bulletCount")) {
        return true;
      }
    }
  }
  return false;
}

SDL_FRect SkillGameInstance::LoadSkiR(const std::u16string& id, SDL_FPoint pos,
                                      bool flip) {
  auto ski_lv = JobSkillGameInstance::LoadSkiLevel(id);
  auto ski_node = LoadSkiLevelNode(id, ski_lv);
  if (ski_node == nullptr) {
    return {0, 0, 0, 0};
  }
  if (ski_node->get_child(u"lt")) {
    auto lt = WzResource::LoadFpoint(ski_node->get_child(u"lt"));
    auto rb = WzResource::LoadFpoint(ski_node->get_child(u"rb"));
    auto g_r = SkillGameInstance::LoadR(lt, rb, pos, flip);
    return g_r;
  }
  if (ski_node->get_child(u"range")) {
    auto range =
        static_cast<wz::Property<int>*>(ski_node->get_child(u"range"))->get();
    SDL_FPoint lt = {static_cast<float>(-range), -100};
    SDL_FPoint rb = {0, 0};
    auto g_r = SkillGameInstance::LoadR(lt, rb, pos, flip);
    return g_r;
  }
  // mag
  if (id.starts_with(u"2")) {
    SDL_FPoint lt = {-300, -90};
    SDL_FPoint rb = {-25, 10};
    auto g_r = SkillGameInstance::LoadR(lt, rb, pos, flip);
    return g_r;
  }
  // afterimage
  auto& sf = CharacterGameInstance::self_;
  auto g_r = AfterimageGameInstance::LoadRect(sf);
  if (g_r.has_value()) {
    return g_r.value();
  }
  return {0, 0, 0, 0};
}

SDL_FRect SkillGameInstance::LoadSkiR(const std::u16string& id) {
  auto& sf = CharacterGameInstance::self_;
  return LoadSkiR(id, sf.pos, sf.flip);
}

int SkillGameInstance::LoadSkiBallNum(const std::u16string& id, uint8_t lv) {
  return LoadSkiLevelInt(id, lv, u"bulletCount", 0);
}

int SkillGameInstance::LoadSkiMobCount(const std::u16string& id, uint8_t lv) {
  // maplegd SkillData.get_mob_count：1..15。
  return std::clamp(LoadSkiLevelInt(id, lv, u"mobCount", 1), 1, 15);
}

int SkillGameInstance::LoadSkiAtkCount(const std::u16string& id, uint8_t lv) {
  // maplegd SkillData.get_attack_count：至少 1。
  return std::max(1, LoadSkiLevelInt(id, lv, u"attackCount", 1));
}

int SkillGameInstance::LoadSkiBulletConsume(const std::u16string& id,
                                            uint8_t lv) {
  // maplegd find_bullet：bulletConsume 缺失或 <=0 时回退 bulletCount，
  // 二者都没有才按 1。Lucky Seven 等只写 bulletCount 的技能因此需要 2 发。
  int count = LoadSkiLevelInt(id, lv, u"bulletConsume", 0);
  if (count <= 0) {
    count = LoadSkiBallNum(id, lv);
  }
  return std::max(1, count);
}

bool SkillGameInstance::ClawMasteryRetrieves(const std::u16string& item_id) {
  // maplegd ServerPassives.retrieves_stars：飞镖物品(207xxxx) + 爪；
  // 已学 4100000 时按 prop 单次判定。调用方每次射击只调用一次。
  if (EquipGameInstance::LoadWeaponType(CharacterGameInstance::self_) !=
      EquipGameInstance::WeaponType::kClaw) {
    return false;
  }
  if (!item_id.starts_with(u"0207")) {
    return false;
  }
  const int raw_level =
      static_cast<int>(JobSkillGameInstance::LoadSkiLevel(u"4100000"));
  if (raw_level <= 0) {
    return false;
  }
  const int level = std::clamp(raw_level, 1, 20);
  const int prop =
      std::clamp(LoadSkiLevelInt(u"4100000", static_cast<uint8_t>(level),
                                 u"prop", 0),
                 0, 100);
  if (prop <= 0) {
    return false;
  }
  std::uniform_int_distribution<int> roll(0, 99);
  return roll(RandomGameInstance::gen_) < prop;
}

bool SkillGameInstance::HasAmmo(const std::u16string& id, int lv) {
  // 3101003/3201003 无形箭：不消耗箭矢，也不需要装备箭矢
  //（h1「Attack without using up any arrows」；maplegd find_bullet 在 Soul
  // Arrow 下直接返回空弹药，用技能自己的 ball 当替身）。
  if (std::ranges::any_of(ski_, [](const GameSkill& s) {
        return s.id == u"3101003" || s.id == u"3201003";
      })) {
    return true;
  }
  auto ball = PackageGameInstance::LoadActiveBall();
  if (ball == nullptr) {
    return false;
  }
  int count =
      LoadSkiBulletConsume(id, static_cast<uint8_t>(std::max(1, lv)));
  // 4111001 Shadow Partner：所有攻击消耗的飞镖数量翻倍（描述）。
  if (std::ranges::any_of(ski_,
                          [](const GameSkill& s) {
                            return s.id == u"4111001";
                          })) {
    count *= 2;
  }
  return ItemGameInstance::LoadItemNum(*ball) >= count;
}

bool SkillGameInstance::ConsumeAmmo(const std::u16string& id, int lv) {
  // 无形箭的判定必须在“有没有装备箭矢”之前：无箭时也要能放技能。
  if (std::ranges::any_of(ski_, [](const GameSkill& s) {
        return s.id == u"3101003" || s.id == u"3201003";
      })) {
    return true;
  }
  auto ball = PackageGameInstance::LoadActiveBall();
  if (ball == nullptr) {
    return false;
  }
  int count =
      LoadSkiBulletConsume(id, static_cast<uint8_t>(std::max(1, lv)));
  if (std::ranges::any_of(ski_,
                          [](const GameSkill& s) {
                            return s.id == u"4111001";
                          })) {
    count *= 2;
  }
  if (ItemGameInstance::LoadItemNum(*ball) < count) {
    return false;
  }
  // 成功回收时整发都不扣（不是扣完再加回）。
  if (ClawMasteryRetrieves((*ball)->id)) {
    return true;
  }
  ItemGameInstance::DecItemNum(*ball, count);
  return true;
}

int SkillGameInstance::LoadSkiMpCost(const std::u16string& id, uint8_t lv) {
  if (lv == 0) {
    return 0;
  }
  auto ski_node = LoadSkiLevelNode(id, lv);
  if (ski_node == nullptr) {
    return 0;
  }
  for (const char16_t* key : {u"mpCon", u"mp"}) {
    auto* node = ski_node->get_child(key);
    if (node == nullptr) {
      continue;
    }
    if (node->type == wz::Type::Int) {
      return std::max(0, static_cast<wz::Property<int>*>(node)->get());
    }
    if (node->type == wz::Type::String) {
      auto text =
          static_cast<wz::Property<std::u16string>*>(node)->get();
      try {
        return std::max(
            0, std::stoi(std::string(text.begin(), text.end())));
      } catch (...) {
        return 0;
      }
    }
  }
  return 0;
}

int SkillGameInstance::LoadSkiCooldown(const std::u16string& id,
                                       uint8_t lv) {
  if (lv == 0) {
    return 0;
  }
  // maplegd SkillData.get_value：cooltimeMS，缺省为 1000 × cooltime。
  // 返回毫秒；RunSkill 直接加到 Window::dt_now_。
  const int ms = LoadSkiLevelInt(id, lv, u"cooltimeMS", 0);
  if (ms > 0) {
    return ms;
  }
  const int seconds = LoadSkiLevelInt(id, lv, u"cooltime", 0);
  return std::max(0, seconds) * 1000;
}

std::vector<int> SkillGameInstance::LoadSkiProcessTypes(
    const std::u16string& id) {
  std::vector<int> r;
  auto* node = LoadSkiNode(id);
  if (node == nullptr) {
    return r;
  }
  // maplegd SkillData.get_process_types：properties["processtype"] 加上
  // additional_process 里的所有值（都在 skill/<id>/ 这一层）。
  if (auto* pt = node->get_child(u"processtype");
      pt != nullptr && pt->type == wz::Type::Int) {
    r.push_back(static_cast<wz::Property<int32_t>*>(pt)->get());
  }
  if (auto* ap = node->get_child(u"additional_process");
      ap != nullptr && ap->get_children() != nullptr) {
    for (const auto& [k, v] : *ap->get_children()) {
      if (!v.empty() && v[0] != nullptr && v[0]->type == wz::Type::Int) {
        r.push_back(static_cast<wz::Property<int32_t>*>(v[0])->get());
      }
    }
  }
  return r;
}

std::vector<int> SkillGameInstance::LoadSkiWeapons(const std::u16string& id) {
  static std::flat_map<std::u16string, std::vector<int>> cache;
  if (auto it = cache.find(id); it != cache.end()) {
    return it->second;
  }
  std::vector<int> r;
  auto* node = LoadSkiNode(id);
  if (node != nullptr) {
    // maplegd SkillData.MAX_WEAPON_KEYS：weapon、weapon2 … weapon19。
    for (int i = 1; i <= 19; ++i) {
      std::u16string key = u"weapon";
      if (i > 1) {
        const auto suffix = std::to_string(i);
        key.append(suffix.begin(), suffix.end());
      }
      int32_t v = 0;
      if (ReadInt(node, key.c_str(), &v)) {
        r.push_back(v);
      }
    }
  }
  cache[id] = r;
  return r;
}

bool SkillGameInstance::SkillFitsWeapon(const std::u16string& id,
                                        int weapon_type) {
  const auto weapons = LoadSkiWeapons(id);
  if (weapons.empty()) {
    return true;
  }
  return std::ranges::find(weapons, weapon_type) != weapons.end();
}

bool SkillGameInstance::SkiNeedsWeapon(const std::u16string& id) {
  const auto processes = LoadSkiProcessTypes(id);
  // maplegd get_attack_kind 先判 MAGIC_PROCESSES(2/116)：法术即使还带
  // 48/119 等附加 process，仍是魔法技能（Action 由技能自己的 action 列表
  // 指定，不需要武器），空手也应放行。
  for (const int process : processes) {
    if (process == 2 || process == 116) {
      return false;
    }
  }
  for (const int process : processes) {
    // 1 方框近战、108 挥击/突刺、115 射击、117/119/134 射击变体、
    // 118 近战延伸、48 伤害交给子技能、110 Final Attack：都要武器。
    // 完全没有 processtype 的技能（治疗、buff、蜗牛投掷术这类魔法小子弹）
    // 也不算——maplegd 的 get_attack_kind 也是这么分的。
    if (process == 1 || process == 108 || process == 115 || process == 117 ||
        process == 118 || process == 119 || process == 134 || process == 48 ||
        process == 110) {
      return true;
    }
  }
  return false;
}

uint64_t SkillGameInstance::LoadSkiReuseDelay(const std::u16string& id,
                                              int level) {
  // maplegd SkillData.get_reuse_delay（CW get_skill_reuse_delay 0x140990B90）。
  if (id == u"2301001") {
    // Heal 没有 reuse 间隔。
    return 0;
  }
  if (id == u"2101001" || id == u"2201001" || id == u"2301000") {
    // maplegd：Teleport 没有 reuse 间隔，只有 teleport lockout（现按需求为 500ms）
    //（在 CharacterLogicSystem::IsTeleportLocked / StartTeleportLockout
    // 里按 maplegd PlayerMobility.is_teleport_locked 统一处理）。
    return 0;
  }
  const int cooltime = LoadSkiCooldown(
      id, static_cast<uint8_t>(std::clamp(level, 0, 255)));
  if (cooltime > 0) {
    return static_cast<uint64_t>(std::max(cooltime - 300, 120));
  }
  if (id == u"1111005" || id == u"1211005" || id == u"4001001") {
    return 1000;
  }
  if (id == u"1101005" || id == u"1201005" || id == u"1301005") {
    return 1700;
  }
  const auto processes = LoadSkiProcessTypes(id);
  for (const int process : processes) {
    if (process == 6 || process == 17 || process == 113) {
      return 600;
    }
  }
  for (const int process : processes) {
    if (process == 27) {
      return 120;
    }
  }
  return 300;
}

bool SkillGameInstance::IsKeydownSkill(const std::u16string& id, uint8_t lv) {
  // 095 CheckConsumeForActiveSkill：咏唱（keydown）技能 MP 消耗为 0。
  // Skill.wz level/<lv>/keydown 存在且非零即为咏唱技能。
  auto ski_node = LoadSkiLevelNode(id, lv);
  if (ski_node == nullptr) {
    return false;
  }
  auto* node = ski_node->get_child(u"keydown");
  if (node == nullptr) {
    return false;
  }
  if (node->type == wz::Type::Int) {
    return static_cast<wz::Property<int32_t>*>(node)->get() != 0;
  }
  if (node->type == wz::Type::String) {
    auto text = static_cast<wz::Property<std::u16string>*>(node)->get();
    try {
      return std::stoi(std::string(text.begin(), text.end())) != 0;
    } catch (...) {
      return false;
    }
  }
  return false;
}

bool SkillGameInstance::IsInfinityActive() {
  // 095 CheckConsumeForActiveSkill：Infinity buff（priest 2311000）激活时
  // MP 消耗为 0。检查 ski_ 中是否有该技能的 buff 条目。
  const std::u16string infinity_id = u"2311000";
  return std::ranges::any_of(ski_, [&](const GameSkill& s) {
    return s.id == infinity_id;
  });
}

void SkillGameInstance::ReportMisses(const CheckMobs& cm, SDL_FPoint pos,
                                     uint64_t delay) {
  if (cm.miss.empty()) {
    return;
  }
  // miss 单独发一个攻击包（num = 0，type = kMiss）：服务端按 hit_time 结算，
  // 只拉仇恨、不扣血（RunHitting 的 miss 分支），远端也只飘 MISS。
  fbs::ClientCharacterAttackT cat;
  for (const auto& miss : cm.miss) {
    fbs::CharacterAttackT ct;
    ct.mob_index = miss.mob.index;
    ct.attack = std::make_unique<fbs::AttackT>();
    ct.attack->num = 0;
    ct.attack->type = static_cast<uint8_t>(DamageData::DamageColor::kMiss);
    ct.attack->delay = delay + miss.delay;
    ct.attack->x = miss.x;
    ct.attack->y = miss.y;
    ct.left = pos.x < miss.mob.pos.x;
    cat.payload.push_back(
        std::make_unique<fbs::CharacterAttackT>(std::move(ct)));
  }
  ClientRequest::SendToHost(cat);
}

void SkillGameInstance::HandleMisses(const CheckMobs& cm, SDL_FPoint pos,
                                     uint64_t delay) {
  if (cm.miss.empty()) {
    return;
  }
  ReportMisses(cm, pos, delay);
}

// 偷窃（4211003，侠盗）：攻击命中时按 WZ prop 掉落金币。
void TriggerPickpocket() {
  const bool active =
      std::ranges::any_of(SkillGameInstance::ski_, [](const GameSkill& s) {
        return s.id == u"4211003";
      });
  if (!active) {
    return;
  }
  const int lv = JobSkillGameInstance::LoadSkiLevel(u"4211003");
  if (lv <= 0) {
    return;
  }
  const int prop = std::clamp(
      SkillGameInstance::LoadSkiLevelInt(u"4211003", static_cast<uint8_t>(lv),
                                         u"prop", 40),
      0, 100);
  std::uniform_int_distribution<int> roll(0, 99);
  if (roll(RandomGameInstance::gen_) >= prop) {
    return;
  }
  const int base = std::max(
      1, SkillGameInstance::LoadSkiLevelInt(u"4211003",
                                            static_cast<uint8_t>(lv), u"y", 10));
  std::uniform_int_distribution<int> amount(base / 2, base * 2);
  PackageGameInstance::AddMeso(static_cast<uint32_t>(std::max(1, amount(
      RandomGameInstance::gen_))));
}

// 致命打击（3110000 游侠 / 3210000 狙击手，被动）：弓箭手攻击时按 WZ prop
// 追加一次 damage% 的伤害。本地没有"被动触发攻击"的统一钩子，这里挂在
// CreateAttackPayload 上，对所有弓/弩攻击生效。
void TriggerMortalBlow(CheckMobs& cm) {
  const auto& job = CharacterGameInstance::self_.job;
  const bool ranger = JobSkillGameInstance::IsSameJobLine(job, u"310");
  const bool sniper = JobSkillGameInstance::IsSameJobLine(job, u"320");
  if (!ranger && !sniper) {
    return;
  }
  const std::u16string id = ranger ? u"3110000" : u"3210000";
  const int lv = JobSkillGameInstance::LoadSkiLevel(id);
  if (lv <= 0) {
    return;
  }
  const int prop = std::clamp(
      SkillGameInstance::LoadSkiLevelInt(id, static_cast<uint8_t>(lv), u"prop",
                                         50),
      0, 100);
  std::uniform_int_distribution<int> roll(0, 99);
  if (roll(RandomGameInstance::gen_) >= prop) {
    return;
  }
  const int damage = std::max(
      1, SkillGameInstance::LoadSkiLevelInt(id, static_cast<uint8_t>(lv),
                                           u"damage", 120));
  for (auto& mob : cm.data) {
    if (!mob.hits.empty()) {
      mob.hits.push_back(damage);
    }
  }
}

// 战士蓄力（1211001 火 / 1211002 冰 / 1211003 雷）：当前攻击附带元素。
char16_t ChargeElement() {
  for (const auto& s : SkillGameInstance::ski_) {
    if (s.id == u"1211001") {
      return u'F';
    }
    if (s.id == u"1211002") {
      return u'I';
    }
    if (s.id == u"1211003") {
      return u'L';
    }
  }
  return 0;
}

// 按怪物 elemAttr 缩放伤害百分比（弱点 1.5 / 抗性 0.5 / 免疫 0）。
// 双属性技能（2111003/2211003）取两个元素倍率的平均（maplegd 规则）。
void ApplyElementToHits(CheckMobs& cm) {
  const char16_t element = cm.element != 0 ? cm.element : ChargeElement();
  const char16_t element2 = cm.element2;
  if (element == 0 && element2 == 0) {
    return;
  }
  for (auto& mob : cm.data) {
    const double mult = ElementMultiplier(mob.mob, element, element2);
    if (mult == 1.0) {
      continue;
    }
    for (auto& hit : mob.hits) {
      hit = static_cast<int64_t>(
          std::llround(static_cast<double>(hit) * mult));
    }
  }
}

void SkillGameInstance::ApplyFlatDot(CheckMobs& cm, uint64_t delay,
                                     int64_t per_tick, int duration_ms,
                                     int interval_ms,
                                     GameDebuff::DebuffType type) {
  if (per_tick <= 0 || duration_ms <= 0 || interval_ms <= 0) {
    return;
  }
  fbs::ClientMobDebuffT cmb;
  cmb.map_id = SceneSystemInstance::map_id_;
  for (auto& mob : cm.data) {
    auto it = MobGameInstance::data_.find(mob.mob.index);
    if (it == MobGameInstance::data_.end() ||
        !MobDebuffAllowed(mob.mob, type)) {
      continue;
    }
    auto md = std::make_unique<fbs::MobDebuffT>();
    md->mob_index = mob.mob.index;
    md->payload = std::make_unique<fbs::StateT>();
    md->payload->val = static_cast<int64_t>(type);
    TagMobDebuff(*md->payload);
    // DoT 结算走 dots 列表；state 只保留表现。
    md->payload->sub_val = 0;
    md->payload->delay = delay;
    md->payload->time = delay + duration_ms;
    cmb.payload.push_back(std::move(md));

    auto [dot_skill, dot_lv] = CurrentSkillReason();
    auto set = std::make_unique<fbs::MobDotSetT>();
    set->mob_index = mob.mob.index;
    auto dot = std::make_unique<fbs::MobDotT>();
    dot->caster_id = CharacterGameInstance::self_.id;
    dot->skill_id = dot_skill;
    dot->skill_lv = dot_lv;
    dot->damage = std::clamp<int64_t>(per_tick, 1, 1000000000);
    dot->interval_ms = static_cast<uint32_t>(interval_ms);
    dot->ticks = std::max(1, duration_ms / interval_ms);
    set->dots.push_back(std::move(dot));
    cmb.dots.push_back(std::move(set));
  }
  if (!cmb.payload.empty() || !cmb.dots.empty()) {
    ClientRequest::SendToHost(cmb);
  }
}

void SkillGameInstance::ApplyDotPerMob(CheckMobs& cm, uint64_t delay,
                                       const std::vector<int64_t>& per_tick,
                                       int duration_ms, int interval_ms,
                                       uint32_t skill_id, uint8_t skill_lv,
                                       GameDebuff::DebuffType type) {
  if (duration_ms <= 0 || interval_ms <= 0) {
    return;
  }
  const int ticks = std::max(1, duration_ms / interval_ms);
  fbs::ClientMobDebuffT cmb;
  cmb.map_id = SceneSystemInstance::map_id_;
  for (size_t i = 0; i < cm.data.size(); ++i) {
    const int64_t tick = i < per_tick.size() ? per_tick[i] : 0;
    if (tick <= 0) {
      continue;
    }
    auto& mob = cm.data[i];
    auto it = MobGameInstance::data_.find(mob.mob.index);
    if (it == MobGameInstance::data_.end() ||
        !MobDebuffAllowed(mob.mob, type)) {
      continue;
    }
    auto md = std::make_unique<fbs::MobDebuffT>();
    md->mob_index = mob.mob.index;
    md->payload = std::make_unique<fbs::StateT>();
    md->payload->val = static_cast<int64_t>(type);
    // 归属技能显式指定（maplegd 的 reason 就是技能的 id）：axe 流血挂在
    // 普通攻击上时没有"正在释放的技能"，走 CurrentSkillReason 会得到 0。
    if (skill_id != 0) {
      md->payload->src_skill = skill_id;
      md->payload->src_lv = skill_lv;
    } else {
      TagMobDebuff(*md->payload);
    }
    // DoT 结算走 dots 列表；state 只保留表现。
    md->payload->sub_val = 0;
    md->payload->delay = delay;
    md->payload->time = delay + duration_ms;
    cmb.payload.push_back(std::move(md));

    auto set = std::make_unique<fbs::MobDotSetT>();
    set->mob_index = mob.mob.index;
    auto dot = std::make_unique<fbs::MobDotT>();
    dot->caster_id = CharacterGameInstance::self_.id;
    if (skill_id != 0) {
      dot->skill_id = skill_id;
      dot->skill_lv = skill_lv;
    } else {
      auto [dot_skill, dot_lv] = CurrentSkillReason();
      dot->skill_id = dot_skill;
      dot->skill_lv = dot_lv;
    }
    dot->damage = std::clamp<int64_t>(tick, 1, 1000000000);
    dot->interval_ms = static_cast<uint32_t>(interval_ms);
    dot->ticks = ticks;
    set->dots.push_back(std::move(dot));
    cmb.dots.push_back(std::move(set));
  }
  if (!cmb.payload.empty() || !cmb.dots.empty()) {
    ClientRequest::SendToHost(cmb);
  }
}

void SkillGameInstance::ApplyMobDebuff(GameDebuff::DebuffType type,
                                       CheckMobs& cm, uint64_t delay,
                                       uint64_t duration, int64_t sub_val) {
  fbs::ClientMobDebuffT cmb;
  cmb.map_id = SceneSystemInstance::map_id_;
  for (auto& mob : cm.data) {
    auto it = MobGameInstance::data_.find(mob.mob.index);
    if (it == MobGameInstance::data_.end() ||
        !MobDebuffAllowed(mob.mob, type)) {
      continue;
    }
    auto md = std::make_unique<fbs::MobDebuffT>();
    md->mob_index = mob.mob.index;
    md->payload = std::make_unique<fbs::StateT>();
    md->payload->val = static_cast<int64_t>(type);
    TagMobDebuff(*md->payload);
    md->payload->sub_val = sub_val;
    md->payload->delay = delay;
    md->payload->time = delay + duration;
    cmb.payload.push_back(std::move(md));
  }
  if (!cmb.payload.empty()) {
    ClientRequest::SendToHost(cmb);
  }
}

bool SkillGameInstance::MobDebuffAllowed(const GameMob& mob,
                                         GameDebuff::DebuffType type) {
  // maplegd MobDebuffs.apply：技能元素被怪物抵抗/免疫时，整个 debuff 不生效
  //（元素崩溃 1211004 会把火/冰/雷变成中性，因此仍可命中）。
  if (!current_skill_id_.empty()) {
    auto [element, element2] = LoadSkiElements(current_skill_id_);
    if (element != 0 && ElementMultiplier(mob, element, element2) < 1.0) {
      return false;
    }
  }
  // maplegd MobDebuffs.BOSS_IGNORED（stun / slow）+ 所有 DoT 不上 boss；
  // Freeze 是 095 的同类控制，按同一规则处理。
  switch (type) {
    case GameDebuff::DebuffType::kDizz:
    case GameDebuff::DebuffType::kSlow:
    case GameDebuff::DebuffType::kFreeze:
    case GameDebuff::DebuffType::kBurn:
    case GameDebuff::DebuffType::kPoison:
      break;
    default:
      return true;
  }
  return !IsBossMob(mob);
}

bool SkillGameInstance::IsBossMob(const GameMob& mob) {
  // maplegd MobData.is_boss：模板 info/boss 非 0。
  auto* info = MobGameInstance::LoadMobInfo(mob.id);
  if (info == nullptr) {
    return false;
  }
  auto* boss = info->get_child(u"boss");
  return boss != nullptr && boss->type == wz::Type::Int &&
         static_cast<wz::Property<int32_t>*>(boss)->get() != 0;
}

bool SkillGameInstance::SkiAlwaysHits(const std::u16string& id) {
  // maplegd SkillData.ALWAYS_HIT_PROCESS = 128："Always hits: no hit roll,
  // bosses too (Threaten, Slow, the damageless debuffs)"。本地 1201004
  // Threaten 的 additional_process 里就有这个 128。
  for (const int process : LoadSkiProcessTypes(id)) {
    if (process == 128) {
      return true;
    }
  }
  return false;
}

bool SkillGameInstance::IsComboActive() {
  return std::ranges::any_of(ski_, [](const GameSkill& s) {
    return s.id == u"1111000";
  });
}

void SkillGameInstance::TagMobDebuff(fbs::StateT& st) {
  auto [skill_id, level] = CurrentSkillReason();
  if (skill_id != 0) {
    st.src_skill = skill_id;
    st.src_lv = level;
  }
}

std::pair<uint32_t, uint8_t> SkillGameInstance::CurrentSkillReason() {
  if (current_skill_id_.empty()) {
    return {0, 0};
  }
  uint32_t skill_id = 0;
  for (char16_t c : current_skill_id_) {
    if (c < u'0' || c > u'9') {
      return {0, 0};
    }
    skill_id = skill_id * 10 + static_cast<uint32_t>(c - u'0');
  }
  if (skill_id == 0) {
    return {0, 0};
  }
  const int level = JobSkillGameInstance::LoadSkiLevel(current_skill_id_);
  return {skill_id, static_cast<uint8_t>(std::clamp(level, 0, 255))};
}

void SkillGameInstance::AddMobDot(fbs::ClientMobDebuffT& cmb,
                                  uint32_t mob_index, int64_t per_tick,
                                  uint32_t interval_ms, int32_t ticks) {
  if (per_tick <= 0 || interval_ms == 0 || ticks <= 0) {
    return;
  }
  auto [skill_id, skill_lv] = CurrentSkillReason();
  auto set = std::make_unique<fbs::MobDotSetT>();
  set->mob_index = mob_index;
  auto dot = std::make_unique<fbs::MobDotT>();
  dot->caster_id = CharacterGameInstance::self_.id;
  dot->skill_id = skill_id;
  dot->skill_lv = skill_lv;
  dot->damage = per_tick;
  dot->interval_ms = interval_ms;
  dot->ticks = ticks;
  set->dots.push_back(std::move(dot));
  cmb.dots.push_back(std::move(set));
}

void SkillGameInstance::AddCombo(int amount) {
  if (amount <= 0 || !IsComboActive()) {
    return;
  }
  if (combo_max_ <= 0) {
    const int lv = JobSkillGameInstance::LoadSkiLevel(u"1111000");
    combo_max_ = std::max(
        1, LoadSkiLevelInt(u"1111000", static_cast<uint8_t>(std::max(1, lv)),
                           u"y", 3));
  }
  const int before = combo_count_;
  combo_count_ = std::clamp(combo_count_ + amount, 0, combo_max_);
  if (combo_count_ != before) {
    CharacterStatGameInstance::Update();
  }
}

void SkillGameInstance::ResetCombo() {
  if (combo_count_ == 0) {
    return;
  }
  combo_count_ = 0;
  CharacterStatGameInstance::Update();
}

fbs::ClientCharacterAttackT SkillGameInstance::CreateAttackPayload(
    CheckMobs& cm, SDL_FPoint pos, uint64_t delay, uint32_t interval,
    std::string effect, std::string sound, float knockback) {
  fbs::ClientCharacterAttackT attack_payload;
  attack_payload.mastery = static_cast<uint8_t>(
      std::clamp<int64_t>(CharacterStatGameInstance::GetSkiPro(), 0, 10));
  // 1111000 连击：不消耗连击的攻击（普通攻击/其它技能）累积 1 点；
  // Panic/Coma/Shout 由各自技能处理。
  if (current_skill_id_ != u"1111001" && current_skill_id_ != u"1111002" &&
      current_skill_id_ != u"1111003") {
    AddCombo(1);
  }
  // 技能自身的 elemAttr/elemAttr2：只补未指定项，蓄力等显式元素优先。
  if (!current_skill_id_.empty()) {
    ApplySkillElement(current_skill_id_, cm);
  }
  // maplegd DamageFormulas.roll_attack / roll_magic：命中按每条伤害线独立掷骰，
  // 不是整次攻击只 roll 一次。选怪阶段现在只按几何选出目标，这里为每条线
  // 各掷一次；没命中的线照样占一行并输出 Miss。
  // raw_damage（固定伤害）和 base_damage（Heal）不掷命中；always-hit 技能全中。
  const bool always_hit_skill =
      !current_skill_id_.empty() && SkiAlwaysHits(current_skill_id_);
  std::vector<std::vector<uint8_t>> line_hits(cm.data.size());
  auto roll_line_hits = [&](size_t m) {
    auto& mob = cm.data[m];
    auto& out = line_hits[m];
    const size_t line_count = std::max<size_t>(1, mob.hits.size());
    const size_t already_rolled = out.size();
    if (out.size() < line_count) {
      out.resize(line_count, 1);
    }
    if (always_hit_skill || mob.raw_damage || mob.base_damage > 0.0) {
      for (size_t n = already_rolled; n < line_count; ++n) {
        out[n] = 1;
      }
      return;
    }
    const uint32_t chance = CharacterLogicSystem::AttackHitChance(
        CharacterGameInstance::self_, mob.mob);
    std::uniform_int_distribution<uint32_t> hit_roll(0, 99);
    for (size_t n = already_rolled; n < line_count; ++n) {
      out[n] = hit_roll(RandomGameInstance::gen_) < chance ? 1 : 0;
    }
  };
  for (size_t m = 0; m < cm.data.size(); ++m) {
    roll_line_hits(m);
  }
  auto has_any_hit = [&line_hits]() {
    return std::ranges::any_of(line_hits, [](const auto& v) {
      return std::ranges::any_of(v, [](uint8_t hit) { return hit != 0; });
    });
  };
  bool any_hit = has_any_hit();
  // 魔法攻击命中时统一触发 MP Eater（普通攻击的 hits 为空，不触发）。
  if (any_hit && (JobSkillGameInstance::IsSameJobLine(
                      CharacterGameInstance::self_.job, u"210") ||
                  JobSkillGameInstance::IsSameJobLine(
                      CharacterGameInstance::self_.job, u"220") ||
                  JobSkillGameInstance::IsSameJobLine(
                      CharacterGameInstance::self_.job, u"230"))) {
    for (auto& mob : cm.data) {
      if (!mob.hits.empty()) {
        TriggerMpEater(cm);
        break;
      }
    }
  }
  // 偷窃（4211003）：有实际命中时按概率掉落金币。
  if (any_hit) {
    for (const auto& mob : cm.data) {
      if (!mob.hits.empty()) {
        TriggerPickpocket();
        // 致命打击（3110000/3210000）：弓/弩攻击按概率追加一次伤害。
        // 它会追加伤害线，追加的线也要各自再 roll 命中。
        TriggerMortalBlow(cm);
        break;
      }
    }
    for (size_t m = 0; m < cm.data.size(); ++m) {
      roll_line_hits(m);
    }
    any_hit = has_any_hit();
  }
  // 元素属性：蓄力状态下按怪物 elemAttr 缩放伤害百分比。
  ApplyElementToHits(cm);
  // 4111001 Shadow Partner：影分身按 x% 追加一条伤害线（maplegd 未建模，
  // 这里按 095 的"额外 10%..40% 伤害"处理；基础攻击路径另见 RunAttack）。
  int shadow_partner_percent = 0;
  for (const auto& buff : ski_) {
    if (buff.id == u"4111001" && buff.lv > 0) {
      shadow_partner_percent =
          std::max(0, LoadSkiLevelInt(u"4111001", buff.lv, u"x", 0));
      break;
    }
  }
  // miss 也要上报服务端（拉仇恨）并显示；处理完清空，后续再建弹道/攻击包
  // 时不会重复上报同一批 miss。
  HandleMisses(cm, pos, delay);
  cm.miss.clear();
  auto& Mobs = cm.data;
  bool any_critical = false;
  // 3200001 Amazon's Judgement：maplegd 服务端按“每只怪每次攻击”最多触发
  // 一次（任意一条暴击线），且目标被这一招击杀时不再套减速。
  std::vector<size_t> crossbow_amazon_mobs;
  for (int m = 0; m < Mobs.size(); m++) {
    auto& mob = Mobs[m];
    auto& mb = MobGameInstance::data_.at(mob.mob.index).mob;
    const double weapon_buff_damage_multiplier =
        WeaponBuffDamageMultiplier(mb);
    bool mob_critical = false;
    uint64_t total_damage = 0;
    std::vector<int64_t> hits = mob.hits;
    if (hits.empty()) {
      // 普通攻击：技能百分比按 100%。
      hits.push_back(100);
    }
    // 记下「这只怪是我打的」：怪物血条只给自己打到的怪显示，别人打的不显示。
    // 服务端按 attack->delay 结算伤害，HP 状态稍后才回来，所以这里只存时刻，
    // 由 HandleServerState 按这个时刻判断这条掉血是不是自己打出来的。
    if (std::ranges::any_of(line_hits[m],
                            [](uint8_t hit) { return hit != 0; })) {
      mb.own_hit = Window::dt_now_;
    }
    for (int n = 0; n < hits.size(); n++) {
      fbs::CharacterAttackT ct;
      ct.mob_index = mob.mob.index;
      ct.attack = std::make_unique<fbs::AttackT>();
      if (n >= static_cast<int>(line_hits[m].size()) ||
          line_hits[m][n] == 0) {
        // maplegd：没命中的伤害线 damage = 0，同样占一条 line 并飘 Miss。
        ct.attack->num = 0;
        ct.attack->type =
            static_cast<uint8_t>(DamageData::DamageColor::kMiss);
        ct.attack->delay = delay + n * interval + mob.delay;
        ct.attack->x = mob.x;
        ct.attack->y = mob.y;
        ct.attack->knockback = knockback;
        ct.left = pos.x < mob.mob.pos.x;
        ct.effect = effect;
        ct.sound = sound;
        attack_payload.payload.push_back(
            std::make_unique<fbs::CharacterAttackT>(std::move(ct)));
        continue;
      }
      if (mob.raw_damage) {
        ct.attack->num = static_cast<uint64_t>(std::max<int64_t>(1, hits[n]));
      } else if (mob.base_damage > 0.0) {
        // 技能已算好基础值（2301001 Heal 的不死伤害）：只补魔防 / 等级差 /
        // 暴击（maplegd DamageFormulas.roll_heal 的尾段）。
        bool critical = false;
        ct.attack->num = CharacterStatGameInstance::RollPrecomputedMagicDamage(
            mob.base_damage, mb, &critical);
        if (critical) {
          ct.attack->type =
              static_cast<uint8_t>(DamageData::DamageColor::kCrit);
          mob_critical = true;
        }
      } else {
        auto percent = static_cast<uint32_t>(
            std::max<int64_t>(0, hits[n]));
        bool critical = false;
        if (mob.magic_mastery >= 0) {
          ct.attack->num = CharacterStatGameInstance::RollMagicDamage(
              percent, static_cast<uint32_t>(mob.magic_mastery), mb,
              &critical);
        } else {
          ct.attack->num = CharacterStatGameInstance::RollAttackDamage(
              percent, mb, &critical, mob.weapon_mult,
              mob.mastery_override, mob.damage_mult, mob.force_critical);
        }
        if (critical) {
          ct.attack->type =
              static_cast<uint8_t>(DamageData::DamageColor::kCrit);
          ApplyAmazonJudgement(mob.mob, delay + n * interval + mob.delay);
          mob_critical = true;
          any_critical = true;
        }
      }
      if (weapon_buff_damage_multiplier != 1.0) {
        ct.attack->num = static_cast<uint64_t>(
            std::max<uint64_t>(1, static_cast<uint64_t>(std::trunc(
                                      static_cast<double>(ct.attack->num) *
                                      weapon_buff_damage_multiplier))));
      }
      total_damage += ct.attack->num;
      ct.attack->delay = delay + n * interval + mob.delay;
      ct.attack->x = mob.x;
      ct.attack->y = mob.y;
      ct.attack->knockback = knockback;
      ct.left = pos.x < mob.mob.pos.x;
      ct.effect = effect;
      ct.sound = sound;
      const uint64_t line_damage = ct.attack->num;
      const uint64_t line_delay = ct.attack->delay;
      const uint8_t line_type = ct.attack->type;
      attack_payload.payload.push_back(
          std::make_unique<fbs::CharacterAttackT>(std::move(ct)));
      if (shadow_partner_percent > 0 && !mob.raw_damage) {
        fbs::CharacterAttackT clone;
        clone.mob_index = mob.mob.index;
        clone.attack = std::make_unique<fbs::AttackT>();
        clone.attack->num = std::max<uint64_t>(
            1, line_damage * static_cast<uint64_t>(shadow_partner_percent) /
                   100);
        clone.attack->delay = line_delay + 60;
        clone.attack->x = mob.x;
        clone.attack->y = mob.y;
        clone.attack->type = line_type;
        clone.left = pos.x < mob.mob.pos.x;
        clone.effect = effect;
        clone.sound = sound;
        attack_payload.payload.push_back(
            std::make_unique<fbs::CharacterAttackT>(std::move(clone)));
        total_damage +=
            attack_payload.payload.back()->attack->num;
      }
    }
    if (mob_critical &&
        total_damage <
            static_cast<uint64_t>(std::max<int64_t>(1, mb.hp))) {
      crossbow_amazon_mobs.push_back(static_cast<size_t>(m));
    }
    // 血条不在这里建：攻击输入这一刻还没到出手帧，提前建会让血条在挥砍
    // 命中之前就冒出来。改由 ServerMobInstance::HandleServerState 在 HP
    // 真正下降（服务端按 attack->delay 的命中时刻结算）时创建。
  }
  // maplegd server_field.gd：一个攻击包中任意目标有暴击，服务端只调用一次
  // Critical Recovery；不能按暴击伤害线重复 roll。
  if (any_critical) {
    ApplyCriticalRecovery();
  }
  for (const size_t m : crossbow_amazon_mobs) {
    ApplyCrossbowAmazonJudgement(Mobs[m].mob, delay + Mobs[m].delay);
  }
  // 一条都没命中的目标不再留在 cm.data：调用方后续的命中效果/后续逻辑
  // 只对真正命中的目标生效（全 Miss 时 cm.data 为空）；Miss 线已经在上面
  // 的 attack_payload 里了。
  {
    size_t kept = 0;
    for (size_t m = 0; m < Mobs.size(); ++m) {
      if (!std::ranges::any_of(line_hits[m],
                               [](uint8_t hit) { return hit != 0; })) {
        continue;
      }
      if (kept != m) {
        Mobs[kept] = std::move(Mobs[m]);
      }
      ++kept;
    }
    Mobs.resize(kept);
  }
  // 1100001 Axe Mastery：装备斧且学会时，攻击有 prop% 概率让被击中的敌人流血
  //（h1：「5%概率使敌人流血，造成总计40%伤害，持续3秒」；数据 prop 20→40、
  // dot 40→100、dotTime 3、dotInterval 1）。
  // maplegd MobDebuffs.apply_bleed + DamageFormulas.roll_bleed：
  //   - 每只被命中的怪各自按角色属性算一次（不是"本次伤害的 dot%"）；
  //   - reason 固定是 1100001（普通攻击没有"正在释放的技能"，旧写法会把
  //     skill_id 写成 0，服务端 (caster, skill) 去重会互相覆盖、客户端也拿不
  //     到正确的技能去播 mob 效果）；
  //   - boss 免疫由 MobDebuffAllowed(kPoison) 挡。
  {
    const uint8_t axe_lv = JobSkillGameInstance::LoadSkiLevel(u"1100001");
    EquipGameInstance::WeaponEnum weapon_enum =
        EquipGameInstance::WeaponEnum::kNone;
    if (CharacterGameInstance::self_.weapon.has_value()) {
      weapon_enum = EquipGameInstance::LoadWeaponEnum(
          CharacterGameInstance::self_.weapon->id);
    }
    const bool axe = weapon_enum == EquipGameInstance::WeaponEnum::kAxe1H ||
                     weapon_enum == EquipGameInstance::WeaponEnum::kAxe2H;
    if (axe && axe_lv > 0) {
      const int prop =
          std::clamp(LoadSkiLevelInt(u"1100001", axe_lv, u"prop", 0), 0, 100);
      std::uniform_int_distribution<int> roll(0, 99);
      if (prop > 0 && roll(RandomGameInstance::gen_) < prop) {
        const int dot =
            std::max(0, LoadSkiLevelInt(u"1100001", axe_lv, u"dot", 40));
        const int duration_ms =
            std::max(1, LoadSkiLevelInt(u"1100001", axe_lv, u"dotTime", 3)) *
            1000;
        const int interval_ms =
            std::max(1, LoadSkiLevelInt(u"1100001", axe_lv, u"dotInterval", 1)) *
            1000;
        std::vector<int64_t> per_tick;
        per_tick.reserve(cm.data.size());
        for (const auto& mob : cm.data) {
          per_tick.push_back(CharacterStatGameInstance::RollBleedDamage(
              dot, mob.mob, nullptr));
        }
        ApplyDotPerMob(cm, delay, per_tick, duration_ms, interval_ms, 1100001,
                       axe_lv);
      }
    }
  }
  // 1211001-1211003 蓄力：命中时按 prop% 追加点燃/冰冻/触电。
  const char16_t* charge_id = nullptr;
  for (const char16_t* id : {u"1211001", u"1211002", u"1211003"}) {
    if (std::ranges::any_of(ski_, [id](const GameSkill& s) {
          return s.id == id;
        })) {
      charge_id = id;
      break;
    }
  }
  if (charge_id != nullptr) {
    const int charge_lv = JobSkillGameInstance::LoadSkiLevel(charge_id);
    const int prop = std::clamp(LoadSkiLevelInt(
                                    charge_id, static_cast<uint8_t>(
                                                   std::max(1, charge_lv)),
                                    u"prop", 45),
                                0, 100);
    std::uniform_int_distribution<int> roll(0, 99);
    if (roll(RandomGameInstance::gen_) < prop) {
      const uint8_t lv = static_cast<uint8_t>(std::max(1, charge_lv));
      if (std::u16string(charge_id) == u"1211001") {
        ApplyDotFromPayload(
            cm, attack_payload, delay,
            std::max(0, LoadSkiLevelInt(charge_id, lv, u"dot", 40)),
            std::max(1, LoadSkiLevelInt(charge_id, lv, u"dotTime", 3)) * 1000,
            std::max(1, LoadSkiLevelInt(charge_id, lv, u"dotInterval", 1)) *
                1000);
      } else if (std::u16string(charge_id) == u"1211002") {
        ApplyMobDebuff(
            GameDebuff::DebuffType::kFreeze, cm, delay,
            static_cast<uint64_t>(
                std::max(1, LoadSkiLevelInt(charge_id, lv, u"time2", 2))) *
                1000,
            LoadSkiLevelInt(charge_id, lv, u"y", 50));
      } else {
        ApplyMobDebuff(
            GameDebuff::DebuffType::kDizz, cm, delay,
            static_cast<uint64_t>(
                std::max(1, LoadSkiLevelInt(charge_id, lv, u"time2", 2))) *
                1000);
      }
    }
  }
  ApplyWeaponSkillProcs(attack_payload);
  ApplyWeaponAttackBuffs(attack_payload);
  return attack_payload;
}

void SkillGameInstance::SendRegionSkill(uint32_t ski_id, uint8_t ski_lv,
                                        SDL_FPoint pos, uint8_t page,
                                        bool flip, uint64_t duration_ms,
                                        int64_t val, uint64_t goal_map,
                                        SDL_FPoint goal_pos) {
  fbs::ClientRSkillT packet;
  packet.map_id = SceneSystemInstance::map_id_;
  auto entry = std::make_unique<fbs::RSkillT>();
  entry->client_id = 0;  // 服务端会补成本客户端 id
  entry->ski_id = ski_id;
  entry->ski_lv = ski_lv;
  entry->x = pos.x;
  entry->y = pos.y;
  entry->flip = flip;
  entry->page = page;
  entry->start = Window::dt_time_;
  entry->end = entry->start + std::max<uint64_t>(1000, duration_ms);
  entry->val = val;
  if (goal_map != 0) {
    entry->portal = std::make_unique<fbs::RSkillPortalT>();
    entry->portal->goal_map = goal_map;
    entry->portal->goal_x = goal_pos.x;
    entry->portal->goal_y = goal_pos.y;
  }
  packet.payload.push_back(std::move(entry));
  ClientRequest::SendToHost(packet);
}

fbs::ClientCharacterAttackT SkillGameInstance::CreateAttackPayload(
    CheckMobs& cm, SDL_FPoint pos, uint64_t delay) {
  return CreateAttackPayload(cm, pos, delay, 60, "", "");
}

fbs::ClientCharacterSkillT SkillGameInstance::CreateSkillPayload(
    const fbs::ClientCharacterAttackT& attack_payload, int ski_id,
    uint8_t ski_lv) {
  fbs::ClientCharacterSkillT skill_payload;
  skill_payload.ski_id = ski_id;
  skill_payload.ski_lv = ski_lv;
  skill_payload.x = INT32_MAX;
  skill_payload.y = INT32_MAX;

  for (const auto& a : attack_payload.payload) {
    // MISS（num == 0）不产生技能 hit 特效：maplegd 只在 damage > 0 时才
    // _show_hit_effect，和 HandleServerAtk 里 ct->effect 的 is_miss 判断
    // 一致。以前这里把 MISS 线也放进了技能包，HandleSki 收到后照常给
    // s->mob 加 kSkillHit，于是飞行道具没打中也会闪一下命中特效。
    if (a == nullptr || a->attack == nullptr || a->attack->num == 0) {
      continue;
    }
    fbs::CharacterSkillT c;
    c.delay = a->attack->delay;
    c.mob = a->mob_index;
    c.x = a->attack->x;
    c.y = a->attack->y;
    skill_payload.payload.push_back(
        std::make_unique<fbs::CharacterSkillT>(std::move(c)));
  }
  return skill_payload;
}

fbs::ClientCharacterSkillT SkillGameInstance::CreateSkillPayload(
    const std::vector<uint64_t>& buff_payload, int ski_id, uint8_t ski_lv) {
  fbs::ClientCharacterSkillT skill_payload;
  skill_payload.ski_id = ski_id;
  skill_payload.ski_lv = ski_lv;
  skill_payload.x = INT32_MAX;
  skill_payload.y = INT32_MAX;

  for (const auto& client_id : buff_payload) {
    fbs::CharacterSkillT c;
    c.delay = 0;
    c.player = client_id;
    skill_payload.payload.push_back(
        std::make_unique<fbs::CharacterSkillT>(std::move(c)));
  }
  return skill_payload;
}

fbs::ClientCharacterSkillT SkillGameInstance::CreateSkillPayload(
    int ski_id, uint8_t ski_lv) {
  fbs::ClientCharacterSkillT skill_payload;
  skill_payload.ski_id = ski_id;
  skill_payload.ski_lv = ski_lv;
  skill_payload.x = INT32_MAX;
  skill_payload.y = INT32_MAX;

  return skill_payload;
}

// ---------------------------------------------------------------------------
// RegionSkillGameInstance（RSkill）：神秘之门 / 毒雾等场上实体
// ---------------------------------------------------------------------------

void RegionSkillGameInstance::Add(const GameRegionSkill& skill) {
  data_.push_back(skill);
}

void RegionSkillGameInstance::Clear() {
  data_.clear();
}

bool RegionSkillGameInstance::Run() {
  const auto now = Window::dt_time_;
  std::erase_if(data_,
                [now](const GameRegionSkill& s) { return s.end <= now; });
  for (auto& region : data_) {
    // 2111002 毒雾：每秒对区域内怪物挂一次中毒（每跳 val）。
    if (region.id != u"2111002") {
      continue;
    }
    if (region.next_tick == 0) {
      region.next_tick = region.start + 1000;
    }
    while (region.next_tick < region.end && now >= region.next_tick) {
      SDL_FRect area{
          .x = region.pos.x - 160.0f,
          .y = region.pos.y - 140.0f,
          .w = 320.0f,
          .h = 200.0f,
      };
      auto cm = CharacterLogicSystem::RunAttackCheck(region.pos, area, 15);
      if (!cm.data.empty()) {
        // 区域 DoT 的归属技能是区域自己的 skill id（否则 dots 的 reason 为 0）。
        SkillGameInstance::current_skill_id_ = region.id;
        SkillGameInstance::ApplyFlatDot(
            cm, 0, std::max<int64_t>(1, region.val), 1000, 1000);
        SkillGameInstance::current_skill_id_.clear();
      }
      region.next_tick += 1000;
    }
  }
  return true;
}

void RegionSkillGameInstance::Render(uint8_t page) {
  const auto now = Window::dt_time_;
  for (const auto& region : data_) {
    if (region.page != page) {
      continue;
    }
    auto* root = SkillGameInstance::LoadSkiNode(region.id);
    if (root == nullptr) {
      continue;
    }
    wz::Node* anim =
        root->get_child(region.id == u"2311001" ? u"cDoor" : u"effect");
    if (anim == nullptr) {
      anim = root->get_child(u"effect");
    }
    if (anim == nullptr || anim->get_children() == nullptr) {
      continue;
    }
    struct Frame {
      wz::Node* node;
      int delay;
    };
    std::vector<Frame> frames;
    int total = 0;
    for (const auto& [key, nodes] : *anim->get_children()) {
      if (key.empty() || key[0] < u'0' || key[0] > u'9' || nodes.empty()) {
        continue;
      }
      int delay = 100;
      if (auto* d = nodes[0]->get_child(u"delay");
          d != nullptr && d->type == wz::Type::Int) {
        delay = std::max(1, static_cast<wz::Property<int32_t>*>(d)->get());
      }
      frames.push_back({nodes[0], delay});
      total += delay;
    }
    if (frames.empty() || total <= 0) {
      continue;
    }
    uint64_t elapsed = now > region.start ? now - region.start : 0;
    int remain = static_cast<int>(elapsed % static_cast<uint64_t>(total));
    wz::Node* frame = frames.back().node;
    for (const auto& f : frames) {
      if (remain < f.delay) {
        frame = f.node;
        break;
      }
      remain -= f.delay;
    }
    auto* texture = WzResource::LoadTexture(frame);
    if (texture == nullptr) {
      continue;
    }
    SDL_FPoint origin{0.0f, 0.0f};
    if (auto* o = frame->get_child(u"origin")) {
      origin = WzResource::LoadFpoint(o);
    }
    const float x = region.pos.x - CameraGameInstance::camera_.x;
    const float y = region.pos.y - CameraGameInstance::camera_.y;
    SDL_FRect dst{
        .x = x - origin.x,
        .y = y - origin.y,
        .w = static_cast<float>(texture->w),
        .h = static_cast<float>(texture->h),
    };
    if (region.flip) {
      dst.x = x - (static_cast<float>(texture->w) - origin.x);
    }
    Window::RenderRotated(texture, nullptr, &dst, 0.0, nullptr,
        region.flip ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE);
  }
}

uint64_t RegionSkillGameInstance::FindDoor(SDL_FPoint pos) {
  const auto now = Window::dt_time_;
  for (const auto& region : data_) {
    if (region.id != u"2311001" || region.goal_map == 0 ||
        region.end <= now) {
      continue;
    }
    if (std::abs(pos.x - region.pos.x) <= 50.0f &&
        std::abs(pos.y - region.pos.y) <= 60.0f) {
      return region.goal_map;
    }
  }
  return 0;
}

namespace {

constexpr uint64_t kWeaponSkillProcDelayMs = 120;
// info/skill 节点没有等级字段，触发的技能统一按 1 级读取。
constexpr uint8_t kWeaponSkillLevel = 1;
// info/skill buff entries currently have no duration field.  Freeze uses the
// same 3 seconds as Ice Strike (2201003 level time=3).
constexpr uint64_t kWeaponBuffFreezeMs = 3000;

enum class WeaponBuffKind {
  kFreeze,
};

struct WeaponBuffProc {
  WeaponBuffKind kind = WeaponBuffKind::kFreeze;
  int prop = 0;
  int fix_damage = 0;  // percent; 150 means 1.5x while the buff is active
  bool on_attack = false;
  bool on_reflect = false;
};

struct WeaponSkillProcEntry {
  uint32_t id = 0;
  int64_t damage = 0;
  int prop = 0;
};

struct WeaponSkillProcTarget {
  uint32_t mob_index = 0;
  uint64_t delay = 0;
  float x = 0.0f;
  float y = 0.0f;
  bool left = false;
};

struct WeaponSkillDebuff {
  GameDebuff::DebuffType type = GameDebuff::DebuffType::kDizz;
  int prop = 0;
  uint64_t duration = 0;
};

struct PendingWeaponSkillProc {
  uint64_t due = 0;
  uint32_t map_id = 0;
  uint64_t damage = 0;
  uint8_t mastery = 0;
  std::string effect;
  uint32_t skill_id = 0;
  std::vector<WeaponSkillProcTarget> targets;
  std::vector<WeaponSkillDebuff> debuffs;
};

std::vector<PendingWeaponSkillProc> pending_weapon_skill_procs;

void ClearPendingWeaponSkillProcs() {
  pending_weapon_skill_procs.clear();
}

bool ReadWeaponSkillInt(wz::Node* node, const char16_t* key, int64_t* out) {
  if (node == nullptr) {
    return false;
  }
  auto* child = node->get_child(key);
  if (child == nullptr) {
    return false;
  }
  if (child->type == wz::Type::Int) {
    *out = static_cast<wz::Property<int32_t>*>(child)->get();
    return true;
  }
  if (child->type == wz::Type::Long) {
    *out = static_cast<wz::Property<int64_t>*>(child)->get();
    return true;
  }
  if (child->type == wz::Type::UnsignedShort) {
    *out = static_cast<wz::Property<uint16_t>*>(child)->get();
    return true;
  }
  if (child->type == wz::Type::String) {
    auto text = static_cast<wz::Property<std::u16string>*>(child)->get();
    try {
      *out = std::stoll(std::string{text.begin(), text.end()});
      return true;
    } catch (...) {
      return false;
    }
  }
  return false;
}

bool ReadWeaponSkillString(wz::Node* node, const char16_t* key,
                           std::u16string* out) {
  if (node == nullptr || out == nullptr) {
    return false;
  }
  auto* child = node->get_child(key);
  if (child == nullptr || child->type != wz::Type::String) {
    return false;
  }
  *out = static_cast<wz::Property<std::u16string>*>(child)->get();
  return true;
}

bool ParseWeaponBuffProc(wz::Node* node, WeaponBuffProc* out) {
  if (node == nullptr || out == nullptr) {
    return false;
  }
  std::u16string buff;
  if (!ReadWeaponSkillString(node, u"buff", &buff)) {
    return false;
  }
  WeaponBuffKind kind;
  if (buff == u"freeze") {
    kind = WeaponBuffKind::kFreeze;
  } else {
    return false;
  }
  int64_t prop = 0;
  int64_t attack = 0;
  int64_t reflect = 0;
  int64_t fix_damage = 0;
  if (!ReadWeaponSkillInt(node, u"prop", &prop)) {
    return false;
  }
  const bool on_attack =
      ReadWeaponSkillInt(node, u"attack", &attack) && attack != 0;
  const bool on_reflect =
      ReadWeaponSkillInt(node, u"reflect", &reflect) && reflect != 0;
  const bool has_fix_damage =
      ReadWeaponSkillInt(node, u"fix_damage", &fix_damage) && fix_damage > 0;
  if (!on_attack && !on_reflect && !has_fix_damage) {
    return false;
  }
  const int parsed_prop = static_cast<int>(std::clamp<int64_t>(prop, 0, 100));
  if (parsed_prop <= 0) {
    return false;
  }
  out->kind = kind;
  out->prop = parsed_prop;
  out->on_attack = on_attack;
  out->on_reflect = on_reflect;
  out->fix_damage =
      has_fix_damage
          ? static_cast<int>(std::clamp<int64_t>(
                fix_damage, 1, std::numeric_limits<int>::max()))
          : 0;
  return true;
}

std::vector<WeaponBuffProc> LoadWeaponBuffs(wz::Node* weapon_info) {
  std::vector<WeaponBuffProc> result;
  auto* skill =
      weapon_info == nullptr ? nullptr : weapon_info->get_child(u"skill");
  if (skill == nullptr) {
    return result;
  }
  // Accept both info/skill/{buff,...} and info/skill/<n>/{buff,...}.
  WeaponBuffProc single;
  if (ParseWeaponBuffProc(skill, &single)) {
    result.push_back(single);
    return result;
  }
  auto* children = skill->get_children();
  if (children == nullptr) {
    return result;
  }
  for (const auto& [key, entries] : *children) {
    (void)key;
    for (auto* entry : entries) {
      WeaponBuffProc proc;
      if (ParseWeaponBuffProc(entry, &proc)) {
        result.push_back(proc);
      }
    }
  }
  return result;
}

bool ParseWeaponSkillProc(wz::Node* node, WeaponSkillProcEntry* out) {
  if (node == nullptr) {
    return false;
  }
  int64_t id = 0;
  int64_t damage = 0;
  int64_t prop = 0;
  if (!ReadWeaponSkillInt(node, u"id", &id) ||
      !ReadWeaponSkillInt(node, u"real_damage", &damage) ||
      !ReadWeaponSkillInt(node, u"prop", &prop)) {
    return false;
  }
  if (id <= 0 ||
      id > static_cast<int64_t>(std::numeric_limits<uint32_t>::max()) ||
      damage <= 0 || prop <= 0) {
    return false;
  }
  out->id = static_cast<uint32_t>(id);
  out->damage = damage;
  out->prop = static_cast<int>(std::clamp<int64_t>(prop, 0, 100));
  return out->prop > 0;
}

std::vector<WeaponSkillProcEntry> LoadWeaponSkillProcs(wz::Node* weapon_info) {
  std::vector<WeaponSkillProcEntry> result;
  auto* skill =
      weapon_info == nullptr ? nullptr : weapon_info->get_child(u"skill");
  if (skill == nullptr) {
    return result;
  }
  // 同时兼容 info/skill/{id,real_damage,prop} 和
  // info/skill/<n>/{id,real_damage,prop}。
  WeaponSkillProcEntry single;
  if (ParseWeaponSkillProc(skill, &single)) {
    result.push_back(single);
    return result;
  }
  auto* children = skill->get_children();
  if (children == nullptr) {
    return result;
  }
  for (const auto& [key, entries] : *children) {
    (void)key;
    for (auto* entry : entries) {
      WeaponSkillProcEntry proc;
      if (ParseWeaponSkillProc(entry, &proc)) {
        result.push_back(proc);
      }
    }
  }
  return result;
}

// info/skill 除了 {id,real_damage,prop} 的固定伤害条目，也可以只写 {id,prop} 来
// 授予 Final Attack 一类的概率触发技能（3101000 等没有 dmg 字段）。这类
// 条目还可以带可选的 damage（技能百分比），Final Attack 触发时优先使用它。
// 返回该技能的最高 prop；0 表示武器没有提供这个技能。
int WeaponSkillGrantProp(wz::Node* weapon_info, uint32_t skill_id,
                         int* damage_out) {
  if (damage_out != nullptr) {
    *damage_out = -1;
  }
  auto* skill =
      weapon_info == nullptr ? nullptr : weapon_info->get_child(u"skill");
  if (skill == nullptr) {
    return 0;
  }
  int best_prop = 0;
  int best_damage = -1;
  auto consider = [&](wz::Node* node) {
    if (node == nullptr) {
      return;
    }
    int64_t id = 0;
    int64_t prop = 0;
    if (!ReadWeaponSkillInt(node, u"id", &id) ||
        !ReadWeaponSkillInt(node, u"prop", &prop)) {
      return;
    }
    if (id <= 0 ||
        id > static_cast<int64_t>(std::numeric_limits<uint32_t>::max()) ||
        static_cast<uint32_t>(id) != skill_id) {
      return;
    }
    const int parsed_prop =
        static_cast<int>(std::clamp<int64_t>(prop, 0, 100));
    if (parsed_prop <= 0) {
      return;
    }
    int64_t damage = 0;
    const int parsed_damage =
        ReadWeaponSkillInt(node, u"damage", &damage)
            ? static_cast<int>(std::clamp<int64_t>(
                  damage, 0, std::numeric_limits<int>::max()))
            : -1;
    if (parsed_prop > best_prop) {
      best_prop = parsed_prop;
      best_damage = parsed_damage;
    } else if (parsed_prop == best_prop && parsed_damage >= 0) {
      best_damage = std::max(best_damage, parsed_damage);
    }
  };
  consider(skill);
  if (auto* children = skill->get_children()) {
    for (const auto& [key, entries] : *children) {
      (void)key;
      for (auto* entry : entries) {
        consider(entry);
      }
    }
  }
  if (damage_out != nullptr) {
    *damage_out = best_damage;
  }
  return best_prop;
}

// info/skill 条目的 free 标志：{id, free}。例如 01332999.img 的
// {id:4001001, free:1} 表示 Dark Sight 的隐身状态在攻击/放技能时由客户端
// 保留，而不是按 4001001 原本的规则主动 end。
bool WeaponSkillFree(wz::Node* weapon_info, uint32_t skill_id) {
  auto* skill =
      weapon_info == nullptr ? nullptr : weapon_info->get_child(u"skill");
  if (skill == nullptr) {
    return false;
  }
  auto matches = [skill_id](wz::Node* node) {
    if (node == nullptr) {
      return false;
    }
    int64_t id = 0;
    if (!ReadWeaponSkillInt(node, u"id", &id) || id <= 0 ||
        id > static_cast<int64_t>(std::numeric_limits<uint32_t>::max()) ||
        static_cast<uint32_t>(id) != skill_id) {
      return false;
    }
    int64_t free_flag = 0;
    return ReadWeaponSkillInt(node, u"free", &free_flag) && free_flag != 0;
  };
  if (matches(skill)) {
    return true;
  }
  if (auto* children = skill->get_children()) {
    for (const auto& [key, entries] : *children) {
      (void)key;
      for (auto* entry : entries) {
        if (matches(entry)) {
          return true;
        }
      }
    }
  }
  return false;
}

std::string SkillIdText(uint32_t id) {
  auto text = std::to_string(id);
  if (text.size() < 7) {
    text.insert(0, 7 - text.size(), '0');
  }
  return text;
}

std::vector<WeaponSkillDebuff> LoadWeaponSkillDebuffs(uint32_t skill_id) {
  std::vector<WeaponSkillDebuff> result;
  switch (skill_id) {
    case 2201004: {
      // Thunder Bolt：按技能 1 级的 prop/time 给每个目标独立判定眩晕。
      const auto text = SkillIdText(skill_id);
      const std::u16string id{text.begin(), text.end()};
      const int prop = std::clamp(
          SkillGameInstance::LoadSkiLevelInt(id, kWeaponSkillLevel, u"prop", 0),
          0, 100);
      const int time_ms = std::max(
          0, SkillGameInstance::LoadSkiLevelInt(id, kWeaponSkillLevel,
                                                u"time", 0));
      if (prop > 0 && time_ms > 0) {
        result.push_back({GameDebuff::DebuffType::kDizz, prop,
                          static_cast<uint64_t>(time_ms)});
      }
      break;
    }
    default:
      break;
  }
  return result;
}

// 与 Final Attack 相同，只使用技能的命中特效，不执行技能释放动作/冷却/MP。
std::string WeaponSkillHitEffectPath(uint32_t skill_id) {
  auto* skill = SkillGameInstance::LoadSkiNode(skill_id);
  if (skill == nullptr) {
    return {};
  }
  auto text = SkillIdText(skill_id);
  const size_t prefix_len = text.size() > 4 ? text.size() - 4 : text.size();
  const auto prefix = text.substr(0, prefix_len);
  if (skill->find(u"hit/0") != nullptr) {
    return prefix + ".img/skill/" + text + "/hit/0";
  }
  const std::u16string uid{text.begin(), text.end()};
  auto* level =
      SkillGameInstance::LoadSkiLevelNode(uid, kWeaponSkillLevel);
  if (level != nullptr && level->find(u"hit/0") != nullptr) {
    return prefix + ".img/skill/" + text + "/level/" +
           std::to_string(kWeaponSkillLevel) + "/hit/0";
  }
  return {};
}

}  // namespace

int SkillGameInstance::LoadWeaponSkillProp(uint32_t id, int* damage) {
  auto& self = CharacterGameInstance::self_;
  if (!self.weapon.has_value()) {
    if (damage != nullptr) {
      *damage = -1;
    }
    return 0;
  }
  auto* weapon_info = EquipGameInstance::LoadEquipInfo(self.weapon->id);
  return WeaponSkillGrantProp(weapon_info, id, damage);
}

bool SkillGameInstance::LoadWeaponSkillFree(uint32_t id) {
  auto& self = CharacterGameInstance::self_;
  if (!self.weapon.has_value()) {
    return false;
  }
  auto* weapon_info = EquipGameInstance::LoadEquipInfo(self.weapon->id);
  return WeaponSkillFree(weapon_info, id);
}

void SkillGameInstance::ApplyWeaponSkillProcs(
    fbs::ClientCharacterAttackT& attack_payload) {
  if (attack_payload.payload.empty()) {
    return;
  }
  auto& self = CharacterGameInstance::self_;
  if (!self.weapon.has_value()) {
    return;
  }
  auto* weapon_info = EquipGameInstance::LoadEquipInfo(self.weapon->id);
  const auto procs = LoadWeaponSkillProcs(weapon_info);
  if (procs.empty()) {
    return;
  }

  struct TargetBase {
    uint64_t delay = 0;
    float x = 0.0f;
    float y = 0.0f;
    bool left = false;
  };
  std::flat_map<uint32_t, TargetBase> targets;
  for (const auto& attack : attack_payload.payload) {
    if (attack == nullptr || attack->attack == nullptr ||
        attack->attack->num == 0) {
      continue;
    }
    auto [it, inserted] = targets.emplace(
        attack->mob_index,
        TargetBase{attack->attack->delay, attack->attack->x,
                   attack->attack->y, attack->left});
    if (!inserted && attack->attack->delay < it->second.delay) {
      it->second = TargetBase{attack->attack->delay, attack->attack->x,
                              attack->attack->y, attack->left};
    }
  }
  if (targets.empty()) {
    return;
  }

  std::uniform_int_distribution<int> roll(0, 99);
  for (const auto& proc : procs) {
    if (roll(RandomGameInstance::gen_) >= proc.prop) {
      continue;
    }
    PendingWeaponSkillProc pending;
    pending.map_id = SceneSystemInstance::map_id_;
    pending.damage = static_cast<uint64_t>(proc.damage);
    pending.mastery = attack_payload.mastery;
    pending.skill_id = proc.id;
    pending.effect = WeaponSkillHitEffectPath(proc.id);
    pending.debuffs = LoadWeaponSkillDebuffs(proc.id);
    for (const auto& [mob_index, target] : targets) {
      pending.targets.push_back(WeaponSkillProcTarget{
          mob_index, target.delay + kWeaponSkillProcDelayMs, target.x,
          target.y, target.left});
    }
    pending.due = pending.targets.front().delay;
    for (const auto& target : pending.targets) {
      pending.due = std::min(pending.due, target.delay);
    }
    pending_weapon_skill_procs.push_back(std::move(pending));
  }
}

void SkillGameInstance::UpdateWeaponSkillProcs() {
  const uint64_t now = Window::dt_time_;
  std::vector<PendingWeaponSkillProc> ready;
  for (auto it = pending_weapon_skill_procs.begin();
       it != pending_weapon_skill_procs.end();) {
    if (it->due <= now) {
      ready.push_back(std::move(*it));
      it = pending_weapon_skill_procs.erase(it);
    } else {
      ++it;
    }
  }
  for (const auto& pending : ready) {
    if (pending.map_id != SceneSystemInstance::map_id_) {
      continue;
    }
    fbs::ClientCharacterAttackT cat;
    cat.mastery = pending.mastery;
    std::vector<WeaponSkillProcTarget> live_targets;
    for (const auto& target : pending.targets) {
      if (!MobGameInstance::data_.contains(
              static_cast<int32_t>(target.mob_index))) {
        continue;
      }
      live_targets.push_back(target);
      auto attack = std::make_unique<fbs::CharacterAttackT>();
      attack->mob_index = target.mob_index;
      attack->left = target.left;
      attack->effect = pending.effect;
      attack->attack = std::make_unique<fbs::AttackT>();
      attack->attack->num = pending.damage;
      attack->attack->delay = target.delay;
      attack->attack->x = target.x;
      attack->attack->y = target.y;
      cat.payload.push_back(std::move(attack));
    }
    if (cat.payload.empty()) {
      continue;
    }
    ClientRequest::SendToHost(cat);

    if (pending.debuffs.empty()) {
      continue;
    }
    // 技能自带的 debuff 与额外伤害使用同一时间点；这里显式写技能 1 级作为
    // 来源，服务端会按该等级重算眩晕时长，不依赖角色是否学过该技能。
    fbs::ClientMobDebuffT cmb;
    cmb.map_id = pending.map_id;
    std::uniform_int_distribution<int> debuff_roll(0, 99);
    const auto skill_text = SkillIdText(pending.skill_id);
    const std::u16string skill_uid{skill_text.begin(), skill_text.end()};
    const std::u16string previous_skill = current_skill_id_;
    current_skill_id_ = skill_uid;
    for (const auto& target : live_targets) {
      auto mob_it = MobGameInstance::data_.find(
          static_cast<int32_t>(target.mob_index));
      if (mob_it == MobGameInstance::data_.end()) {
        continue;
      }
      for (const auto& debuff : pending.debuffs) {
        if (debuff_roll(RandomGameInstance::gen_) >= debuff.prop) {
          continue;
        }
        if (!MobDebuffAllowed(mob_it->second.mob, debuff.type)) {
          continue;
        }
        auto md = std::make_unique<fbs::MobDebuffT>();
        md->mob_index = target.mob_index;
        md->payload = std::make_unique<fbs::StateT>();
        md->payload->val = static_cast<int64_t>(debuff.type);
        // 客户端按 maplegd MobStatEffects 用该技能的 mob/pos 定位 debuff。
        md->payload->src_skill = pending.skill_id;
        md->payload->src_lv = kWeaponSkillLevel;
        md->payload->delay = target.delay;
        md->payload->time = target.delay + debuff.duration;
        cmb.payload.push_back(std::move(md));
      }
    }
    current_skill_id_ = previous_skill;
    if (!cmb.payload.empty()) {
      ClientRequest::SendToHost(cmb);
    }
  }
}

namespace {

bool WeaponBuffTargetAllowed(uint32_t mob_index) {
  auto it = MobGameInstance::data_.find(static_cast<int32_t>(mob_index));
  if (it == MobGameInstance::data_.end()) {
    return false;
  }
  // maplegd/ServerMobInstance: bosses ignore freeze.  The server validates the
  // same rule; checking here avoids sending a debuff that will be rejected.
  return !SkillGameInstance::IsBossMob(it->second.mob);
}

bool WeaponBuffActiveOnTarget(const GameMob& mob, WeaponBuffKind kind) {
  switch (kind) {
    case WeaponBuffKind::kFreeze: {
      auto it = mob.debuffs.find(GameDebuff::DebuffType::kFreeze);
      return it != mob.debuffs.end() &&
             it->second.destroy > Window::dt_time_;
    }
  }
  return false;
}

void AppendWeaponFreezeDebuff(fbs::ClientMobDebuffT& cmb, uint32_t mob_index,
                              uint64_t delay) {
  auto md = std::make_unique<fbs::MobDebuffT>();
  md->mob_index = mob_index;
  md->payload = std::make_unique<fbs::StateT>();
  md->payload->val =
      static_cast<int64_t>(GameDebuff::DebuffType::kFreeze);
  md->payload->sub_val = 0;
  md->payload->delay = delay;
  md->payload->time = delay + kWeaponBuffFreezeMs;
  cmb.payload.push_back(std::move(md));
}

}  // namespace

void SkillGameInstance::ApplyWeaponAttackBuffs(
    const fbs::ClientCharacterAttackT& attack_payload) {
  if (attack_payload.payload.empty()) {
    return;
  }
  auto& self = CharacterGameInstance::self_;
  if (!self.weapon.has_value()) {
    return;
  }
  auto* weapon_info = EquipGameInstance::LoadEquipInfo(self.weapon->id);
  const auto buffs = LoadWeaponBuffs(weapon_info);
  if (buffs.empty()) {
    return;
  }

  // Use the earliest hit time for each target; multi-line attacks should roll
  // the weapon buff once per attacked monster, not once per damage line.
  std::flat_map<uint32_t, uint64_t> targets;
  for (const auto& attack : attack_payload.payload) {
    if (attack == nullptr || attack->attack == nullptr ||
        attack->attack->num == 0) {
      continue;
    }
    auto [it, inserted] =
        targets.emplace(attack->mob_index, attack->attack->delay);
    if (!inserted && attack->attack->delay < it->second) {
      it->second = attack->attack->delay;
    }
  }
  if (targets.empty()) {
    return;
  }

  fbs::ClientMobDebuffT cmb;
  cmb.map_id = SceneSystemInstance::map_id_;
  std::uniform_int_distribution<int> roll(0, 99);
  for (const auto& buff : buffs) {
    if (!buff.on_attack) {
      continue;
    }
    for (const auto& [mob_index, delay] : targets) {
      if (roll(RandomGameInstance::gen_) >= buff.prop) {
        continue;
      }
      if (!WeaponBuffTargetAllowed(mob_index)) {
        continue;
      }
      if (buff.kind == WeaponBuffKind::kFreeze) {
        AppendWeaponFreezeDebuff(cmb, mob_index, delay);
      }
    }
  }
  if (!cmb.payload.empty()) {
    ClientRequest::SendToHost(cmb);
  }
}

void SkillGameInstance::ApplyWeaponReflectBuffs(uint32_t attacker_mob_index,
                                                uint64_t delay) {
  auto& self = CharacterGameInstance::self_;
  if (!self.weapon.has_value()) {
    return;
  }
  auto* weapon_info = EquipGameInstance::LoadEquipInfo(self.weapon->id);
  const auto buffs = LoadWeaponBuffs(weapon_info);
  if (buffs.empty() || !WeaponBuffTargetAllowed(attacker_mob_index)) {
    return;
  }

  fbs::ClientMobDebuffT cmb;
  cmb.map_id = SceneSystemInstance::map_id_;
  std::uniform_int_distribution<int> roll(0, 99);
  for (const auto& buff : buffs) {
    if (!buff.on_reflect) {
      continue;
    }
    if (roll(RandomGameInstance::gen_) >= buff.prop) {
      continue;
    }
    if (buff.kind == WeaponBuffKind::kFreeze) {
      AppendWeaponFreezeDebuff(cmb, attacker_mob_index, delay);
    }
  }
  if (!cmb.payload.empty()) {
    ClientRequest::SendToHost(cmb);
  }
}

double SkillGameInstance::WeaponBuffDamageMultiplier(const GameMob& mob) {
  auto& self = CharacterGameInstance::self_;
  if (!self.weapon.has_value()) {
    return 1.0;
  }
  auto* weapon_info = EquipGameInstance::LoadEquipInfo(self.weapon->id);
  const auto buffs = LoadWeaponBuffs(weapon_info);
  if (buffs.empty()) {
    return 1.0;
  }

  double multiplier = 1.0;
  std::uniform_int_distribution<int> roll(0, 99);
  for (const auto& buff : buffs) {
    if (buff.fix_damage <= 0 || !WeaponBuffActiveOnTarget(mob, buff.kind)) {
      continue;
    }
    if (roll(RandomGameInstance::gen_) >= buff.prop) {
      continue;
    }
    multiplier *= static_cast<double>(buff.fix_damage) / 100.0;
  }
  return multiplier;
}

}  // namespace sdlms
