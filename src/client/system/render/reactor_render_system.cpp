#include "src/client/system/render/reactor_render_system.h"

#include "src/client/game/frame_anim.h"
#include "src/client/game/game_reactor.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/window/window.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <wz/Property.h>
#include <wz/Wz.h>

#include <algorithm>
#include <string>

namespace sdlms {

bool ReactorRenderSystem::Render(GameReactor& g_reactor) {
  // link 反应堆（info/link）沿链解析到真实模板再取帧，
  // 让 0000002/0000008 这类复用模板的反应堆也能正常显示。
  auto node = WzResource::LoadLinkReactorNode(g_reactor.id);
  if (node == nullptr) {
    return true;
  }
  if (node->get_child(std::to_string(g_reactor.state))) {
    node = node->get_child(std::to_string(g_reactor.state));
    if (!g_reactor.hit) {
      node = node->get_child(std::to_string(g_reactor.ani_index));
    } else {
      node = node->find("hit/" + std::to_string(g_reactor.ani_index));
    }
    if (node == nullptr) {
      return true;
    }
    if (node->type == wz::Type::UOL) {
      node = static_cast<wz::Property<wz::WzUOL>*>(node)->get_uol();
    }
    auto t = WzResource::LoadTexture(node);
    SDL_FRect pos_rect;
    auto o = WzResource::LoadFpoint(node->get_child(u"origin"));
    pos_rect.x = g_reactor.pos.x - o.x;
    pos_rect.y = g_reactor.pos.y - o.y;
    pos_rect.w = t->w;
    pos_rect.h = t->h;
    auto& camera = CameraGameInstance::camera_;
    if (SDL_HasRectIntersectionFloat(&pos_rect, &camera)) {
      pos_rect.x -= camera.x;
      pos_rect.y -= camera.y;
      // 帧自带的 a0 / a1 渐隐（花、草药的最后一击；maplegd
      // SpriteAnimationPlayer.get_frame_alpha）。贴图透明度还要乘上进场渐显的
      // alpha，忽略 a0 / a1 会让终结帧一直不透明直到被下一状态替换。
      const int32_t delay = WzGetInt(node->get_child(u"delay"), 100);
      const float progress =
          delay > 0 ? std::clamp(static_cast<float>(g_reactor.ani_time) /
                                     static_cast<float>(delay),
                                 0.0f, 1.0f)
                    : 1.0f;
      const int32_t frame_alpha = FrameNodeAlpha(node, progress);
      const int32_t alpha = std::clamp(
          (static_cast<int32_t>(g_reactor.alpha) * frame_alpha + 127) / 255, 0,
          255);
      // The texture comes out of the shared cache, so the fade must not
      // outlive this draw: any path that renders it without setting an alpha
      // would inherit the reactor fade-in value.
      SDL_SetTextureAlphaMod(t, static_cast<uint8_t>(alpha));
      Window::RenderRotated(t, nullptr, &pos_rect, 0,
                               nullptr, (SDL_FlipMode)g_reactor.f);
      SDL_SetTextureAlphaMod(t, 255);
    }
  }
  return true;
}

}  // namespace sdlms
