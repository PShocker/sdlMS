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

namespace {

constexpr uint64_t kReviveFadeMs = 1000;


// 帧号到 wz 里的画布下标（zigzag 动作是往返播放）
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

// 动作节点的有效帧数（zigzag 时末尾的逆序帧也算）
uint32_t LoadFrameCount(wz::Node* action_node, bool zigzag) {
  if (action_node == nullptr) {
    return 0;
  }
  int32_t canvas_count = action_node->children_count();
  if (zigzag) {
    canvas_count -= 1;
  }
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

// MeowDB「Damage taken」：怪物攻击 × 1.2~1.4，再按 WDEF/等级减伤。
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
      // 怪物技能动作 skill1..skill16（v95 动作表 22..37），
      // 一次性动作播完回落到循环动作
      {u"skill1", ActionEnum::kAttack},  {u"skill2", ActionEnum::kAttack},
      {u"skill3", ActionEnum::kAttack},  {u"skill4", ActionEnum::kAttack},
      {u"skill5", ActionEnum::kAttack},  {u"skill6", ActionEnum::kAttack},
      {u"skill7", ActionEnum::kAttack},  {u"skill8", ActionEnum::kAttack},
      {u"skill9", ActionEnum::kAttack},  {u"skill10", ActionEnum::kAttack},
      {u"skill11", ActionEnum::kAttack}, {u"skill12", ActionEnum::kAttack},
      {u"skill13", ActionEnum::kAttack}, {u"skill14", ActionEnum::kAttack},
      {u"skill15", ActionEnum::kAttack}, {u"skill16", ActionEnum::kAttack},
      // 爬梯 / 爬绳（v95 动作表索引 4）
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
  auto mob_action_node = mob_node->get_child(g_mob.action);
  if (mob_action_node == nullptr) {
    return std::nullopt;
  }
  bool zigzag = mob_action_node->get_child(u"zigzag") == nullptr ? false : true;
  int32_t canvas_count = mob_action_node->children_count();
  if (zigzag) {
    canvas_count -= 1;
  }
  auto frame_index = LoadFrameIndex(g_mob.ani_index, canvas_count, zigzag);

  auto texture_node = mob_action_node->get_child(frame_index);
  if (texture_node == nullptr) {
    return std::nullopt;
  }
  if (texture_node->type == wz::Type::UOL) {
    texture_node =
        static_cast<wz::Property<wz::WzUOL>*>(texture_node)->get_uol();
  }
  if (texture_node->get_child(u"lt") == nullptr) {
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
  auto mob_action_node = mob_node->get_child(g_mob.action);
  if (mob_action_node == nullptr) {
    return std::nullopt;
  }
  bool zigzag = mob_action_node->get_child(u"zigzag") == nullptr ? false : true;
  int32_t canvas_count = mob_action_node->children_count();
  if (zigzag) {
    canvas_count -= 1;
  }
  auto frame_index = LoadFrameIndex(g_mob.ani_index, canvas_count, zigzag);

  auto texture_node = mob_action_node->get_child(frame_index);
  if (texture_node == nullptr) {
    return std::nullopt;
  }
  if (texture_node->type == wz::Type::UOL) {
    texture_node =
        static_cast<wz::Property<wz::WzUOL>*>(texture_node)->get_uol();
  }
  if (texture_node->get_child(u"head") == nullptr) {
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
    // 095 CMob::Update：只有模板标记 bodyAttack 的怪才造成碰撞伤害。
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
    // MeowDB「Damage taken」：怪物 PADamage 的 1.2~1.4 倍，再按玩家 WDEF/等级减伤。
    auto* info = MobGameInstance::LoadMobInfo(mob.id);
    int32_t pad = LoadInt(info, u"PADamage", 0);
    if (pad <= 0) {
      pad = 1;
    }
    std::uniform_real_distribution<double> dist(1.2, 1.4);
    auto& self = CharacterGameInstance::self_;
    uint64_t hit_num = static_cast<uint64_t>(AdjustMobDamageByDefense(
        static_cast<double>(pad) * dist(RandomGameInstance::gen_),
        CharacterStatGameInstance::GetDef(), self.level));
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
  auto action_node =
      MobGameInstance::LoadLinkMobNode(g_mob.id)->get_child(g_mob.action);
  if (action_node == nullptr) {
    return false;
  }
  bool zigzag = action_node->get_child(u"zigzag") == nullptr ? false : true;
  int32_t canvas_count = action_node->children_count();
  if (zigzag) {
    canvas_count -= 1;
  }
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
      // 一次性动作停在最后一帧
      g_mob.ani_index = size - 1;
    } else {
      g_mob.ani_index = g_mob.ani_index % size;
    }
    g_mob.ani_time = 0;
  }
  return r;
}

void MobLogicSystem::RunAlpha(GameMob& g_mob) {
  auto node =
      MobGameInstance::LoadLinkMobNode(g_mob.id)->get_child(g_mob.action);
  if (node == nullptr) {
    return;
  }
  bool zigzag = node->get_child(u"zigzag") == nullptr ? false : true;
  int32_t canvas_count = node->children_count();
  if (zigzag) {
    canvas_count -= 1;
  }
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
    float t = (float)g_mob.ani_time / (float)delay;
    g_mob.alpha = a0 + (a1 - a0) * t;
  }
}

void MobLogicSystem::RunMv() {
  for (auto& c : MobGameInstance::data_ | std::views::values) {
    auto& mvs = c.mvs;
    if (mvs.empty()) {
      continue;
    }
    auto mv = mvs[0];
    auto per = Window::delta_time_ / (float)mv.time;
    // 计算当前点在线段上的进度（基于 x 和 y）
    float dx = mv.x2 - mv.x1;
    float dy = mv.y2 - mv.y1;
    float length_sq = dx * dx + dy * dy;

    if (length_sq > 0) {
      // 投影参数 t：当前点在线段上的位置（0=起点，1=终点）
      float t =
          ((c.mob.pos.x - mv.x1) * dx + (c.mob.pos.y - mv.y1) * dy) / length_sq;
      t = std::clamp(t, 0.0f, 1.0f);
      per += t;
    }
    per = std::min(per, 1.0f);

    auto per_x = mv.x1 + (mv.x2 - mv.x1) * per;
    auto per_y = mv.y1 + (mv.y2 - mv.y1) * per;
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
      // 攻击 / 受击动作只播一次，停在最后一帧等服务器切动作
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
