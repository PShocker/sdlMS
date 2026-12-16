#include "src/common/physic/physic.h"

#include "src/client/game/game_foothold.h"
#include "src/client/window/window.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <flat_map>
#include <ranges>

namespace sdlms {

namespace {

int64_t FootholdSide(const GameFoothold& fh, int64_t px, int64_t py) {
  return static_cast<int64_t>(fh.x2 - fh.x1) * (py - fh.y1) -
         static_cast<int64_t>(fh.y2 - fh.y1) * (px - fh.x1);
}

bool FootholdPassesCorner(const GameFoothold& first,
                          const GameFoothold& second, int64_t end_x,
                          int64_t end_y) {
  const int64_t convex =
      static_cast<int64_t>(first.x2 - first.x1) * (second.y2 - first.y1) -
      static_cast<int64_t>(second.x2 - first.x1) * (first.y2 - first.y1);
  const bool past_first = FootholdSide(first, end_x, end_y) > 0;
  if (convex <= 0) {
    if (past_first) {
      return true;
    }
  } else if (!past_first) {
    return false;
  }
  return FootholdSide(second, end_x, end_y) > 0;
}

}  // namespace

bool Physic::WalkFh(SDL_FPoint& pos, bool fall, int32_t next_fh,
                    int32_t& current_fh, float& hspeed, float& vspeed,
                    const std::flat_map<int32_t, GameFoothold>& fhs) {
  const GameFoothold* n_fh = nullptr;
  if (next_fh != 0) {
    n_fh = &fhs.at(next_fh);
  } else if (fall) {
    vspeed = 0;
    current_fh = 0;
    return false;
  } else {
    // 禁止掉落
    const auto& c_fh = fhs.at(current_fh);
    pos.x = hspeed < 0 ? c_fh.l + 0.1 : c_fh.r - 0.1;
    hspeed = 0;
    vspeed = 0;
    return true;
  }
  if (!n_fh->k.has_value()) {
    if (pos.y == std::clamp(pos.y, (float)n_fh->b - 1, (float)n_fh->b + 1) ||
        pos.y >= (float)n_fh->b + 1) {
      // 撞墙
      const auto& c_fh = fhs.at(current_fh);
      pos.x = std::clamp(pos.x, (float)c_fh.l, (float)c_fh.r);
      pos.x = hspeed < 0 ? pos.x + 0.1 : pos.x - 0.1;
      pos.y = c_fh.k.value() * pos.x + c_fh.intercept.value();
      hspeed = 0;
      return true;
    } else if (fall) {
      // 楼梯上掉落
      vspeed = 0;
      pos.x = hspeed < 0 ? pos.x - 0.1 : pos.x + 0.1;
      current_fh = 0;
      return false;
    } else {
      const auto& c_fh = fhs.at(current_fh);
      // 禁止掉落
      pos.x = hspeed < 0 ? pos.x - 0.1 : pos.x + 0.1;
      pos.x = std::clamp(pos.x, (float)c_fh.l, (float)c_fh.r);
      pos.y = c_fh.k.value() * pos.x + c_fh.intercept.value();
      return true;
    }
  }
  current_fh = next_fh;
  return true;
}

bool Physic::Walk(SDL_FPoint& pos, float delta_time, float& hspeed,
                  float& vspeed, float& hforce, float hspeed_min,
                  float hspeed_max, float friction, bool fall,
                  int32_t& current_fh, std::optional<SDL_FRect> border,
                  const std::flat_map<int32_t, GameFoothold>& fhs) {
  // 判断摩擦力方向
  if (hspeed > 0) {
    hforce -= friction;
    hforce = std::max(-hspeed / delta_time, hforce);
  } else if (hspeed < 0) {
    hforce += friction;
    hforce = std::min(-hspeed / delta_time, hforce);
  }

  hspeed += delta_time * hforce;
  hspeed = std::clamp(hspeed, hspeed_min, hspeed_max);
  auto prev_x = pos.x;
  pos.x = hspeed * delta_time + pos.x;
  if (border.has_value()) {
    pos.x = std::clamp(pos.x, border->x, border->w);
  }

  // 095 CollisionDetectFloat：cantThrough 竖墙不允许横穿。
  if (prev_x != pos.x) {
    for (const auto& fh : fhs | std::views::values) {
      if (!fh.cant_through || fh.x1 != fh.x2) {
        continue;
      }
      if (pos.y < static_cast<float>(fh.t) - 10 ||
          pos.y > static_cast<float>(fh.b) + 10) {
        continue;
      }
      auto wall = static_cast<float>(fh.x1);
      if ((prev_x < wall && pos.x >= wall) ||
          (prev_x > wall && pos.x <= wall)) {
        pos.x = prev_x < wall ? wall - 0.1f : wall + 0.1f;
        hspeed = 0;
      }
    }
  }

  // 往左走
  while (true) {
    const auto& c_fh = fhs.at(current_fh);
    if (pos.x >= c_fh.l) {
      break;
    }
    auto prev_fh = c_fh.prev;
    if (WalkFh(pos, fall, prev_fh, current_fh, hspeed, vspeed, fhs) == false) {
      return false;
    }
  }
  // 往右走
  while (true) {
    const auto& c_fh = fhs.at(current_fh);
    if (pos.x <= c_fh.r) {
      break;
    }
    auto next_fh = c_fh.next;
    if (WalkFh(pos, fall, next_fh, current_fh, hspeed, vspeed, fhs) == false) {
      return false;
    }
  }
  const auto& cur_fh = fhs.at(current_fh);
  pos.y = cur_fh.k.value() * pos.x + cur_fh.intercept.value();
  return true;
}

std::optional<SDL_FPoint> Physic::FallIntersect(const SDL_FPoint& p1,
                                                const SDL_FPoint& p2,
                                                const SDL_FPoint& p3,
                                                const SDL_FPoint& p4) {
  // 预计算差值（复用）
  const float dx1 = p2.x - p1.x;
  const float dy1 = p2.y - p1.y;
  const float dx2 = p4.x - p3.x;
  const float dy2 = p4.y - p3.y;

  // 快速排斥（使用fmaxf/fminf，编译器会优化为内联）
  if (fmaxf(p1.x, p2.x) < fminf(p3.x, p4.x) ||
      fmaxf(p1.y, p2.y) < fminf(p3.y, p4.y) ||
      fmaxf(p3.x, p4.x) < fminf(p1.x, p2.x) ||
      fmaxf(p3.y, p4.y) < fminf(p1.y, p2.y)) {
    return std::nullopt;
  }

  // 跨立实验（使用fma优化）
  const float cross1 = (p1.x - p3.x) * dy2 - (p1.y - p3.y) * dx2;
  const float cross2 = (p2.x - p3.x) * dy2 - (p2.y - p3.y) * dx2;
  const float cross3 = (p3.x - p1.x) * dy1 - (p3.y - p1.y) * dx1;
  const float cross4 = (p4.x - p1.x) * dy1 - (p4.y - p1.y) * dx1;

  if (cross1 * cross2 > 0 || cross3 * cross4 > 0) {
    return std::nullopt;
  }

  // 计算交点（使用优化的公式）
  const float denominator = dx1 * dy2 - dy1 * dx2;
  if (denominator == 0)
    return std::nullopt;

  // 只用除法一次，其他都是乘加
  const float t = ((p3.x - p1.x) * dy2 - (p3.y - p1.y) * dx2) / denominator;

  // 直接返回（不需要clamp，理论上t已经在[0,1]内）
  return SDL_FPoint{p1.x + t * dx1, p1.y + t * dy1};
}

std::flat_multimap<float, Physic::IntersectPos> Physic::FallIntersectPos(
    const SDL_FPoint& p1, const SDL_FPoint& p2,
    const std::flat_map<int32_t, GameFoothold>& fhs) {
  std::flat_multimap<float, Physic::IntersectPos> r;
  for (const auto& fh : fhs | std::views::values) {
    auto collide = FallIntersect(p1, p2, {(float)fh.x1, (float)fh.y1},
                                 {(float)fh.x2, (float)fh.y2});
    if (collide.has_value()) {
      Physic::IntersectPos inter_pos;
      inter_pos.fh = fh;
      inter_pos.pos = collide.value();
      r.emplace(inter_pos.pos.y, inter_pos);
    }
  }
  return r;
}

std::optional<SDL_FPoint> Physic::LineBlock(
    const SDL_FPoint& p1, const SDL_FPoint& p2, int32_t group,
    const std::flat_map<int32_t, GameFoothold>& fhs) {
  const int64_t x0 = static_cast<int64_t>(p1.x);
  const int64_t y0 = static_cast<int64_t>(p1.y);
  const int64_t x1 = static_cast<int64_t>(p2.x);
  const int64_t y1 = static_cast<int64_t>(p2.y);
  const int64_t dx = x1 - x0;
  const int64_t dy = y1 - y0;
  if (dx == 0 && dy == 0) {
    return std::nullopt;
  }
  const int64_t min_x = std::min(x0, x1);
  const int64_t max_x = std::max(x0, x1);
  const int64_t min_y = std::min(y0, y1);
  const int64_t max_y = std::max(y0, y1);
  int64_t best_numerator = 2;
  int64_t best_denominator = 1;
  bool blocked = false;
  for (const auto& fh : fhs | std::views::values) {
    if (fh.r < min_x || fh.l > max_x || fh.b < min_y || fh.t > max_y) {
      continue;
    }
    const bool floor = fh.x2 > fh.x1;
    if (!(floor || fh.zmass == 0 || fh.zmass == group)) {
      continue;
    }
    const int64_t side_start = FootholdSide(fh, x0, y0);
    const int64_t side_end = FootholdSide(fh, x1, y1);
    if (side_start > 0 || side_end < 0 ||
        (side_start == 0 && side_end == 0)) {
      continue;
    }
    const int64_t cross_start =
        dx * (static_cast<int64_t>(fh.y1) - y0) -
        dy * (static_cast<int64_t>(fh.x1) - x0);
    const int64_t cross_end =
        dx * (static_cast<int64_t>(fh.y2) - y0) -
        dy * (static_cast<int64_t>(fh.x2) - x0);
    if (cross_start * cross_end > 0) {
      continue;
    }
    if (cross_start != 0 && cross_end == 0) {
      auto next = fhs.find(static_cast<int32_t>(fh.next));
      if (fh.next == 0 || next == fhs.end() ||
          !FootholdPassesCorner(fh, next->second, x1, y1)) {
        continue;
      }
    } else if (cross_start == 0) {
      auto prev = fhs.find(static_cast<int32_t>(fh.prev));
      if (fh.prev == 0 || prev == fhs.end() ||
          !FootholdPassesCorner(prev->second, fh, x1, y1)) {
        continue;
      }
    }
    const int64_t segment_x = static_cast<int64_t>(fh.x2) - fh.x1;
    const int64_t segment_y = static_cast<int64_t>(fh.y2) - fh.y1;
    const int64_t denominator = std::llabs(dx * segment_y - dy * segment_x);
    if (denominator == 0) {
      continue;
    }
    const int64_t numerator = std::llabs(
        static_cast<int64_t>(fh.x1) * fh.y2 + y0 * segment_x -
        x0 * segment_y - static_cast<int64_t>(fh.y1) * fh.x2);
    if (best_numerator * denominator -
            best_denominator * numerator >
        0) {
      best_numerator = numerator;
      best_denominator = denominator;
      blocked = true;
    }
  }
  if (!blocked) {
    return std::nullopt;
  }
  const double ratio = static_cast<double>(best_numerator) /
                       static_cast<double>(best_denominator);
  return SDL_FPoint{
      static_cast<float>(static_cast<int64_t>(dx * ratio + x0)),
      static_cast<float>(static_cast<int64_t>(dy * ratio + y0)),
  };
}

bool Physic::FallCollideWall(float hspeed, GameFoothold fh,
                             const std::flat_map<int32_t, GameFoothold>& fhs) {
  bool r = false;
  if (fh.k.has_value()) {
    return true;
  }
  if (hspeed > 0 && fh.y1 > fh.y2) {
    while (fh.prev != 0) {
      fh = fhs.at(fh.prev);
      if (fh.k.has_value()) {
        return true;
      }
    }
  } else if (hspeed < 0 && fh.y1 < fh.y2) {
    while (fh.next != 0) {
      fh = fhs.at(fh.next);
      if (fh.k.has_value()) {
        return true;
      }
    }
  }
  return r;
}

bool Physic::Fall(SDL_FPoint& pos, float delta_time, float& hspeed,
                  float& vspeed, float vspeed_min, float vspeed_max,
                  std::optional<SDL_FRect> border, bool fall_collide,
                  bool wall_collide, int32_t& current_fh, uint8_t& page,
                  const std::flat_map<int32_t, GameFoothold>& fhs,
                  int32_t fall_fh) {
  // 限速
  vspeed = std::clamp(vspeed, vspeed_min, vspeed_max);

  // 计算新位置
  SDL_FPoint new_pos = pos;
  new_pos.x += hspeed * delta_time;
  new_pos.y += vspeed * delta_time;

  // 边界限制
  if (border.has_value()) {
    new_pos.x = std::clamp(new_pos.x, border->x, border->w);
    new_pos.y = std::clamp(new_pos.y, border->y, border->h);
  }

  // 获取碰撞信息
  auto inter_pos = FallIntersectPos(pos, new_pos, fhs);
  auto range = inter_pos.equal_range(pos.y);
  for (auto it = range.first; it != range.second; ++it) {
    if (!it->second.fh.k.has_value()) {
      continue;
    }
    if (it->second.pos.x == pos.x && it->second.pos.y == pos.y) {
      inter_pos.erase(it);
      break;
    }
  }

  pos = new_pos;

  // 如果不需要碰撞检测或没有碰撞点，直接返回
  if (!fall_collide || inter_pos.empty()) {
    return true;
  }

  // Lambda: 处理墙碰撞
  const auto handle_wall = [&](const GameFoothold& fh,
                               const SDL_FPoint& collide_pos) -> bool {
    if (!wall_collide)
      return false;
    if (FallCollideWall(hspeed, fh, fhs)) {
      pos.x = fh.x1;
      if (hspeed < 0) {
        pos.x += 1.0f;
      } else if (hspeed > 0) {
        pos.x -= 1.0f;
      }
      float low = std::min(fh.y1, fh.y2) + 0.1;
      float high = std::max(fh.y1, fh.y2) - 0.1;
      pos.y = std::clamp(pos.y, low, high);
      hspeed = 0;
      return true;
    }
    return false;
  };

  // Lambda: 处理落地
  const auto handle_landing = [&](const GameFoothold& fh,
                                  const SDL_FPoint& collide_pos) -> bool {
    current_fh = fh.id;
    hspeed /= 2;
    vspeed = 0;
    page = fh.page;
    pos = collide_pos;
    return false;
  };

  // Lambda: 判断是否在斜坡上
  const auto is_on_slope = [&](const GameFoothold& fh,
                               const SDL_FPoint& collide_pos) -> bool {
    if (hspeed == 0) {
      return false;
    }
    if (!fh.k.has_value() || fh.k.value() == 0) {
      return false;
    }
    if (!(fall_fh == fh.prev || fall_fh == fh.id || fall_fh == fh.next)) {
      return false;
    }
    auto dx = collide_pos.x - pos.x;
    auto dy = collide_pos.y - pos.y;
    auto k = dy / dx;
    if (std::signbit(k) == std::signbit(fh.k.value())) {
      return true;
    }
    return false;
  };

  // 下落 (vspeed >= 0)
  if (vspeed >= 0) {
    for (auto it = inter_pos.begin(); it != inter_pos.end(); ++it) {
      const auto& collide_pos = it->second.pos;
      const auto& fh = it->second.fh;

      // 只处理从左到右的立足点
      if (fh.x2 < fh.x1) {
        continue;
      }

      if (fh.k.has_value()) {
        // 落地
        return handle_landing(fh, collide_pos);
      } else {
        // 撞墙
        if (handle_wall(fh, collide_pos)) {
          return true;
        }
      }
    }
  }
  // 上升 (vspeed < 0)
  else {
    for (auto it = inter_pos.rbegin(); it != inter_pos.rend(); ++it) {
      const auto& collide_pos = it->second.pos;
      const auto& fh = it->second.fh;

      if (!fh.k.has_value()) {
        // 撞墙
        if (handle_wall(fh, collide_pos)) {
          return true;
        }
        continue;
      }

      // 有斜率的情况
      if (fh.k.value() != 0) {
        if (is_on_slope(fh, collide_pos)) {
          // 在斜坡上落地
          return handle_landing(fh, collide_pos);
        }
      }

      // 天花板碰撞
      if (fh.x2 < fh.x1 && fh.zmass == 0) {
        if (wall_collide && FallCollideWall(hspeed, fh, fhs)) {
          vspeed = 0;
          pos.y = collide_pos.y;
          return true;
        }
      }
    }
  }

  return true;
}

}  // namespace sdlms
