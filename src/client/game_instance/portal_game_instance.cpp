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
  auto map_portal_node = map_node->get_child(u"portal");
  for (auto [key, val] : *map_portal_node->get_children()) {
    auto id = std::stoi(std::string{key.begin(), key.end()});
    auto portal_node = val[0];
    auto pt =
        static_cast<wz::Property<int>*>(portal_node->get_child(u"pt"))->get();
    if (!(pt < 0 || pt >= sizeof(pt_list))) {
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
      auto x =
          static_cast<wz::Property<int>*>(portal_node->get_child(u"x"))->get();
      auto y =
          static_cast<wz::Property<int>*>(portal_node->get_child(u"y"))->get();
      g_portal.pos = SDL_FPoint{static_cast<float>(x), static_cast<float>(y)};

      // 095 RestorePortal 只有 case 2/4/7 创建可见图层（三者都用 pv）；
      // pt1 及其余类型不渲染（真隐形）。ph/psh 素材留给 pt10/11 的
      // "靠近显形"（FindPortal_Hidden，暂未实现）。
      if (g_portal.pt == 2 || g_portal.pt == 4 || g_portal.pt == 7) {
        g_portal.path = u"MapHelper.img/portal/game/pv";
      } else {
        g_portal.path = u"";
      }

      g_portal.path2 = u"/default";

      data.emplace(g_portal.pn, g_portal);
    }
  }
  return data;
}

}  // namespace sdlms
