#include "src/server/server_instance/server_mob_instance.h"

#include "src/client/game/game_debuff.h"
#include "src/client/game/game_gain_log.h"
#include "src/client/game/game_mob.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/effect_game_instance.h"
#include "src/client/game_instance/foothold_game_instance.h"
#include "src/client/game_instance/gain_log_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/party_game_instance.h"
#include "src/client/game_instance/quest_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/logic/mob_logic_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/flatbuffers/server.h"
#include "src/common/request/client_request.h"
#include "src/common/response/server_response.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server/server_mob.h"
#include "src/server/server_instance/server_client_instance.h"
#include "src/server/server_instance/server_character_instance.h"
#include "src/server/server_instance/server_drop_instance.h"
#include "src/server/server_instance/server_scene_instance.h"
#include "src/server/server_main.h"
#include "src/server/server_system/server_mob_system.h"
#include "src/server/server_system/server_reliable_system.h"

#include <wz/Property.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cwctype>
#include <flat_map>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace sdlms {

// bandit.cpp：4200001 灵巧恢复（闪避时按 prop% 回复 x% HP / y% MP）。
// 触碰闪避在 mob_logic_system 里触发；怪物主动攻击的闪避也必须触发
//（maplegd 的 on_avoid 对 USER_HIT 的任意 MISS 生效）。
void ApplyNimbleRecovery();

namespace {

constexpr float kWalkSpeedBase = 125.0f;
constexpr float kFlySpeedBase = 200.0f;

double ReadPhysicsDouble(const char16_t* key, double def) {
  auto* node = WzResource::map_->find(u"Physics.img/" + std::u16string(key));
  if (node == nullptr) {
    return def;
  }
  if (node->type == wz::Type::Double) {
    return static_cast<wz::Property<double>*>(node)->get();
  }
  if (node->type == wz::Type::Float) {
    return static_cast<double>(
        static_cast<wz::Property<float>*>(node)->get());
  }
  if (node->type == wz::Type::Int) {
    return static_cast<double>(static_cast<wz::Property<int>*>(node)->get());
  }
  return def;
}
int32_t ReadInt(wz::Node* node, const char16_t* key, int32_t def) {
  if (node == nullptr) {
    return def;
  }
  auto* child = node->get_child(key);
  if (child == nullptr || child->type != wz::Type::Int) {
    return def;
  }
  return static_cast<wz::Property<int32_t>*>(child)->get();
}

SDL_FPoint ReadPoint(wz::Node* node, const char16_t* key) {
  SDL_FPoint p{0, 0};
  if (node == nullptr) {
    return p;
  }
  auto* child = node->get_child(key);
  if (child == nullptr || child->type != wz::Type::Vector2D) {
    return p;
  }
  auto v = static_cast<wz::Property<wz::WzVec2D>*>(child)->get();
  p.x = static_cast<float>(v.x);
  p.y = static_cast<float>(v.y);
  return p;
}

// 单帧的延时（wz 里 delay 可能是 int 也可能是字符串）
uint32_t ReadFrameDelay(wz::Node* node) {
  if (node == nullptr) {
    return 0;
  }
  auto* delay_node = node->get_child(u"delay");
  if (delay_node == nullptr) {
    return 0;
  }
  if (delay_node->type == wz::Type::Int) {
    auto v = static_cast<wz::Property<int32_t>*>(delay_node)->get();
    return v < 0 ? 0 : static_cast<uint32_t>(v);
  }
  if (delay_node->type == wz::Type::String) {
    auto s =
        static_cast<wz::Property<std::u16string>*>(delay_node)->get();
    return static_cast<uint32_t>(std::stoi(std::string{s.begin(), s.end()}));
  }
  return 0;
}

// 动作节点下按帧号排序的延时（"10" 必须排在 "2" 之后）
std::map<int32_t, uint32_t> ReadFrameDelays(wz::Node* action_node) {
  std::map<int32_t, uint32_t> delays;
  if (action_node == nullptr) {
    return delays;
  }
  auto* children = action_node->get_children();
  if (children == nullptr) {
    return delays;
  }
  for (const auto& [key, value] : *children) {
    if (key.empty() || key[0] < u'0' || key[0] > u'9') {
      continue;
    }
    if (value.empty()) {
      continue;
    }
    delays[std::stoi(std::string{key.begin(), key.end()})] =
        ReadFrameDelay(value[0]);
  }
  return delays;
}

// 十进制整数 -> u16string（wz 子节点名、技能 id 拼接用）
std::u16string ItoS(int32_t value) {
  std::u16string out;
  if (value == 0) {
    return u"0";
  }
  bool neg = value < 0;
  uint32_t v = neg ? static_cast<uint32_t>(-value) : static_cast<uint32_t>(value);
  while (v > 0) {
    out.insert(out.begin(), static_cast<char16_t>(u'0' + v % 10));
    v /= 10;
  }
  if (neg) {
    out.insert(out.begin(), u'-');
  }
  return out;
}

bool IsDigits(const std::u16string& s) {
  if (s.empty()) {
    return false;
  }
  for (char16_t c : s) {
    if (c < u'0' || c > u'9') {
      return false;
    }
  }
  return true;
}

}  // namespace

// 怪物模板本身：只取 <id>.img，不跟 info/link。
// 对齐 maplegd 的 MobData：info（level/maxHP/exp/skill/attack 表）取自怪物
// 自己的 img；link 目标只是同一套动作/动画的宿主。
wz::Node* ServerMobInstance::LoadMobNode(const std::u16string& mob_id) {
  static std::flat_map<std::u16string, wz::Node*> cache;
  if (auto it = cache.find(mob_id); it != cache.end()) {
    return it->second;
  }
  wz::Node* node = WzResource::mob_->find(mob_id + u".img");
  cache.emplace(mob_id, node);
  return node;
}

// 动作/动画层：沿 info/link 链走到提供动作的那只怪（对齐 maplegd 导出器，
// animations 取自 link 目标 img）。095 的 link 链可能不止一层，限跳 8 层防环。
wz::Node* ServerMobInstance::LoadMobActionNode(const std::u16string& mob_id) {
  static std::flat_map<std::u16string, wz::Node*> cache;
  if (auto it = cache.find(mob_id); it != cache.end()) {
    return it->second;
  }
  auto* node = LoadMobNode(mob_id);
  for (int depth = 0; node != nullptr && depth < 8; ++depth) {
    auto* info = node->get_child(u"info");
    auto* link_node = info == nullptr ? nullptr : info->get_child(u"link");
    if (link_node == nullptr || link_node->type != wz::Type::String) {
      break;
    }
    auto link = static_cast<wz::Property<std::u16string>*>(link_node)->get();
    auto* next = WzResource::mob_->find(link + u".img");
    if (next == nullptr) {
      break;
    }
    node = next;
  }
  cache.emplace(mob_id, node);
  return node;
}

int32_t ServerMobInstance::LoadMobInfoInt(const std::u16string& mob_id,
                                          const char16_t* key, int32_t def) {
  auto* node = LoadMobNode(mob_id);
  if (node == nullptr) {
    return def;
  }
  return ReadInt(node->get_child(u"info"), key, def);
}

bool ServerMobInstance::HasMobAction(const std::u16string& mob_id,
                                     const std::u16string& action) {
  if (action.empty()) {
    return false;
  }
  auto* node = LoadMobActionNode(mob_id);
  return node != nullptr && node->get_child(action) != nullptr;
}

std::u16string ServerMobInstance::LoadFineAction(const std::u16string& mob_id,
                                                 const std::u16string& action) {
  static std::flat_map<std::u16string, std::u16string> cache;
  std::u16string key = mob_id + u"/" + action;
  if (auto it = cache.find(key); it != cache.end()) {
    return it->second;
  }
  std::u16string result = action;
  if (!HasMobAction(mob_id, action)) {
    // v95 CMob::GetFineAction：动作缺失时回退到 stand，再回退到 fly
    if (HasMobAction(mob_id, u"stand")) {
      result = u"stand";
    } else if (HasMobAction(mob_id, u"fly")) {
      result = u"fly";
    }
  }
  cache.emplace(key, result);
  return result;
}

uint64_t ServerMobInstance::LoadActionDelay(const std::u16string& mob_id,
                                            const std::u16string& action) {
  static std::flat_map<std::u16string, uint64_t> cache;
  std::u16string key = mob_id + u"/" + action;
  if (auto it = cache.find(key); it != cache.end()) {
    return it->second;
  }
  uint64_t total = 0;
  auto* node = LoadMobActionNode(mob_id);
  auto* action_node = node == nullptr ? nullptr : node->get_child(action);
  if (action_node != nullptr) {
    auto delays = ReadFrameDelays(action_node);
    for (const auto& [index, delay] : delays) {
      total += delay;
    }
    // zigzag 动作在播放时会往返一遍：末尾帧不重复
    bool zigzag = action_node->get_child(u"zigzag") != nullptr;
    if (zigzag && delays.size() >= 2) {
      total = total * 2 - delays.begin()->second - delays.rbegin()->second;
    }
  }
  cache[key] = total;
  return total;
}

// v95 CMob::GetHalfWidth：取动作第二帧画布的 cx（没有第二帧就取第一帧）
float ServerMobInstance::LoadMobHalfWidth(const std::u16string& mob_id) {
  static std::flat_map<std::u16string, float> cache;

  auto [it, inserted] = cache.try_emplace(mob_id, 0.0f);
  if (!inserted) {
    return it->second;
  }

  float half = 30.0f;
  auto* node = LoadMobActionNode(mob_id);
  if (node != nullptr) {
    for (const char16_t* action : {u"stand", u"move", u"fly"}) {
      auto* action_node = node->get_child(action);
      if (action_node == nullptr) {
        continue;
      }
      auto* children = action_node->get_children();
      if (children == nullptr) {
        continue;
      }
      std::map<int32_t, wz::Node*> frames;
      for (const auto& [key, value] : *children) {
        if (key.empty() || key[0] < u'0' || key[0] > u'9' || value.empty()) {
          continue;
        }
        frames[std::stoi(std::string{key.begin(), key.end()})] = value[0];
      }
      if (frames.empty()) {
        continue;
      }
      wz::Node* frame = frames.size() >= 2 ? std::next(frames.begin())->second
                                           : frames.begin()->second;
      if (frame->type == wz::Type::UOL) {
        frame = static_cast<wz::Property<wz::WzUOL>*>(frame)->get_uol();
      }
      if (frame == nullptr || frame->type != wz::Type::Canvas) {
        continue;
      }
      auto canvas = static_cast<wz::Property<wz::WzCanvas>*>(frame)->get();
      half = static_cast<float>(canvas.width) / 2.0f;
      break;
    }
  }
  it->second = half;
  return half;
}

