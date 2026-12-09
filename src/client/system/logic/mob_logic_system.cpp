#include "src/client/system/logic/mob_logic_system.h"

#include "src/client/game/game_debuff.h"
#include "src/client/game/game_effect.h"
#include "src/client/game/game_mob.h"
#include "src/client/game_instance/audio_game_instance.h"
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
#include <flat_map>
#include <optional>
#include <cstdio>
#include <ranges>
#include <string>
#include <utility>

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

}  // namespace

MobLogicSystem::ActionEnum MobLogicSystem::LoadActionType(
    const std::u16string& action) {
  const static std::flat_map<std::u16string, ActionEnum> MapName = {
      {u"", ActionEnum::kRevive},        {u"stand", ActionEnum::kStand},
      {u"move", ActionEnum::kMove},      {u"jump", ActionEnum::kJump},
      {u"fly", ActionEnum::kFly},        {u"swim", ActionEnum::kSwim},
      {u"hit1", ActionEnum::kHit},       {u"hit2", ActionEnum::kHit},
      {u"hitF", ActionEnum::kHit},       {u"die1", ActionEnum::kDie},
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
  if (texture_node == nullptr || texture_node->get_child(u"lt") == nullptr) {
    return std::nullopt;
  }
  auto lt = WzResource::LoadFpoint(texture_node->get_child(u"lt"));
  auto rb = WzResource::LoadFpoint(texture_node->get_child(u"rb"));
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

std::optional<SDL_FPoint> MobLogicSystem::LoadHead(const GameMob& g_mob) {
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
  if (texture_node == nullptr || texture_node->get_child(u"head") == nullptr) {
    return std::nullopt;
  }
  auto head = WzResource::LoadFpoint(texture_node->get_child(u"head"));
  return head;
}

void MobLogicSystem::RunCollision() {
  if (CharacterLogicSystem::self_invincible_cooldown_ >= Window::dt_now_) {
    return;
  }
  auto& self = CharacterGameInstance::self_;
  if (self.action == u"dead") {
    return;
  }
  std::flat_map<float, GameMob> Mobs;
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
    auto c_r = CharacterLogicSystem::LoadRect(self);
    if (SDL_HasRectIntersectionFloat(&m_r.value(), &c_r)) {
      auto dx = self.pos.x - m.mob.pos.x;
      auto dy = self.pos.y - m.mob.pos.y;
      auto dis = dx * dx + dy * dy;
      Mobs[dis] = m.mob;
    }
  }
  if (!Mobs.empty()) {
    auto& mob = Mobs.begin()->second;

    auto* info = MobGameInstance::LoadMobInfo(mob.id);
    auto& self = CharacterGameInstance::self_;
    // maplegd DamageFormulas._roll_avoid（CalcDamage::MobAttackHitResult）：
    //   命中 = 100 × 怪物 acc / (5 × (gap + 51))
    //   回避 = avoid / (1 + avoid / 80) / (1 + gap / 40)
    //   spread = 0.15 + 0.2 / (1 + exp((命中 - 回避) / 12))
    //   roll ∈ U(1 - spread, 1 + spread)，roll × 命中 >= 回避 才算命中；
    //   不中时还有保底：floor = clamp(exp((命中 - 回避) / 18) × 0.03, 0.02, 0.03)
    //   命中 = (回避 > 命中 × (1 + spread) && floor > u1) || u2 < 0.08。
    // gap 是"玩家等级 - 怪物等级"（玩家越高 gap 越大）。
    const int32_t mob_acc = LoadInt(info, u"acc", 0);
    const int32_t mob_level = LoadInt(info, u"level", 0);
    const double gap = std::max(0.0, static_cast<double>(self.level) -
                                         static_cast<double>(mob_level));
    const double acc =
        100.0 * static_cast<double>(mob_acc) / (5.0 * (gap + 51.0));
    const double avd_raw =
        static_cast<double>(CharacterStatGameInstance::GetAvd());
    const double avd = avd_raw / (1.0 + avd_raw / 80.0) / (1.0 + gap / 40.0);
    const double spread = 0.15 + 0.2 / (1.0 + std::exp((acc - avd) / 12.0));
    std::uniform_real_distribution<double> hit_roll(1.0 - spread, 1.0 + spread);
    bool hits = hit_roll(RandomGameInstance::gen_) * acc >= avd;
    if (!hits) {
      std::uniform_real_distribution<double> u01(0.0, 1.0);
      const double floor_chance =
          std::clamp(std::exp((acc - avd) / 18.0) * 0.03, 0.02, 0.03);
      const bool floor_hit =
          avd > acc * (1.0 + spread) &&
          floor_chance > u01(RandomGameInstance::gen_);
      hits = floor_hit || u01(RandomGameInstance::gen_) < 0.08;
    }
    if (!hits) {
      // 回避成功：不结算伤害、不击退、不播放受击动作，只在头顶飘一个
      // MISS（和玩家打怪 miss 同一套 BasicEff.img/NoRed0/Miss）。
      fbs::AttackT miss_at{
          .delay = Window::dt_time_,
          .num = 0,
          .x = self.pos.x,
          .y = self.pos.y - 30,
          .type = static_cast<uint8_t>(DamageData::DamageColor::kMiss),
      };
      ServerMobInstance::HandleSAttack(0, miss_at);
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
    auto& buff = SkillGameInstance::ski_;
    for (auto& buf : buff) {
      if (buf.hit) {
        hit_num = buf.hit(&mob, hit_num);
      }
    }
    CharacterLogicSystem::RunBeingHit(mob.pos.x, hit_num);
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
      continue;
    }
    auto mv = mvs[0];




    const float seg_time = mv.time > 0 ? static_cast<float>(mv.time) : 1.0f;
    auto per = static_cast<float>(Window::delta_time_) / seg_time;

    float dx = mv.x2 - mv.x1;
    float dy = mv.y2 - mv.y1;
    float length_sq = dx * dx + dy * dy;

    if (length_sq > 0) {

      float t =
          ((c.mob.pos.x - mv.x1) * dx + (c.mob.pos.y - mv.y1) * dy) / length_sq;
      if (!std::isfinite(t)) {
        t = 0.0f;
      }
      t = std::clamp(t, 0.0f, 1.0f);
      per += t;
    }
    per = std::min(per, 1.0f);

    auto per_x = mv.x1 + (mv.x2 - mv.x1) * per;
    auto per_y = mv.y1 + (mv.y2 - mv.y1) * per;
    if (!std::isfinite(per_x) || !std::isfinite(per_y)) {
      per_x = mv.x2;
      per_y = mv.y2;
      per = 1.0f;
    }
    c.mob.pos.x = per_x;
    c.mob.pos.y = per_y;
    c.mob.page = mv.page;
    if (per >= 1.0f) {
      mvs.erase(mvs.begin());
    }
  }
}

void MobLogicSystem::RunDebuff(GameMob& g_mob) {
  std::erase_if(g_mob.debuffs, [](const auto& pair) {
    GameDebuff db = pair.second;
    return db.destroy <= Window::dt_time_;
  });
}

void MobLogicSystem::RunStateMachine(GameMob& g_mob) {
  auto action_type = LoadActionType(g_mob.action);
  if (action_type == ActionEnum::kDie) {
    g_mob.gauge.reset();
    g_mob.debuffs.clear();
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
