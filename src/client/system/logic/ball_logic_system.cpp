#include "src/client/system/logic/ball_logic_system.h"

#include "src/client/game_instance/ball_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/window/window.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <wz/Node.h>
#include <wz/Property.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <ranges>

namespace sdlms {


void BallLogicSystem::RunAnimate(GameBall& b) {
  // 攻击弹道贴图可能在 Skill.wz 或 Item.wz，两者都没有时直接跳过动画，
  // 否则下面的 get_child 会解引用空节点直接崩溃（攻击闪退）。
  wz::Node* n = nullptr;
  if (WzResource::skill_ != nullptr) {
    n = WzResource::skill_->find(b.path);
  }
  if (n == nullptr && WzResource::item_ != nullptr) {
    n = WzResource::item_->find(b.path);
  }
  if (n == nullptr) {
    return;
  }
  // 只把数字子节点当帧，避免 rotatePeriod/z 之类混进来算错帧数。
  std::vector<std::u16string> frames;
  for (const auto& [key, value] : n->children) {
    if (!key.empty() && std::ranges::all_of(key, [](char16_t c) {
          return c >= u'0' && c <= u'9';
        })) {
      frames.push_back(key);
    }
  }
  if (frames.empty()) {
    return;
  }
  if (b.ani_index >= frames.size()) {
    b.ani_index = 0;
  }
  auto index = std::to_string(b.ani_index);
  auto* texture_node = n->get_child(index);
  if (texture_node == nullptr) {
    b.ani_index = 0;
    texture_node = n->get_child(std::to_string(b.ani_index));
  }
  int delay = 100;
  if (texture_node != nullptr) {
    if (auto* d = texture_node->get_child(u"delay")) {
      delay = static_cast<wz::Property<int>*>(d)->get();
    }
  }
  // WZ 的 rotatePeriod：该弹道需要绕自身旋转（如 4111004 复仇者的飞镖）。
  // 单位按"毫秒转一圈"处理，与 v95 的 rotatePeriod 语义一致。
  int rotate_period = 0;
  if (auto* rp = n->get_child(u"rotatePeriod");
      rp != nullptr && rp->type == wz::Type::Int) {
    rotate_period = static_cast<wz::Property<int>*>(rp)->get();
  }
  b.ani_time += Window::delta_time_;
  if (b.ani_time >= delay) {
    b.ani_time = 0;
    b.ani_index += 1;
    b.ani_index = b.ani_index % frames.size();
  }
  // 需要自旋的弹道：按 发射后经过的时间 计算当前角度；否则按飞行方向朝向。
  if (rotate_period > 0) {
    const uint64_t start = b.move_start != 0 ? b.move_start : Window::dt_time_;
    const double elapsed = static_cast<double>(Window::dt_time_ - start);
    const double spin = std::fmod(
        elapsed * 360.0 / static_cast<double>(rotate_period), 360.0);
    b.rotate = static_cast<int32_t>(b.flip ? -spin : spin);
    return;
  }
  // 095 的子弹 origin 挂在目标 Vector2D 上，但发射时的始/终点偏移固定。
  // 因此这里用固定的相对弹道，不能在每帧朝怪物当前位置重新瞄准。
  SDL_FPoint from = b.start_offset;
  SDL_FPoint to = b.goal;
  if (!MobGameInstance::data_.contains(b.mob_index)) {
    from = b.start;
    to = b.spawn_goal;
  }

  float dx = to.x - from.x;
  float dy = to.y - from.y;
  float angle = SDL_atan2f(dy, dx) * (180.0f / std::numbers::pi);
  if (dx < 0) {
    angle += 180.0f;
    angle -= (angle > 180.0f) ? 360.0f : 0.0f;
  }
  b.rotate = angle;
  return;
}

SDL_FPoint BallLogicSystem::Move(SDL_FPoint p1, SDL_FPoint p2, int speed) {
  auto step = speed * Window::delta_time_ / 1000.0f;

  float dx = p2.x - p1.x;
  float dy = p2.y - p1.y;
  float length = sqrtf(dx * dx + dy * dy);

  // 如果剩余距离 <= 步长，直接到达终点并停止
  if (length <= step) {
    return p2;
  }

  // 否则正常移动 step 距离
  float norm_x = dx / length;
  float norm_y = dy / length;

  SDL_FPoint result;
  result.x = p1.x + norm_x * step;
  result.y = p1.y + norm_y * step;

  return result;
}

bool BallLogicSystem::RunMove(GameBall& b) {
  auto now = Window::dt_time_;
  if (b.move_start == 0) {
    b.move_start = now;
  }
  if (b.duration == 0) {
    b.duration = 1;
  }

  // 目标存在时整条弹道跟随目标平移；目标消失后保留发射时的绝对弹道。
  SDL_FPoint from = b.start;
  SDL_FPoint to = b.spawn_goal;
  if (MobGameInstance::data_.contains(b.mob_index)) {
    const auto mob_pos = MobGameInstance::data_.at(b.mob_index).mob.pos;
    from = {
        b.start_offset.x + mob_pos.x,
        b.start_offset.y + mob_pos.y,
    };
    to = {
        b.goal.x + mob_pos.x,
        b.goal.y + mob_pos.y,
    };
  }

  const auto elapsed = now - b.move_start;
  const float t =
      std::min(1.0f, static_cast<float>(elapsed) / static_cast<float>(b.duration));
  b.pos = {
      from.x + (to.x - from.x) * t,
      from.y + (to.y - from.y) * t,
  };

  // 到达终点后删除 ball
  return t < 1.0f;
}

bool BallLogicSystem::Run() {
  auto now = Window::dt_time_;
  for (auto& bs : BallGameInstance::data_) {
    // 使用迭代器遍历并安全删除
    for (auto it = bs.begin(); it != bs.end();) {
      if (it->delay >= now) {
        it++;
        continue;
      }

      RunAnimate(*it);
      auto r = RunMove(*it);
      if (!r) {
        it = bs.erase(it);  // erase 返回下一个迭代器
        continue;
      }
      it++;
    }
  }

  return true;
}

}  // namespace sdlms