const std::vector<MobAttack>& ServerMobInstance::LoadMobAttacks(
    const std::u16string& mob_id) {
  static std::flat_map<std::u16string, std::vector<MobAttack>> cache;

  auto [it, inserted] = cache.try_emplace(mob_id);
  if (!inserted) {
    return it->second;
  }

  auto& attacks = it->second;
  // 动作帧（attackN/info/range 等）从 link 目标取；服务端攻击表 info/attack
  // 仍按本模板的 info 读（对齐 maplegd 导出器：_attacks 的动画用 link 根、
  // info/attack 记录用自身 info）。
  auto* mob_node = LoadMobActionNode(mob_id);
  auto* template_node = LoadMobNode(mob_id);
  if (mob_node == nullptr || template_node == nullptr) {
    return attacks;
  }

  auto* info_node = template_node->get_child(u"info");
  // v95 服务端攻击表（Mob.wz/<id>.img/info/attack/<i>）。客户端版数据里
  // <actionN>/info 常常没有 type/conMP/magic 等键，这张表是唯一来源。
  auto* table = info_node == nullptr ? nullptr : info_node->get_child(u"attack");

  // v95 RegisterMob：nAttackCount = 根节点里以 "attack" 开头的子项个数（去重）。
  // 注意这是"个数"，LoadAttackInfo 再按序号位置取名字（i=0..7 -> attack1..8，
  // i=8 -> attackF），所以缺少连续前缀时天然会产生"空槽"，这是原版行为。
  int32_t attack_count = 0;
  if (auto* children = mob_node->get_children(); children != nullptr) {
    std::flat_map<std::u16string, int> seen;
    for (const auto& [name, list] : *children) {
      (void)list;
      if (!name.starts_with(u"attack")) {
        continue;
      }
      if (seen.contains(name)) {
        continue;
      }
      seen.emplace(name, 1);
      ++attack_count;
    }
  }

  for (int32_t i = 0; i < attack_count && i <= 8; ++i) {
    std::u16string action =
        i < 8 ? u"attack" + std::u16string(1, static_cast<char16_t>(u'1' + i))
              : u"attackF";
    auto* attack_node = mob_node->get_child(action);
    if (attack_node == nullptr) {
      continue;
    }
    auto* info = attack_node->get_child(u"info");
    // v95 LoadAttackInfo 在取不到 <actionN>/info 时返回 null，该序号被跳过
    if (info == nullptr) {
      continue;
    }
    // 服务端攻击表的同序号条目（键是 0 起的序号）
    auto* entry =
        table == nullptr
            ? nullptr
            : table->get_child(std::u16string(1, static_cast<char16_t>(u'0' + i)));

    MobAttack attack;
    attack.action = action;
    attack.index = i;
    attack.magic = ReadInt(info, u"magic", ReadInt(entry, u"magic", 0)) != 0;
    attack.do_first = ReadInt(info, u"doFirst", 0) != 0;
    attack.inactive = ReadInt(info, u"inactive", 0) != 0;
    attack.jump_attack =
        ReadInt(info, u"jumpAttack", ReadInt(entry, u"jumpAttack", 0)) != 0;
    attack.deadly = ReadInt(info, u"deadlyAttack", 0) != 0;
    attack.mp_burn = ReadInt(info, u"mpBurn", 0) != 0;
    attack.knockback = ReadInt(info, u"knockback", 0) != 0;
    attack.rush = ReadInt(info, u"rush", 0) != 0;
    attack.tremble = ReadInt(info, u"tremble", 0) != 0;
    attack.special_attack = ReadInt(info, u"specialAttack", 0) != 0;
    attack.has_ball = info->get_child(u"ball") != nullptr;
    attack.pad = ReadInt(info, u"PADamage", 0);
    attack.con_mp = ReadInt(info, u"conMP", ReadInt(entry, u"conMP", 0));
    attack.rand_delay_attack = ReadInt(info, u"randDelayAttack", 0);
    attack.attack_after = static_cast<uint64_t>(ReadInt(info, u"attackAfter", 0));
    attack.effect_after = static_cast<uint64_t>(
        ReadInt(info, u"effectAfter", ReadInt(entry, u"effectAfter", 0)));
    // v95 nBulletSpeed 缺省 100；wz 里写成 0 的按缺省处理
    attack.bullet_speed =
        ReadInt(info, u"bulletSpeed", ReadInt(entry, u"bulletSpeed", 0));
    if (attack.bullet_speed <= 0) {
      attack.bullet_speed = 100;
    }
    attack.bullet_number = ReadInt(info, u"bulletNumber", 1);
    if (attack.bullet_number < 1) {
      attack.bullet_number = 1;
    }

    // v95 LoadAttackInfo 按 type 选择 range 结构；这里按实际存在的键判断，
    // 兼容缺失 info/type 的数据
    auto* range = info->get_child(u"range");
    if (range != nullptr) {
      if (range->get_child(u"areaCount") != nullptr) {
        attack.type = MobAttack::RangeType::kArea;
        attack.start = ReadInt(range, u"start", 0);
        attack.area_count = std::min(ReadInt(range, u"areaCount", 0), 32);
        attack.attack_count = ReadInt(range, u"attackCount", 0);
      } else if (range->get_child(u"r") != nullptr) {
        attack.type = MobAttack::RangeType::kTrapezoid;
        attack.range = ReadInt(range, u"r", 0);
        attack.sp = ReadPoint(range, u"sp");
      } else {
        attack.type = MobAttack::RangeType::kRect;
      }
      auto lt = ReadPoint(range, u"lt");
      auto rb = ReadPoint(range, u"rb");
      attack.rect = SDL_FRect{
          .x = lt.x,
          .y = lt.y,
          .w = rb.x - lt.x,
          .h = rb.y - lt.y,
      };
    }

    // nType 优先级：<actionN>/info/type -> info/attack/<i>/type -> 按 range 推断
    int32_t ntype = ReadInt(info, u"type", -1);
    if (ntype < 0) {
      ntype = ReadInt(entry, u"type", -1);
    }
    if (ntype < 0) {
      if (attack.type == MobAttack::RangeType::kArea) {
        ntype = MobAttack::NType::kAreaGround;
      } else if (attack.type == MobAttack::RangeType::kTrapezoid) {
        ntype = attack.has_ball ? MobAttack::NType::kBullet
                                : MobAttack::NType::kRadius;
      } else {
        ntype = MobAttack::NType::kMelee;
      }
    }
    attack.ntype = ntype;

    // v95 LoadAttackInfo 的资源 UOL：Mob/%07d.img/<action>/info/<key>
    const std::u16string prefix = mob_id + u".img/" + action + u"/info/";
    if (info->get_child(u"effect") != nullptr) {
      attack.effect_path = prefix + u"effect";
    }
    if (info->get_child(u"hit") != nullptr) {
      attack.hit_path = prefix + u"hit";
    }
    if (info->get_child(u"ball") != nullptr) {
      attack.ball_path = prefix + u"ball";
    }
    if (info->get_child(u"areaWarning") != nullptr) {
      attack.area_warning_path = prefix + u"areaWarning";
    }

    attacks.push_back(std::move(attack));
  }
  return attacks;
}

const std::vector<MobSkillRef>& ServerMobInstance::LoadMobSkills(
    const std::u16string& mob_id) {
  static std::flat_map<std::u16string, std::vector<MobSkillRef>> cache;

  auto [it, inserted] = cache.try_emplace(mob_id);
  if (!inserted) {
    return it->second;
  }
  auto& skills = it->second;
  auto* mob_node = LoadMobNode(mob_id);
  if (mob_node == nullptr) {
    return skills;
  }
  auto* info = mob_node->get_child(u"info");
  auto* node = info == nullptr ? nullptr : info->get_child(u"skill");
  if (node == nullptr || node->get_children() == nullptr) {
    return skills;
  }

  // v95 LoadSkillInfo：子节点名是 "0","1"…（0 基序号，不是 skill1）
  std::map<int32_t, MobSkillRef> ordered;
  for (const auto& [key, list] : *node->get_children()) {
    if (list.empty() || !IsDigits(key)) {
      continue;
    }
    auto* entry = list[0];
    MobSkillRef ref;
    ref.skill_id = ReadInt(entry, u"skill", 0);
    ref.slv = ReadInt(entry, u"level", 1);
    // v95：nAction = get(action, 1) - 1，键缺失时落到动作 skill1
    ref.action = ReadInt(entry, u"action", 1);
    ref.effect_after = static_cast<uint64_t>(ReadInt(entry, u"effectAfter", 0));
    ref.after_delay = static_cast<uint64_t>(ReadInt(entry, u"afterDelay", 0));
    if (ref.skill_id <= 0) {
      continue;
    }
    if (ref.action < 1) {
      ref.action = 1;
    }
    ordered[std::stoi(std::string{key.begin(), key.end()})] = ref;
  }
  for (const auto& [index, ref] : ordered) {
    (void)index;
    skills.push_back(ref);
  }
  return skills;
}

bool ServerMobInstance::HasMobSkillEffect(int32_t skill_id, int32_t slv) {
  auto* node =
      WzResource::skill_->find(u"MobSkill/" + ItoS(skill_id) + u".img");
  auto* level = node == nullptr ? nullptr : node->get_child(u"level");
  auto* lv = level == nullptr ? nullptr : level->get_child(ItoS(slv));
  return lv != nullptr && lv->get_child(u"effect") != nullptr;
}

MobSkillLevel ServerMobInstance::LoadMobSkillLevel(int32_t skill_id,
                                                   int32_t slv) {
  MobSkillLevel out;
  static std::flat_map<int64_t, MobSkillLevel> cache;
  const int64_t key = (static_cast<int64_t>(skill_id) << 16) | (slv & 0xFFFF);
  if (auto it = cache.find(key); it != cache.end()) {
    return it->second;
  }

  auto* node =
      WzResource::skill_->find(u"MobSkill/" + ItoS(skill_id) + u".img");
  auto* level = node == nullptr ? nullptr : node->get_child(u"level");
  auto* lv = level == nullptr ? nullptr : level->get_child(ItoS(slv));
  if (lv == nullptr) {
    cache.emplace(key, out);
    return out;
  }

  out.hp_below = ReadInt(lv, u"hp", 0);
  out.mp_con = ReadInt(lv, u"mpCon", 0);
  out.prop = ReadInt(lv, u"prop", 0);
  out.x = ReadInt(lv, u"x", 0);
  out.y = ReadInt(lv, u"y", 0);
  // v95：time / interval 的 WZ 单位是秒，读入后 ×1000 变毫秒
  out.duration = static_cast<uint64_t>(ReadInt(lv, u"time", 0)) * 1000;
  out.interval = static_cast<uint64_t>(ReadInt(lv, u"interval", 0)) * 1000;
  out.count = ReadInt(lv, u"count", -1);
  out.random_target = ReadInt(lv, u"randomTarget", 0) != 0;
  out.direction = ReadInt(lv, u"direction", 0);
  // elemAttr 是单个字符：F 火 / I 冰 / L 雷 / P 毒（v95 char2elem_attr）
  auto* elem_node = lv->get_child(u"elemAttr");
  if (elem_node != nullptr && elem_node->type == wz::Type::String) {
    auto s = static_cast<wz::Property<std::u16string>*>(elem_node)->get();
    if (!s.empty()) {
      switch (s[0]) {
        case u'F':
          out.elem = 1;
          break;
        case u'I':
          out.elem = 2;
          break;
        case u'L':
          out.elem = 4;
          break;
        case u'P':
          out.elem = 8;
          break;
        default:
          break;
      }
    }
  }
  out.limit = ReadInt(lv, u"limit", 0);
  // 召唤类技能（200）的出场方式：被召出来的怪用 Effect/Summon.img/<summonEffect>
  // 出场（095 CMob::Init default 分支 / maplegd MobSkillData.summon_effect）。
  out.summon_effect = ReadInt(lv, u"summonEffect", -1);
  auto lt = ReadPoint(lv, u"lt");
  auto rb = ReadPoint(lv, u"rb");
  out.area = SDL_FRect{
      .x = lt.x,
      .y = lt.y,
      .w = rb.x - lt.x,
      .h = rb.y - lt.y,
  };
  if (auto* children = lv->get_children(); children != nullptr) {
    for (const auto& [name, list] : *children) {
      if (list.empty() || !IsDigits(name)) {
        continue;
      }
      if (list[0]->type != wz::Type::Int) {
        continue;
      }
      out.summon_ids.push_back(
          static_cast<wz::Property<int32_t>*>(list[0])->get());
    }
  }
  // 施法特效挂点（v95 CMob::LoadLayer 的 nPos，读 effect/pos）
  out.effect_pos = ReadInt(lv->get_child(u"effect"), u"pos", 0);
  out.valid = true;
  cache.emplace(key, out);
  return out;
}

