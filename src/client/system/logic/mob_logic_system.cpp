#include "src/client/system/logic/mob_logic_system.h"

#include "src/client/game/game_debuff.h"
#include "src/client/game/game_effect.h"
#include "src/client/game/game_mob.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/request/client_request.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_mob_instance.h"

#include <wz/Node.h>
#include <wz/Property.h>
#include <wz/Wz.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <flat_map>
#include <functional>
#include <limits>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

namespace sdlms {

// 4200001 灵巧恢复（bandit.cpp）：闪避成功时按 WZ prop% 概率回 x% HP / y% MP。
void ApplyNimbleRecovery();

namespace {

constexpr uint64_t kReviveFadeMs = 1000;



std::string LoadFrameIndex(uint32_t ani_index, int32_t canvas_count,
                           bool zigzag) {
  if (canvas_count <= 0) {
    return "0";
  }
  if (zigzag && canvas_count >= 2 && ani_index >= canvas_count) {
    uint32_t period = static_cast<uint32_t>(2 * (canvas_count - 1));
    uint32_t phase = ani_index % period;
    uint32_t frame_i = (phase <= static_cast<uint32_t>(canvas_count - 1))
                           ? phase
                           : (period - phase);
    return std::to_string(frame_i);
  }
  return std::to_string(ani_index);
}

// 动作节点下的纯数字帧数。不能直接用 children_count()：攻击动作
// （attack1..8/attackF）在帧之外还挂着 info 子节点（攻击判定数据），
// 把 info 当成一帧会让动画多走一格并停在 info 上，
// RenderMob 取不到该帧就不画，怪物会在攻击动作末尾"消失"。
int32_t CountFrameChildren(wz::Node* action_node) {
  if (action_node == nullptr) {
    return 0;
  }
  int32_t count = 0;
  for (auto&& [name, nodes] : action_node->children) {
    (void)nodes;
    if (!name.empty() && name[0] >= u'0' && name[0] <= u'9') {
      ++count;
    }
  }
  return count;
}


uint32_t LoadFrameCount(wz::Node* action_node, bool zigzag) {
  if (action_node == nullptr) {
    return 0;
  }
  int32_t canvas_count = CountFrameChildren(action_node);
  if (canvas_count <= 0) {
    return 0;
  }
  if (!zigzag) {
    return static_cast<uint32_t>(canvas_count);
  }
  return static_cast<uint32_t>((canvas_count - 1) * 2 + 1);
}

uint32_t LoadFrameDelay(wz::Node* action_node, const std::string& frame_index) {
  if (action_node == nullptr) {
    return 100;
  }
  auto* canvas_node = action_node->get_child(frame_index);
  if (canvas_node == nullptr) {
    return 100;
  }
  auto* delay_node = canvas_node->get_child(u"delay");
  if (delay_node == nullptr) {
    return 100;
  }
  if (delay_node->type == wz::Type::String) {
    auto delay = static_cast<wz::Property<std::u16string>*>(delay_node)->get();
    return static_cast<uint32_t>(
        std::stoi(std::string{delay.begin(), delay.end()}));
  }
  if (delay_node->type == wz::Type::Int) {
    return static_cast<uint32_t>(
        static_cast<wz::Property<int32_t>*>(delay_node)->get());
  }
  return 100;
}

int32_t LoadInt(wz::Node* node, const char16_t* key, int32_t def) {
  if (node == nullptr) {
    return def;
  }
  auto* child = node->get_child(key);
  if (child == nullptr || child->type != wz::Type::Int) {
    return def;
  }
  return static_cast<wz::Property<int32_t>*>(child)->get();
}


int32_t AdjustMobDamageByDefense(double attack, int32_t pdd,
                                 int32_t player_level) {
  double t = attack;
  double def = static_cast<double>(pdd);
  double damage =
      t * (1.0 - def / (def + 300.0 + 2.0 * t)) -
      (def / 25.0 + static_cast<double>(player_level) / 10.0);
  return static_cast<int32_t>(std::max(1.0, std::trunc(damage)));
}

// 当前动作帧的 canvas 节点（UOL 已解开）；没有动画 / 图 / 该帧时返回
// nullptr。LoadRect / LoadHitRects 共用，免得同一帧查两遍 WZ。
wz::Node* LoadMobFrameNode(const GameMob& g_mob) {
  if (g_mob.action.empty()) {
    return nullptr;
  }
  auto mob_node = MobGameInstance::LoadLinkMobNode(g_mob.id);
  if (mob_node == nullptr) {
    return nullptr;
  }
  auto mob_action_node = mob_node->get_child(g_mob.action);
  if (mob_action_node == nullptr) {
    return nullptr;
  }
  bool zigzag = mob_action_node->get_child(u"zigzag") == nullptr ? false : true;
  int32_t canvas_count = CountFrameChildren(mob_action_node);
  auto frame_index = LoadFrameIndex(g_mob.ani_index, canvas_count, zigzag);
  auto texture_node = mob_action_node->get_child(frame_index);
  if (texture_node == nullptr) {
    return nullptr;
  }
  if (texture_node->type == wz::Type::UOL) {
    texture_node =
        static_cast<wz::Property<wz::WzUOL>*>(texture_node)->get_uol();
  }
  return texture_node;
}

// 帧里的一个 lt/rb 矩形换算成地图坐标：加 g_mob.pos，flip==1 时左右镜像
// （maplegd BodyAttack._mirror：x = -rb.x）。缺 lt 或 rb 时返回 nullopt。
std::optional<SDL_FRect> LoadMobFrameRect(wz::Node* node,
                                          const GameMob& g_mob) {
  if (node == nullptr || node->get_child(u"lt") == nullptr ||
      node->get_child(u"rb") == nullptr) {
    return std::nullopt;
  }
  auto lt = WzResource::LoadFpoint(node->get_child(u"lt"));
  auto rb = WzResource::LoadFpoint(node->get_child(u"rb"));
  SDL_FRect rect{
      .x = lt.x,
      .y = lt.y,
      .w = rb.x - lt.x,
      .h = rb.y - lt.y,
  };
  rect.x += g_mob.pos.x;
  rect.y += g_mob.pos.y;
  if (g_mob.flip == 1) {
    rect.x += 2 * (g_mob.pos.x - rect.x) - rect.w;
  }
  return rect;
}

}  // namespace

MobLogicSystem::ActionEnum MobLogicSystem::LoadActionType(
    const std::u16string& action) {
  const static std::flat_map<std::u16string, ActionEnum> MapName = {
      {u"", ActionEnum::kRevive},        {u"stand", ActionEnum::kStand},
      {u"move", ActionEnum::kMove},      {u"jump", ActionEnum::kJump},
      {u"fly", ActionEnum::kFly},        {u"swim", ActionEnum::kSwim},
      {u"hit1", ActionEnum::kHit},       {u"hit2", ActionEnum::kHit},
      {u"hit3", ActionEnum::kHit},       {u"hit4", ActionEnum::kHit},
      {u"hit5", ActionEnum::kHit},       {u"hit6", ActionEnum::kHit},
      {u"hit7", ActionEnum::kHit},       {u"hit8", ActionEnum::kHit},
      {u"hit9", ActionEnum::kHit},       {u"hitF", ActionEnum::kHit},
      {u"die1", ActionEnum::kDie},
      {u"die2", ActionEnum::kDie},       {u"dieF", ActionEnum::kDie},
      {u"attack1", ActionEnum::kAttack}, {u"attack2", ActionEnum::kAttack},
      {u"attack3", ActionEnum::kAttack}, {u"attack4", ActionEnum::kAttack},
      {u"attack5", ActionEnum::kAttack}, {u"attack6", ActionEnum::kAttack},
      {u"attack7", ActionEnum::kAttack}, {u"attack8", ActionEnum::kAttack},
      {u"attackF", ActionEnum::kAttack},


      {u"skill1", ActionEnum::kAttack},  {u"skill2", ActionEnum::kAttack},
      {u"skill3", ActionEnum::kAttack},  {u"skill4", ActionEnum::kAttack},
      {u"skill5", ActionEnum::kAttack},  {u"skill6", ActionEnum::kAttack},
      {u"skill7", ActionEnum::kAttack},  {u"skill8", ActionEnum::kAttack},
      {u"skill9", ActionEnum::kAttack},  {u"skill10", ActionEnum::kAttack},
      {u"skill11", ActionEnum::kAttack}, {u"skill12", ActionEnum::kAttack},
      {u"skill13", ActionEnum::kAttack}, {u"skill14", ActionEnum::kAttack},
      {u"skill15", ActionEnum::kAttack}, {u"skill16", ActionEnum::kAttack},

      {u"rope", ActionEnum::kMove},
  };
  auto it = MapName.find(action);
  if (it == MapName.end()) {
    return ActionEnum::kStand;
  }
  return it->second;
}

bool MobLogicSystem::IsOneShotAction(ActionEnum action_type) {
  return action_type == ActionEnum::kAttack ||
         action_type == ActionEnum::kHit || action_type == ActionEnum::kDie;
}

std::optional<SDL_FRect> MobLogicSystem::LoadRect(const GameMob& g_mob) {
  return LoadMobFrameRect(LoadMobFrameNode(g_mob), g_mob);
}

std::vector<SDL_FRect> MobLogicSystem::LoadHitRects(const GameMob& g_mob) {
  // maplegd Mob.get_hit_areas（CMobPool::FindHitMobInRect 0x141D8C050）：
  // 先帧的 lt/rb（不内缩，也就是 LoadRect），再帧里 rect/<n> 的附加矩形
  // （多部位怪的长矛 / 尾巴 / 上半身，会伸出画布之外）。maplegd 的
  // get_frame_parts 按 0、1、2… 顺序取，遇到第一个缺口就停。
  std::vector<SDL_FRect> rects;
  auto* frame = LoadMobFrameNode(g_mob);
  if (frame == nullptr) {
    return rects;
  }
  if (auto body = LoadMobFrameRect(frame, g_mob); body.has_value()) {
    rects.push_back(*body);
  }
  auto* parts = frame->get_child(u"rect");
  if (parts != nullptr) {
    for (int32_t i = 0;; ++i) {
      auto num = std::to_string(i);
      auto* part = parts->get_child(std::u16string{num.begin(), num.end()});
      if (part == nullptr) {
        break;
      }
      if (auto rect = LoadMobFrameRect(part, g_mob);
          rect.has_value() && rect->w > 0.0f && rect->h > 0.0f) {
        rects.push_back(*rect);
      }
    }
  }
  return rects;
}

std::optional<SDL_FPoint> MobLogicSystem::LoadHead(GameMob& g_mob) {
  if (g_mob.action.empty()) {
    return std::nullopt;
  }
  auto mob_node = MobGameInstance::LoadLinkMobNode(g_mob.id);
  if (mob_node == nullptr) {
    return std::nullopt;
  }
  auto mob_action_node = mob_node->get_child(g_mob.action);
  if (mob_action_node == nullptr) {
    return std::nullopt;
  }
  bool zigzag = mob_action_node->get_child(u"zigzag") == nullptr ? false : true;
  int32_t canvas_count = CountFrameChildren(mob_action_node);
  auto frame_index = LoadFrameIndex(g_mob.ani_index, canvas_count, zigzag);

  auto texture_node = mob_action_node->get_child(frame_index);
  if (texture_node == nullptr) {
    return std::nullopt;
  }
  if (texture_node->type == wz::Type::UOL) {
    texture_node =
        static_cast<wz::Property<wz::WzUOL>*>(texture_node)->get_uol();
  }
  auto* head_node =
      texture_node == nullptr ? nullptr : texture_node->get_child(u"head");
  if (head_node != nullptr) {
    auto head = WzResource::LoadFpoint(head_node);
    g_mob.head_point = head;
    g_mob.head_point_valid = true;
    return head;
  }
  // maplegd Mob._show_frame：当前帧没有 head 时沿用上一帧的 head_point。
  if (g_mob.head_point_valid) {
    return g_mob.head_point;
  }
  return std::nullopt;
}

void MobLogicSystem::RunCollision() {
  // 触碰伤害的无敌窗口：命中无敌（self_invincible_cooldown_）或回避无敌
  //（self_miss_invincible_cooldown_，maplegd 用负计时器实现，两者都 1500ms，
  // 区别是回避的无敌不挡"怪物主动攻击"）。
  if (CharacterLogicSystem::self_invincible_cooldown_ >= Window::dt_now_ ||
      CharacterLogicSystem::self_miss_invincible_cooldown_ >= Window::dt_now_) {
    return;
  }
  auto& self = CharacterGameInstance::self_;
  if (self.action == u"dead") {
    return;
  }
  const auto c_r = CharacterLogicSystem::LoadRect(self);
  GameMob* nearest = nullptr;
  float nearest_dis = std::numeric_limits<float>::max();
  for (auto& m : MobGameInstance::data_ | std::views::values) {
    // 复活渐显尚未结束时，怪物不产生碰撞伤害。
    if (m.mob.revive_time != 0 &&
        Window::dt_now_ - m.mob.revive_time < kReviveFadeMs) {
      continue;
    }
    auto action_type = LoadActionType(m.mob.action);
    if (action_type == ActionEnum::kRevive || action_type == ActionEnum::kDie) {
      continue;
    }
    if (m.mob.hp <= 0) {
      continue;
    }
    auto m_r = LoadRect(m.mob);
    if (!m_r.has_value()) {
      continue;
    }

    {
      auto* info = MobGameInstance::LoadMobInfo(m.mob.id);
      if (info == nullptr) {
        continue;
      }
      auto* ba = info->get_child(u"bodyAttack");
      if (ba == nullptr || ba->type != wz::Type::Int ||
          static_cast<wz::Property<int32_t>*>(ba)->get() == 0) {
        continue;
      }
    }
    if (SDL_HasRectIntersectionFloat(&m_r.value(), &c_r)) {
      auto dx = self.pos.x - m.mob.pos.x;
      auto dy = self.pos.y - m.mob.pos.y;
      const float dis = dx * dx + dy * dy;
      if (nearest == nullptr || dis < nearest_dis) {
        nearest = &m.mob;
        nearest_dis = dis;
      }
    }
  }
  if (nearest != nullptr) {
    // 4001001 Dark Sight：隐身期间怪物看不到玩家，不产生触碰伤害。
    // 不能只依赖 DarkSight 的 frame 每帧刷新 self_invincible_cooldown_：
    // MobLogicSystem 在 SkillLogicSystem 之前运行，而进图淡入结束的最后一帧
    // 会把无敌窗口写成当前时间；下一帧 SkillLogicSystem 还没刷新，碰撞判定
    // 就已经先跑了一次，进图瞬间会被贴身的怪物碰到。这里直接按当前 buff 判定。
    // 只在真的碰到怪时才扫一遍 ski_（碰不到时每帧扫是白费）。
    if (std::ranges::any_of(SkillGameInstance::ski_, [](const GameSkill& s) {
          return s.id == u"4001001";
        })) {
      return;
    }
    GameMob& mob = *nearest;

    auto* info = MobGameInstance::LoadMobInfo(mob.id);
    auto& self = CharacterGameInstance::self_;
    // maplegd DamageFormulas._roll_avoid（CalcDamage::MobAttackHitResult）：
    // 触碰伤害的命中/回避判定，统一走 CharacterStatGameInstance::
    // RollMobHitTaken（roll + 保底 + 8% 救助，和怪物主动攻击同一套）。
    const int32_t mob_acc = LoadInt(info, u"acc", 0);
    const int32_t mob_level = LoadInt(info, u"level", 0);
    if (!CharacterStatGameInstance::RollMobHitTaken(mob_acc, mob_level)) {
      // 回避成功：不结算伤害、不击退、不播放受击动作，只在头顶飘一个
      // 紫色 MISS（BasicEff.img/NoViolet0/Miss，和人物受伤数字同色）。
      fbs::AttackT miss_at{
          .delay = Window::dt_time_,
          .num = 0,
          .x = self.pos.x,
          .y = self.pos.y - 30,
          .type = static_cast<uint8_t>(DamageData::DamageColor::kMissViolet),
      };
      ServerMobInstance::HandleSAttack(0, miss_at);
      // 回避也会给 1500ms 的触碰无敌（maplegd BodyAttack 的负计时器语义：
      // 挡触碰，但不挡"怪物主动攻击"）。
      CharacterLogicSystem::self_miss_invincible_cooldown_ =
          Window::dt_now_ + 1500;
      // 4200001 灵巧恢复（侠客）：闪避成功时按 prop% 概率回 x% HP / y% MP。
      ApplyNimbleRecovery();
      return;
    }

    int32_t pad = LoadInt(info, u"PADamage", 0);
    if (pad <= 0) {
      pad = 1;
    }
    std::uniform_real_distribution<double> dist(1.2, 1.4);
    uint64_t hit_num = static_cast<uint64_t>(AdjustMobDamageByDefense(
        static_cast<double>(pad) * dist(RandomGameInstance::gen_),
        CharacterStatGameInstance::GetDef(), self.level));
    // 2301002 神之保护：接触伤害按 x% 直接削减（maplegd 只对 attack == null
    // 的 touch 伤害乘 invincible_rate）。
    const int32_t reduce = CharacterStatGameInstance::GetBuffDamageReduce();
    if (reduce > 0) {
      hit_num = std::max<uint64_t>(
          1, hit_num * static_cast<uint64_t>(100 - std::min(100, reduce)) /
                 100);
    }
    // 2301003 Bless：一切受到的伤害再按 y% 削减（maplegd get_bless_absorbed
    // 在 _take_damage 里对触碰/攻击/陷阱统一生效），地板 1 点。
    hit_num = CharacterStatGameInstance::ApplyDamageAbsorb(hit_num);
    // 承伤回调可能结束当前 buff（Meso Saver 的致命伤分支会 erase 自己）；
    // 先快照回调，避免遍历 vector 时被 erase 导致迭代器失效。
    std::vector<std::function<uint64_t(GameMob*, uint64_t)>> hit_handlers;
    hit_handlers.reserve(SkillGameInstance::ski_.size());
    for (const auto& buf : SkillGameInstance::ski_) {
      if (buf.hit) {
        hit_handlers.push_back(buf.hit);
      }
    }
    for (auto& hit : hit_handlers) {
      hit_num = hit(&mob, hit_num);
    }
    // maplegd player_hits.gd：触碰（bodyAttack）伤害不播 Mob/<id>/CharDam；
    // CharDam 只用于怪物主动攻击命中（ServerMobInstance::HandleSAttack 那条路径），
    // 否则身体碰撞和技能/普通攻击命中的声音会混成同一个。
    CharacterLogicSystem::RunBeingHit(mob.pos.x, hit_num, mob.index);
    fbs::AttackT at{
        .delay = Window::dt_time_,
        .num = hit_num,
        .x = self.pos.x,
        .y = self.pos.y - 30,
        // 人物受伤统一用紫色数字。
        .type = static_cast<uint8_t>(DamageData::DamageColor::kPurple),
    };
    ServerMobInstance::HandleSAttack(0, at);
    fbs::ClientMobAttackT cma;
    cma.map_id = SceneSystemInstance::map_id_;
    cma.payload = std::make_unique<fbs::AttackT>(at);
    ClientRequest::SendToHost(cma);
  }
}

bool MobLogicSystem::RunAnimate(GameMob& g_mob) {
  if (!g_mob.ani_animate) {
    return false;
  }
  // kFreeze：怪物动画整体静止（冻结期间不推进帧/计时）。
  if (g_mob.debuffs.contains(GameDebuff::DebuffType::kFreeze)) {
    return false;
  }
  auto mob_node = MobGameInstance::LoadLinkMobNode(g_mob.id);
  if (mob_node == nullptr) {
    return false;
  }
  auto action_node = mob_node->get_child(g_mob.action);
  if (action_node == nullptr) {
    return false;
  }
  bool zigzag = action_node->get_child(u"zigzag") == nullptr ? false : true;
  int32_t canvas_count = CountFrameChildren(action_node);
  uint32_t size = LoadFrameCount(action_node, zigzag);
  if (size == 0) {
    return false;
  }
  if (g_mob.ani_index >= size) {
    g_mob.ani_index = 0;
  }

  g_mob.ani_time += Window::delta_time_;
  auto frame_index = LoadFrameIndex(g_mob.ani_index, canvas_count, zigzag);
  uint32_t delay = LoadFrameDelay(action_node, frame_index);


  bool r = false;

  if (g_mob.ani_time >= delay) {
    g_mob.ani_index += 1;
    r = g_mob.ani_index >= size;
    if (r && IsOneShotAction(LoadActionType(g_mob.action))) {

      g_mob.ani_index = size - 1;
    } else {
      g_mob.ani_index = g_mob.ani_index % size;
    }
    g_mob.ani_time = 0;
  }
  return r;
}

void MobLogicSystem::RunAlpha(GameMob& g_mob) {
  auto mob_node = MobGameInstance::LoadLinkMobNode(g_mob.id);
  if (mob_node == nullptr) {
    return;
  }
  auto node = mob_node->get_child(g_mob.action);
  if (node == nullptr) {
    return;
  }
  bool zigzag = node->get_child(u"zigzag") == nullptr ? false : true;
  int32_t canvas_count = CountFrameChildren(node);
  auto frame_index = LoadFrameIndex(g_mob.ani_index, canvas_count, zigzag);

  if (auto canvas_node = node->get_child(frame_index)) {
    int32_t a0 = 255;
    int32_t a1 = 255;
    if (canvas_node->get_child(u"a0")) {
      a0 =
          static_cast<wz::Property<int>*>(canvas_node->get_child(u"a0"))->get();
    }
    if (canvas_node->get_child(u"a1")) {
      a1 =
          static_cast<wz::Property<int>*>(canvas_node->get_child(u"a1"))->get();
    }
    uint32_t delay = LoadFrameDelay(node, frame_index);


    float t = delay > 0 ? static_cast<float>(g_mob.ani_time) /
                              static_cast<float>(delay)
                        : 1.0f;
    g_mob.alpha = static_cast<uint8_t>(
        std::clamp(static_cast<float>(a0) +
                       static_cast<float>(a1 - a0) * t,
                   0.0f, 255.0f));
  }
}

void MobLogicSystem::RunMv() {
  for (auto& c : MobGameInstance::data_ | std::views::values) {
    auto& mvs = c.mvs;
    if (mvs.empty()) {
      c.mv_elapsed_ms = 0;
      if (c.stand_pending) {
        c.mob.action = u"stand";
        c.mob.ani_index = 0;
        c.mob.ani_time = 0;
        c.mob.ani_animate = true;
        c.stand_pending = false;
      }
      continue;
    }
    // 一帧内可能播完一段甚至多段：剩余时间继续给下一段用，不能丢掉，
    // 否则客户端播放速度会持续慢于服务端。
    uint32_t remaining =
        Window::delta_time_ > 0
            ? static_cast<uint32_t>(Window::delta_time_)
            : 0;
    while (!mvs.empty()) {
      auto& mv = mvs.front();
      const uint32_t seg_time = mv.time > 0 ? mv.time : 1;
      const float dx = mv.x2 - mv.x1;
      const float dy = mv.y2 - mv.y1;
      const float length_sq = dx * dx + dy * dy;
      // 刚拿到队首段：用当前位置在段上的投影初始化已播时间，保持“从
      // 当前画面位置续播”的行为；之后只按真实时间推进。
      if (c.mv_elapsed_ms == 0) {
        float t = 0.0f;
        if (length_sq > 0) {
          t = ((c.mob.pos.x - mv.x1) * dx +
               (c.mob.pos.y - mv.y1) * dy) /
              length_sq;
          if (!std::isfinite(t)) {
            t = 0.0f;
          }
          t = std::clamp(t, 0.0f, 1.0f);
        }
        c.mv_elapsed_ms =
            static_cast<uint32_t>(t * static_cast<float>(seg_time));
      }
      // 行走/飞行时，当前正在播放的移动段方向就是实际位移方向。服务端的
      // flip 和移动段是分开下发的：转向时 flip 会立刻更新，而客户端可能
      // 还在播放上一条旧方向的移动段；飞行怪还有水平惯性，减速转向期间
      // 也会先沿旧方向滑行。这里用 move/fly 段自身的 dx 校正朝向；受击/
      // 攻击等非位移动作仍使用服务端下发的朝向（例如被击退时面向
      // 攻击者、向后滑）。
      // 跳跃的朝向在起跳时锁定，起跳前残留的移动段由 HandleServerAction
      // 清掉并从当前画面位置续播，因此这里不能再按段 dx 改朝向。
      if ((c.mob.action == u"move" || c.mob.action == u"fly") && dx != 0.0f) {
        c.mob.flip = dx > 0.0f;
      }
      const uint32_t left =
          seg_time > c.mv_elapsed_ms ? seg_time - c.mv_elapsed_ms : 0;
      const uint32_t step = std::min(remaining, left);
      c.mv_elapsed_ms += step;
      remaining -= step;
      const float per =
          std::min(1.0f, static_cast<float>(c.mv_elapsed_ms) /
                             static_cast<float>(seg_time));
      float per_x = mv.x1 + dx * per;
      float per_y = mv.y1 + dy * per;
      if (!std::isfinite(per_x) || !std::isfinite(per_y)) {
        per_x = mv.x2;
        per_y = mv.y2;
        c.mv_elapsed_ms = seg_time;
      }
      c.mob.pos.x = per_x;
      c.mob.pos.y = per_y;
      c.mob.page = mv.page;
      if (c.mv_elapsed_ms >= seg_time) {
        mvs.erase(mvs.begin());
        c.mv_elapsed_ms = 0;
      } else {
        break;
      }
      if (remaining == 0) {
        break;
      }
    }
    if (mvs.empty() && c.stand_pending) {
      c.mob.action = u"stand";
      c.mob.ani_index = 0;
      c.mob.ani_time = 0;
      c.mob.ani_animate = true;
      c.stand_pending = false;
    }
  }
}

void MobLogicSystem::RunDebuff(GameMob& g_mob) {
  std::erase_if(g_mob.debuffs, [](const auto& pair) {
    GameDebuff db = pair.second;
    return db.destroy <= Window::dt_time_;
  });
  std::erase_if(g_mob.slows, [](const auto& pair) {
    const GameDebuff& db = pair.second;
    return db.destroy <= Window::dt_time_;
  });
}

void MobLogicSystem::RunStateMachine(GameMob& g_mob) {
  // 召唤出场：现身之前这只怪是 hold 住的 —— 不走状态机（不动、不放技能、
  // 不结算碰撞），maplegd _summon 的 "hidden, harmless, untargetable and still"。
  if (g_mob.appear_at != 0 && Window::dt_now_ < g_mob.appear_at) {
    return;
  }
  auto action_type = LoadActionType(g_mob.action);
  if (action_type == ActionEnum::kDie) {
    g_mob.gauge.reset();
    g_mob.debuffs.clear();
    g_mob.slows.clear();
    g_mob.dots.clear();
    g_mob.self_buffs.clear();
    g_mob.pimmune_end = 0;
  }
  if (action_type == ActionEnum::kRevive) {
    return;
  }
  if (RunAnimate(g_mob)) {
    if (action_type == ActionEnum::kDie) {
      g_mob.action = u"";
      return;
    }
    if (IsOneShotAction(action_type)) {

      g_mob.ani_animate = false;
    }
  }
  RunAlpha(g_mob);
  std::erase_if(g_mob.self_buffs, [](const auto& pair) {
    return pair.second.end != 0 && pair.second.end <= Window::dt_now_;
  });
  if (g_mob.revive_time != 0) {
    auto elapsed = Window::dt_now_ - g_mob.revive_time;
    if (elapsed >= kReviveFadeMs) {
      g_mob.alpha = 255;
      g_mob.revive_time = 0;
    } else {
      g_mob.alpha = static_cast<uint8_t>(255 * elapsed / kReviveFadeMs);
    }
  }
  RunDebuff(g_mob);
  // maplegd Mob._show_frame：每帧显示后都刷新 head_point（没有 head 的帧
  // 沿用上一帧），debuff 的 pos=2 特效锚点才能和 maplegd 一致。
  LoadHead(g_mob);
}

bool MobLogicSystem::Run() {
  MobGameInstance::RunEffect();
  for (auto& m : MobGameInstance::data_ | std::views::values) {
    RunStateMachine(m.mob);
  }
  RunCollision();
  RunMv();
  return true;
}

}  // namespace sdlms
