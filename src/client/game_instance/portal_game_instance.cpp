#include "src/client/game_instance/portal_game_instance.h"

#include "src/client/game/game_portal.h"
#include "src/common/wz/wz_resource.h"

#include <wz/Property.h>

#include <string>

namespace sdlms {

const static std::u16string pt_list[] = {
    u"sp",  u"ph",  u"pv", u"pc",  u"pg",  u"tp",  u"ps",   u"pgi",
    u"psi", u"pcs", u"ph", u"psh", u"pcj", u"pci", u"pcig", u"pshg"};

std::flat_multimap<std::u16string, GamePortal> PortalGameInstance::Load(
    uint32_t map_id) {
  std::flat_multimap<std::u16string, GamePortal> data;

  auto map_node = WzResource::LoadMapNode(map_id);
  if (map_node == nullptr) {
    return data;
  }
  auto map_portal_node = map_node->get_child(u"portal");
  if (map_portal_node == nullptr) {
    return data;
  }
  for (auto [key, val] : *map_portal_node->get_children()) {
    auto id = std::stoi(std::string{key.begin(), key.end()});
    auto portal_node = val[0];
    auto pt =
        static_cast<wz::Property<int>*>(portal_node->get_child(u"pt"))->get();
    if (!(pt < 0 || pt >= static_cast<int>(sizeof(pt_list) / sizeof(pt_list[0])))) {
      GamePortal g_portal;
      g_portal.pt = pt;
      g_portal.tm =
          static_cast<wz::Property<int>*>(portal_node->get_child(u"tm"))->get();
      g_portal.pn = static_cast<wz::Property<std::u16string>*>(
                        portal_node->get_child(u"pn"))
                        ->get();
      g_portal.tn = static_cast<wz::Property<std::u16string>*>(
                        portal_node->get_child(u"tn"))
                        ->get();
      // 095 脚本门：pt7/pt8 的 script 字段（tm=999999999 时按上触发）。
      if (auto* sc = portal_node->get_child(u"script");
          sc != nullptr && sc->type == wz::Type::String) {
        g_portal.script = static_cast<wz::Property<std::u16string>*>(sc)->get();
      }
      if (auto* hide = portal_node->get_child(u"hideTooltip");
          hide != nullptr && hide->type == wz::Type::Int) {
        g_portal.hide_tooltip =
            static_cast<wz::Property<int32_t>*>(hide)->get() != 0;
      }
      auto x =
          static_cast<wz::Property<int>*>(portal_node->get_child(u"x"))->get();
      auto y =
          static_cast<wz::Property<int>*>(portal_node->get_child(u"y"))->get();
      g_portal.pos = SDL_FPoint{static_cast<float>(x), static_cast<float>(y)};

      // Keep the raw type: 7 means "script portal" for RunPortal. Only the
      // artwork lookup falls back to the type-2 image.
      const int art_pt = g_portal.pt == 7 ? 2 : g_portal.pt;
      g_portal.path = u"MapHelper.img/portal/game/" + pt_list[art_pt];


      g_portal.path2 = u"/default";

      data.emplace(g_portal.pn, g_portal);
    }
  }
  return data;
}

}  // namespace sdlms