void ServerMobInstance::LoadDefaultMob(const std::u16string id,
                                       ServerMob& mob) {
  mob.id = id;
  auto* template_node = LoadMobNode(mob.id);
  // 动作能力看 link 目标（自身 img 只有 info、动作在 link 链上的怪）。
  auto* action_node = LoadMobActionNode(mob.id);

  // v95 CMobTemplate::RegisterMob 的移动能力推导：
  // 有 fly -> 4；有 jump 且能 move -> 3；只能 move -> 1；否则 0
  bool has_move =
      action_node != nullptr && action_node->get_child(u"move") != nullptr;
  bool has_jump =
      action_node != nullptr && action_node->get_child(u"jump") != nullptr;
  bool has_fly =
      action_node != nullptr && action_node->get_child(u"fly") != nullptr;
  // info/escort 非 0 覆盖 fly/jump/move 推导（v95 RegisterMob 的 nEscortType）
  mob.escort_type =
      ReadInt(template_node == nullptr ? nullptr
                                       : template_node->get_child(u"info"),
              u"escort", 0);
  if (mob.escort_type != 0) {
    mob.move_ability = 6;
  } else if (has_fly) {
    mob.move_ability = 4;
  } else if (has_jump && has_move) {
    mob.move_ability = 3;
  } else if (has_move) {
    mob.move_ability = 1;
  } else {
    mob.move_ability = 0;
  }
  mob.action = LoadFineAction(mob.id, mob.move_ability == 4 ? u"fly" : u"stand");
  mob.one_shot = false;
  mob.action_end = 0;
  mob.attack_hit = 0;
  mob.dead = false;
  mob.hspeed = 0;
  mob.vspeed = 0;
  mob.hforce = 0;
  mob.input_x = 0;
  mob.direction = 0;
  mob.jump_check_pending = false;
  mob.jump_check_y = 0;
  mob.jump_check_time = 0;
  mob.think = Window::dt_now_;
  mob.chase_end = 0;
  mob.attack_cd = Window::dt_now_;

  auto* info_node =
      template_node == nullptr ? nullptr : template_node->get_child(u"info");
  mob.hp = ReadInt(info_node, u"maxHP", 1);
  mob.mp = ReadInt(info_node, u"maxMP", 100);
  // 095 takenDamage 的分母：经验按 maxHP 做单位伤害，不随战斗变化。
  mob.max_hp = std::max<int64_t>(mob.hp, 1);

  // walkSpeed = clamp(100 + speed, 10, 140) / 100 * 125，与 v95 属性表一致
  const int walk_speed =
      std::clamp(ReadInt(info_node, u"speed", 0) + 100, 10, 140);
  mob.hspeed_max = static_cast<float>(walk_speed) / 100.0f * kWalkSpeedBase;

  // maplegd MobData.create_movement_attributes：飞行怪的最大速度取
  // info/flySpeed（缺省 0 → 100%），不是 info/speed。Physics.img/flySpeed
  // 是全局 200px/s。
  const int fly_speed_pct =
      std::clamp(ReadInt(info_node, u"flySpeed", 0) + 100, 10, 140);
  const double physics_fly_speed = ReadPhysicsDouble(u"flySpeed", kFlySpeedBase);
  // maplegd 的飞行速度属性：百分比先加 speed_change 再夹 10..140，然后乘 200。
  mob.fly_speed_pct = fly_speed_pct;
  mob.fly_speed_per_pct = static_cast<float>(physics_fly_speed / 100.0);

  // maplegd MobMovementController：每只怪持有独立的 CRand32 实例，飞行追踪/
  // 巡游的随机落点必须从这只怪自己的生成器取，不共用全局 RNG。
  auto seed_rand = [](MobRand32& rng) {
    uint32_t a = 0;
    uint32_t b = 0;
    uint32_t c = 0;
    do {
      a = RandomGameInstance::gen_();
      b = RandomGameInstance::gen_();
      c = RandomGameInstance::gen_();
    } while ((a | b | c) == 0);
    rng.SetSeeds(a, b, c);
  };
  seed_rand(mob.fly_random);
  seed_rand(mob.fly_area_random);
  seed_rand(mob.fly_chase_x_random);
  seed_rand(mob.fly_chase_y_random);
  seed_rand(mob.fly_foothold_random);
  seed_rand(mob.fly_offset_random);
  seed_rand(mob.fly_height_random);
}

void ServerMobInstance::LoadMob(ServerSceneState& scene) {
  std::flat_map<uint32_t, ServerMob> data;
  auto map_id = scene.map_id;
  auto map_node = WzResource::LoadMapNode(map_id);
  if (map_node == nullptr) {
    return;
  }
  auto map_life_node = map_node->get_child(u"life");
  if (map_life_node == nullptr) {
    return;
  }
  auto fhs = FootholdGameInstance::Load(map_id);
  for (auto [key, val] : *map_life_node->get_children()) {
    auto type =
        static_cast<wz::Property<std::u16string>*>(val[0]->get_child(u"type"))
            ->get();
    if (type == u"n") {
      continue;
    }
    ServerMob mob;
    auto mob_node = val[0];
    mob.index = std::stoi(std::string{key.begin(), key.end()});
    mob.id =
        static_cast<wz::Property<std::u16string>*>(mob_node->get_child(u"id"))
            ->get();
    mob.fh = static_cast<wz::Property<int>*>(mob_node->get_child(u"fh"))->get();
    mob.rx0 =
        static_cast<wz::Property<int>*>(mob_node->get_child(u"rx0"))->get();
    mob.rx1 =
        static_cast<wz::Property<int>*>(mob_node->get_child(u"rx1"))->get();

    auto x = static_cast<wz::Property<int>*>(mob_node->get_child(u"x"))->get();
    auto m_fh = fhs.at(mob.fh);
    auto y = m_fh.k.value() * x + m_fh.intercept.value();
    // life 的 cy 是策划摆放高度，优先使用；缺失时回退 foothold 直线方程
    //（斜坡上摆放的怪用方程反推会有偏差）。
    if (auto* cy_node = mob_node->get_child(u"cy");
        cy_node != nullptr && cy_node->type == wz::Type::Int) {
      y = static_cast<wz::Property<int32_t>*>(cy_node)->get();
    }
    // 095 mobTime（秒）：> 0 重生间隔；0 = 死亡动画时长；< 0（任务怪）不重生。
    mob.respawn_ms =
        static_cast<int64_t>(ReadInt(mob_node, u"mobTime", 0)) * 1000;
    mob.pos = {
        static_cast<float>(x),
        static_cast<float>(y),
    };
    mob.spawn_pos = mob.pos;
    mob.page = m_fh.page;
    mob.spawn_fh = mob.fh;
    mob.spawn_page = mob.page;
    LoadDefaultMob(mob.id, mob);
    // 护送怪：v95 的路线由服务器用 opcode 0x130 下发，本工程没有地图脚本通道，
    // 因此沿 foothold 链把"站着的整条平台"取成航点（左端 → 右端），
    // 链太短时退回 life 的 rx0/rx1。
    if (mob.move_ability == 6) {
      std::vector<MobEscortNode> left;
      int32_t cur = fhs.contains(mob.spawn_fh) ? fhs.at(mob.spawn_fh).prev : 0;
      for (int32_t guard = 0; cur != 0 && guard < 32; ++guard) {
        auto it = fhs.find(cur);
        if (it == fhs.end() || !it->second.k.has_value()) {
          break;
        }
        const auto& fh = it->second;
        const float lx = static_cast<float>(std::min(fh.x1, fh.x2));
        const float ly = static_cast<float>(fh.x1 <= fh.x2 ? fh.y1 : fh.y2);
        left.push_back(MobEscortNode{lx, ly, 0});
        cur = fh.prev;
        if (cur == mob.spawn_fh) {
          break;
        }
      }
      std::vector<MobEscortNode> path;
      for (auto it = left.rbegin(); it != left.rend(); ++it) {
        path.push_back(*it);
      }
      cur = fhs.contains(mob.spawn_fh) ? fhs.at(mob.spawn_fh).next : 0;
      for (int32_t guard = 0; cur != 0 && guard < 32; ++guard) {
        auto it = fhs.find(cur);
        if (it == fhs.end() || !it->second.k.has_value()) {
          break;
        }
        const auto& fh = it->second;
        const float rx = static_cast<float>(std::max(fh.x1, fh.x2));
        const float ry = static_cast<float>(fh.x1 >= fh.x2 ? fh.y1 : fh.y2);
        path.push_back(MobEscortNode{rx, ry, 0});
        cur = fh.next;
        if (cur == mob.spawn_fh) {
          break;
        }
      }
      if (path.size() >= 2) {
        mob.escort_path = std::move(path);
        mob.escort_index = 0;
        mob.escort_stop = 0;
      } else {
        ServerMobSystem::RunSetEscortPath(
            mob, static_cast<float>(mob.rx0) + 20.0f,
            static_cast<float>(mob.rx1) - 20.0f, mob.pos.y);
      }
    }
    data[mob.index] = mob;
  }
  scene.mobs = data;
}

void ServerMobInstance::HandleAttack(uint64_t client_id,
                                     fbs::ClientMobAttackT& r) {
  if (!ServerClientInstance::clients_.contains(client_id)) {
    return;
  }
  // 转发给同地图其他客户端（旁观者按 payload.type 显示人物受伤数字）。
  auto map_id = r.map_id;
  auto it = ServerSceneInstance::scenes_.find(map_id);
  if (it == ServerSceneInstance::scenes_.end()) {
    return;
  }
  // maplegd server_field.apply_attack_disease：TARGETINFO 的 attack 序号由
  // 服务端随伤害包下发，客户端受击后原样带回；这里按
  // Mob.wz/<id>.img/info/attack/<n>/disease + level 给玩家挂疾病。
  if (r.attack_index >= 0 && r.mob_index != 0 &&
      it->second.mobs.contains(r.mob_index)) {
    const auto& mob = it->second.mobs.at(r.mob_index);
    auto* mob_node = LoadMobNode(mob.id);
    auto* info = mob_node == nullptr ? nullptr : mob_node->get_child(u"info");
    auto* attack_node =
        info == nullptr ? nullptr : info->get_child(u"attack");
    const std::string key_text = std::to_string(r.attack_index);
    const std::u16string key(key_text.begin(), key_text.end());
    auto* entry =
        attack_node == nullptr ? nullptr : attack_node->get_child(key);
    auto read_int = [](wz::Node* node, const char16_t* name,
                       int32_t def) -> int32_t {
      if (node == nullptr) {
        return def;
      }
      auto* child = node->get_child(name);
      if (child == nullptr || child->type != wz::Type::Int) {
        return def;
      }
      return static_cast<wz::Property<int32_t>*>(child)->get();
    };
    const int32_t disease = read_int(entry, u"disease", 0);
    if (disease >= 120 && disease <= 126) {
      const int32_t level = std::max(1, read_int(entry, u"level", 1));
      const MobSkillLevel skill = LoadMobSkillLevel(disease, level);
      if (skill.valid) {
        const int32_t prop = std::clamp(skill.prop, 0, 100);
        std::uniform_int_distribution<int32_t> roll(1, 100);
        if (prop <= 0 || roll(RandomGameInstance::gen_) <= prop) {
          GameDebuff::DebuffType type{};
          switch (disease) {
            case 120:
              type = GameDebuff::DebuffType::kSeal;
              break;
            case 121:
              type = GameDebuff::DebuffType::kDarkness;
              break;
            case 122:
              type = GameDebuff::DebuffType::kWeaken;
              break;
            case 123:
              type = GameDebuff::DebuffType::kDizz;
              break;
            case 124:
              type = GameDebuff::DebuffType::kCurse;
              break;
            case 125:
              type = GameDebuff::DebuffType::kPoison;
              break;
            default:
              type = GameDebuff::DebuffType::kSlow;
              break;
          }
          int64_t val = 1;
          if (disease == 121 || disease == 125 || disease == 126) {
            val = std::clamp<int64_t>(skill.x, 0, 100);
          }
          ServerCharacterInstance::ApplyPlayerDebuff(
              client_id, type, val, skill.duration, disease,
              static_cast<uint8_t>(level));
        }
      }
    }
  }
  auto clients = it->second.clients;
  clients.erase(client_id);
  fbs::ServerMobAttackT t;
  t.client_id = client_id;
  t.payload = std::move(r.payload);
  for (auto c : clients) {
    ServerResponse::SendToClient(c, t);
  }
}

