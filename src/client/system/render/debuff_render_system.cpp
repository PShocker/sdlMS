#include "src/client/system/render/debuff_render_system.h"

#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/trap_game_instance.h"
#include "src/client/system/logic/mob_logic_system.h"
#include "src/client/window/window.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <wz/Node.h>

#include <string>

namespace sdlms {

void DebuffRenderSystem::Render(GameDebuff::DebuffType type, SDL_FPoint pos) {
  wz::Node* n;
  switch (type) {
    case GameDebuff::DebuffType::kDizz: {
      // 新资源里这张图的条目名是 Attacktype.img（小写 t）。
      // 帧在 level/<n>/mob 下；直接取 level/1 会在 get_child(index) 得到空指针。
      static auto node =
          WzResource::skill_->find(u"Attacktype.img/1001/level/1/mob");
      n = node;
      break;
    }
    case GameDebuff::DebuffType::kSlow: {
      static auto root = WzResource::skill_->find(u"210.img/skill/2101002/mob");
      if (root == nullptr) {
        return;
      }
      constexpr uint32_t kFrameCount = 5;
      constexpr uint64_t kFrameMs = 100;
      const uint32_t index =
          static_cast<uint32_t>((Window::dt_now_ / kFrameMs) % kFrameCount);
      auto* frame = root->get_child(std::to_string(index));
      if (frame == nullptr) {
        return;
      }
      auto* texture = WzResource::LoadTexture(frame);
      auto origin = WzResource::LoadFpoint(frame->get_child(u"origin"));
      SDL_FRect rect = {
          .x = pos.x - origin.x,
          .y = pos.y - origin.y,
          .w = static_cast<float>(texture->w),
          .h = static_cast<float>(texture->h),
      };
      auto& camera = CameraGameInstance::camera_;
      if (SDL_HasRectIntersectionFloat(&rect, &camera)) {
        rect.x -= camera.x;
        rect.y -= camera.y;
        Window::Render(texture, nullptr, &rect);
      }
      return;
    }
    case GameDebuff::DebuffType::kDisorder: {
      // Disorder 使用技能自带的 mob 动画，循环播放。
      static auto root = WzResource::skill_->find(u"400.img/skill/4001000/mob");
      if (root == nullptr) {
        return;
      }
      constexpr uint32_t kFrameCount = 10;
      constexpr uint64_t kFrameMs = 100;
      const uint32_t index =
          static_cast<uint32_t>((Window::dt_now_ / kFrameMs) % kFrameCount);
      auto* frame = root->get_child(std::to_string(index));
      if (frame == nullptr) {
        return;
      }
      auto* texture = WzResource::LoadTexture(frame);
      auto origin = WzResource::LoadFpoint(frame->get_child(u"origin"));
      SDL_FRect rect = {
          .x = pos.x - origin.x,
          .y = pos.y - origin.y,
          .w = static_cast<float>(texture->w),
          .h = static_cast<float>(texture->h),
      };
      auto& camera = CameraGameInstance::camera_;
      if (SDL_HasRectIntersectionFloat(&rect, &camera)) {
        rect.x -= camera.x;
        rect.y -= camera.y;
        Window::Render(texture, nullptr, &rect);
      }
      return;
    }
    case GameDebuff::DebuffType::kThreaten: {
      static auto root = WzResource::skill_->find(u"120.img/skill/1201004/mob");
      if (root == nullptr) {
        return;
      }
      constexpr uint32_t kFrameCount = 8;
      constexpr uint64_t kFrameMs = 100;
      const uint32_t index =
          static_cast<uint32_t>((Window::dt_now_ / kFrameMs) % kFrameCount);
      auto* frame = root->get_child(std::to_string(index));
      if (frame == nullptr) {
        return;
      }
      auto* texture = WzResource::LoadTexture(frame);
      auto origin = WzResource::LoadFpoint(frame->get_child(u"origin"));
      SDL_FRect rect = {
          .x = pos.x - origin.x,
          .y = pos.y - origin.y,
          .w = static_cast<float>(texture->w),
          .h = static_cast<float>(texture->h),
      };
      auto& camera = CameraGameInstance::camera_;
      if (SDL_HasRectIntersectionFloat(&rect, &camera)) {
        rect.x -= camera.x;
        rect.y -= camera.y;
        Window::Render(texture, nullptr, &rect);
      }
      return;
    }
    case GameDebuff::DebuffType::kBurn: {
      static auto root = WzResource::skill_->find(u"210.img/skill/2101003/mob");
      if (root == nullptr) {
        return;
      }
      constexpr uint32_t kFrameCount = 6;
      constexpr uint64_t kFrameMs = 100;
      const uint32_t index =
          static_cast<uint32_t>((Window::dt_now_ / kFrameMs) % kFrameCount);
      auto* frame = root->get_child(std::to_string(index));
      if (frame == nullptr) {
        return;
      }
      auto* texture = WzResource::LoadTexture(frame);
      auto origin = WzResource::LoadFpoint(frame->get_child(u"origin"));
      SDL_FRect rect = {
          .x = pos.x - origin.x,
          .y = pos.y - origin.y,
          .w = static_cast<float>(texture->w),
          .h = static_cast<float>(texture->h),
      };
      auto& camera = CameraGameInstance::camera_;
      if (SDL_HasRectIntersectionFloat(&rect, &camera)) {
        rect.x -= camera.x;
        rect.y -= camera.y;
        Window::Render(texture, nullptr, &rect);
      }
      return;
    }
    case GameDebuff::DebuffType::kPoison: {
      static auto root = WzResource::skill_->find(u"210.img/skill/2101004/mob");
      if (root == nullptr) {
        return;
      }
      constexpr uint32_t kFrameCount = 5;
      constexpr uint64_t kFrameMs = 100;
      const uint32_t index =
          static_cast<uint32_t>((Window::dt_now_ / kFrameMs) % kFrameCount);
      auto* frame = root->get_child(std::to_string(index));
      if (frame == nullptr) {
        return;
      }
      auto* texture = WzResource::LoadTexture(frame);
      auto origin = WzResource::LoadFpoint(frame->get_child(u"origin"));
      SDL_FRect rect = {
          .x = pos.x - origin.x,
          .y = pos.y - origin.y,
          .w = static_cast<float>(texture->w),
          .h = static_cast<float>(texture->h),
      };
      auto& camera = CameraGameInstance::camera_;
      if (SDL_HasRectIntersectionFloat(&rect, &camera)) {
        rect.x -= camera.x;
        rect.y -= camera.y;
        Window::Render(texture, nullptr, &rect);
      }
      return;
    }
    default: {
      return;
    }
  }
  if (n == nullptr) {
    return;
  }
  auto delays = TrapGameInstance::LoadAnimateDelays(n);
  auto data = TrapGameInstance::LoadAnimateIndex(delays);
  auto index = data.index;
  n = n->get_child(std::to_string(index));
  if (n == nullptr) {
    return;
  }
  auto t = WzResource::LoadTexture(n);
  if (t == nullptr) {
    return;
  }
  auto origin = WzResource::LoadFpoint(n->get_child(u"origin"));
  SDL_FRect pos_rect = {
      .x = pos.x - origin.x,
      .y = pos.y - origin.y,
      .w = static_cast<float>(t->w),
      .h = static_cast<float>(t->h),
  };
  auto& camera = CameraGameInstance::camera_;
  if (SDL_HasRectIntersectionFloat(&pos_rect, &camera)) {
    pos_rect.x -= camera.x;
    pos_rect.y -= camera.y;
    Window::Render(t, nullptr, &pos_rect);
  }
}

void DebuffRenderSystem::RenderCharacter(GameCharacter& character) {
  for (auto k : character.debuffs | std::views::keys) {
    Render(k, character.pos);
  }
}

void DebuffRenderSystem::RenderMob(GameMob& mob) {
  for (auto k : mob.debuffs | std::views::keys) {
    SDL_FPoint pos = mob.pos;
    if (k == GameDebuff::DebuffType::kDizz ||
        k == GameDebuff::DebuffType::kThreaten ||
        k == GameDebuff::DebuffType::kSlow ||
        k == GameDebuff::DebuffType::kPoison ||
        k == GameDebuff::DebuffType::kBurn) {
      if (auto head = MobLogicSystem::LoadHead(mob); head.has_value()) {
        pos.x += head->x;
        pos.y += head->y;
      }
    }
    Render(k, pos);
  }
}

}  // namespace sdlms
