#include "src/server/server_system/server_mob_system.h"

#include "src/client/game/game_debuff.h"
#include "src/client/game/game_effect.h"
#include "src/client/game_instance/ladderrope_game_instance.h"
#include "src/client/game_instance/map_info_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/flatbuffers/server.h"
#include "src/common/physic/physic.h"
#include "src/common/response/server_response.h"
#include "src/server/server_instance/server_client_instance.h"
#include "src/server/server_instance/server_character_instance.h"
#include "src/server/server_instance/server_drop_instance.h"
#include "src/server/server_instance/server_mob_instance.h"
#include "src/server/server_instance/server_party_instance.h"
#include "src/server/server_instance/server_scene_instance.h"
#include "src/server/server_system/server_reliable_system.h"
#include <SDL3/SDL_rect.h>
#include <wz/Property.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <flat_map>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

namespace sdlms {

namespace {

// 移动 / 动作
// 怪物逻辑帧间隔：33ms（约 30Hz），60fps 下每 2 帧执行一次；
// 单次 delta_time_ 同样截断到这里。
constexpr uint32_t kMinFrameIntervalMs = 33;
constexpr float kJumpSpeed = -555.0f;
constexpr float kFallVspeedMin = -5550.0f;
constexpr float kFallVspeedMax = 670.0f;
// maplegd MobMovementController / MovementController 的飞行常量（v83）。
constexpr int32_t kFlySteerDistance = 10;  // FLY_STEER_DISTANCE
constexpr int32_t kFlyArrival = 11;        // FLY_ARRIVAL
constexpr int32_t kFlyTargetLeash = 150;   // FLY_TARGET_LEASH
constexpr int32_t kFlyBounce = 30;         // FLY_BOUNCE
constexpr int32_t kFlyAiIntervalMs = 90;   // AI_INTERVAL_MS
constexpr float kFlyForce = 120000.0f;     // Physics.img/flyForce
constexpr float kFlyMass = 100.0f;
constexpr float kFlyFloatDrag1 = 100000.0f;  // Physics.img/floatDrag1
constexpr float kSwimMaxSpeed = 140.0f;      // Physics.img/swimSpeed
constexpr float kSwimJumpFactor = 5.0f;      // SWIM_JUMP_FACTOR

// 巡游 / 追击方向决策（maplegd MobMovementController._pick_direction）。
// 方向持续时间以 AI step 计，一步 = AI_INTERVAL_MS：
//   巡游 (rand % 2000 + 1000) / 90 步 → 990~2970ms
//   追击方向重判按需求缩短到 180~270ms（原 maplegd 为 720~1170ms）
constexpr int32_t kAiIntervalMs = 90;       // AI_INTERVAL_MS
constexpr int32_t kDecisionDivisor = 90;    // DECISION_DIVISOR
// 追击时贴目标这么近就保持当前方向（CHASE_HOLD_DISTANCE）。原 100 的
// 死区在人物上绳子/窄平台时会让怪冲出目标两侧很远再回头；按需求缩小到 20。
constexpr int32_t kChaseHoldDistance = 20;
// 被端点/墙挡住时把剩余追击时间压到 3~6 秒（STUCK_CHASE_TIME_MS）。
constexpr uint64_t kStuckChaseMs = 3000;
// 跳跃落点探测（maplegd can_jump_toward / JUMP_PROBE_*）。
constexpr float kJumpProbeNear = 4.0f;
constexpr float kJumpProbeFar = 50.0f;
constexpr int32_t kJumpHomeRange = 400;
constexpr float kJumpNearDepth = 70.0f;
constexpr float kJumpFarDepth = 90.0f;
constexpr float kJumpNearLedge = 75.0f;
constexpr float kJumpFarLedge = 100.0f;
// 走速力模型（maplegd MovementController._calc_walk）：mob 的推力与摩擦是
// 角色的 WALK_FORCE_SCALE 倍，所以起停只有几帧，但不是一帧内从 +v 跳到 -v。
constexpr float kWalkForce = 140000.0f;       // Physics.img/walkForce
constexpr float kWalkDrag = 80000.0f;         // Physics.img/walkDrag
constexpr float kMobWalkForceScale = 10.0f;   // WALK_FORCE_SCALE
constexpr float kMaxFriction = 2.0f;
constexpr float kMinFriction = 0.05f;

// 仇恨 / 攻击
constexpr float kAggroRange = 280.0f;   // 主动仇恨水平距离
constexpr float kAggroHeight = 120.0f;  // 主动仇恨高度差
constexpr float kLoseRange = 900.0f;    // 放弃追击水平距离
constexpr float kLoseHeight = 400.0f;   // 放弃追击高度差
constexpr uint32_t kChaseMs = 180'000;  // 追击持续时间（v95: 180~240s）
constexpr uint32_t kChaseRandomMs = 60'000;  // maplegd CHASE_TIME_RANDOM_MS
constexpr uint32_t kAttackGapMs = 300;  // 动作结束后的攻击间隔

// 区域攻击（v95 IsTargetInAttackRange 的 nType 3/4 分支）
constexpr uint32_t kAreaCooldownMs = 2500;  // m_tLastAreaAttack 硬冷却
constexpr float kAreaFootSearch = 100.0f;   // GetFootholdRange 的竖直搜索半径
constexpr float kBulletAimInset = 10.0f;    // 子弹瞄准点水平/竖直内缩

// 迷惑（Dazzle）：怪打怪
constexpr uint64_t kDazzleBodyGapMs = 2000;   // v95 Update：身体撞击间隔
constexpr uint64_t kHitByMobGapMs = 2000;     // v95 SetDamagedByMob：普通怪被怪打间隔
constexpr uint64_t kHitByMobGapEscortMs = 1500;  // 护送怪的被怪打间隔
constexpr float kDazzleSearchWidth = 300.0f;     // v95 FindNearestMob 搜索框半宽
constexpr float kDazzleSearchHeight = 100.0f;    // 搜索框半高
constexpr float kDazzleRoughGap = 40.0f;         // |dx|/10 + |dy|/3 的粗略近距阈值

// 护送（v95 OnEscortFullPath / CollisionDetectEscortDest）
constexpr float kEscortWindow = 25.0f;  // 穿越判定窗口（±25）
// 爬梯 / 绳（v95 WorkUpdateActiveLadderOrRope）
constexpr float kRopeSnapTolerance = 10.0f;  // GetLadderOrRope 的 x 容差 ±10
constexpr float kRopeClimbScale = 3.0f;      // 爬速 = walkSpeed × inputY × 3.0
constexpr float kRopeProbeUp = -20.0f;       // 上梯探针偏移
constexpr float kRopeProbeDown = 10.0f;      // 下梯探针偏移
constexpr float kRopeNeedHeight = 100.0f;    // 目标高差超过它才考虑爬梯

// 数字 -> u16string（动作名拼接用）
std::u16string NumToU16(int32_t value) {
  std::string narrow = std::to_string(value);
  return std::u16string(narrow.begin(), narrow.end());
}

// 死亡后原地复活：6 秒后开始渐显，1 秒渐显完成
constexpr uint64_t kReviveDelayMs = 6000;
constexpr uint64_t kReviveFadeMs = 1000;
// 怪物位姿权威快照的间隔（毫秒）。和人物移动的 MovePath 关键帧同节奏：
// 丢包/卡顿后最晚这么久把怪物拉回服务端的位置。
constexpr uint64_t kMobKeyframeMs = 1000;

// 被打断位移（v95 CVecCtrlMob::UpdateActiveInterrupted）
constexpr uint32_t kInterruptSliceMs = 30;  // 每片最多 30ms
constexpr float kMobMass = 100.0f;          // CAttrShoe::mass 默认值
constexpr float kSlowDiv = 3.0f;            // 减速档：每片速度 /3
constexpr float kStopNear = 10.0f;          // 5/7/6/8/9 档的停止距离
constexpr float kSlowNear = 40.0f;          // 5/7 档的减速距离
constexpr float kSlowNearFar = 100.0f;      // 6/8/9 档的减速距离
constexpr float kAccessPad = 40.0f;         // 访问限位外的减速余量

// 玩家身体矩形（宽 36 高 60，脚在 pos.y）
constexpr float kPlayerHalfWidth = 18.0f;
constexpr float kPlayerHeight = 60.0f;

// Threaten 与 IndieSlow 两个减速来源的百分点（都已 clamp 到 0..100）。
// maplegd Mob.get_speed_change：多条 IndieSlow 取最大值（不是求和）。
struct MobSpeedDowns {
  int32_t threaten = 0;
  int32_t slow = 0;
};

MobSpeedDowns LoadMobSpeedDowns(const ServerMob& mob) {
  MobSpeedDowns down;
  if (auto it = mob.debuffs.find(GameDebuff::DebuffType::kThreaten);
      it != mob.debuffs.end()) {
    down.threaten =
        static_cast<int32_t>(std::clamp<int64_t>(it->second.db.val, 0, 100));
  }
  for (const auto& slow : mob.slows) {
    down.slow = std::max(
        down.slow, static_cast<int32_t>(
                       std::clamp<int64_t>(slow.second.db.val, 0, 100)));
  }
  return down;
}

// 步行速度用的乘法折扣：Threaten / slow 各乘一次 (100-down)/100。
float MobSpeedScale(const ServerMob& mob) {
  const MobSpeedDowns down = LoadMobSpeedDowns(mob);
  float scale = 1.0f;
  if (down.threaten > 0) {
    scale *= std::max(0.1f, (100.0f - static_cast<float>(down.threaten)) / 100.0f);
  }
  if (down.slow > 0) {
    scale *= std::max(0.1f, (100.0f - static_cast<float>(down.slow)) / 100.0f);
  }
  // kFreeze 不在此处降速：095 DoAttack/TryDoingSkill 对 nFreeze 直接
  // return（状态机把冻结怪整体挂起，仅 DoT 与已发射子弹继续）。
  return std::max(0.1f, scale);
}

// maplegd Mob.get_speed_change：MOB_SPEED（Threaten）与 -slow 取 min（不是相乘）。
// 返回要加到速度百分比上的值（负数=减速）。
int32_t MobSpeedChange(const ServerMob& mob) {
  const MobSpeedDowns down = LoadMobSpeedDowns(mob);
  return std::min(-down.threaten, -down.slow);
}

// maplegd MobData.create_movement_attributes(speed_change) 的飞行最大速度：
// clamp(info/flySpeed + 100 + speed_change, 10, 140)% × Physics.img/flySpeed。
// 步行速度用的 MobSpeedScale 是乘法折扣；飞行速度要按 maplegd 的
// 「百分比相加后再夹」来算，两者在减速时并不等价。
float FlyMaxSpeed(const ServerMob& mob) {
  const int32_t pct =
      std::clamp(mob.fly_speed_pct + MobSpeedChange(mob), 10, 140);
  return static_cast<float>(pct) * mob.fly_speed_per_pct;
}

// maplegd Mob._send_action → MobMovementController.begin_chunk（180-192）：每个
// 动作（攻击 / 技能 / 受击）开始都会重开一个 chunk，清掉飞行怪的落点、朝向、
// 组、计数和 AI 计时；目标随后由 set_target(chased) 保留，这里不动 target。
void ResetFlyChunk(ServerMob& mob) {
  mob.fly_target = SDL_FPoint{0.0f, 0.0f};
  mob.fly_heading = false;
  mob.fly_group = 0;
  mob.fly_counter = 0;
  mob.fly_ai_elapsed = 0;
  mob.fly_input_x = 0;
  mob.fly_input_y = 0;
  mob.fly_vx = 0.0f;
  mob.fly_vy = 0.0f;
}

// 攻击 / 技能起手时共用的收尾（maplegd _send_action → controller.begin_chunk）：
// 清掉方向和决策计时（否则决策窗口 1~3 秒，攻击后要站很久），飞行怪再重开
// 飞行 chunk。以前 RunTryAttack / RunTrySkill 各抄了一份。
void RefreshChaseTimer(ServerMob& mob);

void BeginMobAction(ServerMob& mob) {
  mob.input_x = 0;
  mob.hspeed = 0;
  mob.hforce = 0;
  mob.direction = 0;
  mob.think = 0;
  if (mob.move_ability == 4) {
    ResetFlyChunk(mob);
  }
  if (mob.target_id != 0) {
    RefreshChaseTimer(mob);  // maplegd _send_action：set_target(chased) 重掷计时
  }
}

// 冻结状态（2201003 Cold Beam / 1211002 等）：冻结期间怪物的动作与状态
// 保持冻结那一刻的样子，伤害照常结算但不推进状态机。
bool IsMobFrozen(const ServerMob& mob) {
  return mob.debuffs.contains(GameDebuff::DebuffType::kFreeze);
}

// maplegd Player.is_in_dark_sight / Mob._drops_chase：Dark Sight 期间怪物看不到该
// 玩家。客户端把 Buff 状态作为 Character.state (BUFF_SKILL, val=4001001) 发给服务端，
// 服务端存放在 character->states；原代码里的 state.action=="darkSight" 没有任何
// 地方会写入，不能用。
bool IsPlayerInDarkSight(uint64_t client_id) {
  auto it = ServerClientInstance::clients_.find(client_id);
  if (it == ServerClientInstance::clients_.end() ||
      it->second.player_t.character == nullptr) {
    return false;
  }
  for (const auto& st : it->second.player_t.character->states) {
    if (st != nullptr && st->state == fbs::StateEnum_BUFF_SKILL &&
        st->val == 4001001 && st->sub_val != 0) {
      return true;
    }
  }
  return false;
}

// maplegd Mob._try_action：非飞行怪不在 foothold 上时（跳跃 / 坠落 / 被打飞 /
// 爬梯绳，fh 都是 0）不能触发主动攻击；飞行怪（move_ability 4）始终在空中，
// 不受这条限制。
bool IsMobAirborne(const ServerMob& mob) {
  return mob.move_ability != 4 && mob.fh == 0;
}

// v95 ReturnDecSpeed(v, f, m, 0, tSec)：朝 0 减速
float DecSpeed(float v, float decel, float dt) {
  if (v > 0.0f) {
    return std::max(0.0f, v - decel * dt);
  }
  if (v < 0.0f) {
    return std::min(0.0f, v + decel * dt);
  }
  return 0.0f;
}

// v95 adjust_rect(rc, x, y, bFlip)：先按朝向镜像，再平移到 (x, y)
SDL_FRect AdjustRect(SDL_FRect rect, float x, float y, bool flip) {
  if (flip) {
    // 镜像：swap(-left, -right)，宽度不变
    rect.x = -(rect.x + rect.w);
  }
  rect.x += x;
  rect.y += y;
  return rect;
}

bool PointInRect(const SDL_FRect& rect, float x, float y) {
  return x >= rect.x && x <= rect.x + rect.w && y >= rect.y &&
         y <= rect.y + rect.h;
}

float Lerp(float a, float b, float t) { return a + (b - a) * t; }

// maplegd MovementController._accelerate：把速度朝 ±limit 推进，不超过 limit。
float FlyAccelerate(float speed, float force, float mass, float limit,
                    float seconds) {
  if (limit < 0.0f) {
    return speed;
  }
  if (force > 0.0f) {
    if (speed < limit) {
      speed = force / mass * seconds + speed;
      if (speed > limit) {
        speed = limit;
      }
    }
  } else if (-limit < speed) {
    speed = force / mass * seconds + speed;
    if (speed < -limit) {
      speed = -limit;
    }
  }
  return speed;
}

// maplegd MovementController._limit：超出 ±limit 时按 drag 减速到 limit 内。
float FlyLimitSpeed(float speed, float limit, float drag, float mass,
                    float seconds) {
  if (speed > limit) {
    speed = speed - drag / mass * seconds;
    if (speed < limit) {
      speed = limit;
    }
  } else if (speed < -limit) {
    speed = drag / mass * seconds + speed;
    if (speed > -limit) {
      speed = -limit;
    }
  }
  return speed;
}

// maplegd MovementController._brake：把速度按 drag 减到 0。
float FlyBrake(float speed, float drag, float mass, float seconds) {
  if (speed > 0.0f) {
    speed = speed - drag / mass * seconds;
    if (speed < 0.0f) {
      speed = 0.0f;
    }
  } else if (speed < 0.0f) {
    speed = drag / mass * seconds + speed;
    if (speed > 0.0f) {
      speed = 0.0f;
    }
  }
  return speed;
}

// maplegd MobMovementController 的 direction 是 AI 决策方向，input_x 是当前输入。
// 撞墙/到端点后不再自动反向 Steer（小空间里会反复掉头）；反向等 RunInput 的
// 决策计时（think）到点重新选方向。Steer 只给起跳失败时改当前输入。
void SetDirection(ServerMob& mob, int8_t direction) {
  mob.direction = direction;
  mob.input_x = direction;
  mob.input_y = 0;
}

void Steer(ServerMob& mob, int8_t input_x) {
  mob.input_x = input_x;
  mob.input_y = 0;
}

// maplegd _shorten_chase：被墙 / 走到端点挡住时把剩余追击时间压到 3~6 秒
// （v95 的 DelayedGiveUpChasing，同样只缩短不延长）。
void ShortenChase(ServerMob& mob) {
  if (mob.target_id == 0) {
    return;
  }
  // maplegd _shorten_chase 用 _chase_rand()（controller.random = fly_random）。
  const uint64_t limited = Window::dt_now_ + kStuckChaseMs +
                           mob.fly_random.Next() % kStuckChaseMs;
  if (mob.chase_end == 0 || mob.chase_end > limited) {
    mob.chase_end = limited;
  }
}

// maplegd MobMovementController.set_target：
//   chase_ms = _chase_rand() % CHASE_TIME_RANDOM_MS + CHASE_TIME_MS
// _chase_rand() 就是 controller.random（= sdlMS 的 fly_random）的 next()。
// 每次 set_target(chased) 都重掷：首次索敌、命中 provoke、攻击/技能 _send_action 后。
void RefreshChaseTimer(ServerMob& mob) {
  mob.chase_end = Window::dt_now_ + kChaseMs +
                  mob.fly_random.Next() % kChaseRandomMs;
}

// maplegd MobMovementController._pick_direction 的决策窗口（ms）：方向持续时间以
// AI step（90ms）计。巡游 (rand % 2000 + 1000) / 90 步 → 990~2970ms；追击方向
// 重判间隔按需求从 720~1170ms 缩短到 360~540ms，再减半到 180~270ms。
uint64_t WanderDecisionMs() {
  const int32_t r = static_cast<int32_t>(RandomGameInstance::gen_() % 2000u);
  return static_cast<uint64_t>((r + 1000) / kDecisionDivisor) *
         kAiIntervalMs;
}

uint64_t ChaseDecisionMs() {
  // 人物在绳子上/窄平台时目标 x 很窄，过长的追击方向窗口会让怪走出目标两侧
  // 很远才回头（看着像来回摆）。再减半：2~3 个 AI step = 180~270ms。
  const int32_t r = static_cast<int32_t>(RandomGameInstance::gen_() % 100u);
  return static_cast<uint64_t>((r + 200) / kDecisionDivisor) * kAiIntervalMs;
}

// maplegd MovementController._calc_walk 的平地段（on.force == 0、无斜坡）：
// 有方向输入时按推力加速，没输入时按摩擦力刹停，最大速度 = on.walk × 走速。
// mob 的推力与摩擦都是角色的 WALK_FORCE_SCALE 倍，所以换向要经过 0 但只有几帧，
// 不会像直接写 hspeed 那样一帧内从 +v 跳到 -v（看起来像"突然回头"）。
float WalkStepSpeed(const GameFoothold& on, int8_t input_x, float speed,
                    float max_speed, float delta_time) {
  const float walk = on.walk > 0.0f ? on.walk : 1.0f;
  const float limit = max_speed * walk;
  const float drag = std::clamp(on.drag * kMobWalkForceScale, kMinFriction,
                                kMaxFriction);
  const float friction = drag * kWalkDrag;
  const float brake = drag == 0.0f ? kWalkDrag * 0.2f : friction;
  float v = FlyLimitSpeed(speed, limit, brake, kMobMass, delta_time);
  if (input_x != 0) {
    v = FlyAccelerate(v,
                      static_cast<float>(input_x) * walk * kWalkForce *
                          kMobWalkForceScale,
                      kMobMass, limit, delta_time);
  } else {
    v = FlyBrake(v, friction, kMobMass, delta_time);
  }
  return v;
}

// maplegd PhysicalSpace.floor_below：x 处 [from_y, max_y] 之间最近的地面高度。
std::optional<float> FloorBelow(const std::flat_map<int32_t, GameFoothold>& fhs,
                                float x, float from_y, float max_y) {
  std::optional<float> best;
  for (const auto& entry : fhs) {
    const GameFoothold& fh = entry.second;
    if (!fh.k.has_value()) {
      continue;
    }
    if (x < static_cast<float>(std::min(fh.x1, fh.x2)) ||
        x > static_cast<float>(std::max(fh.x1, fh.x2))) {
      continue;
    }
    const float y = fh.k.value() * x + fh.intercept.value();
    if (y < from_y || y > max_y) {
      continue;
    }
    if (!best.has_value() || y < best.value()) {
      best = y;
    }
  }
  return best;
}

// maplegd PhysicalSpace.floor_at_or_above：x 处 <= from_y 且 > min_y 的最高地面。
std::optional<float> FloorAtOrAbove(
    const std::flat_map<int32_t, GameFoothold>& fhs, float x, float from_y,
    float min_y) {
  std::optional<float> best;
  for (const auto& entry : fhs) {
    const GameFoothold& fh = entry.second;
    if (!fh.k.has_value()) {
      continue;
    }
    if (x < static_cast<float>(std::min(fh.x1, fh.x2)) ||
        x > static_cast<float>(std::max(fh.x1, fh.x2))) {
      continue;
    }
    const float y = fh.k.value() * x + fh.intercept.value();
    if (y > from_y || y <= min_y) {
      continue;
    }
    if (!best.has_value() || y > best.value()) {
      best = y;
    }
  }
  return best;
}

// maplegd MobMovementController.can_jump_toward（Classic World）：朝 toward 起跳
// 有没有落点。前方 4 / 50px 两点探测：脚下 70 / 90px 内都有地面，或上方
// 75 / 100px 内都有平台；有出生点时探测点不得超出出生点 400px，落点深度按
// 出生点抬到 75 / 100px，跳上去的平台不得低于出生点 100px。
bool CanJumpToward(const ServerMob& mob, int8_t toward,
                   const std::flat_map<int32_t, GameFoothold>& fhs) {
  if (toward == 0) {
    return true;
  }
  const float at_x = mob.pos.x;
  const float at_y = mob.pos.y;
  const float near_x = at_x + (toward > 0 ? kJumpProbeNear : -kJumpProbeNear);
  const float far_x = at_x + (toward > 0 ? kJumpProbeFar : -kJumpProbeFar);
  float near_depth = at_y + kJumpNearDepth;
  float far_depth = at_y + kJumpFarDepth;
  const bool has_home = mob.spawn_fh != 0;
  if (has_home) {
    const float home_x = mob.spawn_pos.x;
    if (std::fabs(near_x - home_x) > static_cast<float>(kJumpHomeRange) ||
        std::fabs(far_x - home_x) > static_cast<float>(kJumpHomeRange)) {
      return false;
    }
    near_depth = std::max(mob.spawn_pos.y + kJumpNearLedge, near_depth);
    far_depth = std::max(mob.spawn_pos.y + kJumpFarLedge, far_depth);
  }
  const bool below =
      FloorBelow(fhs, near_x, at_y, near_depth).has_value() &&
      FloorBelow(fhs, far_x, at_y, far_depth).has_value();
  const auto near_ledge =
      FloorAtOrAbove(fhs, near_x, at_y, at_y - kJumpNearLedge);
  const auto far_ledge = FloorAtOrAbove(fhs, far_x, at_y, at_y - kJumpFarLedge);
  const bool above = near_ledge.has_value() && far_ledge.has_value();
  bool low_enough = true;
  if (has_home && above) {
    low_enough = std::max(near_ledge.value(), far_ledge.value()) >=
                 mob.spawn_pos.y - kJumpFarLedge;
  }
  if (below) {
    return !above || low_enough;
  }
  return above && low_enough;
}

// foothold 的段长与单位向量；起点统一归一化到左端（v95 要求 m_x1 < m_x2）
struct FootholdAxis {
  float ox = 0.0f;
  float oy = 0.0f;
  float len = 0.0f;
  float uvx = 0.0f;
  float uvy = 0.0f;
  bool valid = false;
};

FootholdAxis LoadAxis(const GameFoothold& fh) {
  FootholdAxis axis;
  float dx = static_cast<float>(fh.x2 - fh.x1);
  float dy = static_cast<float>(fh.y2 - fh.y1);
  const bool forward = dx > 0.0f || (dx == 0.0f && dy >= 0.0f);
  if (!forward) {
    dx = -dx;
    dy = -dy;
  }
  axis.len = std::hypot(dx, dy);
  if (axis.len <= 0.0f) {
    return axis;
  }
  axis.ox = static_cast<float>(forward ? fh.x1 : fh.x2);
  axis.oy = static_cast<float>(forward ? fh.y1 : fh.y2);
  axis.uvx = dx / axis.len;
  axis.uvy = dy / axis.len;
  axis.valid = true;
  return axis;
}

// v95 CMob::GetBodyRect + LoadLayer(pos == 3)：动作帧身体矩形的中心，
// 相对怪物原点（脚底）的偏移。怪物施法特效（MobSkill effect/pos = 3）
// 挂在身体中心，而不是脚底、也不是头顶。
bool LoadMobBodyCenter(const ServerMob& mob, SDL_FPoint* out) {
  // 动作帧可能在 info/link 指向的模板上。
  auto* node = ServerMobInstance::LoadMobActionNode(mob.id);
  if (node == nullptr) {
    return false;
  }
  auto* action = node->get_child(mob.action);
  if (action == nullptr) {
    return false;
  }
  for (auto&& [name, list] : action->children) {
    if (name.empty() || name[0] < u'0' || name[0] > u'9') {
      continue;
    }
    auto* frame = list.empty() ? nullptr : list[0];
    if (frame == nullptr) {
      continue;
    }
    if (frame->type == wz::Type::UOL) {
      frame = static_cast<wz::Property<wz::WzUOL>*>(frame)->get_uol();
    }
    if (frame == nullptr) {
      continue;
    }
    auto* lt = frame->get_child(u"lt");
    auto* rb = frame->get_child(u"rb");
    if (lt == nullptr || rb == nullptr || lt->type != wz::Type::Vector2D ||
        rb->type != wz::Type::Vector2D) {
      continue;
    }
    auto ltv = static_cast<wz::Property<wz::WzVec2D>*>(lt)->get();
    auto rbv = static_cast<wz::Property<wz::WzVec2D>*>(rb)->get();
    out->x = (static_cast<float>(ltv.x) + static_cast<float>(rbv.x)) * 0.5f;
    out->y = (static_cast<float>(ltv.y) + static_cast<float>(rbv.y)) * 0.5f;
    return true;
  }
  return false;
}

}  // namespace

std::u16string ServerMobSystem::LoadDefaultAction(const ServerMob& mob) {
  if (mob.move_ability == 4) {
    return ServerMobInstance::LoadFineAction(mob.id, u"fly");
  }
  return ServerMobInstance::LoadFineAction(mob.id, u"stand");
}

void ServerMobSystem::RunSetAction(ServerMob& mob,
                                   const std::u16string& action) {
  if (mob.action == action) {
    return;
  }
  mob.action = action;
  mob.one_shot = false;
  mob.action_end = 0;
  mob.attack_hit = 0;
  mob.hit_action_end = 0;
}

void ServerMobSystem::RunMoveAction(ServerMob& mob) {
  switch (mob.move_ability) {
    case 4: {  // 飞行：无地形约束，用 fly 动作
      if (mob.input_x != 0) {
        mob.flip = mob.input_x > 0;
      }
      RunSetAction(mob, ServerMobInstance::LoadFineAction(mob.id, u"fly"));
      return;
    }
    case 0: {  // 原地怪：只转向
      if (mob.input_x != 0) {
        mob.flip = mob.input_x > 0;
      }
      RunSetAction(mob, ServerMobInstance::LoadFineAction(mob.id, u"stand"));
      mob.hspeed = 0;
      return;
    }
    case 6: {  // 护送：路线由服务器下发/维护，没有路线就原地不动
      if (RunEscort(mob)) {
        return;
      }
      RunSetAction(mob, ServerMobInstance::LoadFineAction(mob.id, u"stand"));
      mob.hspeed = 0;
      return;
    }
    default: {  // 1 / 3：地面行走
      if (mob.fh == 0) {
        RunSetAction(mob, ServerMobInstance::LoadFineAction(mob.id, u"jump"));
        return;
      }
      if (mob.input_x != 0) {
        mob.flip = mob.input_x > 0;
        RunSetAction(mob, ServerMobInstance::LoadFineAction(mob.id, u"move"));
      } else {
        // 走速由 RunWalk 的推力/摩擦模型推进（maplegd _calc_walk），这里不再
        // 直接写 hspeed，否则换向与刹停都是一帧到位。
        RunSetAction(mob, ServerMobInstance::LoadFineAction(mob.id, u"stand"));
      }
      return;
    }
  }
}

bool ServerMobSystem::CanAttack(const ServerMob& mob) {
  if (ServerMobInstance::LoadMobInfoInt(mob.id, u"notAttack", 0) != 0) {
    return false;
  }
  // 13/28 技能怪没有 attackN，只要会技能也算"会攻击"
  return !ServerMobInstance::LoadMobAttacks(mob.id).empty() ||
         !ServerMobInstance::LoadMobSkills(mob.id).empty();
}

SDL_FRect ServerMobSystem::LoadTargetRect(uint64_t client_id) {
  SDL_FRect rect{0, 0, 0, 0};
  auto& clients = ServerClientInstance::clients_;
  if (!clients.contains(client_id) ||
      clients.at(client_id).player_t.character == nullptr) {
    return rect;
  }
  const auto& state = *clients.at(client_id).player_t.character->state;
  rect.x = state.x - kPlayerHalfWidth;
  rect.y = state.y - kPlayerHeight;
  rect.w = kPlayerHalfWidth * 2;
  rect.h = kPlayerHeight;
  return rect;
}

void ServerMobSystem::RunTarget(ServerMob& mob) {
  // maplegd Mob.is_disordered / _drops_chase：被某玩家打上 Disorder 之后，
  // 这只怪（非 boss，且 Disorder 是那个人打的）不再把那个玩家当目标 ——
  // "the mob doesn't chase it, so it wanders and picks no attacks;
  // touch damage still applies"。直接丢掉已有的目标，索敌时也跳过它。
  auto disordered_by = [&mob](uint64_t client_id) {
    if (client_id == 0 || ServerMobInstance::LoadMobInfoInt(mob.id, u"boss", 0) != 0) {
      return false;  // maplegd：boss 不吃 is_disordered（data.is_boss() 直接排除）
    }
    auto it = mob.debuffs.find(GameDebuff::DebuffType::kDisorder);
    return it != mob.debuffs.end() && it->second.client_id == client_id;
  };
  // 被迷惑的怪不打玩家：目标是"最近的未被迷惑的怪"（v95 TryFirstAttack 分支 A）
  if (mob.dazzle_owner != 0) {
    mob.target_id = 0;
    RunDazzleTarget(mob);
    return;
  }
  const auto now = Window::dt_now_;
  auto& clients = ServerClientInstance::clients_;

  // 1) 目标失效检查
  if (mob.target_id != 0) {
    bool valid = clients.contains(mob.target_id) &&
                 clients.at(mob.target_id).player_t.character != nullptr;
    bool timed_out = false;
    if (valid) {
      const auto& state = *clients.at(mob.target_id).player_t.character->state;
      float dx = state.x - mob.pos.x;
      float dy = state.y - mob.pos.y;
      if (state.action == "dead" || std::fabs(dx) > kLoseRange ||
          std::fabs(dy) > kLoseHeight || disordered_by(mob.target_id) ||
          IsPlayerInDarkSight(mob.target_id)) {
        valid = false;
      } else if (now >= mob.chase_end) {
        valid = false;
        timed_out = true;
      }
    }
    if (!valid) {
      mob.target_id = 0;
      // maplegd _think 超时 set_target(null) 后不会自己重新索敌（要等被命中
      // provoke）。飞行怪用 fly_chase_given_up 挡住下面 firstAttack 的重扫。
      if (timed_out && mob.move_ability == 4) {
        mob.fly_chase_given_up = true;
      }
    }
  }
  if (mob.target_id != 0) {
    return;
  }
  // maplegd 的 fly_counter 用尽后 controller.set_target(null)：飞行怪不再由
  // 自身重新索敌/追击，直到被攻击 provoke（RunHitting 清掉此标记）。
  if (mob.move_ability == 4 && mob.fly_chase_given_up) {
    return;
  }

  // 2) 不会攻击的怪不建立仇恨
  if (!CanAttack(mob)) {
    return;
  }
  // maplegd Mob.attacks_first：只有 info/firstAttack 非 0 的怪会在视野内
  // 主动索敌；其余怪必须被玩家命中（RunHitting 设 target_id）后才会追击。
  if (ServerMobInstance::LoadMobInfoInt(mob.id, u"firstAttack", 0) == 0) {
    return;
  }

  // 3) 找最近的可攻击玩家（v95 TryFirstAttack）
  uint64_t best_id = 0;
  float best_dist = kAggroRange;
  for (const auto& [client_id, client] : clients) {
    if (client.map_id != map_id_ || client.player_t.character == nullptr) {
      continue;
    }
    const auto& state = *client.player_t.character->state;
    if (state.action == "dead") {
      continue;
    }
    // Disorder 的施法者不是这只怪的目标（见函数开头 disordered_by）。
    if (disordered_by(client_id)) {
      continue;
    }
    // maplegd _drops_chase：Dark Sight 的玩家不能成为（重新）索敌的目标。
    if (IsPlayerInDarkSight(client_id)) {
      continue;
    }
    float dx = std::fabs(state.x - mob.pos.x);
    float dy = std::fabs(state.y - mob.pos.y);
    if (dy > kAggroHeight) {
      continue;
    }
    if (dx < best_dist) {
      best_dist = dx;
      best_id = client_id;
    }
  }
  if (best_id != 0) {
    mob.target_id = best_id;
    RefreshChaseTimer(mob);
    // maplegd set_target：刚拿到目标时方向与决策计时清零，下一步立刻朝目标定向。
    mob.direction = 0;
    mob.think = 0;
  }
}

void ServerMobSystem::RunInput(ServerMob& mob) {
  const auto now = Window::dt_now_;
  if (mob.move_ability == 0 || mob.move_ability == 4) {
    // 原地怪没有水平输入；飞行怪的方向在 RunFly 里处理
    mob.input_x = 0;
    return;
  }
  // 迷惑 / 被迷惑怪撞到后的反击：走向 target_mob。
  // 只在没有玩家目标时接管，避免盖掉正常仇恨。
  if (mob.target_id == 0 && mob.target_mob != 0) {
    SDL_FPoint target{};
    if (LoadMobTargetPos(mob, &target)) {
      const float dx = target.x - mob.pos.x;
      SetDirection(mob, dx > 0.0f ? 1 : (dx < 0.0f ? -1 : 0));
      mob.think = now + ChaseDecisionMs();
      return;
    }
    mob.target_mob = 0;  // 目标已消失
  }
  // 决策窗口内保持当前方向（maplegd 的 decision_ticks 倒计时）。
  if (now < mob.think) {
    return;
  }

  // 有玩家目标：朝目标走，每隔 chase 决策窗口重算一次方向。
  auto& clients = ServerClientInstance::clients_;
  if (mob.target_id != 0 && clients.contains(mob.target_id) &&
      clients.at(mob.target_id).player_t.character != nullptr) {
    const auto& state = *clients.at(mob.target_id).player_t.character->state;
    mob.think = now + ChaseDecisionMs();
    // 贴到目标 20px 内时保持当前方向（原 v83 CHASE_HOLD_DISTANCE=100 的
    // 死区，按需求缩小）：否则每次决策都以目标为界重算方向，怪物会在玩家
    // 脚下左右横跳。只有被顶到地图左右边界才强制反向。
    if (mob.direction != 0 &&
        std::fabs(state.x - mob.pos.x) <
            static_cast<float>(kChaseHoldDistance)) {
      const auto border = map_border_;
      if (mob.pos.x <= border.x) {
        SetDirection(mob, 1);
      } else if (mob.pos.x >= border.w) {
        SetDirection(mob, -1);
      } else {
        SetDirection(mob, mob.direction);
      }
      return;
    }
    SetDirection(mob, state.x >= mob.pos.x ? 1 : -1);
    return;
  }

  // 无目标巡游：每 990~2970ms 随机掷一次方向（-1 / 0 / 1）。
  mob.think = now + WanderDecisionMs();
  // 跳跃怪：决策时有 1/5 概率原地起跳（v83/classic world 要求前方有落点，
  // 否则继续巡游）。
  if (mob.move_ability == 3 && mob.fh != 0 &&
      RandomGameInstance::gen_() % 5u == 0 &&
      CanJumpToward(mob, mob.input_x, *g_fhs_)) {
    RunTryJump(mob);
    return;
  }
  SetDirection(
      mob,
      static_cast<int8_t>(static_cast<int32_t>(RandomGameInstance::gen_() % 3u) -
                          1));
}

bool ServerMobSystem::RunAttackRange(const ServerMob& mob,
                                     const MobAttack& attack,
                                     const SDL_FRect& target) {
  // flip == true 表示朝右；素材默认朝左
  const float facing = mob.flip ? 1.0f : -1.0f;
  switch (attack.type) {
    case MobAttack::RangeType::kArea: {
      // 区域攻击不再用"整段区域矩形"近似：候选判定见 RunAreaCandidate，
      // 命中判定见 RunAttackTimers 里的逐块矩形
      return false;
    }
    case MobAttack::RangeType::kRect: {
      SDL_FRect rect;
      rect.w = std::fabs(attack.rect.w);
      rect.h = std::fabs(attack.rect.h);
      rect.y =
          mob.pos.y + std::min(attack.rect.y, attack.rect.y + attack.rect.h);
      if (mob.flip) {
        rect.x = mob.pos.x - (attack.rect.x + attack.rect.w);
      } else {
        rect.x = mob.pos.x + attack.rect.x;
      }
      return SDL_HasRectIntersectionFloat(&rect, &target);
    }
    case MobAttack::RangeType::kTrapezoid: {
      // v95 IsRectIntersectWithTrapezoid：从攻击原点沿朝向切片，
      // 纵向半高 = 水平距离 / 4
      float origin_x = mob.pos.x + facing * std::fabs(attack.sp.x);
      float origin_y = mob.pos.y + attack.sp.y;
      float center_x = target.x + target.w / 2;
      float center_y = target.y + target.h / 2;
      float dx = (center_x - origin_x) * facing;  // 朝向前方为正
      float dy = std::fabs(center_y - origin_y);
      if (dx < -target.w / 2 || dx > static_cast<float>(attack.range)) {
        return false;
      }
      float half = std::max(1.0f, std::fabs(dx) / 4.0f) + 1.0f;
      return dy - target.h / 2 <= half;
    }
    default: {
      return false;
    }
  }
}

bool ServerMobSystem::RunTryAttack(ServerMob& mob) {
  // 空中的怪不能触发主动攻击（走 / 跳 / 落地后才会重新尝试）。
  if (IsMobAirborne(mob)) {
    return false;
  }
  if (mob.target_id == 0 || Window::dt_now_ < mob.attack_cd) {
    return false;
  }
  const auto& attacks = ServerMobInstance::LoadMobAttacks(mob.id);
  if (attacks.empty()) {
    return false;
  }
  // v95 IsTargetInAttackRange：bDisable 时不能攻击。
  if (ServerMobInstance::LoadMobInfoInt(mob.id, u"bDisable", 0) != 0) {
    return false;
  }
  auto& clients = ServerClientInstance::clients_;
  if (!clients.contains(mob.target_id) ||
      clients.at(mob.target_id).player_t.character == nullptr) {
    return false;
  }

  const auto& state = *clients.at(mob.target_id).player_t.character->state;
  // 这里只是为了把攻击范围按目标方向镜像；真正出手前若没有可用攻击就
  // 恢复原朝向，否则飞行怪在追击途中会被每帧改成“面向玩家”，与其按
  // 落点/速度实际飞行的方向不一致（走路怪的朝向仍由移动逻辑维护）。
  const bool old_flip = mob.flip;
  mob.flip = state.x > mob.pos.x;

  // v95 IsTargetInAttackRange：非魔法攻击且目标隐身时跳过。
  const bool player_invisible =
      IsPlayerInDarkSight(mob.target_id) || state.action == "darkSight" ||
      state.action == "windWalk" || state.action == "sneak";

  auto target = LoadTargetRect(mob.target_id);
  std::vector<size_t> candidates;
  // 区域攻击的位掩码按候选下标缓存（v95 TARGETINFO.dwTargetInfo）
  std::vector<uint32_t> area_masks(attacks.size(), 0);
  for (size_t i = 0; i < attacks.size(); ++i) {
    if (attacks[i].inactive) {
      continue;
    }
    // v95 bSpecialAttack：没有蓄力就绪时该攻击不可用
    if (attacks[i].special_attack && !mob.attack_ready) {
      continue;
    }
    // v95 IsTargetInAttackRange：非魔法攻击且目标隐身 → 跳过。
    if (!attacks[i].magic && player_invisible) {
      continue;
    }
    // v95 IsTargetInAttackRange：自爆招（最后一招 + selfDestruction）不进普通候选。
    if (ServerMobInstance::LoadMobInfoInt(mob.id, u"selfDestruction", 0) != 0 &&
        i == attacks.size() - 1) {
      continue;
    }
    // v95 IsTargetInAttackRange：conMP > 当前 MP 时该攻击不进候选。
    if (attacks[i].con_mp > 0 && mob.mp < attacks[i].con_mp) {
      continue;
    }
    switch (attacks[i].ntype) {
      case MobAttack::NType::kAreaGround:
      case MobAttack::NType::kAreaSelf: {
        uint32_t mask = 0;
        if (!RunAreaCandidate(mob, attacks[i], target, &mask)) {
          continue;
        }
        area_masks[i] = mask;
        break;
      }
      default: {
        if (!RunAttackRange(mob, attacks[i], target)) {
          continue;
        }
        break;
      }
    }
    candidates.push_back(i);
  }
  if (candidates.empty()) {
    mob.flip = old_flip;
    return false;
  }

  // v95 IsTargetInAttackRange：候选之间等概率随机
  std::uniform_int_distribution<size_t> dist(0, candidates.size() - 1);
  size_t index = candidates[dist(RandomGameInstance::gen_)];
  const auto& attack = attacks[index];

  auto delay = ServerMobInstance::LoadActionDelay(mob.id, attack.action);
  if (delay == 0) {
    delay = 500;
  }
  // 判定时刻 = 动作开始 + attackAfter（v95 用毫秒而不是帧号）
  uint64_t hit_after = attack.attack_after;
  if (hit_after == 0) {
    hit_after = delay * 2 / 3;
  }

  const auto now = Window::dt_now_;
  mob.action = attack.action;
  mob.one_shot = true;
  // v95 DoAttack：命中后蓄力清零、conMP 扣除。
  if (attack.special_attack) {
    mob.attack_ready = false;
    mob.charge_count = 0;
    mob.charge_accum = 0;
  }
  if (attack.con_mp > 0) {
    mob.mp = std::max<int64_t>(0, mob.mp - attack.con_mp);
  }
  // attackAfter 可能晚于动画结束（v95 里两者独立），此处保证动作覆盖到判定时刻
  mob.action_end = now + std::max(delay, hit_after + 100);
  // v95 DoAttack：攻击特效层在 t0 + effectAfter 出现（与判定时刻无关）。
  // 多层规则与 CMob::ProcessAttack 一致：先 effect，再依次试 effect0/effect1…，
  // 查到不存在为止。
  {
    const std::u16string prefix =
        mob.id + u".img/" + attack.action + u"/info/";
    // 动作帧可能在 info/link 指向的模板上：存在性检查按动作节点做相对
    // 路径，下发给客户端的 path 仍带 <id>.img/ 前缀（客户端按 Files
    // 路径解析，两种都认）。
    auto* action_mob = ServerMobInstance::LoadMobActionNode(mob.id);
    const std::u16string rel_prefix = attack.action + u"/info/";
    for (int32_t layer = -1; layer < 8; ++layer) {
      const std::u16string name =
          layer < 0 ? u"effect" : u"effect" + NumToU16(layer);
      const std::u16string path = prefix + name;
      if (action_mob == nullptr ||
          action_mob->find(rel_prefix + name) == nullptr) {
        if (layer < 0 && attack.effect_path.empty()) {
          continue;
        }
        break;
      }
      RunSendEffect(mob, 0, path, mob.pos.x, mob.pos.y, !mob.flip,
                attack.effect_after);
    }
  }
  // v95 的攻击条目/子弹是挂在怪物身上、按绝对时刻结算的独立列表，
  // 发起新攻击时不清空（旧条目自然到期），只在死亡/复活时清理
  mob.area_mask = 0;
  mob.attack_index = static_cast<int32_t>(index);

  if (attack.ntype == MobAttack::NType::kBullet) {
    // 远程子弹：判定由 RunUpdateBullets 逐帧做，没有统一的 attack_hit
    mob.attack_hit = 0;
    RunBulletEntries(mob, attack, static_cast<int32_t>(index), target);
  } else if (attack.ntype == MobAttack::NType::kAreaGround ||
             attack.ntype == MobAttack::NType::kAreaSelf) {
    // 区域攻击：v95 DoAttack 在此刷新 m_tLastAreaAttack 并逐块生成条目
    mob.last_area_attack = now;
    mob.attack_hit = 0;
    mob.area_mask = area_masks[index];
    RunAreaEntries(mob, attack, static_cast<int32_t>(index), area_masks[index]);
  } else {
    mob.attack_hit = now + hit_after;
  }
  mob.attack_cd = now + delay + kAttackGapMs;
  // v95 DoAttack：特殊攻击消耗蓄力
  if (attack.special_attack) {
    mob.attack_ready = false;
  }
  BeginMobAction(mob);
  return true;
}

// 把"怪物攻击玩家"事件打包下发：只给怪物攻击力，伤害浮动与减伤由客户端结算。
void ServerMobSystem::RunSendMobDamage(ServerMob& mob, uint64_t client_id,
                                      const MobAttack& attack) {
  // 魔法攻击的伤害基数取 MADamage（v95 SetDamaged 同口径）。
  int32_t pad = ServerMobInstance::LoadMobInfoInt(
      mob.id, attack.magic ? u"MADamage" : u"PADamage", 0);
  // MobSkill 自 buff（100/110/160/164 PAD、101/111/161/165 MAD + x）
  // 服务器怪物逻辑使用 dt_now_（SDL 单调时钟）计时，和 RunSkillHit 写入的
  // 到期时刻保持一致（dt_time_ 是网络绝对时间，不能用于这里的比较）。
  const uint64_t now = Window::dt_now_;
  if (attack.magic) {
    if (mob.buff_mad.end > now) {
      pad += mob.buff_mad.value;
    }
  } else if (mob.buff_pad.end > now) {
    pad += mob.buff_pad.value;
  }
  for (const auto& [type, debuff] : mob.debuffs) {
    if (type == GameDebuff::DebuffType::kDisorder) {
      pad -= static_cast<int32_t>(debuff.db.val);
    }
  }
  pad = std::clamp(pad + attack.pad, 0, 29999);
  if (pad <= 0) {
    pad = 1;
  }

  fbs::ServerMobAttackPlayerT event;
  // v95 SetDamaged：deadlyAttack 把目标打到剩 1 HP，mpBurn 的魔法伤害强制为 1。
  // 8 = 魔法攻击：受伤侧改用 MDEF 曲线，不走物理回避（MeowDB Incoming hits）。
  if (attack.deadly) {
    event.flags |= 1;
  }
  if (attack.mp_burn) {
    event.flags |= 2;
  }
  if (attack.tremble) {
    event.flags |= 4;
  }
  if (attack.magic) {
    event.flags |= 8;
  }
  event.mob_index = mob.index;
  event.attack_index = attack.index;
  event.client_id = client_id;
  event.payload = std::make_unique<fbs::AttackT>(fbs::AttackT{
      .delay = Window::dt_time_,
      .num = static_cast<uint64_t>(pad),
      .x = mob.pos.x,
      .y = mob.pos.y,
      .type = 0,
  });

  fbs::MobEventUnionUnion muu;
  muu.Set(std::move(event));
  events_.payload.push_back(std::move(muu));

  // v95 SetDamaged 的命中特效 sHit：在受害者身体矩形内随机一点播放
  if (!attack.hit_path.empty()) {
    auto target = LoadTargetRect(client_id);
    float hx = mob.pos.x;
    float hy = mob.pos.y;
    if (target.w > 0.0f) {
      std::uniform_real_distribution<float> rx(target.x, target.x + target.w);
      std::uniform_real_distribution<float> ry(target.y, target.y + target.h);
      hx = rx(RandomGameInstance::gen_);
      hy = ry(RandomGameInstance::gen_);
    }
    RunSendEffect(mob, 0, attack.hit_path, hx, hy, !mob.flip, 0);
  }
}

void ServerMobSystem::RunAttackHit(ServerMob& mob) {
  mob.attack_hit = 0;
  const auto& attacks = ServerMobInstance::LoadMobAttacks(mob.id);
  if (mob.attack_index < 0 ||
      static_cast<size_t>(mob.attack_index) >= attacks.size()) {
    return;
  }
  if (mob.target_id == 0 ||
      !ServerClientInstance::clients_.contains(mob.target_id)) {
    return;
  }
  const auto& attack = attacks[static_cast<size_t>(mob.attack_index)];

  // 判定时刻重新取一次目标位置：目标已经离开攻击范围就落空
  // （v95 ProcessAttack 在 tAttackAfter 时才做 IntersectRect）
  auto target = LoadTargetRect(mob.target_id);
  if (target.w <= 0 || !RunAttackRange(mob, attack, target)) {
    return;
  }

  RunSendMobDamage(mob, mob.target_id, attack);

  // v95 bRush：冲锋攻击命中后沿目标方向继续推进（nMoveType 14）
  if (attack.rush) {
    const float dir = target.x + target.w / 2.0f > mob.pos.x ? 1.0f : -1.0f;
    RunInterruptDistance(mob, 120.0f, dir > 0.0f);
  }
}

// 自爆在 RunDie 之后不再重复触发；死亡时重置标记由复活流程负责

// v95 GetFootholdRange(x, top, bottom)：在某列竖直区间内找 foothold 的 y
bool ServerMobSystem::LoadFootholdY(float x, float top, float bottom,
                                    float* y) {
  bool found = false;
  float best = 0.0f;
  float best_dy = 0.0f;
  const float mid = (top + bottom) * 0.5f;
  for (const auto& entry : *g_fhs_) {
    const GameFoothold& fh = entry.second;
    if (!fh.k.has_value() || !fh.intercept.has_value()) {
      continue;  // 没有斜率的是墙面，不是可站立的 foothold
    }
    if (x < std::min(fh.x1, fh.x2) || x > std::max(fh.x1, fh.x2)) {
      continue;
    }
    const float fy = fh.k.value() * x + fh.intercept.value();
    if (fy < std::min(top, bottom) || fy > std::max(top, bottom)) {
      continue;
    }
    const float dy = std::fabs(fy - mid);
    if (!found || dy < best_dy) {
      found = true;
      best = fy;
      best_dy = dy;
    }
  }
  if (found) {
    *y = best;
  }
  return found;
}

bool ServerMobSystem::RunAreaCandidate(const ServerMob& mob,
                                       const MobAttack& attack,
                                       const SDL_FRect& target,
                                       uint32_t* mask) {
  if (attack.area_count <= 0) {
    return false;
  }
  // 1) 2500ms 硬冷却（v95 m_tLastAreaAttack）
  if (mob.last_area_attack != 0 &&
      Window::dt_now_ - mob.last_area_attack < kAreaCooldownMs) {
    return false;
  }

  // 2) 整段区域矩形：x 由 start / start+areaCount 铺开，y 用单块矩形的高度
  const float w = std::fabs(attack.rect.w);  // 单块区域宽度 W = rb.x - lt.x
  const float dir = mob.flip ? 1.0f : -1.0f;
  SDL_FRect total;
  total.h = std::fabs(attack.rect.h);
  total.y = mob.pos.y + std::min(attack.rect.y, attack.rect.y + attack.rect.h);
  const float x0 = mob.pos.x + dir * w * static_cast<float>(attack.start);
  const float x1 =
      mob.pos.x + dir * w * static_cast<float>(attack.start + attack.area_count);
  total.x = std::min(x0, x1);
  total.w = std::fabs(x1 - x0);
  if (!SDL_HasRectIntersectionFloat(&total, &target)) {
    return false;
  }

  // 3) 从 [start, start+areaCount-1] 里不重复随机抽 attackCount 个区域
  //    （v95 get_random_unique_array）
  const int32_t count = std::min(attack.attack_count, attack.area_count);
  std::vector<int32_t> pool(static_cast<size_t>(attack.area_count));
  for (int32_t i = 0; i < attack.area_count; ++i) {
    pool[static_cast<size_t>(i)] = attack.start + i;
  }
  uint32_t flags = 0;
  for (int32_t k = 0; k < count && !pool.empty(); ++k) {
    std::uniform_int_distribution<size_t> pick(0, pool.size() - 1);
    const size_t at = pick(RandomGameInstance::gen_);
    const int32_t idx = pool[at];
    pool.erase(pool.begin() + static_cast<ptrdiff_t>(at));

    // 4) 逐列找地面：type 3 在 my±100 内找 foothold，type 4 直接用自身 y
    const float x = mob.pos.x + dir * (w / 2.0f + w * static_cast<float>(idx));
    float y = 0.0f;
    bool ok = true;
    if (attack.ntype == MobAttack::NType::kAreaGround) {
      ok = LoadFootholdY(x, mob.pos.y + kAreaFootSearch,
                         mob.pos.y - kAreaFootSearch, &y);
    }
    if (!ok) {
      continue;
    }
    const int32_t bit = idx - attack.start;
    if (bit >= 0 && bit < 32) {
      flags |= 1u << bit;
    }
  }
  if (flags == 0) {
    return false;
  }
  *mask = flags;
  return true;
}

void ServerMobSystem::RunAreaEntries(ServerMob& mob, const MobAttack& attack,
                                     int32_t attack_index, uint32_t mask) {
  if (attack.area_count <= 0) {
    return;
  }
  const float w = std::fabs(attack.rect.w);
  const float dir = mob.flip ? 1.0f : -1.0f;
  const bool left = !mob.flip;
  const auto now = Window::dt_now_;
  const int32_t count = std::min(attack.attack_count, attack.area_count);

  // v95 SetRandTimeForAreaAttack：每块区域预填 [0, randDelayAttack) 的随机延迟
  std::vector<uint64_t> delays(static_cast<size_t>(std::max(count, 0)), 0);
  if (attack.rand_delay_attack > 0) {
    std::uniform_int_distribution<int32_t> dist(0, attack.rand_delay_attack - 1);
    for (auto& d : delays) {
      d = static_cast<uint64_t>(dist(RandomGameInstance::gen_));
    }
  }

  int32_t k = 0;
  for (int32_t bit = 0; bit < attack.area_count && k < count; ++bit) {
    if ((mask & (1u << bit)) == 0) {
      continue;
    }
    const int32_t idx = attack.start + bit;
    const float x = mob.pos.x + dir * (w / 2.0f + w * static_cast<float>(idx));
    float y = mob.pos.y;
    if (attack.ntype == MobAttack::NType::kAreaGround) {
      float fy = 0.0f;
      if (LoadFootholdY(x, mob.pos.y + kAreaFootSearch,
                        mob.pos.y - kAreaFootSearch, &fy)) {
        y = fy;
      }
    }
    MobAttackTimer timer;
    // 每块各自延迟：tCur + rand + tAttackAfter
    timer.time = now + delays[static_cast<size_t>(k)] + attack.attack_after;
    timer.attack_index = attack_index;
    timer.block = idx;
    timer.x = x;
    timer.y = y;
    timer.left = left;
    mob.attack_timers.push_back(timer);
    // v95 DoAttack：每块区域在生成时播放 areaWarning 预警特效
    if (!attack.area_warning_path.empty()) {
      // v95 Effect_ApplyStartDelay：预警在攻击开始时播放（先于命中判定）
      RunSendEffect(mob, 0, attack.area_warning_path, x, y, left, 0);
    }
    ++k;
  }
}

void ServerMobSystem::RunAttackTimers(ServerMob& mob) {
  if (mob.attack_timers.empty()) {
    return;
  }
  const auto& attacks = ServerMobInstance::LoadMobAttacks(mob.id);
  const auto now = Window::dt_now_;
  auto& clients = ServerClientInstance::clients_;

  for (auto it = mob.attack_timers.begin(); it != mob.attack_timers.end();) {
    if (now < it->time) {
      ++it;
      continue;
    }
    const MobAttackTimer timer = *it;
    it = mob.attack_timers.erase(it);
    if (timer.attack_index < 0 ||
        static_cast<size_t>(timer.attack_index) >= attacks.size()) {
      continue;
    }
    if (timer.block < 0) {
      continue;
    }
    const auto& attack = attacks[static_cast<size_t>(timer.attack_index)];
    // 单块区域的判定矩形：先按朝向镜像，再平移到该列中心/地面高度
    const SDL_FRect rect =
        AdjustRect(attack.rect, timer.x, timer.y, timer.left);
    // v95 ProcessAttack：区域攻击对范围内所有玩家结算（这里遍历同图玩家）
    for (const auto& [client_id, client] : clients) {
      if (client.map_id != map_id_ || client.player_t.character == nullptr) {
        continue;
      }
      const auto& state = *client.player_t.character->state;
      if (state.action == "dead") {
        continue;
      }
      auto target = LoadTargetRect(client_id);
      if (target.w <= 0) {
        continue;
      }
      if (!SDL_HasRectIntersectionFloat(&rect, &target)) {
        continue;
      }
      RunSendMobDamage(mob, client_id, attack);
    }
  }
}

void ServerMobSystem::RunBulletEntries(ServerMob& mob, const MobAttack& attack,
                                       int32_t attack_index,
                                       const SDL_FRect& target) {
  // v95 DoAttack nType==2：没有 sBall 就不生成子弹
  if (!attack.has_ball) {
    return;
  }
  const bool left = !mob.flip;
  const float facing = mob.flip ? 1.0f : -1.0f;
  // 子弹起点 = 攻击原点
  const float sx = mob.pos.x + facing * std::fabs(attack.sp.x);
  const float sy = mob.pos.y + attack.sp.y;
  // 瞄准点（v95 IsTargetInAttackRange 的 nType 2 分支）
  float aim_y = sy;
  if (aim_y < target.y + kBulletAimInset) {
    aim_y = target.y + kBulletAimInset;
  } else if (aim_y > target.y + target.h - kBulletAimInset) {
    aim_y = target.y + target.h - kBulletAimInset;
  } else {
    aim_y = target.y + target.h / 2.0f;
  }
  const float center_x = target.x + target.w / 2.0f;
  const float aim_x =
      left ? std::min(center_x, target.x + target.w - kBulletAimInset)
           : std::max(center_x, target.x + kBulletAimInset);

  // 飞行时间 = r * 600 / nBulletSpeed（毫秒）
  const float speed =
      attack.bullet_speed > 0 ? static_cast<float>(attack.bullet_speed) : 100.0f;
  const auto flight = static_cast<uint64_t>(
      std::max(1.0f, static_cast<float>(attack.range) * 600.0f / speed));
  const auto now = Window::dt_now_;

  MobBullet bullet;
  bullet.x1 = sx;
  bullet.y1 = sy;
  bullet.x2 = aim_x;
  bullet.y2 = aim_y;
  bullet.start = now + attack.attack_after;
  bullet.end = bullet.start + flight;
  bullet.attack_index = attack_index;
  bullet.left = left;
  mob.bullets.push_back(bullet);

  // v95 MobBullet 的 sBall：从攻击原点飞到瞄准点的飞行体特效
  if (!attack.ball_path.empty()) {
    fbs::ServerMobEffectT effect_msg;
    effect_msg.mob_index = mob.index;
    effect_msg.kind = 0;
    effect_msg.path = std::string{attack.ball_path.begin(), attack.ball_path.end()};
    effect_msg.x = sx;
    effect_msg.y = sy;
    effect_msg.x2 = aim_x;
    effect_msg.y2 = aim_y;
    effect_msg.move_ms = flight;
    effect_msg.flip = left;
    effect_msg.delay = attack.attack_after;
    fbs::MobEventUnionUnion muu;
    muu.Set(std::move(effect_msg));
    events_.payload.push_back(std::move(muu));
  }

  // 多弹：v95 SetMultiBallTarget 会为 bulletNumber-1 个额外目标各生成一颗子弹，
  // 这里取同图内其他存活玩家作为额外目标（目标不足时不补足）。
  if (attack.bullet_number <= 1) {
    return;
  }
  int32_t extra = attack.bullet_number - 1;
  for (const auto& [client_id, client] : ServerClientInstance::clients_) {
    if (extra <= 0) {
      break;
    }
    if (client_id == mob.target_id || client.map_id != map_id_ ||
        client.player_t.character == nullptr) {
      continue;
    }
    const auto& state = *client.player_t.character->state;
    if (state.action == "dead") {
      continue;
    }
    if (std::fabs(state.x - mob.pos.x) > static_cast<float>(attack.range)) {
      continue;
    }
    auto other = LoadTargetRect(client_id);
    if (other.w <= 0) {
      continue;
    }
    MobBullet b = bullet;
    b.x2 = other.x + other.w / 2.0f;
    b.y2 = other.y + other.h / 2.0f;
    mob.bullets.push_back(b);
    --extra;
  }
}

void ServerMobSystem::RunUpdateBullets(ServerMob& mob) {
  if (mob.bullets.empty()) {
    return;
  }
  const auto& attacks = ServerMobInstance::LoadMobAttacks(mob.id);
  const auto now = Window::dt_now_;
  auto& clients = ServerClientInstance::clients_;

  for (auto it = mob.bullets.begin(); it != mob.bullets.end();) {
    const MobBullet bullet = *it;
    if (now < bullet.start) {
      ++it;
      continue;
    }
    const uint64_t span =
        bullet.end > bullet.start ? bullet.end - bullet.start : 1;
    const float t = std::clamp(
        static_cast<float>(now - bullet.start) / static_cast<float>(span), 0.0f,
        1.0f);
    const float px = Lerp(bullet.x1, bullet.x2, t);
    const float py = Lerp(bullet.y1, bullet.y2, t);

    bool hit = false;
    if (bullet.attack_index >= 0 &&
        static_cast<size_t>(bullet.attack_index) < attacks.size()) {
      const auto& attack = attacks[static_cast<size_t>(bullet.attack_index)];
      // v95 MobBullet::ProcessAttack：逐帧"点是否在目标身体矩形内"
      for (const auto& [client_id, client] : clients) {
        if (client.map_id != map_id_ || client.player_t.character == nullptr) {
          continue;
        }
        const auto& state = *client.player_t.character->state;
        if (state.action == "dead") {
          continue;
        }
        auto target = LoadTargetRect(client_id);
        if (target.w <= 0 || !PointInRect(target, px, py)) {
          continue;
        }
        // v95 bJumpAttack：目标不在跳跃状态时该次伤害被丢弃
        if (attack.jump_attack && state.action != "jump") {
          continue;
        }
        RunSendMobDamage(mob, client_id, attack);
        hit = true;
        break;
      }
    }
    if (hit || now >= bullet.end) {
      it = mob.bullets.erase(it);
    } else {
      ++it;
    }
  }
}

// 只下发一次伤害事件（伤害数值已经在服务端算好）
void ServerMobSystem::RunSendDamageValue(ServerMob& mob, uint64_t client_id,
                                        int64_t damage, float x, float y) {
  fbs::ServerMobAttackPlayerT event;
  event.mob_index = mob.index;
  event.client_id = client_id;
  event.payload = std::make_unique<fbs::AttackT>(fbs::AttackT{
      .delay = Window::dt_time_,
      .num = static_cast<uint64_t>(std::max<int64_t>(1, damage)),
      .x = x,
      .y = y,
      .type = 0,
  });

  fbs::MobEventUnionUnion muu;
  muu.Set(std::move(event));
  events_.payload.push_back(std::move(muu));
}

bool ServerMobSystem::RunTrySkill(ServerMob& mob) {
  // 技能同样属于主动攻击：空中不触发（maplegd _try_action 的门槛）。
  if (IsMobAirborne(mob)) {
    return false;
  }
  if (mob.one_shot) {
    return false;
  }
  if (ServerMobInstance::LoadMobInfoInt(mob.id, u"notAttack", 0) != 0) {
    return false;
  }
  // v95 TryDoingSkill：bDisable 时不能使用技能。
  if (ServerMobInstance::LoadMobInfoInt(mob.id, u"bDisable", 0) != 0) {
    return false;
  }
  // v95 TryDoingSkill 的门禁里没有眩晕判定，但被眩晕的怪不会思考，这里补齐；
  // 冻结同理（095 DoAttack/TryDoingSkill 前置 nFreeze/nStun 直接 return）。
  if (mob.debuffs.contains(GameDebuff::DebuffType::kDizz) || IsMobFrozen(mob)) {
    return false;
  }
  const auto& skills = ServerMobInstance::LoadMobSkills(mob.id);
  if (skills.empty() || mob.target_id == 0) {
    return false;
  }
  auto& clients = ServerClientInstance::clients_;
  if (!clients.contains(mob.target_id) ||
      clients.at(mob.target_id).player_t.character == nullptr) {
    return false;
  }
  const auto& state = *clients.at(mob.target_id).player_t.character->state;
  if (state.action == "dead") {
    return false;
  }
  const bool old_flip = mob.flip;
  mob.flip = state.x > mob.pos.x;

  const auto now = Window::dt_now_;
  const int64_t max_hp = std::max<int64_t>(
      1, ServerMobInstance::LoadMobInfoInt(mob.id, u"maxHP", 1));
  const int64_t hp_percent = mob.hp * 100 / max_hp;

  std::vector<size_t> candidates;
  std::vector<MobSkillLevel> levels(skills.size());
  for (size_t i = 0; i < skills.size(); ++i) {
    const auto& ref = skills[i];
    auto level = ServerMobInstance::LoadMobSkillLevel(ref.skill_id, ref.slv);
    if (!level.valid) {
      continue;
    }
    // 动作缺失（数据里有 10 只怪整条动作节点缺失）直接跳过，避免"播 stand 放技能"
    const std::u16string action =
        u"skill" + NumToU16(static_cast<int32_t>(ref.action));
    if (!ServerMobInstance::HasMobAction(mob.id, action)) {
      continue;
    }
    // v95 服务端语义：HP 阈值、MP、冷却、次数上限、触发概率
    if (level.hp_below > 0 && hp_percent > level.hp_below) {
      continue;
    }
    if (level.mp_con > mob.mp) {
      continue;
    }
    if (auto it = mob.skill_cd.find(ref.skill_id);
        it != mob.skill_cd.end() && now < it->second) {
      continue;
    }
    if (level.limit > 0) {
      auto it = mob.skill_used.find(ref.skill_id);
      if (it != mob.skill_used.end() && it->second >= level.limit) {
        continue;
      }
    }
    // 120~126 的疾病由 maplegd _spread_disease 在"每个目标"上单独掷 prop，
    // 不做施法前的整体门槛；其余技能仍按施法概率筛选。
    const bool per_target_prop = ref.skill_id >= 120 && ref.skill_id <= 126;
    if (!per_target_prop && level.prop > 0) {
      std::uniform_int_distribution<int32_t> roll(1, 100);
      if (roll(RandomGameInstance::gen_) > level.prop) {
        continue;
      }
    }
    levels[i] = level;
    candidates.push_back(i);
  }
  if (candidates.empty()) {
    mob.flip = old_flip;
    return false;
  }

  std::uniform_int_distribution<size_t> dist(0, candidates.size() - 1);
  const size_t index = candidates[dist(RandomGameInstance::gen_)];
  const auto& ref = skills[index];
  const auto& level = levels[index];
  const std::u16string action =
      u"skill" + NumToU16(static_cast<int32_t>(ref.action));

  auto delay = ServerMobInstance::LoadActionDelay(mob.id, action);
  if (delay == 0) {
    delay = 500;
  }
  // 技能没有 attackAfter：按"动作播完才结算"（v95 客户端不做技能判定，
  // 生效时刻由服务端决定，见 notes/mob-skill-spec.md §8.2）
  const uint64_t hit_after = delay;

  mob.action = action;
  mob.one_shot = true;
  mob.action_end = now + delay + kAttackGapMs;
  mob.attack_hit = 0;
  mob.skill_hit = now + hit_after;
  mob.skill_index = static_cast<int32_t>(index);
  mob.skill_id = ref.skill_id;
  mob.skill_slv = ref.slv;
  mob.mp -= level.mp_con;
  mob.attack_cd = now + delay + kAttackGapMs;
  // 冷却：interval（秒×1000）；缺省时退到 afterDelay，再不行给 1 秒
  uint64_t cooldown = level.interval;
  if (cooldown == 0) {
    cooldown = ref.after_delay;
  }
  if (cooldown == 0) {
    cooldown = 1000;
  }
  mob.skill_cd[ref.skill_id] = now + cooldown;
  ++mob.skill_used[ref.skill_id];
  // MobSkill 的施法特效：Skill/MobSkill.img/<id>/level/<slv>/effect
  if (ServerMobInstance::HasMobSkillEffect(ref.skill_id, ref.slv)) {
    // v95 CMob::LoadLayer：effect/pos 决定特效挂点——
    //   3 = 身体矩形中心（本地数据里 27 个 mob 技能特效全是 3，
    //       例如封印 120 / 诅咒 124，挂在怪物身体中心）；
    //   5 = 身体矩形底部中心（≈脚底）；
    //   1/2/4 = 动作层/命中层原点或显式偏移（本工程用怪物原点近似）。
    // 以前一律按脚底发，特效会偏低半个身体，看起来像贴在脚下。
    float effect_x = mob.pos.x;
    float effect_y = mob.pos.y;
    if (level.effect_pos == 3) {
      SDL_FPoint center{};
      if (LoadMobBodyCenter(mob, &center)) {
        effect_y += center.y;
      }
    }
    RunSendEffect(mob, 1,
                  u"MobSkill/" + NumToU16(ref.skill_id) + u".img/level/" +
                      NumToU16(ref.slv) + u"/effect",
                  effect_x, effect_y, !mob.flip, ref.effect_after);
  }
  BeginMobAction(mob);
  return true;
}

// ---- MobSkill 114 / 140：治疗与武器免疫（v95 MobSkill.img）----

// 治疗目标：区域技能（level.area 非空）覆盖到的怪物，含施法者自己；
// 没有区域时只治疗自己。区域按施法朝向镜像，与攻击判定同一套 AdjustRect。
void ServerMobSystem::RunSkillHeal(ServerMob& mob, const MobSkillLevel& level) {
  if (mobs_ == nullptr) {
    return;
  }
  const SDL_FRect area =
      AdjustRect(level.area, mob.pos.x, mob.pos.y, !mob.flip);
  const bool has_area = level.area.w != 0 || level.area.h != 0;
  std::uniform_int_distribution<int32_t> extra(0, std::max(0, level.y));

  std::vector<ServerMob*> targets;
  targets.push_back(&mob);
  if (has_area) {
    for (auto other_it = mobs_->begin(); other_it != mobs_->end();
         ++other_it) {
      ServerMob& other = other_it->second;
      if (other.index == mob.index || other.dead || other.reviving ||
          other.killed || other.hp <= 0) {
        continue;
      }
      const SDL_FRect target = LoadMobRect(other);
      if (SDL_HasRectIntersectionFloat(&area, &target)) {
        targets.push_back(&other);
      }
    }
  }

  for (auto* target : targets) {
    if (target == nullptr || target->dead) {
      continue;
    }
    // v95 治疗量 = x + rand(0..y)，y 缺省时只有 x；上限 max HP。
    int64_t amount = std::max<int64_t>(0, level.x);
    if (level.y > 0) {
      amount += extra(RandomGameInstance::gen_);
    }
    if (amount <= 0) {
      continue;
    }
    target->hp = std::min<int64_t>(target->max_hp, target->hp + amount);
    // 参考 Maple.GD mob_skills.gd heal()：蓝色数字显示的是**掷出的治疗量**，
    // 即使 HP 已经满了也照常显示（它的返回值就是掷出的数）。
    RunSendHitMob(mob, *target, amount, 1);
  }
}

// 广播怪物自身增益：time 是剩余持续时间（毫秒），客户端据此到期；
// src_skill/src_lv 是 MobSkill.img 的键，用来加载头顶的 mob 图标节点。
void ServerMobSystem::RunSendMobBuff(ServerMob& mob, uint32_t skill_id,
                                     uint8_t skill_lv,
                                     uint64_t duration_ms) {
  fbs::ServerMobStateT state;
  state.mob_index = mob.index;
  fbs::StateT st;
  st.state = fbs::StateEnum_BUFF_SKILL;
  st.val = 1;
  st.time = duration_ms;
  st.src_skill = skill_id;
  st.src_lv = skill_lv;
  state.payload.push_back(std::make_unique<fbs::StateT>(std::move(st)));

  fbs::MobEventUnionUnion muu;
  muu.Set(std::move(state));
  events_.payload.push_back(std::move(muu));
}

// 武器免疫：duration 内物理伤害固定 1；没有 time 字段时按 10 秒兜底。
// 通过 ServerMobState(BUFF_SKILL, src_skill=140) 广播，客户端据此同判定
// 并绘制 MobSkill/140.img 的头顶图标（若数据存在）。
void ServerMobSystem::RunSkillPImmune(ServerMob& mob,
                                      const MobSkillLevel& level,
                                      uint8_t skill_lv) {
  const uint64_t duration = level.duration != 0 ? level.duration : 10000;
  mob.pimmune_end = Window::dt_now_ + duration;
  mob.pimmune_lv = skill_lv;
  RunSendMobBuff(mob, 140, skill_lv, duration);
}

void ServerMobSystem::RunSkillHit(ServerMob& mob) {
  mob.skill_hit = 0;
  const auto& skills = ServerMobInstance::LoadMobSkills(mob.id);
  if (mob.skill_index < 0 ||
      static_cast<size_t>(mob.skill_index) >= skills.size()) {
    return;
  }
  const auto& ref = skills[static_cast<size_t>(mob.skill_index)];
  const auto level = ServerMobInstance::LoadMobSkillLevel(ref.skill_id, ref.slv);
  if (!level.valid) {
    return;
  }

  // 114 = 治疗（Heal）：范围内怪物按 x + rand(0..y) 回复 HP，显示蓝色数字。
  // 140 = 武器免疫（PImmune）：期间物理伤害固定为 1，魔法照常。
  // 两者在本地精简 MobSkill.img 里没有（只有 100~103 / 110~113 / 120~126 /
  // 160~167 / 200），但逻辑按 v95 的技能语义实现，换成完整数据即可生效。
  if (ref.skill_id == 114) {
    RunSkillHeal(mob, level);
    return;
  }
  if (ref.skill_id == 140) {
    RunSkillPImmune(mob, level, static_cast<uint8_t>(ref.slv));
    return;
  }

  // HeavenMS MobSkill.applyEffect 分发表（本地 WZ MobSkill.img 实测同源）：
  // 120~126 = disease（封印/黑暗/虚弱/眩晕/诅咒/中毒/减速）——对范围内玩家
  // 挂状态，不造成直接伤害；100~103、110~113、160~167 = 怪物自身
  // 攻击/魔法提升（x 点，time 秒）；200 = 召唤。其余 id 本地无数据，
  // 静默跳过。elemAttr 只参与伤害计算、不决定 debuff（本地 120~126 无该
  // 字段，旧按元素字符判定 debuff 的链路全部失效，已按 skill_id 重写）。
  if (ref.skill_id >= 120 && ref.skill_id <= 126) {
    GameDebuff::DebuffType type{};
    switch (ref.skill_id) {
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
      case 126:
        type = GameDebuff::DebuffType::kSlow;
        break;
      default:
        return;
    }
    if (level.duration == 0) {
      return;  // 无持续时间：disease 无意义，静默跳过
    }

    // 收集命中玩家：有 lt/rb 用矩形（朝左镜像）；无范围时只作用于当前
    // 追击目标（HeavenMS 无 lt/rb 的 disease 作用于 player 参数）。
    const SDL_FRect area =
        AdjustRect(level.area, mob.pos.x, mob.pos.y, !mob.flip);
    const bool has_area = level.area.w != 0 || level.area.h != 0;
    auto& clients = ServerClientInstance::clients_;
    std::vector<uint64_t> hits;
    for (const auto& [client_id, client] : clients) {
      if (client.map_id != map_id_ || client.player_t.character == nullptr) {
        continue;
      }
      const auto& state = *client.player_t.character->state;
      if (state.action == "dead") {
        continue;
      }
      if (has_area) {
        auto target = LoadTargetRect(client_id);
        if (target.w <= 0 || !SDL_HasRectIntersectionFloat(&area, &target)) {
          continue;
        }
      } else if (client_id != mob.target_id) {
        continue;
      }
      hits.push_back(client_id);
    }
    // v95：count 限制命中数（-1 = 不限），randomTarget 决定是否随机挑
    if (level.count > 0 && hits.size() > static_cast<size_t>(level.count)) {
      if (level.random_target) {
        std::shuffle(hits.begin(), hits.end(), RandomGameInstance::gen_);
      }
      hits.resize(static_cast<size_t>(level.count));
    }

    for (auto client_id : hits) {
      // maplegd _spread_disease：每个目标单独按 prop 掷骰（不是施法前一次）。
      if (level.prop > 0) {
        std::uniform_int_distribution<int32_t> roll(1, 100);
        if (roll(RandomGameInstance::gen_) > level.prop) {
          continue;
        }
      }
      // maplegd MobDebuffs/_give_disease：数值只有黑暗(121)/中毒(125)/减速(126)
      // 取 WZ 的 x，其余疾病固定 1；持续时间都是 time×1000。
      int64_t val = 1;
      if (ref.skill_id == 121 || ref.skill_id == 125 || ref.skill_id == 126) {
        val = std::clamp<int64_t>(level.x, 0, 100);
      }
      RunSendPlayerDebuff(client_id, type, val, level.duration, ref.skill_id,
                          static_cast<uint8_t>(ref.slv));
    }
    return;
  }

  // 召唤类技能（level 下的 0..N 是召唤模板 id）：延迟到本帧 mob 循环结束后
  // 再创建，避免在遍历 scene.mobs 的过程中插入导致迭代器失效
  if (ref.skill_id == 200) {
    if (!level.summon_ids.empty()) {
      PendingSummon summon;
      summon.map_id = map_id_;
      summon.x = mob.pos.x;
      summon.y = mob.pos.y;
      summon.page = mob.page;
      summon.fh = mob.fh;
      summon.mob_ids = level.summon_ids;
      summon.appear_type = level.summon_effect;
      pending_summons_.push_back(std::move(summon));
    }
    return;
  }

  // 怪物自身 buff：HeavenMS applyMonsterBuff（PAD/MAD + x，time 秒）。
  // 100/110/160/164 = PAD、101/111/161/165 = MAD；PDD/MDD 两组
  // （102/103/112/113/162/163/166/167）按客户端权威约定不参与玩家本地
  // 伤害计算，跳过。本地数据 lt/rb 均为空 → 只作用于自身。
  // 同族技能覆盖旧增益（原版 MobStat 同一槽位只保留最后一个 reason），
  // 并广播给客户端绘制头顶的 MobSkill/<id>.img/level/<lv>/mob 图标。
  const uint64_t buff_duration = level.duration != 0 ? level.duration : 30000;
  const uint64_t buff_end = Window::dt_now_ + buff_duration;
  const uint8_t skill_lv = static_cast<uint8_t>(ref.slv);
  switch (ref.skill_id) {
    case 100:
    case 110:
    case 160:
    case 164:
      mob.buff_pad = {ref.skill_id, skill_lv, level.x, buff_end};
      RunSendMobBuff(mob, static_cast<uint32_t>(ref.skill_id), skill_lv,
                     buff_duration);
      break;
    case 101:
    case 111:
    case 161:
    case 165:
      mob.buff_mad = {ref.skill_id, skill_lv, level.x, buff_end};
      RunSendMobBuff(mob, static_cast<uint32_t>(ref.skill_id), skill_lv,
                     buff_duration);
      break;
    default:
      return;
  }
}

SDL_FRect ServerMobSystem::LoadMobRect(const ServerMob& mob) {
  const float half = ServerMobInstance::LoadMobHalfWidth(mob.id);
  return SDL_FRect{
      .x = mob.pos.x - half,
      .y = mob.pos.y - half * 2.0f,
      .w = half * 2.0f,
      .h = half * 2.0f,
  };
}

int64_t ServerMobSystem::MobVsMobDamage(const ServerMob& attacker,
                                        const ServerMob& victim, bool magic) {
  // 参考 Maple.GD damage_formulas.gd：物理免疫（模板 info/PImmune 或
  // MobSkill 140 的 Weapon Immunity）时，物理伤害固定为 PImmuneDamage（至少 1），
  // 魔法伤害不受影响。
  if (!magic) {
    const bool immune =
        victim.IsPImmune(Window::dt_now_) ||
        ServerMobInstance::LoadMobInfoInt(victim.id, u"PImmune", 0) != 0;
    if (immune) {
      return std::max<int64_t>(
          1, ServerMobInstance::LoadMobInfoInt(victim.id, u"PImmuneDamage", 1));
    }
  }
  // v95 CalcDamage::PDamage(const MobStat*, const MobStat*)：
  // dmg = max(1, rand[0.85,1] × atk.PAD × (100 - 目标 PDRate) / 100)
  int32_t atk = std::clamp(
      ServerMobInstance::LoadMobInfoInt(
          attacker.id, magic ? u"MADamage" : u"PADamage", 0),
      0, 29999);
  int32_t reduce = std::clamp(
      ServerMobInstance::LoadMobInfoInt(
          victim.id, magic ? u"MDRate" : u"PDRate", 0),
      0, 100);
  std::uniform_real_distribution<float> dist(0.85f, 1.0f);
  const float scale = dist(RandomGameInstance::gen_);
  int64_t damage = static_cast<int64_t>(static_cast<float>(atk) * scale *
                                       static_cast<float>(100 - reduce) / 100.0f);
  if (damage <= 0 && !magic) {
    damage = 1;  // 只有 PDamage 有 ≥1 下限
  }
  return damage;
}

void ServerMobSystem::RunSendHitMob(ServerMob& mob, const ServerMob& victim,
                                    int64_t damage, uint8_t color) {
  fbs::ServerMobHitMobT event;
  event.mob_index = victim.index;
  event.from_index = mob.index;
  event.payload = std::make_unique<fbs::AttackT>(fbs::AttackT{
      .delay = Window::dt_time_,
      .num = static_cast<uint64_t>(std::max<int64_t>(1, damage)),
      .x = victim.pos.x,
      .y = victim.pos.y,
      .type = color,
  });

  fbs::MobEventUnionUnion muu;
  muu.Set(std::move(event));
  events_.payload.push_back(std::move(muu));
}

void ServerMobSystem::RunSendEffect(ServerMob& mob, uint8_t kind,
                                    const std::u16string& path, float x,
                                    float y, bool flip, uint64_t delay) {
  if (path.empty()) {
    return;
  }
  fbs::ServerMobEffectT effect_msg;
  effect_msg.mob_index = mob.index;
  effect_msg.kind = kind;
  effect_msg.path = std::string{path.begin(), path.end()};
  effect_msg.x = x;
  effect_msg.y = y;
  effect_msg.x2 = x;
  effect_msg.y2 = y;
  effect_msg.move_ms = 0;
  effect_msg.flip = flip;
  effect_msg.delay = delay;

  fbs::MobEventUnionUnion muu;
  muu.Set(std::move(effect_msg));
  events_.payload.push_back(std::move(muu));
}

void ServerMobSystem::RunSetAttackReady(ServerMob& mob, bool ready) {
  mob.attack_ready = ready;
}

// 给玩家挂状态：走既有的角色状态通道（ServerCharacterState + StateEnum_DEBUFF）
void ServerMobSystem::RunSendPlayerDebuff(uint64_t client_id,
                                          GameDebuff::DebuffType type,
                                          int64_t val, uint64_t duration_ms,
                                          uint32_t src_skill, uint8_t src_lv) {
  // 统一走 ServerCharacterInstance：服务端记录到期时间，RunDebuffs 负责
  // 到期广播 time=0 的 reset（maplegd TEMPORARY_STAT_RESET 的语义）。
  ServerCharacterInstance::ApplyPlayerDebuff(client_id, type, val, duration_ms,
                                             src_skill, src_lv);
}

// v95 TryFirstSelfDestruction：nType 0 的攻击框与玩家身体矩形相交即自爆
void ServerMobSystem::RunTrySelfDestruction(ServerMob& mob) {
  // 自爆同样是一次主动攻击：空中不触发，落地后再判定。
  if (IsMobAirborne(mob)) {
    return;
  }
  if (mob.self_destroyed || mob.dead || mob.hp <= 0) {
    return;
  }
  // v95 Update_654300：!bNotAttack && !bDisable 才调用 TryFirstSelfDestruction。
  if (ServerMobInstance::LoadMobInfoInt(mob.id, u"notAttack", 0) != 0) {
    return;
  }
  if (ServerMobInstance::LoadMobInfoInt(mob.id, u"bDisable", 0) != 0) {
    return;
  }
  if (ServerMobInstance::LoadMobInfoInt(mob.id, u"selfDestruction", 0) == 0) {
    return;
  }
  // v95 RegisterMob：bFirstSelfDestruction 也必须为 1 才触发首次自爆。
  if (ServerMobInstance::LoadMobInfoInt(mob.id, u"firstSelfDestruction", 0) == 0) {
    return;
  }
  const auto& attacks = ServerMobInstance::LoadMobAttacks(mob.id);
  if (attacks.empty()) {
    return;
  }
  auto& clients = ServerClientInstance::clients_;
  const bool left = !mob.flip;
  std::vector<uint64_t> victims;
  const MobAttack* used = nullptr;
  for (const auto& attack : attacks) {
    if (attack.ntype != MobAttack::NType::kMelee) {
      continue;
    }
    const SDL_FRect rect =
        AdjustRect(attack.rect, mob.pos.x, mob.pos.y, left);
    for (const auto& [client_id, client] : clients) {
      if (client.map_id != map_id_ || client.player_t.character == nullptr) {
        continue;
      }
      const auto& state = *client.player_t.character->state;
      if (state.action == "dead") {
        continue;
      }
      auto target = LoadTargetRect(client_id);
      if (target.w <= 0 || !SDL_HasRectIntersectionFloat(&rect, &target)) {
        continue;
      }
      if (std::find(victims.begin(), victims.end(), client_id) ==
          victims.end()) {
        victims.push_back(client_id);
      }
    }
    if (!victims.empty() && used == nullptr) {
      used = &attack;
    }
  }
  if (victims.empty() || used == nullptr) {
    return;
  }
  mob.self_destroyed = true;
  for (auto client_id : victims) {
    RunSendMobDamage(mob, client_id, *used);
  }
  // 自爆：直接死亡（不做埋点掉落之外的额外处理，RunDie 里有掉落与事件）
  RunDie(mob, 0);
}

void ServerMobSystem::RunDazzleBodyAttack(ServerMob& mob) {
  if (mob.dazzle_owner == 0 || mob.one_shot) {
    return;
  }
  const auto now = Window::dt_now_;
  if (now < mob.dazzle_cd) {
    return;
  }
  if (mobs_ == nullptr) {
    return;
  }
  const SDL_FRect self = LoadMobRect(mob);
  for (auto&& [index, other] : *mobs_) {
    if (index == mob.index || other.hp <= 0 || other.dead) {
      continue;
    }
    // v95 FindBodyAttackMob：目标必须"未被迷惑"且模板 info/bodyAttack 为真
    if (other.dazzle_owner != 0) {
      continue;
    }
    if (ServerMobInstance::LoadMobInfoInt(other.id, u"bodyAttack", 0) == 0) {
      continue;
    }
    const SDL_FRect victim = LoadMobRect(other);
    if (!SDL_HasRectIntersectionFloat(&self, &victim)) {
      continue;
    }
    if (now < other.hit_by_mob) {
      continue;  // 受方节流（护送怪 1500ms，其余 2000ms）
    }
    const int64_t damage = MobVsMobDamage(mob, other, false);
    other.hp -= damage;
    // v95 SetDamagedByMob：双向结算——迷惑怪自身也受伤害。
    mob.hp -= MobVsMobDamage(other, mob, false);
    other.hit_by_mob = now + (ServerMobInstance::LoadMobInfoInt(other.id, u"escort", 0) != 0 ? kHitByMobGapEscortMs : kHitByMobGapMs);
    mob.dazzle_cd = now + kDazzleBodyGapMs;
    RunSendHitMob(mob, other, damage);
    // 被撞的怪反手追攻击者（v95 SetDamagedByMob 里的 ChaseTarget）
    if (other.target_id == 0 && other.target_mob == 0) {
      other.target_mob = mob.index;
    }
    break;  // v95 一次只撞一只
  }
}

void ServerMobSystem::RunDazzleTarget(ServerMob& mob) {
  if (mobs_ == nullptr) {
    return;
  }
  // 当前目标失效检查
  if (mob.target_mob != 0) {
    auto it = mobs_->find(mob.target_mob);
    if (it != mobs_->end() && it->second.hp > 0 && !it->second.dead) {
      return;
    }
    mob.target_mob = 0;
  }
  // v95 FindNearestMob：搜索框半宽 300 / 半高 100，选最近的怪
  uint32_t best = 0;
  float best_dist = std::numeric_limits<float>::max();
  for (const auto& [index, other] : *mobs_) {
    if (index == mob.index || other.hp <= 0 || other.dead) {
      continue;
    }
    if (other.dazzle_owner != 0) {
      continue;  // 只打未被迷惑的怪
    }
    if (ServerMobInstance::LoadMobInfoInt(other.id, u"bodyAttack", 0) == 0) {
      continue;
    }
    const float dx = std::fabs(other.pos.x - mob.pos.x);
    const float dy = std::fabs(other.pos.y - mob.pos.y);
    if (dx > kDazzleSearchWidth || dy > kDazzleSearchHeight) {
      continue;
    }
    if (dx < best_dist) {
      best_dist = dx;
      best = index;
    }
  }
  mob.target_mob = best;
}

bool ServerMobSystem::LoadMobTargetPos(const ServerMob& mob, SDL_FPoint* out) {
  if (mobs_ == nullptr || mob.target_mob == 0 || out == nullptr) {
    return false;
  }
  auto it = mobs_->find(mob.target_mob);
  if (it == mobs_->end() || it->second.hp <= 0 || it->second.dead) {
    return false;
  }
  *out = it->second.pos;
  return true;
}

void ServerMobSystem::RunInterruptStart(ServerMob& mob, int32_t type,
                                        float end_x, float end_y,
                                        uint32_t t_elapse) {
  auto& it = mob.interrupt;
  it.type = type;
  it.end_x = end_x;
  it.end_y = end_y;
  it.vy = 0.0f;
  it.drag = 0.0f;
  it.access = 0.0f;
  it.relocated = false;
  it.fixed_distance = false;

  // v95 GenerateMovePath 里的 nMoveType -> (初速, 阻力, 访问限位) 表
  float vx = 0.0f;
  const float adx = std::fabs(mob.pos.x - end_x);
  switch (type) {
    case 2: {
      vx = 300.0f;
      it.drag = 20000.0f;
      break;
    }
    case 3: {
      it.access = ServerMobInstance::LoadMobHalfWidth(mob.id) + 45.0f;
      vx = adx < it.access ? 0.0f : -1000.0f;
      break;
    }
    case 4: {
      it.access = 75.0f;
      vx = adx < 75.0f ? 0.0f : -1400.0f;
      break;
    }
    case 5: {
      vx = adx >= 100.0f ? 1000.0f : 300.0f;
      break;
    }
    case 6: {
      vx = adx >= 100.0f ? 700.0f : 300.0f;
      break;
    }
    case 7: {
      vx = 300.0f;
      break;
    }
    case 8: {
      vx = adx >= 100.0f ? -700.0f : -300.0f;
      break;
    }
    case 9: {
      vx = 700.0f;
      break;
    }
    case 10:
    case 12:
    case 13: {
      vx = 0.0f;
      break;
    }
    default: {  // 0 / 1 / 11 / 14 ...
      vx = 130.0f;
      it.drag = 40000.0f;
      break;
    }
  }

  // 方向：3~9 是"朝终点推/拉"，其余是"背向朝向被弹开"
  // （095: bDirLeft = (bLeft == 0)，随后 vx = -vx，符号完全由方向位决定）
  float dir = 0.0f;
  const bool towards_target = type >= 3 && type <= 9;
  if (towards_target && adx > 1.0f) {
    dir = end_x > mob.pos.x ? 1.0f : -1.0f;
  } else {
    dir = mob.flip ? -1.0f : 1.0f;
  }
  // 3~9 档表里给的是带符号的初速，真正方向由 dir 决定
  it.vx = (towards_target ? std::fabs(vx) : vx) * dir;
  it.active = true;
  it.end_time = Window::dt_now_ + t_elapse;
}

void ServerMobSystem::RunInterrupt(ServerMob& mob, int32_t type, float end_x,
                                   float end_y) {
  // 095 里 tElapse 传的是当前一次性动作的总时长
  auto t_elapse = ServerMobInstance::LoadActionDelay(mob.id, mob.action);
  if (t_elapse == 0) {
    t_elapse = 300;
  }
  RunInterruptStart(mob, type, end_x, end_y, static_cast<uint32_t>(t_elapse));
}

void ServerMobSystem::RunInterruptDistance(ServerMob& mob, float distance,
                                           bool left, float speed_scale) {
  if (distance <= 0.0f) {
    return;
  }
  auto t_elapse = ServerMobInstance::LoadActionDelay(mob.id, mob.action);
  if (t_elapse == 0) {
    t_elapse = 300;
  }
  // 095 CMob::GenerateMovePath case 2：初速 300、drag 20000，
  // 按 hit 动作时长更新，击退不是匀速直线。
  const float dir = left ? 1.0f : -1.0f;
  RunInterruptStart(mob, 2, mob.pos.x + dir * distance, mob.pos.y,
                    static_cast<uint32_t>(t_elapse));
  // Rush 等技能传 >1 的推进速度倍率：提高初速，阻力不变。
  mob.interrupt.vx *= std::max(1.0f, speed_scale);
  mob.interrupt.fixed_distance = false;
}

void ServerMobSystem::RunInterruptGround(ServerMob& mob, uint32_t t_elapse) {
  auto& it = mob.interrupt;
  uint32_t rest = t_elapse;

  while (rest > 0) {
    const uint32_t slice_ms = std::min(rest, kInterruptSliceMs);
    rest -= slice_ms;
    const float dt = static_cast<float>(slice_ms) / 1000.0f;

    if (mob.fh == 0 || !g_fhs_->contains(mob.fh)) {
      it.vx = 0.0f;
      return;
    }
    const GameFoothold& fh = g_fhs_->at(mob.fh);
    const FootholdAxis axis = LoadAxis(fh);
    if (!axis.valid) {
      it.vx = 0.0f;
      return;
    }

    // 世界坐标 -> 沿段一维位置（v95 RelPos::SetFromAbsPos）
    float pos = std::fabs(axis.uvx) > 0.5f ? (mob.pos.x - axis.ox) / axis.uvx
                                           : (mob.pos.y - axis.oy) / axis.uvy;

    const float adx = std::fabs(mob.pos.x - it.end_x);
    const float dir_v = it.vx > 0.0f ? 1.0f : (it.vx < 0.0f ? -1.0f : 0.0f);
    // "收到距终点 remaining 处"：世界 x 距离换算成沿段长度
    auto snap = [&](float remaining) {
      if (it.vx != 0.0f && axis.uvx != 0.0f) {
        pos += dir_v * remaining / axis.uvx;
      }
    };
    // 5/7/6/8/9 档共用的停止与减速规则
    auto stop_or_decel = [&]() {
      const float slow_near = (it.type == 6 || it.type == 8 || it.type == 9)
                                  ? kSlowNearFar
                                  : kSlowNear;
      if (adx < kStopNear) {
        it.vx = 0.0f;
      } else if (adx < slow_near) {
        it.vx /= kSlowDiv;
        // type 2（Power Knockback）不能 snap 剩余距离，否则最后会出现瞬移。
        if (it.type != 2) {
          snap(adx);
        }
      } else {
        // 默认档：按 drag / mass 恒定减速，梯形积分推进
        const float decel = it.drag / kMobMass;
        const float v_old = it.vx;
        it.vx = DecSpeed(it.vx, decel, dt);
        pos += (v_old + it.vx) * 0.5f * dt;
      }
    };

    // 固定距离击退：匀速走完，接近终点时不能 snap，否则会产生瞬移。
    auto fixed_step = [&]() {
      const float uv = std::fabs(axis.uvx) > 0.5f ? axis.uvx : axis.uvy;
      if (std::fabs(uv) > 1e-4f) {
        pos += it.vx * dt / uv;
      }
    };

    if (it.type == 3 || it.type == 4) {
      // 3/4 档：还远时按 5/7 档处理，进入 access+40 后减速并收到 access
      if (adx < it.access + kAccessPad) {
        it.vx /= kSlowDiv;
        if (it.vx != 0.0f) {
          snap(std::fabs(adx - it.access));
        }
      } else {
        stop_or_decel();
      }
    } else if (it.type == 10 || it.type == 12 || it.type == 13) {
      // 瞬时位移：只生效一次
      if (!it.relocated && axis.uvx != 0.0f) {
        const float delta = it.end_x / axis.uvx;
        pos += delta;
        it.vx = delta;
        it.relocated = true;
      } else {
        it.vx = 0.0f;
      }
    } else if (it.fixed_distance) {
      fixed_step();
    } else {
      stop_or_decel();
    }

    // 越过段端点：能接上就换段，接不上就减速停在端点
    if (pos < 0.0f) {
      int32_t prev = fh.prev;
      bool wall =
          prev == 0 || !g_fhs_->contains(prev) || !g_fhs_->at(prev).k.has_value();
      if (wall) {
        it.vx /= kSlowDiv;
        pos = 0.0f;
      } else {
        const FootholdAxis p_axis = LoadAxis(g_fhs_->at(prev));
        pos += p_axis.len;
        if (pos < 0.0f) {
          pos = 0.0f;
        }
        mob.fh = prev;
      }
    } else if (pos > axis.len) {
      int32_t next = fh.next;
      bool wall =
          next == 0 || !g_fhs_->contains(next) || !g_fhs_->at(next).k.has_value();
      if (wall) {
        it.vx /= kSlowDiv;
        pos = axis.len;
      } else {
        const FootholdAxis n_axis = LoadAxis(g_fhs_->at(next));
        pos -= axis.len;
        if (pos > n_axis.len) {
          pos = n_axis.len;
        }
        mob.fh = next;
      }
    }

    const GameFoothold& cur = g_fhs_->at(mob.fh);
    const FootholdAxis cur_axis = LoadAxis(cur);
    if (cur_axis.valid) {
      mob.pos.x = cur_axis.ox + pos * cur_axis.uvx;
      mob.pos.y = cur_axis.oy + pos * cur_axis.uvy;
    }
  }
}

void ServerMobSystem::ClampFlyerToMapBorder(ServerMob& mob,
                                             const SDL_FRect& border) {
  // maplegd _keep_flyer_inside 的 MBR：right - 1 / bottom - 1。
  mob.pos.x = std::clamp(mob.pos.x, border.x, border.w - 1.0f);
  mob.pos.y = std::clamp(mob.pos.y, border.y, border.h - 1.0f);
}

void ServerMobSystem::RunInterruptFlight(ServerMob& mob, uint32_t t_elapse) {
  auto& it = mob.interrupt;
  const auto border = map_border_;
  uint32_t rest = t_elapse;

  while (rest > 0) {
    const uint32_t slice_ms = std::min(rest, kInterruptSliceMs);
    rest -= slice_ms;
    const float dt = static_cast<float>(slice_ms) / 1000.0f;
    const float adx = std::fabs(mob.pos.x - it.end_x);
    const float vx_old = it.vx;
    const float vy_old = it.vy;

    switch (it.type) {
      case 3:
      case 4: {
        if (adx < it.access + kAccessPad) {
          it.vx /= kSlowDiv;
        }
        // 竖直方向固定 ±100 贴着终点高度
        it.vy = it.end_y <= mob.pos.y ? -100.0f : 100.0f;
        break;
      }
      case 5:
      case 7: {
        if (adx < it.access + kAccessPad) {
          it.vx /= kSlowDiv;
        }
        break;
      }
      case 6:
      case 8:
      case 9: {
        if (adx < it.access + kSlowNearFar) {
          it.vx /= kSlowDiv;
        }
        break;
      }
      default: {
        const float decel = it.drag / kMobMass;
        it.vx = DecSpeed(it.vx, decel, dt);
        it.vy = DecSpeed(it.vy, decel, dt);
        break;
      }
    }

    mob.pos.x += (vx_old + it.vx) * 0.5f * dt;
    mob.pos.y += (vy_old + it.vy) * 0.5f * dt;
    ClampFlyerToMapBorder(mob, border);
  }
}

void ServerMobSystem::RunInterruptStep(ServerMob& mob, uint32_t t_elapse) {
  if (mob.move_ability == 4) {
    RunInterruptFlight(mob, t_elapse);
  } else if (mob.fh != 0) {
    RunInterruptGround(mob, t_elapse);
  } else {
    mob.interrupt.vx = 0.0f;
    mob.interrupt.vy = 0.0f;
  }
  // 击退落点不能越过地图边缘，否则怪物会被推出地图。
  const auto border = map_border_;
  if (mob.move_ability == 4) {
    // 飞行怪和 maplegd _keep_flyer_inside 用同一组 MBR：right - 1 / bottom - 1。
    ClampFlyerToMapBorder(mob, border);
  } else {
    mob.pos.x = std::clamp(mob.pos.x, border.x + 10.0f, border.w - 10.0f);
    mob.pos.y = std::clamp(mob.pos.y, border.y + 10.0f, border.h - 10.0f);
  }
}

void ServerMobSystem::RunTryJump(ServerMob& mob) {
  if (mob.fh == 0 || mob.move_ability != 3) {
    return;
  }
  mob.vspeed = kJumpSpeed;
  // 跳跃时保留并补足水平速度：落地可以不是当前 foothold（跳到相邻平台/
  // 斜坡上）。方向优先取行走输入，其次取朝向；速度取当前水平速度与最大
  // 速度的较大者，避免被墙/悬崖挡停后只剩原地起跳。
  const int32_t dir = mob.input_x != 0 ? mob.input_x : (mob.flip ? 1 : -1);
  mob.flip = dir > 0;
  const float base_speed = mob.hspeed_max > 0.0f ? mob.hspeed_max : 100.0f;
  const float speed = std::max(std::fabs(mob.hspeed), base_speed * 0.6f);
  mob.hspeed = static_cast<float>(dir) * speed;
  mob.fh = 0;
  // maplegd _jump_and_check：一个 AI step 后还在原高度就判定"这一跳没跳上去"，
  // 由 RunPhysicsInternal 掉头（撞到天花板 / 没有落点时会出现）。
  mob.jump_check_pending = true;
  mob.jump_check_y = static_cast<int32_t>(std::lround(mob.pos.y));
  mob.jump_check_time = Window::dt_now_ + kAiIntervalMs;
  // 统一走 RunSetAction：清掉 one_shot/attack_hit/hit_action_end，避免状态残留
  RunSetAction(mob, ServerMobInstance::LoadFineAction(mob.id, u"jump"));
}

void ServerMobSystem::RunWalk(ServerMob& mob) {
  // maplegd MobMovementController 不读取 life 的 rx0/rx1（那是 NPC 的巡游
  // 范围；LifePlacement 保留给地图，怪物移动控制器不使用）。地面怪无论
  // 巡游还是追击，都只受地图 border 和落脚点链约束。此前把 input_x 的
  // 移动夹在 rx0..rx1 内，会让怪追到该范围边缘后原地停住。
  const auto border = map_border_;

  const float delta_time = static_cast<float>(delta_time_) / 1000.0f;
  const float max_speed = mob.hspeed_max * MobSpeedScale(mob);

  const GameFoothold* on =
      mob.fh != 0 && g_fhs_->contains(mob.fh) ? &g_fhs_->at(mob.fh) : nullptr;
  // maplegd MovementController._calc_walk：走速按推力/摩擦推进，没输入时刹停，
  // 换向要经过 0（mob 的力是角色的 10 倍，起停都只有几帧）。
  if (on != nullptr && on->k.has_value()) {
    mob.hspeed = WalkStepSpeed(*on, mob.input_x, mob.hspeed, max_speed,
                               delta_time);
  }
  const float walk_limit =
      max_speed * (on != nullptr && on->walk > 1.0f ? on->walk : 1.0f) + 1.0f;

  const float before_x = mob.pos.x;
  Physic::Walk(mob.pos, delta_time, mob.hspeed, mob.vspeed, mob.hforce,
               -walk_limit, walk_limit, 0, false, mob.fh, border, *g_fhs_);

  if (mob.input_x == 0) {
    return;
  }
  if (std::fabs(mob.pos.x - before_x) >= 0.01f) {
    return;
  }

  // 走不动（foothold 链尽头、cantThrough 竖墙等）：
  // 跳跃怪先探测落点（can_jump_toward），前方真有落脚点才起跳；其余情况只停下，
  // 不再立刻反向掉头，等 RunInput 的 think 到点后重新选方向。
  // 受击 / 一次性动作期间不能起跳：RunWalk 是物理层每帧调用的，起跳会把正在播的
  // hit 动作改写成 jump，下一帧命中队列又会重新触发 hit，形成 "hit ↔ jump"
  // 的原地跳死循环。
  const bool busy = mob.dead || mob.one_shot || mob.action.starts_with(u"hit");
  if (mob.move_ability == 3 && !busy &&
      CanJumpToward(mob, mob.input_x, *g_fhs_)) {
    RunTryJump(mob);
    return;
  }
  mob.hspeed = 0.0f;
  if (busy) {
    return;
  }
  if (mob.target_id != 0) {
    // 追击中被挡住：只停住，并像 v95 的 DelayedGiveUpChasing 一样把剩余追击
    // 时间压到 3~6 秒（不清 input_x、不切 stand）。
    ShortenChase(mob);
    return;
  }
}

bool ServerMobSystem::RunFall(ServerMob& mob) {
  if (mob.fh != 0) {
    return false;
  }
  auto border = map_border_;
  // 和 maplegd 一样，空中只受地图 border 限制，不读取 rx0/rx1；跳跃/被击退
  // 的落点可以是当前落脚点链之外的相邻 foothold。

  // 重力：与人物一致的 2000 px/s^2
  mob.vspeed += static_cast<float>(delta_time_) * 2.0f;

  bool falling =
      Physic::Fall(mob.pos, static_cast<float>(delta_time_) / 1000.0f,
                   mob.hspeed, mob.vspeed, kFallVspeedMin, kFallVspeedMax,
                   border, true, true, mob.fh, mob.page, *g_fhs_, INT32_MAX);
  if (!falling) {
    // 落地
    mob.vspeed = 0;
    mob.hspeed = 0;
    // 死亡动作不能因为落地切回 stand，否则尸体会停在死亡帧；
    // 受击动作（hit1）也不能被落地打断，交给 RunHitCheck 按动画时长结束。
    if (!mob.dead && !mob.action.starts_with(u"hit") && !IsMobFrozen(mob)) {
      RunSetAction(mob, LoadDefaultAction(mob));
    }
    return false;
  }
  return true;
}

// 建立飞行怪巡游用的 foothold 组表（每张图只建一次，供 RunFlyerThink 选组）：
// 组顺序是 WZ 存储序的 group_order（maplegd PhysicalSpace.group_order，由
// FootholdGameInstance::Load 一并取出）；组内 foothold 用 g_fhs_ 的 id 序
// （本地数据里与 maplegd group_footholds 的存储序一致）。range 是组内 x 范围。
void ServerMobSystem::EnsureFlyGroups(
    uint32_t map_id, const std::vector<int32_t>& group_order) {
  if (g_fly_groups_.contains(map_id)) {
    return;
  }
  std::vector<FlyGroupInfo> groups;
  std::flat_map<int32_t, size_t> group_index;
  for (const auto& [id, fh] : *g_fhs_) {
    const int32_t group = static_cast<int32_t>(fh.zmass);
    auto [it, inserted] = group_index.try_emplace(group, groups.size());
    if (inserted) {
      groups.push_back(FlyGroupInfo{group, std::min(fh.x1, fh.x2),
                                    std::max(fh.x1, fh.x2), {}});
    }
    groups[it->second].foothold_ids.push_back(id);
  }
  if (!group_order.empty()) {
    std::flat_map<int32_t, size_t> rank;
    for (size_t i = 0; i < group_order.size(); ++i) {
      rank.try_emplace(group_order[i], i);
    }
    std::stable_sort(
        groups.begin(), groups.end(),
        [&rank](const FlyGroupInfo& a, const FlyGroupInfo& b) {
          const auto ra = rank.find(a.group);
          const auto rb = rank.find(b.group);
          const size_t va =
              ra == rank.end() ? std::numeric_limits<size_t>::max() : ra->second;
          const size_t vb =
              rb == rank.end() ? std::numeric_limits<size_t>::max() : rb->second;
          return va < vb;
        });
  }
  g_fly_groups_.emplace(map_id, std::move(groups));
}

void ServerMobSystem::RunFly(ServerMob& mob) {
  // maplegd MobMovementController.update：先跑 AI step（每 90ms 一次，不补跑），
  // 再跑 physics。
  mob.fly_ai_elapsed += static_cast<int32_t>(delta_time_);
  if (mob.fly_ai_elapsed >= kFlyAiIntervalMs) {
    mob.fly_ai_elapsed -= kFlyAiIntervalMs;
    RunFlyerThink(mob);
    // maplegd _think 的 chase_ms 是在 _think_flyer 之后扣的：这一拍仍按旧目标
    // 做决定，下一拍才看到 target=null。one_shot / frozen 时 RunTarget 不跑，
    // 所以这里每次 AI step 都查一次。
    if (mob.target_id != 0 && Window::dt_now_ >= mob.chase_end) {
      mob.target_id = 0;
      mob.target_mob = 0;
      mob.fly_chase_given_up = true;
    }
  }

  // 还在出生 foothold 上（第一次 AI step 之前）：maplegd 的 update 走 _calc_walk，
  // 输入为 0 所以原地不动；第一次 _think_flyer 会 _leave_foothold 才进入空中物理。
  if (mob.fh != 0) {
    return;
  }

  const float seconds = static_cast<float>(delta_time_) / 1000.0f;
  if (seconds > 0.0f) {
    // maplegd MovementController._calc_float（飞行的 attributes.fly_acceleration=1、
    // max_speed = flySpeed%，force=120000、floatDrag1=100000、mass=100）。
    const bool in_water = MapInfoGameInstance::IsSwimMap(map_id_);
    const float max_speed =
        in_water ? kSwimMaxSpeed : FlyMaxSpeed(mob);
    float new_vx = FlyLimitSpeed(mob.fly_vx, max_speed, kFlyFloatDrag1,
                                 kFlyMass, seconds);
    if (mob.fly_input_x != 0) {
      new_vx = FlyAccelerate(new_vx, mob.fly_input_x * kFlyForce, kFlyMass,
                             max_speed, seconds);
    } else {
      new_vx = FlyBrake(new_vx, kFlyFloatDrag1, kFlyMass, seconds);
    }

    float new_vy = FlyLimitSpeed(mob.fly_vy, max_speed, kFlyFloatDrag1,
                                 kFlyMass, seconds);
    const float vertical_accel = kFlyForce / kFlyMass;
    if (mob.fly_input_y < 0) {
      const float rise_target = max_speed * 0.3f;
      if (new_vy > rise_target) {
        new_vy = new_vy - vertical_accel * seconds;
        if (new_vy < rise_target) {
          new_vy = rise_target;
        }
      } else if (new_vy < rise_target) {
        new_vy = vertical_accel * seconds * 0.5f + new_vy;
        if (new_vy > rise_target) {
          new_vy = rise_target;
        }
      }
    } else if (mob.fly_input_y > 0) {
      const float sink_target = max_speed * 1.5f;
      if (new_vy > sink_target) {
        new_vy = vertical_accel * seconds * 0.5f + new_vy;
        if (new_vy > sink_target) {
          new_vy = sink_target;
        }
      } else if (new_vy < sink_target) {
        new_vy = new_vy - vertical_accel * seconds;
        if (new_vy < sink_target) {
          new_vy = sink_target;
        }
      }
    } else {
      new_vy = FlyAccelerate(new_vy, vertical_accel * kFlyMass, kFlyMass,
                             max_speed, seconds);
    }

    mob.pos.x = (mob.fly_vx + new_vx) * seconds * 0.5f + mob.pos.x;
    mob.pos.y = (mob.fly_vy + new_vy) * seconds * 0.5f + mob.pos.y;
    mob.fly_vx = new_vx;
    mob.fly_vy = new_vy;
  }

  // maplegd _keep_flyer_inside：飞行怪撞到地图边界时夹住，并把当前落点向
  // 内改 FLY_BOUNCE(30)px；它不会在选点时提前夹落点。
  const auto border = map_border_;
  // maplegd 用的是 MBR 原值：x ∈ [left, right - 1]、y ∈ [top, bottom - 1]
  // （旧版的 ±10 内缩是 204605d8 之前遗留的）。
  const float min_x = border.x;
  const float max_x = border.w - 1.0f;
  const float min_y = border.y;
  const float max_y = border.h - 1.0f;
  if (border.w > border.x && border.h > border.y) {
    if (mob.pos.x < min_x || mob.pos.x > max_x) {
      const bool at_left = mob.pos.x < min_x;
      mob.pos.x = std::clamp(mob.pos.x, min_x, max_x);
      mob.fly_target.x = static_cast<float>(static_cast<int>(
          mob.pos.x + (at_left ? kFlyBounce : -kFlyBounce)));
    }
    if (mob.pos.y < min_y || mob.pos.y > max_y) {
      const bool at_top = mob.pos.y < min_y;
      mob.pos.y = std::clamp(mob.pos.y, min_y, max_y);
      mob.fly_target.y = static_cast<float>(static_cast<int>(
          mob.pos.y + (at_top ? kFlyBounce : -kFlyBounce)));
    }
  }
}

void ServerMobSystem::RunFlyerThink(ServerMob& mob) {
  if (mob.debuffs.contains(GameDebuff::DebuffType::kDizz) || IsMobFrozen(mob)) {
    mob.fly_input_x = 0;
    mob.fly_input_y = 0;
    return;
  }

  // maplegd _think_flyer 开头：if foothold != null: _leave_foothold()。
  // 出生 / 复活后先站在 foothold 上，第一次 AI step 先贴回 foothold（斜坡
  // 用方程算回线上、x 夹进段内，= _snap_to_foothold），把它抬 1px 后放开，
  // 之后一直是空中状态（穿过 foothold）。
  if (mob.fh != 0) {
    if (const auto fh_it = g_fhs_->find(mob.fh); fh_it != g_fhs_->end()) {
      const GameFoothold& fh = fh_it->second;
      if (fh.k.has_value()) {
        mob.pos.y = fh.k.value() * mob.pos.x + fh.intercept.value();
      }
      mob.pos.x = std::clamp(
          mob.pos.x, static_cast<float>(std::min(fh.x1, fh.x2)),
          static_cast<float>(std::max(fh.x1, fh.x2)));
    }
    mob.pos.y = std::floor(mob.pos.y - 1.0f);
    mob.fh = 0;
  }

  auto& clients = ServerClientInstance::clients_;
  bool has_chase = false;
  SDL_FPoint target{};
  if (mob.target_id == 0 && mob.target_mob != 0) {
    if (!LoadMobTargetPos(mob, &target)) {
      mob.target_mob = 0;
    } else {
      has_chase = true;
    }
  } else if (mob.target_id != 0 && clients.contains(mob.target_id) &&
             clients.at(mob.target_id).player_t.character != nullptr) {
    const auto& state = *clients.at(mob.target_id).player_t.character->state;
    target = SDL_FPoint{state.x, state.y};
    has_chase = true;
  }
  const int target_x = static_cast<int>(std::lround(target.x));
  const int target_y = static_cast<int>(std::lround(target.y));

  const int x = static_cast<int>(mob.pos.x);
  const int y = static_cast<int>(mob.pos.y);
  const int dest_x = static_cast<int>(mob.fly_target.x);
  const int dest_y = static_cast<int>(mob.fly_target.y);
  if (mob.fly_heading) {
    // maplegd MobMovementController._think_flyer（FLY）。
    int horizontal = 0;
    if (std::abs(static_cast<int>(mob.fly_target.x - mob.pos.x)) >=
        kFlySteerDistance) {
      horizontal = mob.fly_target.x >= mob.pos.x ? 1 : -1;
    }
    int vertical = 0;
    if (std::abs(static_cast<int>(mob.fly_target.y - mob.pos.y)) >=
        kFlySteerDistance) {
      if (mob.fly_target.y < mob.pos.y) {
        // maplegd _jump()：飞行怪扇翅，竖直速度直接设为 -max_speed。
        const float paddle_speed =
            MapInfoGameInstance::IsSwimMap(map_id_)
                ? kSwimMaxSpeed * kSwimJumpFactor
                : FlyMaxSpeed(mob);
        mob.fly_vy = -paddle_speed;
      }
    } else {
      vertical = -1;
    }
    mob.fly_input_x = static_cast<int8_t>(horizontal);
    mob.fly_input_y = static_cast<int8_t>(vertical);
    if (horizontal != 0) {
      mob.flip = horizontal > 0;
    }

    const bool arrived =
        x >= dest_x - kFlyArrival && x <= dest_x + kFlyArrival - 1 &&
        y >= dest_y - kFlyArrival && y <= dest_y + kFlyArrival - 1;
    bool target_away = false;
    if (has_chase) {
      target_away =
          !(target_x >= dest_x - kFlyTargetLeash &&
            target_x <= dest_x + kFlyTargetLeash - 1 &&
            target_y >= dest_y - kFlyTargetLeash &&
            target_y <= dest_y + kFlyTargetLeash - 1);
    }
    if (arrived || target_away) {
      mob.fly_heading = false;
    }
  }
  if (mob.fly_heading) {
    return;
  }

  if (has_chase) {
    // 飞向目标周围随机落点；目标追击的落点次数用完时放弃（maplegd 的
    // `set_target(null)`）。
    if (mob.fly_counter == 0) {
      mob.fly_counter = static_cast<int32_t>(mob.fly_random.Next() % 60u) + 60;
    }
    const int ox =
        static_cast<int>(mob.fly_chase_x_random.Next() % 240u) - 120;
    const int oy = static_cast<int>(mob.fly_chase_y_random.Next() % 80u) - 40;
    mob.fly_target = SDL_FPoint{static_cast<float>(target_x + ox),
                                static_cast<float>(target_y + oy)};
    mob.fly_group = -1;
    mob.fly_counter -= 1;
    mob.fly_heading = true;
    if (mob.fly_counter <= 0) {
      mob.target_id = 0;
      mob.target_mob = 0;
      mob.chase_end = 0;
      mob.fly_chase_given_up = true;
    }
    return;
  }

  if (mob.fly_counter <= 0 || mob.fly_group < 0) {
    // maplegd _think_flyer 的巡游：先随机选 foothold group，再按组的 x 范围
    // 和 random.next()%200 设下一次换组前的落点次数。
    const auto groups_it = g_fly_groups_.find(map_id_);
    if (groups_it == g_fly_groups_.end() || groups_it->second.empty()) {
      return;
    }
    const auto& groups = groups_it->second;
    const FlyGroupInfo& picked = groups[mob.fly_area_random.Next() % groups.size()];
    mob.fly_group = picked.group;
    const int32_t reach = picked.max_x - picked.min_x;
    mob.fly_counter =
        (reach + static_cast<int32_t>(mob.fly_random.Next() % 200u) + 40) >> 3;
  }

  const auto groups_it = g_fly_groups_.find(map_id_);
  const FlyGroupInfo* group = nullptr;
  if (groups_it != g_fly_groups_.end()) {
    for (const FlyGroupInfo& info : groups_it->second) {
      if (info.group == mob.fly_group) {
        group = &info;
        break;
      }
    }
  }
  if (group == nullptr || group->foothold_ids.empty()) {
    mob.fly_group = -1;
    return;
  }
  const size_t pick =
      mob.fly_foothold_random.Next() % group->foothold_ids.size();
  const auto fh_it = g_fhs_->find(group->foothold_ids[pick]);
  if (fh_it == g_fhs_->end()) {
    mob.fly_group = -1;
    return;
  }
  const GameFoothold& on = fh_it->second;
  const float dx = static_cast<float>(on.x2 - on.x1);
  const float dy = static_cast<float>(on.y2 - on.y1);
  const float length = std::hypot(dx, dy);
  const float direction_x = length > 0.0f ? dx / length : 0.0f;
  const float direction_y = length > 0.0f ? dy / length : 0.0f;
  uint32_t along = mob.fly_offset_random.Next();
  const int32_t length_i = static_cast<int32_t>(length);
  if (length_i > 0) {
    along %= static_cast<uint32_t>(length_i);
  }
  const int height = static_cast<int>(mob.fly_height_random.Next() % 60u);
  mob.fly_target = SDL_FPoint{
      static_cast<float>(static_cast<int>(direction_x * static_cast<float>(along) +
                                          static_cast<float>(on.x1))),
      static_cast<float>(static_cast<int>(
          direction_y * static_cast<float>(along) + static_cast<float>(height) +
          static_cast<float>(on.y1) - 50.0f)),
  };
  mob.fly_counter -= 1;
  mob.fly_heading = true;
}
// 把怪物位置夹进地图 border：走路/跳跃/击退/飞行都不允许离开地图。
void ServerMobSystem::ClampMobToMapBorder(ServerMob& mob) {
  const auto border = map_border_;
  if (border.w <= border.x || border.h <= border.y) {
    return;
  }
  mob.pos.x = std::clamp(mob.pos.x, border.x, border.w);
  mob.pos.y = std::clamp(mob.pos.y, border.y, border.h);
}

void ServerMobSystem::RunPhysics(ServerMob& mob) {
  RunPhysicsInternal(mob);
  ClampMobToMapBorder(mob);
}

void ServerMobSystem::RunPhysicsInternal(ServerMob& mob) {
  // 死亡动画期间停止物理：只播放 die1，不再让尸体下落。
  // 注意这只排除 dead；HP<=0 但攻击 delay 未到时仍按空中 fall 处理。
  if (mob.dead) {
    return;
  }

  // maplegd MobMovementController._think_jumper 的起跳自检：起跳后一个 AI step
  // 还在起跳时的高度 → 这一跳没把它送上去（撞天花板/无落点），掉头。
  if (mob.jump_check_pending && Window::dt_now_ >= mob.jump_check_time) {
    mob.jump_check_pending = false;
    if (mob.input_x != 0 &&
        static_cast<int32_t>(std::lround(mob.pos.y)) == mob.jump_check_y) {
      Steer(mob, static_cast<int8_t>(-mob.input_x));
    }
  }

  // 爬梯 / 绳：吸附时 fh 被清 0，必须在 fall 之前拦截（v95 用 m_pLadderOrRope 顶点）
  if (mob.on_rope) {
    RunRope(mob);
    return;
  }

  // 095/main：只要在地上怪的 fh == 0（跳跃/被打飞），就必须执行 fall，
  // 不能被受击 interrupt 提前 return 挡住。
  if (mob.fh == 0 && mob.move_ability != 4) {
    mob.interrupt.active = false;
    mob.interrupt.vx = 0.0f;
    mob.interrupt.vy = 0.0f;
    RunFall(mob);
    return;
  }

  // 被打断位移（击退等）进行中：这段时间由 RunInterruptStep 接管，不走路
  if (mob.interrupt.active) {
    if (Window::dt_now_ >= mob.interrupt.end_time) {
      mob.interrupt.active = false;
      mob.interrupt.vx = 0.0f;
      mob.interrupt.vy = 0.0f;
    } else {
      RunInterruptStep(mob, delta_time_);
      return;
    }
  }

  if (mob.move_ability == 4) {
    RunFly(mob);
    return;
  }
  if (mob.fh != 0 && !g_fhs_->contains(mob.fh)) {
    // 落脚点不在当前地图数据里：让怪落回地面，避免 Physic 里 at() 抛异常
    mob.fh = 0;
    mob.hspeed = 0;
    mob.vspeed = 0;
    return;
  }
  if (mob.fh == 0) {
    RunFall(mob);
    return;
  }
  // 地面怪：目标在高处且附近有梯/绳时吸附上去
  if (RunTryRope(mob)) {
    return;
  }
  RunWalk(mob);
}

bool ServerMobSystem::RunHitAction(ServerMob& mob) {
  // maplegd Mob._roll_hit_action：hit1..hit3 等概率随机（遇到第一个缺失就停），
  // 一个受击动作都没有时不播动作。
  int32_t count = 0;
  while (count < 3 &&
         ServerMobInstance::HasMobAction(mob.id,
                                         u"hit" + NumToU16(count + 1))) {
    ++count;
  }
  if (count == 0) {
    return false;
  }
  std::uniform_int_distribution<int32_t> dist(1, count);
  mob.hit_action = u"hit" + NumToU16(dist(RandomGameInstance::gen_));
  mob.action = mob.hit_action;
  // 受击动作由 RunHitCheck 按所选 hitN 动画总 delay 结束，不走 one_shot 计时
  mob.one_shot = false;
  mob.action_end = 0;
  mob.attack_hit = 0;
  uint64_t delay = ServerMobInstance::LoadActionDelay(mob.id, mob.hit_action);
  if (delay == 0) {
    delay = 300;
  }
  mob.hit_action_end = Window::dt_time_ + delay;
  return true;
}

bool ServerMobSystem::RunHitCheck(ServerMob& mob) {
  // 受击状态时长为所选 hitN 动画的总 delay（v95 的 max(delay,1000) 属于
  // GenerateMovePath 的移动挂起，不是受击动画时长，不能套用在这里）。
  const uint64_t now = Window::dt_time_;
  if (mob.hit_action_end > now) {
    return false;
  }
  // 动作结束：丢掉已经到时刻的命中（未到时刻的后续段继续排队）。
  std::erase_if(mob.hits,
                [now](const auto& entry) { return entry.first <= now; });
  return true;
}

void ServerMobSystem::RunDot(ServerMob& mob) {
  if (mob.dots.empty()) {
    return;
  }
  const auto now = Window::dt_time_;

  // maplegd 的 dots 列表：按 (caster, skill) 逐条 tick，服务端结算伤害与贡献。
  std::vector<std::unique_ptr<fbs::MobDotSetT>> ended;
  for (auto it = mob.dots.begin(); it != mob.dots.end();) {
    if (now < it->next) {
      ++it;
      continue;
    }
    const int64_t raw_damage = std::max<int64_t>(it->damage, 0);
    if (raw_damage <= 0 || mob.hp <= 0) {
      it = mob.dots.erase(it);
      continue;
    }
    // HP/贡献按实际扣到的血量结算；发给客户端的跳字保持 DoT 本身每跳
    // 伤害，不收紧到怪物剩余 HP（maplegd 客户端 MobStatEffects.tick_dots
    // 也是直接显示 dot["damage"]）。
    const int64_t dealt = std::min<int64_t>(raw_damage, mob.hp);
    mob.hp -= dealt;
    mob.damage[it->caster_id] += dealt;
    if (mob.hp <= 0) {
      // DoT 击杀：尾刀归属给 DoT 的施法者（掉落/经验用 target_id）。
      mob.target_id = it->caster_id;
    }

    fbs::ServerMobAttackT dot_t;
    dot_t.client_id = 0;
    dot_t.payload = std::make_unique<fbs::AttackT>(fbs::AttackT{
        .delay = now,
        .num = static_cast<uint64_t>(raw_damage),
        .x = mob.pos.x,
        .y = mob.pos.y,
        .type = static_cast<uint8_t>(DamageData::DamageColor::kRed),
    });
    if (auto scene = ServerSceneInstance::scenes_.find(map_id_);
        scene != ServerSceneInstance::scenes_.end()) {
      for (auto c : scene->second.clients) {
        ServerResponse::SendToClient(c, dot_t);
      }
    }

    --it->ticks;
    if (it->ticks <= 0) {
      auto set = std::make_unique<fbs::MobDotSetT>();
      set->mob_index = mob.index;
      auto rm = std::make_unique<fbs::MobDotT>();
      rm->caster_id = it->caster_id;
      rm->skill_id = it->skill_id;
      rm->ticks = 0;
      set->dots.push_back(std::move(rm));
      ended.push_back(std::move(set));
      it = mob.dots.erase(it);
    } else {
      it->next = now + it->interval;
      ++it;
    }
  }
  if (!ended.empty()) {
    fbs::ServerMobDebuffT smd;
    smd.dots = std::move(ended);
    if (auto scene = ServerSceneInstance::scenes_.find(map_id_);
        scene != ServerSceneInstance::scenes_.end()) {
      for (auto c : scene->second.clients) {
        ServerResponse::SendToClient(c, smd);
      }
    }
  }
}

bool ServerMobSystem::RunHitting(ServerMob& mob) {
  if (mob.hits.empty()) {
    return false;
  }
  const uint64_t current_time = Window::dt_time_;

  // 1) 只结算已经到时刻的命中：多段伤害各按自己的 hit_time 落地，
  //    不能一帧把整条队列扣完（maplegd mob.gd::_take_hits 的 due 语义）。
  int64_t total_damage = 0;
  int64_t hp_left = std::max<int64_t>(mob.hp, 0);
  uint64_t last_damage_id = 0;
  for (auto&& [hit_time, hit] : mob.hits) {
    if (hit_time > current_time) {
      break;  // flat_map 按时刻有序，后面都还没到
    }
    if (hit.settled) {
      continue;
    }
    hit.settled = true;
    // 每一条落地命中都会 provoke（miss 也算）；但 maplegd 的 provoke 先查
    // _drops_chase(player)：Dark Sight 的玩家不拉仇恨、不重掷追击计时。
    if (!IsPlayerInDarkSight(hit.hit_id)) {
      mob.target_id = hit.hit_id;
      RefreshChaseTimer(mob);
      if (mob.move_ability == 4) {
        mob.fly_chase_given_up = false;  // maplegd provoke：命中后重新锁目标
      }
    }
    if (hit.hit_num <= 0) {
      continue;  // miss：只参与仇恨
    }
    // 对齐 maplegd ServerMob.damage()：只记实际扣掉的 HP，溢出伤害不算经验，
    // 否则经验池 = 累计伤害/maxHP×exp 会超过怪物自身经验（一击秒低血怪可拿
    // 数倍）。
    const int64_t dealt = std::clamp<int64_t>(hit.hit_num, 0, hp_left);
    hp_left -= dealt;
    total_damage += dealt;
    // 095 takenDamage：按攻击者累计伤害，死亡时结算经验分成。
    mob.damage[hit.hit_id] += dealt;
    if (dealt > 0) {
      last_damage_id = hit.hit_id;
    }
  }
  mob.hp -= total_damage;

  // 2) 死亡：打到 0 后先锁定，等"击杀时已排队"的最后一段落地再死。
  //    新来的命中由 HandleAttack 直接拒绝，不能把死亡时间往后拖。
  if (mob.hp <= 0) {
    if (!mob.killed) {
      mob.killed = true;
      mob.killed_by = last_damage_id != 0 ? last_damage_id : mob.target_id;
      mob.killed_until = mob.hits.rbegin()->first;
    }
    if (current_time >= mob.killed_until) {
      const uint64_t killer_id = mob.killed_by;
      mob.hits.clear();
      RunDie(mob, killer_id);
      return true;
    }
    return true;  // 等已排队的最后一段
  }

  // 冻结中：命中照常结算伤害与仇恨，但不触发受击动作、转向和击退，
  // 让怪物保持冻结时的动作状态（例如正在播放的 hitN）。
  if (IsMobFrozen(mob)) {
    while (!mob.hits.empty() && mob.hits.begin()->first <= current_time) {
      mob.hits.erase(mob.hits.begin());
    }
    return false;
  }

  // 3) 受击动作进行中：后续命中只结算伤害，不再触发第二次受击/击退。
  if (mob.action.starts_with(u"hit")) {
    return true;
  }

  // 4) 队首命中还没到时刻
  auto first_it = mob.hits.begin();
  if (first_it->first > current_time) {
    return false;
  }
  const MobHit& first = first_it->second;
  const bool first_dark_sight = IsPlayerInDarkSight(first.hit_id);

  // 5) miss：只拉仇恨（仇恨已在结算时更新），不播受击动作、不击退
  //    （maplegd mob.gd:697-703）。
  if (first.hit_num <= 0) {
    mob.hits.erase(first_it);
    return false;
  }

  // 6) 伤害 < info/pushed：不进入受击状态（不打断当前移动/攻击），只把
  //    目标锁到造成伤害的玩家（结算阶段已写 target_id/chase_end）。
  //    低于 pushed 的命中不会产生受击动作，处理完直接丢掉。
  if (!first.hit_push) {
    if (!first_dark_sight) {
      mob.target_id = first.hit_id;
      RefreshChaseTimer(mob);
      if (mob.move_ability == 4) {
        mob.fly_chase_given_up = false;
      }
    }
    mob.hits.erase(first_it);
    return false;
  }

  // 7) 受击动作：hit1..hit3 随机。模板没有受击动作时只结算伤害。
  // 跳跃/腾空中的地面怪不能改朝向：受击时保持起跳时的朝向。
  if (!IsMobAirborne(mob)) {
    mob.flip = !first.left;
  }
  mob.hspeed = 0.0f;
  mob.hforce = 0.0f;
  // 清掉受击前的移动输入：否则物理层的 RunWalk 会沿用旧方向继续撞墙，
  // 对跳跃怪会直接起跳并覆盖 hit 动作。受击动作结束后立刻重新决策方向
  //（maplegd begin_chunk 的 direction = 0 / decision_ticks = 0）。
  mob.input_x = 0;
  mob.input_y = 0;
  mob.direction = 0;
  mob.think = 0;
  if (!RunHitAction(mob)) {
    mob.hits.erase(first_it);
    return false;
  }
  // maplegd _send_action 的 begin_chunk：受击动作会重开飞行块并清掉当前
  // 追踪落点；下一次 RunFly 会在目标周围重新选点，不沿旧落点继续飞。
  if (mob.move_ability == 4) {
    ResetFlyChunk(mob);
    if (!first_dark_sight) {
      mob.fly_chase_given_up = false;
    }
  }
  // maplegd _send_action 在 begin_chunk 之后还会 set_target(chased) 再掷一次计时。
  // 被 Dark Sight 命中不会 provoke，但旧目标还在时这一步照样会重掷。
  if (mob.target_id != 0) {
    RefreshChaseTimer(mob);
  }
  if (first.knockback > 0.0f && (mob.fh != 0 || mob.move_ability == 4)) {
    RunInterruptDistance(mob, first.knockback, first.left,
                         first.knockback_speed);
  } else if (mob.fh != 0 || mob.move_ability == 4) {
    // 095 的击退距离由 RunInterrupt 的 nMoveType 0 档负责，不用 hforce。
    const float dir = first.left ? 1.0f : -1.0f;
    RunInterrupt(mob, 0, mob.pos.x + dir * 130.0f, mob.pos.y);
  }
  return true;
}

// 095 MapleMonster::distributeExperience：按伤害参与度结算经验分成。
//   无队伍攻击者：各自按 伤害/maxHP × 怪物经验 拿（soloExpDist）。
//   有队伍：队伍伤害池按等级比例分给“同图全体队员”（未动手的也有份），
//   MVP（伤害最高的队员）额外 +0.2 池；各队员再乘 5% × 同图队员数 的
//   队伍加成（HeavenMS EXP_SPLIT_COMMON_MOD 0.8 / MVP 0.2 /
//   partyBonusMod 0.05×N）。
//   结果随 ServerMobDie 广播，客户端只入账本机条目。
void ServerMobSystem::DistributeMobExp(ServerMob& mob,
                                       fbs::ServerMobDieT& smd) {
  if (mob.damage.empty() || mob.max_hp <= 0) {
    return;
  }
  const int32_t mob_exp = ServerMobInstance::LoadMobInfoInt(mob.id, u"exp", 0);
  if (mob_exp <= 0) {
    return;
  }
  const double exp_per_dmg =
      static_cast<double>(mob_exp) / static_cast<double>(mob.max_hp);

  const auto& scene = ServerSceneInstance::scenes_[map_id_];
  const auto& in_map = scene.clients;

  // 攻击者按队伍分组；无队伍的按 095 soloExpDist 各自按伤害比例拿。
  std::flat_map<uint64_t, ServerParty> parties;               // party_id -> 队伍
  std::flat_map<uint64_t, std::flat_map<uint64_t, int64_t>> participation;
  std::vector<std::pair<uint64_t, int64_t>> solo;
  for (const auto& [cid, dmg] : mob.damage) {
    if (dmg <= 0 || !in_map.contains(cid)) {
      continue;  // 已不在本图的攻击者（095：离线算独立队伍，跳过）
    }
    auto party = ServerPartyInstance::LoadClientParty(cid);
    if (party.has_value()) {
      const auto party_id = party->id;
      if (!parties.contains(party_id)) {
        parties.emplace(party_id, std::move(*party));
      }
      participation[party_id][cid] = dmg;
    } else {
      solo.emplace_back(cid, dmg);
    }
  }

  auto push = [&smd](uint64_t cid, double exp, double bonus) {
    auto& e = smd.exp.emplace_back(std::make_unique<fbs::MobDieExpT>());
    e->client_id = cid;
    e->exp = static_cast<uint32_t>(std::llround(std::max(0.0, exp)));
    e->bonus = static_cast<uint32_t>(std::llround(std::max(0.0, bonus)));
  };

  // 经验按 伤害/maxHP × 模板经验 结算。命中伤害已经按剩余 HP 截断（见
  // RunHitting），正常情况下累计伤害不会超过 maxHP；但怪物技能回血、以及
  // 回血后继续挨打时仍可能超出。这里再兜一层：把本图参与者的伤害按比例压到
  // maxHP 以内，保证所有条目加起来正好是这一只怪的经验；离场者原本就不分成，
  // 不计入分母。
  int64_t eligible_damage = 0;
  for (const auto& [cid, dmg] : mob.damage) {
    if (dmg > 0 && in_map.contains(cid)) {
      eligible_damage += dmg;
    }
  }
  const double damage_scale =
      eligible_damage > mob.max_hp
          ? static_cast<double>(mob.max_hp) /
                static_cast<double>(eligible_damage)
          : 1.0;

  for (const auto& [cid, dmg] : solo) {
    push(cid, static_cast<double>(dmg) * damage_scale * exp_per_dmg, 0);
  }

  for (const auto& [party_id, party] : parties) {
    auto it = participation.find(party_id);
    if (it == participation.end()) {
      continue;
    }

    // 同图全体队员（不只攻击者）都参与等级比例分成。
    std::vector<uint64_t> members;
    uint64_t total_level = 0;
    for (auto member : party.client_ids) {
      if (!in_map.contains(member) ||
          !ServerClientInstance::clients_.contains(member)) {
        continue;
      }
      const auto& c = ServerClientInstance::clients_.at(member);
      if (c.player_t.character == nullptr) {
        continue;
      }
      members.push_back(member);
      total_level += std::max<uint32_t>(c.player_t.character->level, 1);
    }
    if (members.empty() || total_level == 0) {
      continue;
    }

    // 队伍伤害池 + MVP（伤害最高的队员）。
    int64_t party_damage = 0;
    uint64_t mvp = 0;
    int64_t mvp_damage = -1;
    for (const auto& [cid, dmg] : it->second) {
      party_damage += dmg;
      if (dmg > mvp_damage) {
        mvp_damage = dmg;
        mvp = cid;
      }
    }
    const double pool =
        static_cast<double>(party_damage) * damage_scale * exp_per_dmg;
    const size_t n = members.size();
    const double bonus_mod = n > 1 ? 0.05 * static_cast<double>(n) : 0.0;

    for (auto member : members) {
      const auto level = std::max<uint32_t>(
          ServerClientInstance::clients_.at(member).player_t.character->level,
          1);
      double frac = 0.8 * static_cast<double>(level) /
                    static_cast<double>(total_level);
      if (member == mvp) {
        frac += 0.2;
      }
      const double base = frac * pool;
      // 095/HeavenMS 的组队加成 = base × 5%×同图人数；低经验怪取整后会是 0，
      // 这里至少给 1 点，保证有队伍时黄字（组队加成）一定能看到。
      double bonus = base * bonus_mod;
      if (bonus_mod > 0.0 && std::llround(std::max(0.0, base)) > 0) {
        bonus = std::max(1.0, static_cast<double>(std::llround(bonus)));
      }
      push(member, base, bonus);
    }
  }

  // 每条都 llround，合计最多会多出 0.5×条目数；按预算把超出模板经验的部分
  // 从后往前扣掉，保证这一只怪发出去的基础经验永远不超过 info/exp。
  int64_t awarded = 0;
  for (const auto& e : smd.exp) {
    awarded += e->exp;
  }
  for (auto it = smd.exp.rbegin(); it != smd.exp.rend() && awarded > mob_exp;
       ++it) {
    const int64_t take = std::min<int64_t>(awarded - mob_exp, (*it)->exp);
    (*it)->exp -= static_cast<uint32_t>(take);
    awarded -= take;
  }
}

void ServerMobSystem::RunDie(ServerMob& mob, uint64_t client_id) {
  mob.dead = true;
  mob.reviving = false;
  // 095 SpawnPoint（HeavenMS monsterKilled 的 nextPossibleSpawn）：
  //   mobTime > 0 → 按秒数重生；== 0 → 按死亡动画时长；< 0（任务怪）不重生。
  uint64_t delay = kReviveDelayMs;
  if (mob.respawn_ms > 0) {
    delay = static_cast<uint64_t>(mob.respawn_ms);
  } else if (mob.respawn_ms == 0) {
    // mobTime 缺省时按死亡动画 + 重生淡入，但不短于默认重生间隔，
    // 否则怪几乎秒刷（die1 动画通常只有几百毫秒）。
    uint64_t die_ms = 0;
    if (auto v = ServerMobInstance::LoadActionDelay(mob.id, u"die1"); v > 0) {
      die_ms = v;
    }
    delay = std::max(die_ms + kReviveFadeMs, kReviveDelayMs);
  }
  mob.revive = mob.respawn_ms < 0
                   ? std::numeric_limits<uint64_t>::max()
                   : Window::dt_now_ + delay;
  mob.target_id = 0;
  mob.one_shot = false;
  mob.attack_hit = 0;
  mob.skill_hit = 0;
  mob.hits.clear();
  mob.hit_action_end = 0;
  mob.dots.clear();
  mob.attack_timers.clear();
  mob.bullets.clear();
  mob.target_mob = 0;
  mob.interrupt = MobInterrupt{};
  mob.hspeed = 0;
  mob.vspeed = 0;
  mob.hforce = 0;
  mob.input_x = 0;
  // 095 OnDie：nDieCount>1 时随机播 die1..dieN（多死亡动画的怪
  // 不再永远只播 die1）。
  {
    std::u16string die = u"die1";
    int die_count = 1;
    for (int i = 2; i <= 9; ++i) {
      if (ServerMobInstance::HasMobAction(mob.id, u"die" + NumToU16(i))) {
        ++die_count;
      } else {
        break;
      }
    }
    if (die_count > 1) {
      std::uniform_int_distribution<int> dist(1, die_count);
      die = u"die" + NumToU16(dist(RandomGameInstance::gen_));
    }
    mob.action = ServerMobInstance::LoadFineAction(mob.id, die);
  }

  // 这个死亡版本号同时用于权威死亡通知的去重/防旧包：客户端只接受比本地
  // 更新的版本。复活时还会再递增一次。
  mob.life_version = ++next_life_version_;
  fbs::ServerMobDieT smd;
  smd.client_id = client_id;
  smd.mob_index = mob.index;
  DistributeMobExp(mob, smd);

  std::vector<fbs::DropT> dts =
      ServerMobInstance::CreateMobDts(mob.id, mob.pos.x, mob.pos.y, mob.page,
                                      client_id);

  fbs::ServerMobDropT smt;
  smt.mob_index = mob.index;
  smt.drop = ServerDropInstance::CreateDts(dts, map_id_);
  for (const auto& dt : smt.drop) {
    // 095 ownType=1：怪掉落 5 秒内归属者（击杀者）与同队可拾取。
    ServerDropInstance::SaveDrop(map_id_, *dt, client_id, true);
  }

  // 死亡动画/经验/掉落不再作为一次性的 ServerMobEvent 发出去：它们随
  // ServerMobLifeState 一起重传，任一客户端丢包都能恢复。
  fbs::ServerMobLifeStateT life;
  life.map_id = map_id_;
  life.mob_index = mob.index;
  life.life_version = mob.life_version;
  life.dead = true;
  life.action = std::string{mob.action.begin(), mob.action.end()};
  life.x = mob.pos.x;
  life.y = mob.pos.y;
  life.page = mob.page;
  life.flip = mob.flip;
  life.hp = mob.hp;
  life.client_id = client_id;
  life.exp = std::move(smd.exp);
  life.drop = std::move(smt.drop);
  QueueMobLifeState(std::move(life));

  mob.debuffs.clear();
  mob.slows.clear();
  mob.damage.clear();  // 095 takenDamage：经验已结算，清空本只怪的伤害记录
  ServerMobInstance::ClearPendingDebuffs(map_id_, mob.index);
}

void ServerMobSystem::RunNetworkSyncPos(ServerMob& mob, const MobNetSnapshot& o_mob) {
  if (o_mob.pos.x != mob.pos.x || o_mob.pos.y != mob.pos.y) {
    fbs::MovementT mv;
    mv.x1 = o_mob.pos.x;
    mv.y1 = o_mob.pos.y;
    mv.x2 = mob.pos.x;
    mv.y2 = mob.pos.y;
    mv.page = mob.page;
    // 用怪物逻辑本帧的时长（已截断到 kMinFrameIntervalMs），而不是渲染帧的
    // Window::delta_time_；否则网络段只按 16ms 播放，客户端会在两次转发之间
    // 停顿，低频逻辑帧下尤其明显。
    mv.time = delta_time_;

    fbs::ServerMobMvT mvt;
    mvt.mob_index = mob.index;
    mvt.payload = std::make_unique<fbs::MovementT>(std::move(mv));

    fbs::MobEventUnionUnion muu;
    muu.Set(std::move(mvt));
    events_.payload.push_back(std::move(muu));
  }
}

void ServerMobSystem::RunNetworkSyncFlip(ServerMob& mob, const MobNetSnapshot& o_mob,
                                         bool force) {
  if (force || o_mob.flip != mob.flip) {
    fbs::FlipT ft;
    ft.flip = mob.flip;

    fbs::ServerMobFlipT smf;
    smf.mob_index = mob.index;
    smf.payload = std::make_unique<fbs::FlipT>(std::move(ft));

    fbs::MobEventUnionUnion muu;
    muu.Set(std::move(smf));
    events_.payload.push_back(std::move(muu));
  }
}

void ServerMobSystem::RunNetworkSyncAction(ServerMob& mob, const MobNetSnapshot& o_mob) {
  if (o_mob.action != mob.action) {
    fbs::ActionT a;
    a.action = std::string{mob.action.begin(), mob.action.end()};
    a.action_animate = true;
    a.action_index = 0;

    fbs::ServerMobActionT sma;
    sma.mob_index = mob.index;
    sma.payload = std::make_unique<fbs::ActionT>(std::move(a));

    fbs::MobEventUnionUnion muu;
    muu.Set(std::move(sma));
    events_.payload.push_back(std::move(muu));
  }
}

void ServerMobSystem::RunNetworkSyncHp(ServerMob& mob, const MobNetSnapshot& o_mob) {
  if (o_mob.hp != mob.hp) {
    fbs::StateT st;
    st.state = fbs::StateEnum_HP;
    st.val = mob.hp;

    fbs::ServerMobStateT smb;
    smb.mob_index = mob.index;
    smb.payload.push_back(std::make_unique<fbs::StateT>(std::move(st)));

    fbs::MobEventUnionUnion muu;
    muu.Set(std::move(smb));
    events_.payload.push_back(std::move(muu));
  }
}

void ServerMobSystem::RunNetworkSync(ServerMob& mob, const MobNetSnapshot& o_mob) {
  // 受击动作和起跳动作开始时客户端会丢掉之前残留的移动段（见
  // ServerMobInstance::HandleServerAction）。所以要把动作事件放在本帧
  // 位移之前下发，否则本帧的击退/起跳位移也会被客户端一起丢掉。
  if (o_mob.action != mob.action &&
      (mob.action.starts_with(u"hit") || mob.action == u"jump")) {
    RunNetworkSyncAction(mob, o_mob);
    // 客户端会把 move/fly 的朝向按回放中的移动段覆盖掉；到受击/起跳这种
    // 重新以服务端 flip 为准的动作时，即使服务端 flip 这段没变也要重发一次，
    // 否则客户端可能一直沿用旧的本地朝向。
    RunNetworkSyncFlip(mob, o_mob, true);
    RunNetworkSyncPos(mob, o_mob);
    RunNetworkSyncHp(mob, o_mob);
    return;
  }
  RunNetworkSyncPos(mob, o_mob);
  RunNetworkSyncFlip(mob, o_mob);
  RunNetworkSyncAction(mob, o_mob);
  RunNetworkSyncHp(mob, o_mob);
}

void ServerMobSystem::RunStateMachine(ServerMob& mob) {
  const MobNetSnapshot o_mob{mob.pos, mob.flip, mob.action, mob.hp,
                             mob.life_version};

  // 死亡：6 秒后回到出生点满血复活，并保持 1 秒的渐显阶段。
  if (mob.dead) {
    if (Window::dt_now_ >= mob.revive) {
      mob.dead = false;
      mob.reviving = true;
      mob.revive = Window::dt_now_ + kReviveFadeMs;
      mob.pos = mob.spawn_pos;
      mob.fh = mob.spawn_fh;
      mob.page = mob.spawn_page;
      mob.hp = ServerMobInstance::LoadMobInfoInt(mob.id, u"maxHP", 1);
      mob.mp = ServerMobInstance::LoadMobInfoInt(mob.id, u"maxMP", 100);
      mob.action = u"";
      mob.hits.clear();
      mob.dots.clear();
      mob.killed = false;
      mob.kill_pending = false;
      mob.killed_until = 0;
      mob.killed_by = 0;
      mob.target_id = 0;
      mob.one_shot = false;
      mob.action_end = 0;
      mob.attack_hit = 0;
      mob.skill_hit = 0;
      mob.attack_timers.clear();
      mob.bullets.clear();
      mob.skill_cd.clear();
      mob.skill_used.clear();
      mob.buff_pad = {};
      mob.buff_mad = {};
      mob.self_destroyed = false;
      mob.dazzle_owner = 0;
      mob.target_mob = 0;
      mob.debuffs.clear();
      mob.slows.clear();
      // 复活必须清掉跨死亡残留的状态（爬绳/护送/免疫/蓄力/迷惑计时等），
      // 否则下一条命会继承上一命的 on_rope / attack_cd / pimmune_end。
      mob.hspeed = 0.0f;
      mob.vspeed = 0.0f;
      mob.hforce = 0.0f;
      mob.input_x = 0;
      mob.input_y = 0;
      mob.direction = 0;
      mob.jump_check_pending = false;
      mob.jump_check_y = 0;
      mob.jump_check_time = 0;
      mob.interrupt = MobInterrupt{};
      mob.on_rope = false;
      mob.rope_id = 0;
      mob.rope_x = 0.0f;
      mob.think = 0;
      mob.chase_end = 0;
      mob.attack_cd = 0;
      mob.attack_index = 0;
      mob.skill_index = 0;
      mob.attack_ready = false;
      mob.charge_accum = 0;
      mob.charge_count = 0;
      mob.pimmune_end = 0;
      mob.pimmune_lv = 1;
      ResetFlyChunk(mob);
      mob.fly_group = -1;  // 新 controller 的默认 fly_group
      mob.fly_chase_given_up = false;
      mob.last_area_attack = 0;
      mob.area_mask = 0;
      mob.escort_index = 0;
      mob.escort_stop = 0;
      mob.dazzle_end = 0;
      mob.dazzle_cd = 0;
      mob.hit_by_mob = 0;
      mob.hit_action.clear();
      mob.hit_action_end = 0;
      // 复活和死亡一样是关键生命周期变化：用带 ACK 的权威状态通知，而不是
      // 只发一次、可能和其他怪物事件一起丢掉。版本号再递增一次，旧的死亡
      // 通知即使迟到也会因为版本较旧被客户端丢弃。
      mob.life_version = ++next_life_version_;
      fbs::ServerMobLifeStateT life;
      life.map_id = map_id_;
      life.mob_index = mob.index;
      life.life_version = mob.life_version;
      life.dead = false;
      life.action = std::string{mob.action.begin(), mob.action.end()};
      life.x = mob.pos.x;
      life.y = mob.pos.y;
      life.page = mob.page;
      life.flip = mob.flip;
      life.hp = mob.hp;
      QueueMobLifeState(std::move(life));
    }
    return;
  }
  if (mob.reviving) {
    if (Window::dt_now_ >= mob.revive) {
      mob.reviving = false;
      mob.revive = 0;
      mob.action = LoadDefaultAction(mob);
      RunNetworkSync(mob, o_mob);
    }
    // 渐显结束前：不产生 AI 碰撞/攻击，也不接受玩家攻击。
    return;
  }

  // 到期 debuff：服务端移除并广播 time=0 的 reset（maplegd MOB_STAT_RESET 语义）。
  {
    const uint64_t now = Window::dt_time_;
    std::vector<std::unique_ptr<fbs::MobDebuffT>> expired;
    auto expire = [&](auto& entries, bool is_slow) {
      for (auto it = entries.begin(); it != entries.end();) {
        if (it->second.db.destroy > now) {
          ++it;
          continue;
        }
        auto md = std::make_unique<fbs::MobDebuffT>();
        md->mob_index = mob.index;
        md->payload = std::make_unique<fbs::StateT>();
        md->payload->state = fbs::StateEnum_DEBUFF;
        md->payload->val =
            is_slow ? static_cast<int64_t>(GameDebuff::DebuffType::kSlow)
                    : static_cast<int64_t>(it->first);
        md->payload->sub_val = 0;
        md->payload->time = 0;  // reset：客户端据此移除
        md->payload->delay = 0;
        md->payload->src_skill = it->second.src_skill;
        md->payload->src_lv = it->second.src_lv;
        expired.push_back(std::move(md));
        it = entries.erase(it);
      }
    };
    expire(mob.debuffs, false);
    expire(mob.slows, true);
    if (!expired.empty()) {
      fbs::ServerMobDebuffT smd;
      smd.payload = std::move(expired);
      if (auto scene = ServerSceneInstance::scenes_.find(map_id_);
          scene != ServerSceneInstance::scenes_.end()) {
        for (auto c : scene->second.clients) {
          ServerResponse::SendToClient(c, smd);
        }
      }
    }
  }

  RunDot(mob);

  // 迷惑：身体撞击（怪打怪）与到期清理
  if (mob.dazzle_owner != 0 && Window::dt_now_ >= mob.dazzle_end) {
    mob.dazzle_owner = 0;
    mob.target_mob = 0;
  }
  RunDazzleBodyAttack(mob);

  // v95 ProcessAttack 每帧都会处理"已生成的攻击条目 + 在飞子弹"，
  // 与当前是否在播一次性动作无关（区域攻击的条目会活过动作结束）
  RunAttackTimers(mob);
  RunUpdateBullets(mob);

  if (!mob.dead) {
    bool hit_state = mob.action.starts_with(u"hit");
    const bool frozen = IsMobFrozen(mob);
    // 受击队列必须继续处理，即使 HP 已经 <= 0；死亡要等攻击 delay 到达。
    const bool hit_action = RunHitting(mob);

    // 冻结中暂停动作计时：状态与动画都保持在冻结时的样子，解冻后继续。
    if (!mob.dead && frozen) {
      if (hit_state) {
        mob.hit_action_end += delta_time_;
      }
      if (mob.one_shot) {
        mob.action_end += delta_time_;
      }
    }

    // 受击动作按所选 hitN 的总 delay 收尾（RunHitCheck 里判断），
    // 收尾后丢掉已到时刻的命中，再回到 stand。冻结期间不结束受击动作。
    if (!mob.dead && hit_state && !frozen && RunHitCheck(mob)) {
      RunSetAction(mob, LoadDefaultAction(mob));
      hit_state = false;
    }

    if (!mob.dead) {
      if (mob.hp <= 0 && mob.hits.empty()) {
        // delay 已过但仍未死亡（例如同时间戳命中/空队列边界），补死亡
        RunDie(mob, mob.target_id);
      } else if (!hit_state && !hit_action) {
        // 095 DoAttack/TryDoingSkill 前置 nFreeze：冻结怪整体挂起——
        // 移动/思考/新攻击/待结算技能全部停止（连带取消本次攻击），
        // 仅 DoT 与已发射的区域条目/子弹继续（上面已处理）。
        // 冻结不切换动作：怪物保持冻结那一刻的状态（比如正在播的 hitN）。
        if (frozen) {
          mob.input_x = 0;
          mob.hspeed = 0;
          mob.attack_hit = 0;
          mob.skill_hit = 0;
        } else if (mob.one_shot) {
          // 一次性动作（攻击 / 受击）：推进到判定与结束时刻
          if (mob.attack_hit != 0 && Window::dt_now_ >= mob.attack_hit) {
            RunAttackHit(mob);
          }
          if (mob.skill_hit != 0 && Window::dt_now_ >= mob.skill_hit) {
            RunSkillHit(mob);
          }
          if (Window::dt_now_ >= mob.action_end) {
            RunSetAction(mob, LoadDefaultAction(mob));
            mob.attack_hit = 0;
          }
        } else if (mob.debuffs.contains(GameDebuff::DebuffType::kDizz)) {
          // 眩晕：停止思考，原地待机
          mob.input_x = 0;
          mob.hspeed = 0;
          RunSetAction(mob, LoadDefaultAction(mob));
        } else {
          // 正常思考 / 最后一击等待死亡期间：追击 target_id 的玩家
          RunTarget(mob);
          RunTrySelfDestruction(mob);
          // 蓄力充能：v95 CP_MobChargeCount 按时间填充，有 specialAttack
          // 的怪需要蓄力就绪才能使用蓄力招。
          {
            const auto& attacks = ServerMobInstance::LoadMobAttacks(mob.id);
            bool has_special = false;
            for (const auto& a : attacks) {
              if (a.special_attack) {
                has_special = true;
                break;
              }
            }
            if (has_special && !mob.attack_ready) {
              if (mob.charge_accum == 0) {
                mob.charge_accum = Window::dt_now_;
              } else if (Window::dt_now_ - mob.charge_accum >= 1000) {
                mob.charge_accum = Window::dt_now_;
                mob.charge_count++;
                if (mob.charge_count >= 3) {
                  RunSetAttackReady(mob, true);
                }
              }
            }
          }
          // v95 DoAttack：蛛网（nWeb_）状态下怪物不能攻击，但仍可移动。
          const bool mob_webbed =
              mob.debuffs.contains(GameDebuff::DebuffType::kWeb);
          // v95：TryDoingSkill 优先于普通攻击
          if (!mob.dead && !mob_webbed && !RunTrySkill(mob) && !RunTryAttack(mob)) {
            RunInput(mob);
            RunMoveAction(mob);
          } else if (mob_webbed) {
            RunInput(mob);
            RunMoveAction(mob);
          }
        }
      }
    }
  }

  // 空血待死亡期间继续物理；dead 后 RunPhysics 会停止死亡动画的下落
  RunPhysics(mob);
  // 刚死亡的这一帧，动作/HP/位置已经由可靠的 ServerMobLifeState 完整下发；
  // 不再在同一帧的普通 ServerMobEvent 里重复发一遍（重复的 die 动作会把
  // 已经开始的死亡动画重置）。其它普通变化仍走原同步。
  if (mob.life_version == o_mob.life_version) {
    RunNetworkSync(mob, o_mob);
  }
}

void ServerMobSystem::RunSend() {
  // 约 1 秒一次给在场每只怪发一份权威位姿快照。普通的移动转发是「往客户端
  // 队列追加一段」，丢包后怪物会一直停在旧位置；这份快照让客户端直接落到
  // 服务端的位置/动作/朝向（和人物 MovePath.snapshot 同一套思路）。
  // 每个地图各记一份时刻：一张图发过快照不能把别的地图一起跳过。
  const auto now = Window::dt_now_;
  auto& next_keyframe = next_keyframe_ms_[map_id_];
  if (now >= next_keyframe) {
    next_keyframe = now + kMobKeyframeMs;
    auto& sc = ServerSceneInstance::scenes_[map_id_];
    for (auto& mob : sc.mobs | std::views::values) {
      if (mob.dead) {
        continue;  // 死亡/复活的位姿由可靠的 ServerMobLifeState 带过去
      }
      RunSendSnapshot(mob);
    }
  }
  if (events_.payload.empty()) {
    return;
  }
  events_.map_id = map_id_;
  auto& clients = ServerSceneInstance::scenes_[map_id_].clients;
  for (auto client_id : clients) {
    ServerResponse::SendToClient(client_id, events_);
  }
  events_.payload.clear();
}

void ServerMobSystem::RunSendSnapshot(ServerMob& mob) {
  fbs::MovementT mv;
  mv.x1 = mob.pos.x;
  mv.y1 = mob.pos.y;
  mv.x2 = mob.pos.x;
  mv.y2 = mob.pos.y;
  mv.page = mob.page;
  mv.time = 0;
  mv.action = std::string{mob.action.begin(), mob.action.end()};
  mv.action_index = 0;
  mv.action_animate = true;
  mv.flip = mob.flip;

  fbs::ServerMobMvT mvt;
  mvt.mob_index = mob.index;
  mvt.payload = std::make_unique<fbs::MovementT>(std::move(mv));
  mvt.snapshot = true;

  fbs::MobEventUnionUnion muu;
  muu.Set(std::move(mvt));
  events_.payload.push_back(std::move(muu));
}

bool ServerMobSystem::Run() {
  static uint64_t last = SDL_GetTicks();

  delta_time_ = static_cast<uint32_t>(Window::dt_now_ - last);
  if (delta_time_ < kMinFrameIntervalMs) {
    return true;
  }
  last = Window::dt_now_;
  delta_time_ = std::min(delta_time_, kMinFrameIntervalMs);

  auto& scenes = ServerSceneInstance::scenes_;
  for (auto& sc : scenes | std::views::values) {
    if (sc.mobs.empty() || sc.clients.empty()) {
      continue;
    }
    map_id_ = sc.map_id;
    map_border_ = MapInfoGameInstance::LoadMrBorder(map_id_);
    g_fhs_ = &sc.fhs;
    EnsureFlyGroups(sc.map_id, sc.fly_group_order);
    mobs_ = &sc.mobs;
    for (auto& mob : sc.mobs | std::views::values) {
      RunStateMachine(mob);
    }
    mobs_ = nullptr;
    RunSend();
  }
  RunPendingSummons();
  ServerMobInstance::RunPendingDebuffs();
  return true;
}

// 技能召唤：把延迟的召唤请求批量创建（复用客户端创建怪物通道，同图广播）
void ServerMobSystem::RunPendingSummons() {
  if (pending_summons_.empty()) {
    return;
  }
  auto summons = std::move(pending_summons_);
  pending_summons_.clear();
  for (const auto& summon : summons) {
    fbs::ClientCreateMobT r;
    r.map_id = summon.map_id;
    for (size_t i = 0; i < summon.mob_ids.size(); ++i) {
      fbs::MobT m;
      m.mob_id = summon.mob_ids[i];
      // 出场方式随怪物一起下发（maplegd _summon 的 appear_type = skill.summon_effect）。
      m.appear_type = static_cast<int8_t>(summon.appear_type);
      m.state = std::make_unique<fbs::LifeStateT>(fbs::LifeStateT{
          .x = summon.x + static_cast<float>(i) * 30.0f - 15.0f,
          .y = summon.y,
          .action = "",
          .page = summon.page,
          .fh = static_cast<int16_t>(summon.fh),
      });
      r.mobs.push_back(std::make_unique<fbs::MobT>(std::move(m)));
    }
    ServerMobInstance::HandleCreateMob(r);
  }
}

// 护送：按航点表推进（v95 ±25 窗口 + 越侧穿越判定，到点后按 nStopDuration 停留）
bool ServerMobSystem::RunEscort(ServerMob& mob) {
  if (mob.escort_path.empty()) {
    return false;
  }
  const auto now = Window::dt_now_;
  if (mob.escort_stop != 0) {
    if (now < mob.escort_stop) {
      mob.input_x = 0;
      mob.hspeed = 0;
      RunSetAction(mob, ServerMobInstance::LoadFineAction(mob.id, u"stand"));
      return true;
    }
    mob.escort_stop = 0;
  }
  if (mob.escort_index >= mob.escort_path.size()) {
    // v95：走到终点后 RemoveAll，没有路线就不巡游
    mob.escort_path.clear();
    mob.escort_index = 0;
    return false;
  }
  const auto& node = mob.escort_path[mob.escort_index];
  const float dx = node.x - mob.pos.x;
  mob.input_x = dx > 0.0f ? 1 : (dx < 0.0f ? -1 : 0);
  if (mob.input_x != 0) {
    mob.flip = mob.input_x > 0;
  }
  mob.input_y = 0;
  if (std::fabs(dx) <= kEscortWindow) {
    // 到点：推进航点并在需要时进入停留
    ++mob.escort_index;
    if (node.stop_ms > 0) {
      mob.escort_stop = now + node.stop_ms;
    }
    mob.input_x = 0;
  }
  RunSetAction(mob, ServerMobInstance::LoadFineAction(
                        mob.id, mob.input_x != 0 ? u"move" : u"stand"));
  if (mob.input_x != 0) {
    const float speed = mob.hspeed_max * MobSpeedScale(mob);
    mob.hspeed = mob.input_x > 0 ? speed : -speed;
  } else {
    mob.hspeed = 0;
  }
  return true;
}

// 爬梯/绳：目标在高处、附近 ±10 内有梯绳且高度覆盖目标时吸附
bool ServerMobSystem::RunTryRope(ServerMob& mob) {
  // 冻结期间不抓梯绳，保持原动作。
  if (IsMobFrozen(mob)) {
    return false;
  }
  // 受击动作期间不抓梯绳（会把 hit 动作直接顶掉）。
  if (mob.action.starts_with(u"hit")) {
    return false;
  }
  // v95 CVecCtrlMob::IsAbleToClimbLadderOrRope 只对 nMoveAbility == 6（护送怪）
  // 返回真：普通地面怪（0/1/3）/飞行怪（4）根本不会去抓梯绳。
  // 之前这里没有这道门槛，追击中的普通怪会突然吸附到旁边 ±10px 的梯绳上，
  // 再配合下面 RunRope 每帧 375px 的爬速，怪物会瞬间窜出画面——
  // 表现就是"怪物追击我时突然消失"。
  if (mob.move_ability != 6) {
    return false;
  }
  if (mob.on_rope) {
    return false;
  }
  if (mob.target_id == 0 || mob.fh == 0) {
    return false;
  }
  auto& clients = ServerClientInstance::clients_;
  if (!clients.contains(mob.target_id) ||
      clients.at(mob.target_id).player_t.character == nullptr) {
    return false;
  }
  const auto& state = *clients.at(mob.target_id).player_t.character->state;
  const float dy = state.y - mob.pos.y;
  if (std::fabs(dy) < kRopeNeedHeight) {
    return false;
  }
  // v95 GetLadderOrRope：x 容差 ±10，取最近的梯绳
  const GameLadderrope* best = nullptr;
  int32_t best_id = 0;
  float best_dx = kRopeSnapTolerance;
  for (const auto& [id, lr] : LadderropeGameInstance::data_) {
    const float dx = std::fabs(static_cast<float>(lr.x) - mob.pos.x);
    if (dx > best_dx) {
      continue;
    }
    // 梯绳必须朝目标方向延伸：目标在上方要用 y1 探针，下方用 y2 探针
    const float probe = dy < 0.0f ? lr.y1 + kRopeProbeUp : lr.y2 + kRopeProbeDown;
    if (dy < 0.0f ? probe < state.y : probe > state.y) {
      continue;
    }
    best = &lr;
    best_id = id;
    best_dx = dx;
  }
  if (best == nullptr) {
    return false;
  }
  mob.on_rope = true;
  mob.rope_id = best_id;
  mob.rope_x = static_cast<float>(best->x);
  mob.pos.x = mob.rope_x;
  mob.fh = 0;
  mob.hspeed = 0;
  mob.vspeed = 0;
  mob.interrupt.active = false;
  RunSetAction(mob, ServerMobInstance::LoadFineAction(mob.id, u"rope"));
  return true;
}

// 爬梯推进：v95 WorkUpdateActiveLadderOrRope 的 walkSpeed*nInputY*3 是
// "每个 update" 的固定步长；本工程按 px/s 记速，必须乘 dt，否则 60fps 下
// 每帧移动 375px，怪物会直接瞬移出画面。
void ServerMobSystem::RunRope(ServerMob& mob) {
  auto it = LadderropeGameInstance::data_.find(mob.rope_id);
  if (it == LadderropeGameInstance::data_.end()) {
    mob.on_rope = false;
    return;
  }
  // 冻结期间停在绳上，不推进爬绳也不改写动作。
  if (IsMobFrozen(mob)) {
    return;
  }
  // 受击动作期间不要覆盖成 rope 动作：否则 hit 状态被改写，命中队列又会
  // 重新触发 hit（与 RunWalk 的起跳是同一类死循环）。
  if (mob.action.starts_with(u"hit")) {
    return;
  }
  const auto& lr = it->second;
  const float top = static_cast<float>(std::min(lr.y1, lr.y2));
  const float bottom = static_cast<float>(std::max(lr.y1, lr.y2));
  mob.pos.x = mob.rope_x;

  float dy = 0.0f;
  auto& clients = ServerClientInstance::clients_;
  if (mob.target_id != 0 && clients.contains(mob.target_id) &&
      clients.at(mob.target_id).player_t.character != nullptr) {
    dy = clients.at(mob.target_id).player_t.character->state->y - mob.pos.y;
  }
  int8_t input_y = 0;
  if (std::fabs(dy) > 10.0f) {
    input_y = dy < 0.0f ? -1 : 1;
  }
  const float dt = static_cast<float>(delta_time_) / 1000.0f;
  mob.pos.y +=
      static_cast<float>(input_y) * mob.hspeed_max * kRopeClimbScale * dt;

  bool detach = false;
  if (input_y < 0 && mob.pos.y <= top) {
    // 到顶：v95 在有上层落脚点（uf）时走到 y1-5 并脱钩站上去，否则停在梯顶
    mob.pos.y = top;
    if (lr.uf == 1) {
      mob.pos.y = top - 5.0f;
      detach = true;
    }
  } else if (input_y > 0 && mob.pos.y >= bottom) {
    mob.pos.y = bottom + 1.0f;  // 到底 → 脱钩站到地面
    detach = true;
  }
  RunSetAction(mob, ServerMobInstance::LoadFineAction(mob.id, u"rope"));
  if (detach) {
    mob.on_rope = false;
    mob.fh = 0;  // 交给 RunFall 重新落地
    mob.vspeed = 0;
  }
}

// 给护送怪设置一条往返路线（本工程由服务端生成，v95 由服务器 0x130 下发）
void ServerMobSystem::RunSetEscortPath(ServerMob& mob, float x1, float x2,
                                       float y, uint64_t stop_ms) {
  mob.escort_path.clear();
  mob.escort_index = 0;
  mob.escort_stop = 0;
  if (x1 == x2) {
    return;
  }
  // 顺序：先近端再远端，形成往返
  const float near_x = std::fabs(mob.pos.x - x1) <= std::fabs(mob.pos.x - x2)
                           ? x1
                           : x2;
  const float far_x = near_x == x1 ? x2 : x1;
  mob.escort_path.push_back(MobEscortNode{near_x, y, stop_ms});
  mob.escort_path.push_back(MobEscortNode{far_x, y, stop_ms});
}

void ServerMobSystem::QueueMobLifeState(fbs::ServerMobLifeStateT state) {
  if (state.map_id == 0 || state.life_version == 0) {
    return;
  }
  auto scene_it = ServerSceneInstance::scenes_.find(state.map_id);
  if (scene_it == ServerSceneInstance::scenes_.end() ||
      scene_it->second.clients.empty()) {
    return;
  }
  // 死亡/复活是影响全场表现的关键事件，走可靠投递：每个收件人单独重传，
  // 直到它回 ClientMobLifeAck（见 ServerReliableSystem）。
  std::vector<uint64_t> client_ids(scene_it->second.clients.begin(),
                                   scene_it->second.clients.end());
  ServerReliableSystem::Publish(ServerReliableSystem::kMobLife, state.map_id,
                                state.mob_index, state.life_version, state,
                                client_ids);
}

}  // namespace sdlms