void ServerMobInstance::HandleServerMv(const fbs::ServerMobMvT& m) {
  auto mob_it = MobGameInstance::data_.find(m.mob_index);
  if (mob_it == MobGameInstance::data_.end()) {
    return;
  }
  auto& data = mob_it->second;
  // 死亡后仍可能有旧地图/旧动作期间的在途普通移动包：不能让它们把已经
  // 播完死亡动画(dead=true)的怪再次拖走。复活由带版本号的可靠通知处理。
  if (data.mob.dead) {
    return;
  }
  // 周期的权威位姿快照：丢弃队列里还没走完的旧段，直接落到服务端的位置/
  // 动作/朝向。丢包后怪物会停在旧位置，靠这份快照纠偏。
  if (m.snapshot && m.payload != nullptr) {
    data.mvs.clear();
    data.mv_elapsed_ms = 0;
    data.rebase_mv = false;
    data.stand_pending = false;
    data.mob.pos.x = m.payload->x2;
    data.mob.pos.y = m.payload->y2;
    data.mob.page = m.payload->page;
    data.mob.flip = m.payload->flip;
    if (!m.payload->action.empty()) {
      data.mob.action = {m.payload->action.begin(), m.payload->action.end()};
      data.mob.ani_index = m.payload->action_index;
      data.mob.ani_animate = m.payload->action_animate;
      data.mob.ani_time = 0;
    }
    return;
  }
  if (data.rebase_mv && m.payload != nullptr) {
    bool allow_rebase = true;
    if (data.mob.action == u"jump") {
      // 起跳前可能刚掉头，客户端画面位置在旧方向一侧；如果直接把新段起点
      // 改到当前画面位置，跳跃第一段会变成朝反方向移动。只有重定位后仍与
      // 服务端原跳跃段同方向时才允许 rebase。
      const float original_dx = m.payload->x2 - m.payload->x1;
      const float rebased_dx = m.payload->x2 - data.mob.pos.x;
      allow_rebase = original_dx == 0.0f
                         ? rebased_dx == 0.0f
                         : (original_dx > 0.0f ? rebased_dx >= 0.0f
                                               : rebased_dx <= 0.0f);
    }
    if (allow_rebase) {
      // 受击时刚把旧移动段清掉，画面位置可能还没走到服务端的 x1。
      // 让第一段新位移从当前画面位置起步，避免怪物在 hit 动作开始时瞬移。
      m.payload->x1 = data.mob.pos.x;
      m.payload->y1 = data.mob.pos.y;
      data.mv_elapsed_ms = 0;
    }
    data.rebase_mv = false;
  }
  auto& mvs = data.mvs;
  mvs.push_back(*m.payload);
}

void ServerMobInstance::HandleServerFlip(const fbs::ServerMobFlipT& m) {
  auto& data = MobGameInstance::data_.at(m.mob_index);
  if (data.mob.dead) {
    return;
  }
  data.mob.flip = m.payload->flip;
}

void ServerMobInstance::HandleServerAction(const fbs::ServerMobActionT& m) {
  auto& data = MobGameInstance::data_.at(m.mob_index);
  auto& mob = data.mob;
  const auto& a = m.payload;
  const std::u16string action{a->action.begin(), a->action.end()};
  // 受击动作（包括 Power Knockback 的击退）会打断怪物当前的移动。
  // 客户端队列里可能还留着受击前朝玩家走的移动段，必须丢掉，否则会
  // 先沿旧段朝玩家滑一下再被击退，看起来像推反了。服务端对受击动作
  // 先发动作、再发本帧位移（见 ServerMobSystem::RunNetworkSync），所以
  // 这里清空不会把本帧新的击退位移一起清掉。
  if (MobLogicSystem::LoadActionType(action) ==
      MobLogicSystem::ActionEnum::kHit) {
    data.stand_pending = false;
    data.mv_elapsed_ms = 0;
    data.mvs.clear();
    data.rebase_mv = true;
  }
  // 死亡动画开始后不能再让客户端继续消化旧的移动段：否则 die 动画播着，
  // 位置还沿上一条移动段滑。这里只清空移动队列，不改位置，直接在当前
  // 显示位置播放死亡动画。
  if (!action.empty() && action.starts_with(u"die")) {
    data.stand_pending = false;
    data.mv_elapsed_ms = 0;
    data.mvs.clear();
    data.rebase_mv = false;
  }
  // 起跳：丢掉起跳前残留的移动段，从当前画面位置续播跳跃的第一段，
  // 避免客户端在 jump 动作下继续沿旧方向的移动段滑行。
  if (!action.empty() && action == u"jump") {
    data.stand_pending = false;
    data.mv_elapsed_ms = 0;
    data.mvs.clear();
    data.rebase_mv = true;
  }
  // 服务端把动作和移动段分开下发；如果 stand 到达时客户端还在播放上一条
  // 移动段，直接切 stand 会出现“站着滑步”。先挂起，RunMv 播完最后一段
  // 再切；其他动作（包括空动作=复活渐显）立即生效并取消挂起。
  if (!action.empty() && action == u"stand" && !data.mvs.empty()) {
    data.stand_pending = true;
    return;
  }
  data.stand_pending = false;
  mob.action = action;
  mob.ani_index = 0;
  mob.ani_time = 0;
  mob.ani_animate = true;

  // 服务器复活时先发空动作：客户端用 stand/fly 显示，并在 1 秒内渐显。
  if (mob.action.empty()) {
    auto node = MobGameInstance::LoadLinkMobNode(mob.id);
    if (node != nullptr && node->get_child(u"stand") != nullptr) {
      mob.action = u"stand";
    } else if (node != nullptr && node->get_child(u"fly") != nullptr) {
      mob.action = u"fly";
    }
    mob.alpha = 0;
    mob.gauge.reset();
    mob.killed = false;
    mob.dead = false;
    mob.revive_time = Window::dt_now_;
    mob.self_buffs.clear();
    mob.pimmune_end = 0;
  }

  auto MobType = MobLogicSystem::LoadActionType(mob.action);
  switch (MobType) {
    case MobLogicSystem::ActionEnum::kDie: {
      mob.killed = true;
      mob.dead = true;
      mob.debuffs = {};
      mob.slows = {};
      mob.self_buffs.clear();
      mob.pimmune_end = 0;
      AudioGameInstance::PlayNow(u"Mob.img/" + mob.id + u"/Die", mob.pos);
      break;
    }
    case MobLogicSystem::ActionEnum::kAttack: {
      // maplegd mob.gd：动作开始时播 Mob/<id>/<动作名>，attack1..8 和
      // skill1..16 各自有独立音效；不能再统一成不存在的 "Attack"。
      std::u16string sound = mob.action;
      if (!sound.empty()) {
        sound[0] = static_cast<char16_t>(std::towupper(sound[0]));
        for (size_t i = 1; i < sound.size(); ++i) {
          sound[i] = static_cast<char16_t>(std::towlower(sound[i]));
        }
      }
      AudioGameInstance::PlayNow(u"Mob.img/" + mob.id + u"/" + sound, mob.pos);
      break;
    }
    default: {
      break;
    }
  }
}

void ServerMobInstance::HandleServerState(const fbs::ServerMobStateT& m) {
  auto& mob = MobGameInstance::data_.at(m.mob_index).mob;
  if (mob.dead) {
    return;
  }
  for (const auto& s : m.payload) {
    switch (s->state) {
      case fbs::StateEnum_HP: {
        // 095 CMob：血条在真正掉血之后才出现，而且只给「自己打到的怪」看
        // （m_tLastHitted 只由本地命中续时）。服务端把伤害排在 attack->delay
        // （出手帧）结算，HP 也到那一刻才下发，所以这里建血条就等于「攻击帧
        // 打到之后才显示」；掉血前的百分比留作红色残影的起点。
        // 判断完全在客户端：CreateAttackPayload 里把打中的怪记上 own_hit，
        // 这里只在 own_hit 还新鲜（2 秒内）时建血条/续时，别人打的怪不显示。
        constexpr uint64_t kOwnHitWindowMs = 2000;
        const int64_t old_hp = mob.hp;
        mob.hp = s->val;
        if (mob.max_hp > 0 && old_hp > 0 && mob.hp < old_hp &&
            mob.own_hit != 0 && Window::dt_now_ - mob.own_hit <= kOwnHitWindowMs) {
          if (!mob.gauge.has_value()) {
            GameGauge g;
            g.hp_percent =
                static_cast<float>(std::clamp<int64_t>(old_hp, 0, mob.max_hp)) /
                static_cast<float>(mob.max_hp);
            g.hp_percent_now = g.hp_percent;
            mob.gauge = g;
          }
          mob.gauge->last_hit = Window::dt_now_;
        }
        break;
      }
      case fbs::StateEnum_BUFF_SKILL: {
        // 怪物自身增益：time 是剩余持续时间（毫秒，0 = 清除）。
        // src_skill/src_lv 是 MobSkill/<id>.img/level/<lv>，客户端据此
        // 在怪物头顶绘制 mob 节点；140 还承担 PImmune 的本地判定。
        const uint64_t now = Window::dt_now_;
        if (s->src_skill == 140) {
          mob.pimmune_end = s->time == 0 ? 0 : now + s->time;
        }
        if (s->src_skill == 0) {
          if (s->time == 0) {
            mob.self_buffs.clear();
          }
          break;
        }
        const int32_t slot =
            MobSelfBuffSlot(static_cast<uint32_t>(s->src_skill));
        if (s->time == 0) {
          mob.self_buffs.erase(slot);
          break;
        }
        GameMobBuff buff;
        buff.skill_id = static_cast<uint32_t>(s->src_skill);
        buff.skill_lv = s->src_lv;
        buff.start = now;
        buff.end = now + s->time;
        mob.self_buffs[slot] = buff;
        break;
      }
      default: {
        break;
      }
    }
  }
}

namespace {

void ApplyMobDeathRewards(
    GameMob& mob, uint64_t killer_id,
    const std::vector<std::unique_ptr<fbs::MobDieExpT>>& exp_entries) {
  // maplegd _award_exp：Curse（124）把本次经验（含队伍加成）减半。
  const bool cursed = CharacterGameInstance::self_.debuffs.contains(
      GameDebuff::DebuffType::kCurse);
  // 095 经验由服务器按 distributeExperience 结算（ServerMobDie.exp 携带
  // 各客户端的分成），本机只入账自己的条目。
  for (const auto& e : exp_entries) {
    if (e == nullptr || e->client_id != ServerMain::local_addr_) {
      continue;
    }
    uint32_t exp = e->exp;
    uint32_t bonus = e->bonus;
    if (cursed) {
      exp /= 2;
      bonus /= 2;
    }
    // 提示显示的是真正入账的数值：先过一遍 AddExp 用的同一套经验倍率
    //（全局获取经验倍率 × 技能经验加成），否则 2 倍经验服上提示还是原始值。
    if (exp > 0) {
      GainLogGameInstance::Add(
          u"", CharacterStatGameInstance::ApplyExpRate(exp),
          GainEnum::kExperience);
    }
    // 095 队伍加成经验单独一条（HeavenMS giveExpToCharacter 的 partyExp），
    // 客户端 gaintip 里用黄色显示（String[3805] "组队加经验(+%d)"）。
    if (bonus > 0) {
      GainLogGameInstance::Add(
          u"", CharacterStatGameInstance::ApplyExpRate(bonus),
          GainEnum::kPartyExperience);
    }
    CharacterStatGameInstance::AddExp(exp + bonus);
    break;
  }
  // 同图队伍成员的击杀也会计入自己的“击杀怪物”任务（ServerMobLifeState
  // 只发给同图玩家，所以这里能收到就代表击杀者和自己在同一张图）。
  bool party_member_kill = false;
  if (killer_id != ServerMain::local_addr_ &&
      PartyGameInstance::data_.has_value()) {
    for (const auto& member : PartyGameInstance::data_->members) {
      if (member.player.client_id == killer_id) {
        party_member_kill = true;
        break;
      }
    }
  }
  if (killer_id == ServerMain::local_addr_ || party_member_kill) {
    QuestGameInstance::UpdateCheckMob(mob.id, 1);
  }
}

void ApplyMobDrops(const std::vector<std::unique_ptr<fbs::DropT>>& drops) {
  // Drop：空掉落列表（没掷中任何道具/任务道具被过滤）不发掉落音效。
  // 之前无论 m.drop 是否为空都会播 Game.img/DropItem，导致“只响声音、
  // 地上什么都没有”。
  bool has_drop = false;
  SDL_FPoint at{};
  for (const auto& dt : drops) {
    if (dt == nullptr) {
      continue;
    }
    ServerDropInstance::HandleServerDt(*dt);
    if (!has_drop) {
      at = SDL_FPoint{dt->x1, dt->y1};
      has_drop = true;
    }
  }
  if (has_drop) {
    AudioGameInstance::PlayNow(u"Game.img/DropItem", at);
  }
}

}  // namespace

