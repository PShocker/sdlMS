#include "src/client/game_instance/ball_game_instance.h"

#include "src/client/game/game_foothold.h"
#include "src/client/game_instance/foothold_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/system/logic/mob_logic_system.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/physic/physic.h"

#include <SDL3/SDL_rect.h>

#include <cmath>
#include <cstdint>
#include <flat_map>
#include <memory>
#include <string>

namespace sdlms {

void BallGameInstance::Reset() {
  data_ = {};
}

SDL_FPoint BallGameInstance::ClosestPointOnRect(const SDL_FPoint& pos,
                                                const SDL_FRect& rect) {
  SDL_FPoint closest;

  // X 方向夹紧（clamp）
  if (pos.x < rect.x)
    closest.x = rect.x;
  else if (pos.x > rect.x + rect.w)
    closest.x = rect.x + rect.w;
  else
    closest.x = pos.x;  // 点在矩形 X 范围内

  // Y 方向夹紧（clamp）
  if (pos.y < rect.y)
    closest.y = rect.y;
  else if (pos.y > rect.y + rect.h)
    closest.y = rect.y + rect.h;
  else
    closest.y = pos.y;  // 点在矩形 Y 范围内

  return closest;
}

fbs::ClientCharacterBallT BallGameInstance::CreateBallPayload(
    CheckMobs& cm, SDL_FPoint pos, SDL_FPoint goal, uint64_t delay, int page,
    float speed, const std::u16string& path) {
  fbs::ClientCharacterBallT ccb;

  // 协议里的 Ball.delay 是相对延迟（收到消息后还要等多久），不是绝对时间戳。
  // 调用方传进来的 delay 是本地 LoadSkiTime 算出的绝对出手时间；这里减掉当前
  // 本地时间。远端收到后由 HandleServerB 加上它自己的 Window::dt_time_，
  // 这样弹道从“远端开始播放施法动作”的那一刻起算，而不是从发送方的时间线起算
  //（远端动作包和弹道包同时到，差的就是网络/服务端排队时间）。
  const uint64_t now = Window::dt_time_;
  const uint64_t relative_delay = delay > now ? delay - now : 0;

  // 1. 直接构造BallT，避免unique_ptr的单独分配
  auto ball = std::make_unique<fbs::BallT>(fbs::BallT{
      .x1 = pos.x,
      .y1 = pos.y,
      .x2 = goal.x,  // 默认值
      .y2 = goal.y,  // 默认值
      .speed = (float)speed,
      .mob_index = UINT32_MAX,
      .delay = relative_delay,
      .page = (uint8_t)page,
  });

  const auto& fhs = FootholdGameInstance::data_;
  auto hspeed = (goal.x > pos.x) ? speed : -speed;

  // 2. 提取目标计算逻辑为lambda，减少重复
  auto calculate_target = [&](SDL_FPoint target) -> SDL_FPoint {
    auto ins = Physic::FallIntersectPos(pos, target, fhs);

    SDL_FPoint best_point = target;
    float min_dx = std::numeric_limits<float>::max();
    const float pos_x = pos.x;  // 缓存pos.x

    for (const auto& [k, v] : ins) {
      bool check = false;
      // 预计算dx避免重复
      const float dx = std::abs(pos_x - v.pos.x);
      if (dx >= min_dx)
        continue;  // 提前剪枝

      if (!v.fh.k.has_value()) {
        check = Physic::FallCollideWall(hspeed, v.fh, fhs);
      } else if (v.fh.k == 0) {
        check = (pos.y < target.y);  // 禁止从上到下
      } else {
        // 禁止同向
        const bool moving_right = v.fh.x1 < v.fh.x2;
        const bool target_right = pos.x < target.x;
        check =
            (moving_right && target_right) || (!moving_right && !target_right);
      }
      if (check) {
        min_dx = dx;
        best_point = {v.pos.x, v.pos.y};
      }
    }
    return best_point;
  };

  // 3. 主逻辑流
  CheckMobs::Mobs* target = nullptr;
  if (!cm.data.empty()) {
    target = &cm.data[0];
  } else if (!cm.miss.empty()) {
    target = &cm.miss[0];
  }
  if (target != nullptr) {
    const auto& mob = target->mob;
    auto mob_r = MobLogicSystem::LoadRect(mob);

    if (mob_r.has_value()) {
      auto closest_pos = ClosestPointOnRect(pos, mob_r.value());
      auto target_pos = calculate_target(closest_pos);

      // 检查是否命中墙面
      if (target_pos.x != closest_pos.x || target_pos.y != closest_pos.y) {
        // 命中墙面
        cm.data.clear();
        cm.miss.clear();
        ball->x2 = target_pos.x;
        ball->y2 = target_pos.y;
      } else {
        // 命中怪物
        ball->mob_index = mob.index;
        ball->x2 = closest_pos.x - mob.pos.x;
        ball->y2 = closest_pos.y - mob.pos.y;
        target->x = ball->x2;
        target->y = ball->y2;
      }
    } else {
      // load_rect失败，回退到goal
      auto target_pos = calculate_target(goal);
      ball->x2 = target_pos.x;
      ball->y2 = target_pos.y;
    }
  } else {
    // 无目标
    auto target_pos = calculate_target(goal);
    ball->x2 = target_pos.x;
    ball->y2 = target_pos.y;
  }
  // 4. 构造payload
  ccb.payload = std::make_unique<fbs::CharacterBallT>();
  ccb.payload->path.assign(path.begin(), path.end());
  ccb.payload->ball = std::move(ball);

  if (!cm.miss.empty()) {
    const auto impact = LoadBallTime(ccb);
    // miss 也要上报服务端拉仇恨；本地 MISS 表现照旧。
    SkillGameInstance::HandleMisses(cm, pos, impact);
    cm.miss.clear();
  }

  return ccb;
}

uint64_t BallGameInstance::LoadBallTime(fbs::ClientCharacterBallT& cct) {
  const auto& b = cct.payload->ball;

  // 一次查找，避免 contains + at 的双重开销
  auto it = MobGameInstance::data_.find(b->mob_index);
  if (it == MobGameInstance::data_.end()) {
    return 0;
  }

  const auto& mob_pos = it->second.mob.pos;

  // 起点 = b->x1/y1,终点 = b->x2/y2 + mob 偏移
  const float dx = (b->x2 + mob_pos.x) - b->x1;
  const float dy = (b->y2 + mob_pos.y) - b->y1;

  const float length = sqrt(dx * dx + dy * dy);

  // 防止除零；speed 为 0 时按 0 处理（或按业务定义）
  if (b->speed <= 0.0f) {
    return 0;
  }

  // 统一转 double 计算，最后四舍五入，避免截断误差
  const double dt = (static_cast<double>(length) * 1000.0) / b->speed;
  // b->delay 是相对延迟，命中时间是相对“现在”的飞行时间 + 剩余出手延迟。
  return Window::dt_time_ + static_cast<uint64_t>(dt + 0.5) + b->delay;
}

std::u16string BallGameInstance::LoadBallPath(const std::u16string& id) {
  // 3101003/3201003 无形箭：用技能自己的 ball 当箭矢替身（maplegd
  // items.md "Ammo" 6）。这时不需要装备箭矢，id 可能为空。
  auto& ski = SkillGameInstance::ski_;
  if (std::ranges::any_of(ski, [](const GameSkill& s) {
        return s.id == u"3101003";
      })) {
    return u"310.img/skill/3101003/ball";
  }
  if (std::ranges::any_of(ski, [](const GameSkill& s) {
        return s.id == u"3201003";
      })) {
    return u"320.img/skill/3201003/ball";
  }
  auto sub_id = id.substr(0, 4) + u".img";
  return u"Consume/" + sub_id + u"/" + id + u"/bullet";
}

std::u16string BallGameInstance::LoadCashBallPath(const std::u16string& id) {
  std::u16string path;
  if (!id.empty()) {
    auto sub_id = id.substr(0, 4) + u".img";
    path = u"Cash/" + sub_id + u"/" + id + u"/bullet";
  }
  return path;
}

std::u16string BallGameInstance::LoadCashBallEffect(const std::u16string& id) {
  std::u16string effect;
  if (!id.empty()) {
    auto sub_id = id.substr(0, 4) + u".img";
    effect = u"Cash/" + sub_id + u"/" + id + u"/hit";
  }
  return effect;
}

}  // namespace sdlms
