#include "src/client/system/render/portal_render_system.h"

#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/portal_game_instance.h"
#include "src/client/system/render/npc_render_system.h"
#include "src/client/system/ui/minimap_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <wz/Node.h>
#include <wz/Property.h>

#include <cstdint>
#include <flat_map>
#include <string>

namespace sdlms {

bool PortalRenderSystem::RenderPortal(GamePortal& g_portal) {
  // 095 RestorePortal：只有 case 2/4/7 有可见图层（都画 pv）；
  // pt1 隐形门不渲染，其余类型同样不画。
  if (!(g_portal.pt == 2 || g_portal.pt == 4 || g_portal.pt == 7)) {
    return true;
  }
  if (g_portal.path.empty()) {
    return true;
  }
  auto path = g_portal.path + g_portal.path2;

  auto portal_node = WzResource::map_->find(path);
  auto portal_pos = g_portal.pos;
  wz::Node* texture_node;
  if (portal_node->get_child(u"portalStart")) {
    // 三段式传送门
    auto self_character = CharacterGameInstance::self_;
    auto distance_x = (portal_pos.x - self_character.pos.x);
    auto distance_y = (portal_pos.y - self_character.pos.y);
    auto distance = distance_x * distance_x + distance_y * distance_y;
    if (distance <= 10000) {
      texture_node = portal_node->get_child(u"portalStart");
    } else if (distance <= 22500) {
      texture_node = portal_node->get_child(u"portalExit");
    } else {
      return false;
    }
  } else {
    texture_node = portal_node;
  }
  auto index =
      std::to_string(g_portal.ani_index % texture_node->children_count());
  texture_node = texture_node->get_child(index);
  auto texture = WzResource::LoadTexture(texture_node);
  auto v = static_cast<wz::Property<wz::WzVec2D>*>(
               texture_node->get_child(u"origin"))
               ->get();
  auto origin = SDL_FPoint{static_cast<float>(v.x), static_cast<float>(v.y)};

  SDL_FRect pos_rect = {
      .x = portal_pos.x - origin.x,
      .y = portal_pos.y - origin.y,
      .w = static_cast<float>(texture->w),
      .h = static_cast<float>(texture->h),
  };
  auto& camera = CameraGameInstance::camera_;
  if (SDL_HasRectIntersectionFloat(&pos_rect, &camera)) {
    pos_rect.x -= camera.x;
    pos_rect.y -= camera.y;
    SDL_RenderTexture(Window::renderer_, texture, nullptr, &pos_rect);
  }
  return true;
}

void PortalRenderSystem::RenderNametag(GamePortal& g_portal) {
  if (g_portal.tm == SceneSystemInstance::map_id_) {
    return;
  }
  if (g_portal.tm == 999999999) {
    return;
  }
  auto name = MinimapUiSystem::LoadMapName(g_portal.tm).map_name;
  NpcRenderSystem::RenderNametag(name, {g_portal.pos.x, g_portal.pos.y + 4});
}

bool PortalRenderSystem::Render(GamePortal& g_portal) {
  RenderPortal(g_portal);
  RenderNametag(g_portal);
  return true;
}

}  // namespace sdlms