void ServerMobInstance::HandleServerDie(const fbs::ServerMobDieT& m) {
  auto& mob = MobGameInstance::data_.at(m.mob_index).mob;
  mob.killed = true;
  ApplyMobDeathRewards(mob, m.client_id, m.exp);
}

void ServerMobInstance::HandleServerDrop(const fbs::ServerMobDropT& m) {
  ApplyMobDrops(m.drop);
  return;
}

void ServerMobInstance::HandleServerMobLifeState(
    const fbs::ServerMobLifeStateT& m) {
  if (m.map_id != SceneSystemInstance::map_id_) {
    return;
  }
  auto mob_it = MobGameInstance::data_.find(m.mob_index);
  if (mob_it == MobGameInstance::data_.end()) {
    return;
  }
  auto& data = mob_it->second;
  auto& mob = data.mob;
  // 重复通知/旧版本：不再执行死亡或复活效果（尤其不能重复结算经验/掉落）。
  // ACK 由 request_handler 统一回（重复也要回，否则服务端会一直重传）。
  if (m.life_version <= mob.life_version) {
    return;
  }
  mob.life_version = m.life_version;

  // 复用现有动作处理：它负责死亡动作的音频/清队列，以及复活空动作的
  // stand/fly 回退、alpha=0 和 revive_time。这里的版本号保证只执行一次。
  fbs::ServerMobActionT action;
  action.mob_index = m.mob_index;
  action.payload = std::make_unique<fbs::ActionT>();
  action.payload->action = m.action;
  action.payload->action_animate = true;
  HandleServerAction(action);

  // 状态通道本身不带位置，靠可靠的死亡/复活消息补齐权威位姿；旧地图/丢失
  // 的移动段不会再把怪物留在错误位置。
  data.mvs.clear();
  data.mv_elapsed_ms = 0;
  data.rebase_mv = false;
  data.stand_pending = false;
  mob.pos = {m.x, m.y};
  mob.page = m.page;
  mob.flip = m.flip;
  mob.hp = m.hp;
  if (m.dead) {
    mob.dead = true;
    mob.killed = true;
    mob.revive_time = 0;
    mob.alpha = 255;
    mob.gauge.reset();
    ApplyMobDeathRewards(mob, m.client_id, m.exp);
    ApplyMobDrops(m.drop);
  } else {
    mob.dead = false;
    mob.killed = false;
    mob.gauge.reset();
  }
  // ACK 由 request_handler 在应用之后统一回（见 ClientRequest::SendAck）。
}

void ServerMobInstance::HandleServerEvent(const fbs::ServerMobEventT& m) {
  if (m.map_id != SceneSystemInstance::map_id_) {
    return;
  }
  for (const auto& ev : m.payload) {
    switch (ev.type) {
      case fbs::MobEventUnion_ServerMobMv: {
        const auto mv = ev.AsServerMobMv();
        HandleServerMv(*mv);
        break;
      }
      case fbs::MobEventUnion_ServerMobFlip: {
        const auto fp = ev.AsServerMobFlip();
        HandleServerFlip(*fp);
        break;
      }
      case fbs::MobEventUnion_ServerMobAction: {
        const auto action = ev.AsServerMobAction();
        auto mob_it = MobGameInstance::data_.find(action->mob_index);
        // dead 的怪只接受 ServerMobLifeState 里的可靠动作；普通事件可能是
        // 死亡前迟到的一个 stand/hit，不能覆盖死亡动画。
        if (mob_it != MobGameInstance::data_.end() &&
            !mob_it->second.mob.dead) {
          HandleServerAction(*action);
        }
        break;
      }
      case fbs::MobEventUnion_ServerMobState: {
        const auto st = ev.AsServerMobState();
        HandleServerState(*st);
        break;
      }
      case fbs::MobEventUnion_ServerMobDie: {
        const auto d = ev.AsServerMobDie();
        HandleServerDie(*d);
        break;
      }
      case fbs::MobEventUnion_ServerMobDrop: {
        const auto d = ev.AsServerMobDrop();
        HandleServerDrop(*d);
        break;
      }
      case fbs::MobEventUnion_ServerMobAttackPlayer: {
        const auto d = ev.AsServerMobAttackPlayer();
        HandleServerAttackPlayer(*d);
        break;
      }
      case fbs::MobEventUnion_ServerMobHitMob: {
        const auto d = ev.AsServerMobHitMob();
        HandleServerHitMob(*d);
        break;
      }
      case fbs::MobEventUnion_ServerMobEffect: {
        const auto d = ev.AsServerMobEffect();
        HandleServerEffect(*d);
        break;
      }
      default: {
        break;
      }
    }
  }
}

void ServerMobInstance::HandleSAttack(uint64_t client_id, fbs::AttackT& at) {
  const auto& attack = at;
  // 伤害数字
  DamageData data = {
      .num = attack.num,
      .type = (DamageData::DamageColor)attack.type,
  };
  GameEffect d = {
      .id = u"",
      .index = 0,
      .time = 0,
      .delay = attack.delay,
      .type = GameEffect::EffectType::kDamage,
      .pos = SDL_FPoint{attack.x, attack.y - 10},
      .z = true,
      .flip = false,
      .data = data,
  };
  EffectGameInstance::data_[7].emplace_back(d);
}

void ServerMobInstance::HandleServerAttack(fbs::ServerMobAttackT& r) {
  HandleSAttack(r.client_id, *r.payload);
}

// 怪物特效：sEffect / sHit / areaWarning / MobSkill effect
void ServerMobInstance::HandleServerEffect(const fbs::ServerMobEffectT& m) {
  if (m.path.empty()) {
    return;
  }
  MobGameInstance::AddEffect(m.mob_index, m.kind,
                         std::u16string{m.path.begin(), m.path.end()}, m.x, m.y,
                         m.x2, m.y2, m.move_ms, m.flip, m.delay);
}

// 怪打怪：伤害已由服务端结算，客户端只画伤害数字（v95 里这条路径纯表现）
void ServerMobInstance::HandleServerHitMob(const fbs::ServerMobHitMobT& m) {
  if (m.payload == nullptr) {
    return;
  }
  HandleSAttack(0, *m.payload);
}

void ServerMobInstance::HandleServerAttackPlayer(
    const fbs::ServerMobAttackPlayerT& m) {
  auto it = MobGameInstance::data_.find(static_cast<int32_t>(m.mob_index));
  if (it == MobGameInstance::data_.end() || m.payload == nullptr) {
    return;
  }
  const auto& g_mob = it->second.mob;

  // 伤害判定完全在客户端：服务端只下发怪物攻击力和目标 client_id。
  if (m.client_id != ServerMain::local_addr_) {
    return;
  }
  // v95 的受击无敌期：无敌期间整次攻击被吞掉
  if (CharacterLogicSystem::self_invincible_cooldown_ >= Window::dt_now_) {
    return;
  }
  // v95 CheckPDamageMiss：bCannotEvade 的怪攻击必定命中（跳过回避判定）。
  const bool cannot_evade =
      ServerMobInstance::LoadMobInfoInt(g_mob.id, u"cannotEvade", 0) != 0;
  SDL_FPoint target_pos = CharacterGameInstance::self_.pos;
  const bool magic = (m.flags & 8) != 0;

  // maplegd DamageFormulas._roll_avoid（CalcDamage::MobAttackHitResult）：
  // 物理攻击先做命中/回避判定，魔法攻击必定命中；和触碰伤害共用
  // CharacterStatGameInstance::RollMobHitTaken（同一套 roll + 保底 + 8% 救助）。
  if (!magic && !cannot_evade &&
      !CharacterStatGameInstance::RollMobHitTaken(
          LoadMobInfoInt(g_mob.id, u"acc", 0),
          LoadMobInfoInt(g_mob.id, u"level", 1))) {
    // 回避：本次攻击无伤害，只在人物头顶飘一个紫色 MISS
    //（BasicEff.img/NoViolet0/Miss，和人物受伤数字同色）。
    fbs::AttackT miss_at{
        .delay = Window::dt_time_,
        .num = 0,
        .x = target_pos.x,
        .y = target_pos.y - 30,
        .type = static_cast<uint8_t>(DamageData::DamageColor::kMissViolet),
    };
    HandleSAttack(0, miss_at);
    // 回避给 1500ms 的触碰无敌（maplegd BodyAttack 的负计时器语义：
    // 挡触碰，但不挡"怪物主动攻击"）。
    CharacterLogicSystem::self_miss_invincible_cooldown_ =
        Window::dt_now_ + 1500;
    // 4200001 灵巧恢复：任意一次闪避成功都要掷 prob%（和触碰闪避同一入口）。
    ApplyNimbleRecovery();
    return;
  }

  // MeowDB「Damage taken」：attack × 1.2~1.4，再按 WDEF（魔法用 MDEF）/
  // 等级减伤。
  auto def = static_cast<double>(magic ? CharacterStatGameInstance::GetMdef()
                                       : CharacterStatGameInstance::GetDef());
  std::uniform_real_distribution<double> dist(1.2, 1.4);
  double attack = static_cast<double>(m.payload->num) *
                  dist(RandomGameInstance::gen_);
  double damage =
      attack * (1.0 - def / (def + 300.0 + 2.0 * attack)) -
      (def / 25.0 +
       static_cast<double>(CharacterGameInstance::self_.level) / 10.0);
  // 095 nInvincible（Invincible）：x% 直接削减最终物理伤害（魔法不受影响）。
  if (!magic && CharacterStatGameInstance::GetBuffDamageReduce() > 0) {
    const double reduce = std::clamp<double>(
        CharacterStatGameInstance::GetBuffDamageReduce(), 0.0, 90.0);
    damage *= 1.0 - reduce / 100.0;
  }
  int64_t final_damage =
      static_cast<int64_t>(std::max(1.0, std::trunc(damage)));
  // 2301003 Bless：一切受到的伤害（含魔法）再按 y% 削减，地板 1 点
  //（maplegd get_bless_absorbed 在玩家受伤的最后一步，Invincible 之后）。
  final_damage = static_cast<int64_t>(CharacterStatGameInstance::ApplyDamageAbsorb(
      static_cast<uint64_t>(std::max<int64_t>(0, final_damage))));

  // v95 CalcPImmune/MImmune：物理/魔法免疫时伤害强制为 1。
  if (!magic && ServerMobInstance::LoadMobInfoInt(g_mob.id, u"PImmune", 0) != 0) {
    final_damage = 1;
  } else if (magic &&
             ServerMobInstance::LoadMobInfoInt(g_mob.id, u"MImmune", 0) != 0) {
    final_damage = 1;
  }
  // v95 bDeadlyAttack：把目标打到剩 1 HP（先于 bMPBurn）。
  if ((m.flags & 1) != 0) {
    final_damage = std::max<int64_t>(
        1, static_cast<int64_t>(CharacterStatGameInstance::GetHp()) - 1);
  }
  // v95 bMPBurn：魔法攻击的伤害强制为 1（后于 bDeadlyAttack，覆盖之）。
  if ((m.flags & 2) != 0) {
    final_damage = 1;
  }
  // v95 bTremble：命中震屏（强度 30.0、1 次，约 300ms）
  if ((m.flags & 4) != 0) {
    CameraGameInstance::Shake(30.0f, 300);
  }

  // 人物受伤：095 玩家受伤数字为紫色（BasicEff.img/NoViolet0）。
  fbs::AttackT at{
      .delay = Window::dt_time_,
      .num = static_cast<uint64_t>(final_damage),
      .x = target_pos.x,
      .y = target_pos.y - 30,
      .type = static_cast<uint8_t>(DamageData::DamageColor::kPurple),
  };
  HandleSAttack(0, at);

  // maplegd player_hits.gd：怪物打中本地角色时播 Mob/<id>/CharDam<攻击序号+1>。
  // 攻击序号由服务端随伤害包下发（MobAttack.index，0 基）；旧包没有该字段时
  // 才退回从当前动作名（attack1..8）里取。
  int32_t attack_index = m.attack_index;
  int attack_no = attack_index >= 0 ? attack_index + 1 : 1;
  if (attack_index < 0 && !g_mob.action.empty()) {
    const char16_t last = g_mob.action.back();
    if (last >= u'1' && last <= u'9') {
      attack_no = last - u'0';
    }
  }
  auto attack_no_text = std::to_string(attack_no);
  AudioGameInstance::PlayNow(
      u"Mob.img/" + g_mob.id + u"/CharDam" +
          std::u16string{attack_no_text.begin(), attack_no_text.end()},
      g_mob.pos);

  CharacterLogicSystem::RunBeingHit(g_mob.pos.x,
                                    static_cast<uint64_t>(final_damage),
                                    m.mob_index);

  // 把真正的伤害数字广播出去：服务端 HandleAttack 会转发给同地图其他客户端，
  // 旁观者按 payload.type 显示同样的紫色数字。
  fbs::ClientMobAttackT cma;
  cma.map_id = SceneSystemInstance::map_id_;
  cma.mob_index = m.mob_index;
  cma.attack_index = attack_index;
  cma.payload = std::make_unique<fbs::AttackT>(at);
  ClientRequest::SendToHost(cma);
}

