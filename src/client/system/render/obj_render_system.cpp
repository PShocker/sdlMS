#include "src/client/system/render/obj_render_system.h"

#include "src/client/game/frame_anim.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/window/window.h"
#include "src/common/wz/wz_resource.h"
#include "src/common/wz/wz_value.h"

#include <SDL3/SDL_render.h>
#include <wz/Property.h>
#include <wz/Wz.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace sdlms {

bool ObjRenderSystem::Render(GameObj& g_obj) {
  if (!g_obj.visible) {
    return true;
  }
  auto* art = WzResource::LoadMapAsset(g_obj.path);
  if (art == nullptr) {
    return false;
  }
  // 资源节点自身是 canvas 时它就是一帧（maplegd animation_resource 的
  // 兜底路径），否则取当前编号帧。
  auto* obj_node = art->type == wz::Type::Canvas
                       ? art
                       : WzGetFrame(art, g_obj.ani_index);
  if (obj_node == nullptr) {
    return false;
  }
  auto* texture = WzResource::LoadTexture(obj_node);
  if (texture == nullptr) {
    return false;
  }
  auto origin = SDL_FPoint{};
  if (auto* origin_node = obj_node->get_child(u"origin");
      origin_node != nullptr && origin_node->type == wz::Type::Vector2D) {
    auto v = static_cast<wz::Property<wz::WzVec2D>*>(origin_node)->get();
    origin = SDL_FPoint{static_cast<float>(v.x), static_cast<float>(v.y)};
  }
  // 帧运动宏的位移作用在绘制位置上（maplegd _apply_motion）。
  // 陷阱的 pos 已经由 TrapLogicSystem 按同一运动宏算好，不能再加一次。
  SDL_FPoint motion{0.0f, 0.0f};
  if (!g_obj.trap) {
    const auto elapsed = Window::dt_time_ >= g_obj.motion_start
                             ? Window::dt_time_ - g_obj.motion_start
                             : 0;
    motion = MotionOffset(g_obj.move.type, g_obj.move.w, g_obj.move.h,
                          g_obj.move.p, elapsed);
  }
  SDL_FRect pos_rect = {
      .x = g_obj.pos.x + motion.x - origin.x,
      .y = g_obj.pos.y + motion.y - origin.y,
      .w = static_cast<float>(texture->w),
      .h = static_cast<float>(texture->h),
  };
  auto& camera = CameraGameInstance::camera_;
  if (SDL_HasRectIntersectionFloat(&pos_rect, &camera)) {
    pos_rect.x -= camera.x;
    pos_rect.y -= camera.y;
    // maplegd MapBlend：art "blend" 1 加色混合，其余正常混合。
    SDL_SetTextureBlendMode(
        texture, g_obj.blending ? SDL_BLENDMODE_ADD : SDL_BLENDMODE_BLEND);
    SDL_SetTextureAlphaMod(texture, g_obj.alpha);
    Window::RenderRotated(texture, nullptr, &pos_rect, 0, nullptr,
                          static_cast<SDL_FlipMode>(g_obj.flip));
    SDL_SetTextureAlphaMod(texture, 255);
    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
  }

  return true;
}

void ObjRenderSystem::RenderClock(SDL_FRect& r) {}

}  // namespace sdlms
