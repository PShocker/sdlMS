#include "src/client/game_instance/obj_game_instance.h"

#include "src/client/game/game_obj.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <wz/Property.h>
#include <wz/Wz.h>

#include <cstdint>
#include <string>

namespace sdlms {

void ObjGameInstance::Load(wz::Node* image) {
  data_ = {};
  if (image == nullptr) {
    return;
  }
  auto map_node = image;
  uint8_t map_layer = 0;
  for (auto i : {u"0", u"1", u"2", u"3", u"4", u"5", u"6", u"7"}) {
    auto layer_node = map_node->get_child(i);
    auto* obj_layer =
        layer_node != nullptr ? layer_node->get_child(u"obj") : nullptr;
    if (obj_layer == nullptr) {
      map_layer++;
      continue;  // 该层没有物件段
    }
    for (auto [key, val] : *obj_layer->get_children()) {
      GameObj g_obj;
      auto obj_node = val[0];
      auto os_node =
          static_cast<wz::Property<std::u16string>*>(obj_node->get_child(u"oS"))
              ->get();
      if (os_node == u"obj_trap") {
        continue;
      }
      auto l0 =
          static_cast<wz::Property<std::u16string>*>(obj_node->get_child(u"l0"))
              ->get();
      auto l1 =
          static_cast<wz::Property<std::u16string>*>(obj_node->get_child(u"l1"))
              ->get();
      auto l2 =
          static_cast<wz::Property<std::u16string>*>(obj_node->get_child(u"l2"))
              ->get();
      g_obj.path = u"Obj/" + os_node + u".img/" + l0 + u"/" + l1 + u"/" + l2;

      auto x =
          static_cast<wz::Property<int>*>(obj_node->get_child(u"x"))->get();
      auto y =
          static_cast<wz::Property<int>*>(obj_node->get_child(u"y"))->get();
      auto z =
          static_cast<wz::Property<int>*>(obj_node->get_child(u"z"))->get();

      g_obj.pos = SDL_FPoint{static_cast<float>(x), static_cast<float>(y)};

      auto flip =
          static_cast<wz::Property<int>*>(obj_node->get_child(u"f"))->get();

      g_obj.flip = flip;

      auto load_z = std::stoi(std::string{key.begin(), key.end()});

      g_obj.z = z * 100000 + load_z * 10;

      obj_node = WzResource::LoadMapAsset(g_obj.path);
      if (obj_node == nullptr) {
        // sdlMS.wz 和 Map.wz 都没有这套 obj 资源：跳过该物件，
        // 以前会直接解空指针闪退。
        continue;
      }
      uint8_t canvas_count = 0;
      for (auto [k, v] : *obj_node->get_children()) {
        if (v[0]->type == wz::Type::UOL) {
          v[0] = static_cast<wz::Property<wz::WzUOL>*>(v[0])->get_uol();
        }
        if (v[0]->type == wz::Type::Canvas) {
          canvas_count++;
        }
      }
      g_obj.ani_count = canvas_count;

      data_[map_layer].emplace(g_obj.z, g_obj);
    }
    map_layer++;
  }
}

void ObjGameInstance::Load(uint32_t map_id) {
  auto map_node = WzResource::LoadMapNode(map_id);
  if (map_node == nullptr) {
    return;
  }
  Load(map_node);
}

}  // namespace sdlms