void ServerMobInstance::HanleServerMob(const std::unique_ptr<fbs::MobT>& m) {
  auto& data = MobGameInstance::data_;
  GameMob g_mob;
  auto tmp = std::format("{:07d}", m->mob_id);
  g_mob.id = {tmp.begin(), tmp.end()};
  g_mob.index = m->mob_index;
  const auto& state = m->state;
  g_mob.action = {
      state->action.begin(),
      state->action.end(),
  };
  g_mob.page = state->page;
  g_mob.flip = state->flip;
  g_mob.pos.x = state->x;
  g_mob.pos.y = state->y;
  g_mob.hp = m->mob_hp;
  g_mob.life_version = m->life_version;
  g_mob.dead = m->dead;
  if (g_mob.dead) {
    g_mob.killed = true;
  }
  auto info_node = MobGameInstance::LoadMobInfo(g_mob.id);
  // 模板缺失（例如当前地图没有加载这种怪物）→ 直接跳过，避免空指针崩溃。
  if (info_node == nullptr) {
    return;
  }
  if (auto* n = info_node->get_child(u"maxHP");
      n != nullptr && n->type == wz::Type::Int) {
    g_mob.max_hp = static_cast<wz::Property<int>*>(n)->get();
  } else {
    g_mob.max_hp = std::max<int64_t>(1, g_mob.hp);
  }
  if (auto* n = info_node->get_child(u"maxMP");
      n != nullptr && n->type == wz::Type::Int) {
    g_mob.mp = static_cast<wz::Property<int>*>(n)->get();
  } else {
    g_mob.mp = 0;
  }
  g_mob.ani_index = 0;
  g_mob.ani_time = 0;
  g_mob.ani_animate = true;

  // 召唤出场（095 CMob::Init 的 default 分支 / maplegd field_mobs.gd::_summon）：
  // appear_type >= 0 表示这只怪是被召出来的 —— Effect/Summon.img/<appear_type>
  // 在出生点播一次（不翻转），怪物在 appear_option + 该动画的 "delay" 毫秒之后
  // 才现身；在这之前不画、不动。
  std::u16string summon_effect_path;
  uint64_t summon_appear_at = 0;
  if (m->appear_type >= 0) {
    auto text = std::to_string(m->appear_type);
    summon_effect_path = u"Summon.img/" + std::u16string(text.begin(), text.end());
    auto* node = WzResource::effect_ == nullptr
                     ? nullptr
                     : WzResource::effect_->find(summon_effect_path);
    if (node != nullptr) {
      const uint64_t option =
          m->appear_option > 0 ? static_cast<uint64_t>(m->appear_option) : 0u;
      // 动画节点自己的 "delay"（maplegd effect.properties["delay"]，缺省 0）。
      uint64_t delay = 0;
      if (auto* dn = node->get_child(u"delay");
          dn != nullptr && dn->type == wz::Type::Int) {
        const auto v = static_cast<wz::Property<int32_t>*>(dn)->get();
        delay = v > 0 ? static_cast<uint64_t>(v) : 0u;
      }
      if (option + delay > 0) {
        g_mob.appear_at = Window::dt_now_ + option + delay;
      }
      summon_appear_at = option;
    } else {
      summon_effect_path.clear();
    }
  }

  // 095：进图补发的怪物状态（服务端 scene 同步的 states）。
  // DEBUFF 的 time 是服务端绝对时间；BUFF_SKILL 的 time 是剩余持续时间。
  for (const auto& s : m->states) {
    if (s->state == fbs::StateEnum_BUFF_SKILL) {
      if (s->src_skill == 140) {
        g_mob.pimmune_end =
            s->time == 0 ? 0 : Window::dt_now_ + s->time;
      }
      if (s->src_skill != 0 && s->time != 0) {
        GameMobBuff buff;
        buff.skill_id = static_cast<uint32_t>(s->src_skill);
        buff.skill_lv = s->src_lv;
        buff.start = Window::dt_now_;
        buff.end = buff.start + s->time;
        g_mob.self_buffs[MobSelfBuffSlot(buff.skill_id)] = buff;
      }
      continue;
    }
    if (s->state != fbs::StateEnum_DEBUFF) {
      continue;
    }
    if (s->time != 0 && s->time <= Window::dt_time_) {
      continue;  // 已过期
    }
    GameDebuff db;
    db.type = static_cast<GameDebuff::DebuffType>(s->val);
    db.val = s->sub_val;
    db.delay = s->delay;
    db.destroy = s->time;
    db.start = Window::dt_now_;
    db.src_skill = s->src_skill;
    if (db.type == GameDebuff::DebuffType::kSlow) {
      g_mob.slows[db.src_skill] = db;
    } else {
      g_mob.debuffs[db.type] = db;
    }
  }

  auto action_type = MobLogicSystem::LoadActionType(g_mob.action);
  if (action_type == MobLogicSystem::ActionEnum::kDie) {
    g_mob.action = u"";
  }

  data[g_mob.index] = {g_mob, {}};
  // 召唤出场特效：在出生点播一次（不翻转）。要放在 data[g_mob.index] 之后 ——
  // AddEffect 用怪物的位置算相对偏移。
  if (!summon_effect_path.empty()) {
    MobGameInstance::AddEffect(g_mob.index, 2, summon_effect_path, g_mob.pos.x,
                               g_mob.pos.y, g_mob.pos.x, g_mob.pos.y, 0, false,
                               summon_appear_at);
  }
  return;
}

void ServerMobInstance::HandleCreateMob(fbs::ClientCreateMobT& r) {
  auto map_id = r.map_id;
  auto& scene = ServerSceneInstance::scenes_[map_id];
  int i = 0;
  for (const auto& mb : r.mobs) {
    ServerMob mob;
    mob.create = true;
    // Summoned mobs must not respawn at the summon point (respawn_ms == 0
    // means "revive after the death animation").
    mob.respawn_ms = -1;
    // scene.mobs is keyed by the WZ "life" key and is sparse (NPC entries are
    // skipped), so size() can collide with a live mob. Use max key + 1.
    uint32_t next_mob_index = 0;
    for (const auto& entry : scene.mobs) {
      next_mob_index = std::max<uint32_t>(
          next_mob_index, static_cast<uint32_t>(entry.first) + 1);
    }
    mob.index = next_mob_index;
    mob.rx0 = INT32_MIN;
    mob.rx1 = INT32_MAX;
    mob.pos = {
        static_cast<float>(mb->state->x),
        static_cast<float>(mb->state->y),
    };
    mob.spawn_pos = mob.pos;
    mob.page = mb->state->page;
    mob.fh = mb->state->fh;
    mob.spawn_fh = mob.fh;
    mob.spawn_page = mob.page;
    auto tmp = std::format("{:07d}", mb->mob_id);
    LoadDefaultMob({tmp.begin(), tmp.end()}, mob);
    scene.mobs[mob.index] = mob;

    r.mobs[i]->mob_index = mob.index;
    r.mobs[i]->mob_hp = mob.hp;
    r.mobs[i]->state->action = {mob.action.begin(), mob.action.end()};
    i++;
  }
  fbs::ServerCreateMobT sct;
  sct.mobs = std::move(r.mobs);
  // 中途造怪是一次性结论：丢了这只怪在别人画面上根本不存在（也打不到）。
  // 走可靠投递，客户端按 mob_index + life_version 幂等。
  const uint64_t key =
      sct.mobs.empty() ? 0 : static_cast<uint64_t>(sct.mobs.front()->mob_index);
  std::vector<uint64_t> client_ids(scene.clients.begin(), scene.clients.end());
  ServerReliableSystem::Publish(ServerReliableSystem::kCreateMob, map_id, key,
                                0, sct, client_ids);
  return;
}

void ServerMobInstance::HandleSCreateMob(fbs::ServerCreateMobT& r) {
  // 可靠通道重传同一批怪时不要再建一遍（那会把已经走开的怪重置回出生姿态）。
  // 用整批内容做签名去重：跨地图不会误判，因为落点坐标也进了签名。
  static std::string last_signature;
  std::string signature;
  signature.reserve(r.mobs.size() * 32);
  for (const auto& m : r.mobs) {
    if (m == nullptr) {
      continue;
    }
    const float x = m->state != nullptr ? m->state->x : 0.0f;
    const float y = m->state != nullptr ? m->state->y : 0.0f;
    signature.append(reinterpret_cast<const char*>(&m->mob_index),
                     sizeof(m->mob_index));
    signature.append(reinterpret_cast<const char*>(&m->mob_id),
                     sizeof(m->mob_id));
    signature.append(reinterpret_cast<const char*>(&m->life_version),
                     sizeof(m->life_version));
    signature.append(reinterpret_cast<const char*>(&x), sizeof(x));
    signature.append(reinterpret_cast<const char*>(&y), sizeof(y));
  }
  if (signature == last_signature) {
    return;
  }
  last_signature = signature;
  for (const auto& m : r.mobs) {
    HanleServerMob(m);
  }
  return;
}

std::vector<ServerMobInstance::MobDrop> ServerMobInstance::LoadMobDrops(
    const std::u16string& mob_id) {
  using CacheType = std::flat_map<std::u16string, std::vector<MobDrop>>;
  static CacheType cache;

  // 使用 try_emplace 一次完成查找和插入
  auto [it, inserted] = cache.try_emplace(mob_id);
  if (!inserted) {
    return it->second;
  }

  auto node = WzResource::ms_->get_root()->find(u"MobDrop.img/" + mob_id);
  if (node == nullptr) {
    return {};
  }

  auto& drops = it->second;
  auto* children = node->get_children();
  drops.reserve(children ? children->size() : 0);

  if (!children) {
    return drops;
  }

  for (auto [k, v] : *children) {
    if (v.empty())
      continue;

    auto* child = v[0];
    if (!child)
      continue;

    auto* min_quantity_prop =
        static_cast<wz::Property<int>*>(child->get_child(u"min_quantity"));
    auto* max_quantity_prop =
        static_cast<wz::Property<int>*>(child->get_child(u"max_quantity"));
    auto* chance_prop =
        static_cast<wz::Property<int>*>(child->get_child(u"chance"));

    if (!min_quantity_prop || !max_quantity_prop || !chance_prop) {
      continue;
    }

    MobDrop md;
    md.id = k;  // 如果后续不需要原字符串，可改为 std::move(k)
    md.min_quantity = min_quantity_prop->get();
    md.max_quantity = max_quantity_prop->get();
    md.rate = chance_prop->get() / 1000000.0f;
    // 掉落表里混着 095 遗留、CW 本地数据没有的道具（如 04031129、部分装备）：
    // 这些 id 没有名字/图标，客户端拾取提示会解空指针闪退，这里直接跳过。
    if (md.id != u"00000000" && !ItemGameInstance::HasItemData(md.id)) {
      continue;
    }
    drops.push_back(std::move(md));
  }

  return drops;
}

