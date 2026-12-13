#include "src/client/system/render/tile_render_system.h"

#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/window/window.h"
#include "src/common/wz/wz_resource.h"
#include "src/common/wz/wz_value.h"

#include <wz/Property.h>

namespace sdlms {

bool TileRenderSystem::Render(GameTile& g_tile) {
  auto* tile_node = WzResource::LoadMapAsset(g_tile.path);
  if (tile_node == nullptr) {
    return false;
  }
  auto* texture = WzResource::LoadTexture(tile_node);
  if (texture == nullptr) {
    return false;
  }
  auto origin = SDL_FPoint{};
  // 地砖的 origin 可能挂在 UOL 目标节点上。
  auto* real = WzResolveFrame(tile_node);
  if (auto* origin_node =
          real != nullptr ? real->get_child(u"origin") : nullptr;
      origin_node != nullptr && origin_node->type == wz::Type::Vector2D) {
    auto v = static_cast<wz::Property<wz::WzVec2D>*>(origin_node)->get();
    origin = SDL_FPoint{static_cast<float>(v.x), static_cast<float>(v.y)};
  }
  SDL_FRect pos_rect = {
      .x = g_tile.pos.x - origin.x,
      .y = g_tile.pos.y - origin.y,
      .w = static_cast<float>(texture->w),
      .h = static_cast<float>(texture->h),
  };
  auto& camera = CameraGameInstance::camera_;
  if (SDL_HasRectIntersectionFloat(&pos_rect, &camera)) {
    pos_rect.x -= camera.x;
    pos_rect.y -= camera.y;
    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
    SDL_SetTextureAlphaMod(texture, g_tile.alpha);
    Window::Render(texture, nullptr, &pos_rect);
    SDL_SetTextureAlphaMod(texture, 255);
  }
  return true;
}

}  // namespace sdlms