std::vector<fbs::DropT> ServerMobInstance::CreateMobDts(
    const std::u16string& mob_id, float x, float y, int page,
    uint64_t owner) {
  auto mob_drops = LoadMobDrops(mob_id);
  // 全局掉落倍率（sdlMS.wz/Game.img/drop_ac，基础值 100 = 1 倍、200 = 2 倍）
  // 直接乘在掉落表的每条概率上，放大到 100% 以上就是必掉。
  const int32_t drop_ac_percent =
      std::max(0, WzResource::LoadGameInt(u"drop_ac", 100));
  const float drop_ac = static_cast<float>(drop_ac_percent) / 100.0f;
  // 全局金币倍率（sdlMS.wz/Game.img/meso_ac，基础值 100 = 1 倍、200 = 2 倍）：
  // 只放大"掉出来的金币数量"，掉不掉金币仍然是上面 drop_ac 那层概率管。
  const int64_t meso_ac =
      std::max(0, WzResource::LoadGameInt(u"meso_ac", 100));
  std::vector<fbs::DropT> dts;
  for (const auto& drop : mob_drops) {
    // maplegd ServerField._can_drop_for：任务道具只在击杀者当前进行中的
    // 任务还需要它时才掉；"only" 道具持有中不再掉。远端玩家的任务状态
    // 不在本进程里，只对本地玩家做这层过滤。
    if (owner == ServerMain::local_addr_ && drop.id != u"00000000") {
      if (auto* info = ItemGameInstance::LoadItemInfo(drop.id, 0);
          info != nullptr) {
        auto read_int = [info](const char16_t* key) {
          auto* node = info->get_child(key);
          return node != nullptr && node->type == wz::Type::Int
                     ? static_cast<wz::Property<int32_t>*>(node)->get()
                     : 0;
        };
        if (read_int(u"quest") != 0 &&
            !QuestGameInstance::WantsItem(drop.id)) {
          continue;
        }
        if (read_int(u"only") != 0 &&
            PackageGameInstance::LoadItemNum(drop.id) > 0) {
          continue;
        }
      }
    }
    auto& gen_ = RandomGameInstance::gen_;
    std::uniform_real_distribution<float> dis(0.0f, 1.0f);
    // 掉落概率按全局掉落倍率放大，超过 100% 按必掉处理。
    const float rate = std::min(1.0f, drop.rate * drop_ac);
    bool success = dis(gen_) <= rate;
    if (!success) {
      continue;
    }
    fbs::DropT dt;
    dt.x1 = x;
    dt.y1 = y;
    dt.page = page;
    // 095 掉落表的金币条目：id 全零（"00000000"），chance 是掉金币的概率。
    // 金额按参考项目 Maple.GD（server_field.gd drop_loot / get_meso_drop）：
    //   非 boss → (floor(2.1 × level) + 3) × rand(90..110) / 100
    //   boss   → 掉落表里的 min_quantity..max_quantity
    // 之前这里落到 Equip 分支，生成 equip_id = 0 的假装备，金币永远掉不出来。
    if (drop.id == u"00000000") {
      int64_t meso = 0;
      if (ServerMobInstance::LoadMobInfoInt(mob_id, u"boss", 0) != 0) {
        std::uniform_int_distribution<int> boss_meso(drop.min_quantity,
                                                     drop.max_quantity);
        meso = boss_meso(gen_);
      } else {
        const int level =
            std::max(1, ServerMobInstance::LoadMobInfoInt(mob_id, u"level", 1));
        const int base = static_cast<int>(std::floor(2.1 * level)) + 3;
        std::uniform_int_distribution<int> roll(90, 110);
        meso = static_cast<int64_t>(base) * roll(gen_) / 100;
      }
      meso = std::max<int64_t>(meso, 1);
      // 全局金币倍率（Game.img/meso_ac）：0 倍时这一条金币掉落干脆不生成，
      // 免得地上躺着一枚 0 金币。
      meso = meso * meso_ac / 100;
      if (meso <= 0) {
        continue;
      }
      fbs::ItemT meso_item;
      meso_item.item_id = 0;
      meso_item.item_num = static_cast<uint32_t>(meso);
      dt.drop.Set(meso_item);
      dts.push_back(dt);
      continue;
    }
    if (ItemGameInstance::CheckItem(drop.id)) {
      auto min_quantity = drop.min_quantity;
      auto max_quantity = drop.max_quantity;
      std::uniform_int_distribution<int> dis(min_quantity, max_quantity);
      int random_num = dis(gen_);
      fbs::ItemT it;
      it.item_id = std::stoi(std::string{drop.id.begin(), drop.id.end()});
      it.item_num = random_num;
      dt.drop.Set(it);
    } else {
      fbs::EquipT et;
      et.equip_id = std::stoi(std::string{drop.id.begin(), drop.id.end()});
      dt.drop.Set(et);
    }
    dts.push_back(dt);
  }
  return dts;
}

std::vector<fbs::DropT> ServerMobInstance::CreateStolenDrop(
    const std::u16string& mob_id, float x, float y, int page,
    uint64_t owner) {
  std::vector<fbs::DropT> result;
  auto mob_drops = LoadMobDrops(mob_id);
  std::vector<const MobDrop*> pool;
  double total_rate = 0.0;
  for (const auto& drop : mob_drops) {
    // maplegd ServerField._drop_stolen：只从 items 行里挑，永远不偷金币；
    // 概率为 0 的行也不参与。
    if (drop.id == u"00000000" || drop.rate <= 0.0f) {
      continue;
    }
    // 与普通掉落相同的任务道具 / only 道具过滤（只对本地玩家有任务数据）。
    if (owner == ServerMain::local_addr_) {
      if (auto* info = ItemGameInstance::LoadItemInfo(drop.id, 0);
          info != nullptr) {
        auto read_int = [info](const char16_t* key) {
          auto* node = info->get_child(key);
          return node != nullptr && node->type == wz::Type::Int
                     ? static_cast<wz::Property<int32_t>*>(node)->get()
                     : 0;
        };
        if (read_int(u"quest") != 0 &&
            !QuestGameInstance::WantsItem(drop.id)) {
          continue;
        }
        if (read_int(u"only") != 0 &&
            PackageGameInstance::LoadItemNum(drop.id) > 0) {
          continue;
        }
      }
    }
    pool.push_back(&drop);
    total_rate += static_cast<double>(drop.rate);
  }
  if (pool.empty() || total_rate <= 0.0) {
    return result;
  }
  std::uniform_real_distribution<double> pick(0.0, total_rate);
  double roll = pick(RandomGameInstance::gen_);
  const MobDrop* chosen = pool.back();
  for (const MobDrop* drop : pool) {
    roll -= static_cast<double>(drop->rate);
    if (roll < 0.0) {
      chosen = drop;
      break;
    }
  }
  fbs::DropT dt;
  dt.x1 = x;
  dt.y1 = y;
  dt.page = page;
  if (ItemGameInstance::CheckItem(chosen->id)) {
    fbs::ItemT it;
    it.item_id = std::stoi(std::string{chosen->id.begin(), chosen->id.end()});
    it.item_num = 1;
    dt.drop.Set(it);
  } else {
    fbs::EquipT et;
    et.equip_id = std::stoi(std::string{chosen->id.begin(), chosen->id.end()});
    dt.drop.Set(et);
  }
  result.push_back(dt);
  return result;
}

namespace {

struct PendingMobDebuff {
  uint32_t map_id = 0;
  uint64_t client_id = 0;
  std::unique_ptr<fbs::MobDebuffT> payload;
};

std::vector<PendingMobDebuff> pending_mob_debuffs;

// maplegd MobDebuffs.DEBUFFS 里与 095 对应的 slow/stun 技能：服务端按
// skill id + level 重算数值和持续时间，客户端只负责上报命中的 mob。
bool ComputeSkillDebuff(uint32_t skill_id, uint8_t skill_lv,
                        GameDebuff::DebuffType type, int64_t* value,
                        uint64_t* duration_ms) {
  if (value == nullptr || duration_ms == nullptr) {
    return false;
  }
  const std::string id_text = std::to_string(skill_id);
  const std::u16string id(id_text.begin(), id_text.end());
  const uint8_t lv = static_cast<uint8_t>(std::max<int32_t>(1, skill_lv));
  auto read = [&](const char16_t* key, int32_t def) -> int32_t {
    return SkillGameInstance::LoadSkiLevelInt(id, lv, key, def);
  };
  switch (skill_id) {
    case 2101002:
    case 2201002: {
      if (type == GameDebuff::DebuffType::kSlow) {
        *value = std::clamp(read(u"speed", 0), 0, 100);
        *duration_ms = static_cast<uint64_t>(std::max(1, read(u"time", 10))) *
                       1000;
        return true;
      }
      if (type == GameDebuff::DebuffType::kAvoidDown) {
        *value = std::max(0, read(u"x", 0));
        *duration_ms = static_cast<uint64_t>(std::max(1, read(u"time", 10))) *
                       1000;
        return true;
      }
      return false;
    }
    case 2201003: {
      if (type != GameDebuff::DebuffType::kSlow) {
        return false;
      }
      *value = std::clamp(read(u"speed", 0), 0, 100);
      *duration_ms =
          static_cast<uint64_t>(std::max(1, read(u"time", 10))) * 1000;
      return true;
    }
    case 2201004: {
      if (type != GameDebuff::DebuffType::kDizz) {
        return false;
      }
      *value = 1;  // maplegd：STUN 固定 1
      *duration_ms = static_cast<uint64_t>(std::max(1, read(u"time", 2000)));
      return true;
    }
    case 3101005: {
      if (type != GameDebuff::DebuffType::kDizz) {
        return false;
      }
      *value = 1;
      *duration_ms =
          static_cast<uint64_t>(std::max(1, read(u"time", 2))) * 1000;
      return true;
    }
    case 3100001: {
      if (type != GameDebuff::DebuffType::kSlow) {
        return false;
      }
      *value = std::clamp(read(u"speed", 0), 0, 100);
      *duration_ms =
          static_cast<uint64_t>(std::max(1, read(u"time", 3))) * 1000;
      return true;
    }
    case 3200001: {
      if (type != GameDebuff::DebuffType::kSlow) {
        return false;
      }
      *value = std::clamp(read(u"speed", 0), 0, 100);
      *duration_ms =
          static_cast<uint64_t>(std::max(1, read(u"time", 3))) * 1000;
      return true;
    }
    case 4201002: {
      if (type != GameDebuff::DebuffType::kDizz) {
        return false;
      }
      *value = 1;
      *duration_ms =
          static_cast<uint64_t>(std::max(1, read(u"subTime", 1500)));
      return true;
    }
    default:
      return false;
  }
}

// maplegd 语义：regular stat（stun 等）后设覆盖；Slow 是 indie 列表求和，
// 单槽近似为"更慢的保留"；DoT 是 per-caster 列表，单槽近似为"每跳更高者保留"。
bool ShouldReplaceMobDebuff(const ServerDebuff& old,
                            const ServerDebuff& incoming, uint64_t now) {
  if (old.db.destroy <= now) {
    return true;
  }
  if (old.src_skill == incoming.src_skill && old.src_lv == incoming.src_lv) {
    return true;  // 同一来源重放：刷新
  }
  switch (incoming.db.type) {
    case GameDebuff::DebuffType::kSlow:
      return incoming.db.val > old.db.val;  // 数值越大越慢
    case GameDebuff::DebuffType::kBurn:
    case GameDebuff::DebuffType::kPoison:
      return incoming.db.val > old.db.val ||
             (incoming.db.val == old.db.val &&
              incoming.db.destroy > old.db.destroy);
    default:
      return true;  // regular：最后设置者赢
  }
}

void ApplyMobDebuffPayload(
    uint32_t map_id, uint64_t client_id,
    std::vector<std::unique_ptr<fbs::MobDebuffT>>& payload) {
  if (payload.empty()) {
    return;
  }
  auto& scene = ServerSceneInstance::scenes_[map_id];
  auto& Mobs = scene.mobs;
  std::vector<std::unique_ptr<fbs::MobDebuffT>> accepted;
  for (auto& db : payload) {
    if (Mobs.contains(db->mob_index)) {
      auto& mb = Mobs.at(db->mob_index);
      if (mb.hp <= 0) {
        continue;
      }
      const auto type = static_cast<GameDebuff::DebuffType>(db->payload->val);
      // 服务端权威校验（与客户端 MobDebuffAllowed 同规则）：boss 免疫
      // stun / slow / freeze / DoT。
      if (ServerMobInstance::LoadMobInfoInt(mb.id, u"boss", 0) != 0 &&
          (type == GameDebuff::DebuffType::kDizz ||
           type == GameDebuff::DebuffType::kSlow ||
           type == GameDebuff::DebuffType::kFreeze ||
           type == GameDebuff::DebuffType::kBurn ||
           type == GameDebuff::DebuffType::kPoison)) {
        continue;
      }
      if (db->payload->time <= Window::dt_time_) {
        continue;  // 已过期的包不再落库
      }
      // maplegd 表里的 slow/stun 技能：服务端按 skill id/level 重算数值和
      // 持续时间（客户端只决定命中了哪些 mob）。
      {
        int64_t override_val = 0;
        uint64_t override_duration = 0;
        if (ComputeSkillDebuff(db->payload->src_skill, db->payload->src_lv,
                               type, &override_val, &override_duration) &&
            override_duration > 0) {
          db->payload->sub_val = override_val;
          db->payload->time = Window::dt_time_ + override_duration;
        }
      }
      ServerDebuff sd;
      GameDebuff debuff;
      debuff.type = type;
      const uint64_t packed =
          static_cast<uint64_t>(db->payload->sub_val);
      debuff.val = static_cast<int64_t>(packed & 0xFFFF);
      debuff.val2 = static_cast<int64_t>((packed >> 16) & 0xFFFF);
      debuff.delay = db->payload->delay;
      debuff.destroy = db->payload->time;

      sd.client_id = client_id;
      sd.db = debuff;
      sd.src_skill = db->payload->src_skill;
      sd.src_lv = db->payload->src_lv;
      if (type == GameDebuff::DebuffType::kSlow) {
        // maplegd MobDebuffs.apply：IndieSlow 按来源保存；2101002 /
        // 2201002 只在没有任何同类减速时生效。
        const uint32_t src = db->payload->src_skill;
        if ((src == 2101002 || src == 2201002) &&
            (mb.slows.contains(2101002) || mb.slows.contains(2201002))) {
          continue;
        }
        mb.slows[src] = sd;
        accepted.push_back(std::move(db));
        continue;
      }
      auto existing = mb.debuffs.find(debuff.type);
      if (existing != mb.debuffs.end() &&
          !ShouldReplaceMobDebuff(existing->second, sd, Window::dt_time_)) {
        continue;  // 旧状态更强（Slow/DoT）或同槽更晚：不覆盖
      }
      mb.debuffs[debuff.type] = sd;

      // 迷惑：nDazzle_ 存施法者角色 ID，0 表示未被迷惑
      if (debuff.type == GameDebuff::DebuffType::kDazzle) {
        mb.dazzle_owner = client_id;
        mb.dazzle_end = debuff.destroy;
        // v95 构造函数里 m_tLastHitDazzledMob = 出生时刻 ⇒ 前 2 秒不撞击
        mb.dazzle_cd = Window::dt_now_ + 2000;  // v95 m_tLastHitDazzledMob 的 2000ms
      }
      accepted.push_back(std::move(db));
    }
  }
  if (accepted.empty()) {
    return;
  }
  fbs::ServerMobDebuffT smd;
  smd.payload = std::move(accepted);
  for (auto c : scene.clients) {
    ServerResponse::SendToClient(c, smd);
  }
}

// DoT 列表（maplegd MOB_STAT_SET.dots）：按 (caster, skill) 唯一；ticks=0 移除。
void ApplyMobDotsPayload(
    uint32_t map_id, uint64_t client_id,
    std::vector<std::unique_ptr<fbs::MobDotSetT>>& sets) {
  if (sets.empty()) {
    return;
  }
  auto& scene = ServerSceneInstance::scenes_[map_id];
  auto& Mobs = scene.mobs;
  const uint64_t now = Window::dt_time_;
  std::vector<std::unique_ptr<fbs::MobDotSetT>> accepted;
  for (auto& set : sets) {
    if (!Mobs.contains(set->mob_index)) {
      continue;
    }
    auto& mb = Mobs.at(set->mob_index);
    if (mb.hp <= 0) {
      continue;
    }
    // maplegd：boss 不吃 DoT。
    if (ServerMobInstance::LoadMobInfoInt(mb.id, u"boss", 0) != 0) {
      continue;
    }
    auto out = std::make_unique<fbs::MobDotSetT>();
    out->mob_index = set->mob_index;
    for (auto& d : set->dots) {
      if (d == nullptr) {
        continue;
      }
      // 统一用网络 client_id 作为归属键（与 MobHit.hit_id 一致，经验/掉落
      // 结算都按它），客户端传的 character id 只用于它自己的 key。
      d->caster_id = client_id;
      if (d->ticks <= 0) {
        std::erase_if(mb.dots, [&](const ServerMobDot& x) {
          return x.caster_id == d->caster_id && x.skill_id == d->skill_id;
        });
        auto rm = std::make_unique<fbs::MobDotT>();
        rm->caster_id = d->caster_id;
        rm->skill_id = d->skill_id;
        rm->ticks = 0;
        out->dots.push_back(std::move(rm));
        continue;
      }
      if (d->damage <= 0 || d->interval_ms == 0) {
        continue;
      }
      ServerMobDot dot;
      dot.caster_id = d->caster_id;
      dot.skill_id = d->skill_id;
      dot.skill_lv = d->skill_lv;
      dot.damage = std::clamp<int64_t>(d->damage, 0, 1000000000);
      dot.interval = std::clamp<uint32_t>(d->interval_ms, 100, 60000);
      dot.ticks = std::clamp<int32_t>(d->ticks, 1, 1000);
      dot.next = now + dot.interval;
      bool replaced = false;
      for (auto& old : mb.dots) {
        if (old.caster_id == dot.caster_id && old.skill_id == dot.skill_id) {
          old = dot;
          replaced = true;
          break;
        }
      }
      if (!replaced) {
        mb.dots.push_back(dot);
      }
      auto copy = std::make_unique<fbs::MobDotT>();
      copy->caster_id = dot.caster_id;
      copy->skill_id = dot.skill_id;
      copy->skill_lv = dot.skill_lv;
      copy->damage = dot.damage;
      copy->interval_ms = static_cast<uint32_t>(dot.interval);
      copy->ticks = dot.ticks;
      out->dots.push_back(std::move(copy));
    }
    if (!out->dots.empty()) {
      accepted.push_back(std::move(out));
    }
  }
  if (accepted.empty()) {
    return;
  }
  fbs::ServerMobDebuffT smd;
  smd.dots = std::move(accepted);
  for (auto c : scene.clients) {
    ServerResponse::SendToClient(c, smd);
  }
}

}  // namespace

void ServerMobInstance::HandleDebuff(uint64_t client_id,
                                     fbs::ClientMobDebuffT& r) {
  const uint64_t now = Window::dt_time_;
  std::vector<std::unique_ptr<fbs::MobDebuffT>> due;
  for (auto& db : r.payload) {
    if (db->payload->delay > now) {
      pending_mob_debuffs.push_back(
          PendingMobDebuff{r.map_id, client_id, std::move(db)});
    } else {
      due.push_back(std::move(db));
    }
  }
  ApplyMobDebuffPayload(r.map_id, client_id, due);
  ApplyMobDotsPayload(r.map_id, client_id, r.dots);
}

void ServerMobInstance::RunPendingDebuffs() {
  const uint64_t now = Window::dt_time_;
  for (auto it = pending_mob_debuffs.begin();
       it != pending_mob_debuffs.end();) {
    if (it->payload->payload->delay <= now) {
      std::vector<std::unique_ptr<fbs::MobDebuffT>> due;
      due.push_back(std::move(it->payload));
      const auto map_id = it->map_id;
      const auto client_id = it->client_id;
      it = pending_mob_debuffs.erase(it);
      ApplyMobDebuffPayload(map_id, client_id, due);
    } else {
      ++it;
    }
  }
}

void ServerMobInstance::ClearPendingDebuffs(uint32_t map_id,
                                            uint32_t mob_index) {
  std::erase_if(pending_mob_debuffs, [map_id, mob_index](const auto& p) {
    return p.map_id == map_id && p.payload->mob_index == mob_index;
  });
}

void ServerMobInstance::HandleSDebuff(fbs::ServerMobDebuffT& r) {
  auto& Mobs = MobGameInstance::data_;
  const uint64_t now = Window::dt_time_;
  for (const auto& db : r.payload) {
    if (!Mobs.contains(db->mob_index)) {
      continue;
    }
    auto& mb = Mobs.at(db->mob_index).mob;
    const auto type = static_cast<GameDebuff::DebuffType>(db->payload->val);
    const uint32_t src = db->payload->src_skill;
    // time == 0：服务端的 reset（地图 MOB_STAT_RESET 语义），直接移除。
    if (db->payload->time == 0) {
      if (type == GameDebuff::DebuffType::kSlow) {
        mb.slows.erase(src);
      } else {
        mb.debuffs.erase(type);
      }
      continue;
    }
    if (db->payload->time <= now) {
      continue;
    }
    GameDebuff debuff;
    debuff.type = type;
    const uint64_t packed =
        static_cast<uint64_t>(db->payload->sub_val);
    debuff.val = static_cast<int64_t>(packed & 0xFFFF);
    debuff.val2 = static_cast<int64_t>((packed >> 16) & 0xFFFF);
    debuff.delay = db->payload->delay;
    debuff.destroy = db->payload->time;
    debuff.start = Window::dt_now_;
    debuff.src_skill = src;
    if (type == GameDebuff::DebuffType::kSlow) {
      if (auto old = mb.slows.find(src);
          old != mb.slows.end() && old->second.destroy > now) {
        debuff.start = old->second.start;
      }
      mb.slows[src] = debuff;
    } else {
      if (auto old = mb.debuffs.find(type);
          old != mb.debuffs.end() && old->second.src_skill == src &&
          old->second.destroy > now) {
        debuff.start = old->second.start;
      }
      mb.debuffs[debuff.type] = debuff;
    }
  }
  // DoT 列表：服务端 tick，客户端只保存用于表现。
  for (const auto& set : r.dots) {
    if (set == nullptr || !Mobs.contains(set->mob_index)) {
      continue;
    }
    auto& mb = Mobs.at(set->mob_index).mob;
    for (const auto& d : set->dots) {
      if (d == nullptr) {
        continue;
      }
      auto it = std::find_if(
          mb.dots.begin(), mb.dots.end(), [&](const GameMobDot& x) {
            return x.caster_id == d->caster_id &&
                   x.skill_id == d->skill_id;
          });
      if (d->ticks <= 0) {
        if (it != mb.dots.end()) {
          mb.dots.erase(it);
        }
        continue;
      }
      GameMobDot dot;
      dot.caster_id = d->caster_id;
      dot.skill_id = d->skill_id;
      dot.skill_lv = d->skill_lv;
      dot.damage = d->damage;
      dot.interval = d->interval_ms == 0 ? 1000 : d->interval_ms;
      dot.ticks = d->ticks;
      dot.end = now + dot.interval * static_cast<uint64_t>(dot.ticks);
      if (it != mb.dots.end()) {
        *it = dot;
      } else {
        mb.dots.push_back(dot);
      }
    }
  }
}

}  // namespace sdlms
