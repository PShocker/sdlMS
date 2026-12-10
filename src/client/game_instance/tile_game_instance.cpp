#include "src/client/game_instance/tile_game_instance.h"

#include "src/client/game/game_tile.h"
#include "src/common/wz/wz_resource.h"

#include <wz/Property.h>

#include <string>

namespace sdlms {

void TileGameInstance::Load(wz::Node* image) {
  data_ = {};
  if (image == nullptr) {
    return;
  }
  auto map_node = image;
  uint8_t map_layer = 0;
  for (auto i : {u"0", u"1", u"2", u"3", u"4", u"5", u"6", u"7"}) {
    auto layer_node = map_node->get_child(i);
    auto ts_node = layer_node->get_child(u"info")->get_child(u"tS");
    if (ts_node == nullptr) {
      map_layer++;
      continue;
    }
    auto ts = static_cast<wz::Property<std::u16string>*>(ts_node)->get();
    for (auto [key, val] : *layer_node->get_child(u"tile")->get_children()) {
      GameTile g_tile;
      auto tile_node = val[0];

      auto u =
          static_cast<wz::Property<std::u16string>*>(tile_node->get_child(u"u"))
              ->get();
      auto no =
          static_cast<wz::Property<int>*>(tile_node->get_child(u"no"))->get();
      auto x =
          static_cast<wz::Property<int>*>(tile_node->get_child(u"x"))->get();
      auto y =
          static_cast<wz::Property<int>*>(tile_node->get_child(u"y"))->get();

      g_tile.pos = SDL_FPoint{static_cast<float>(x), static_cast<float>(y)};

      auto no2 = std::to_string(no);
      auto no3 = std::u16string{no2.begin(), no2.end()};

      g_tile.path = u"Tile/" + ts + u".img/" + u + u"/" + no3;

      auto zm =
          static_cast<wz::Property<int>*>(tile_node->get_child(u"zM"))->get();

      auto load_z = std::stoi(std::string{key.begin(), key.end()});
      auto frame_node = WzResource::LoadMapAsset(g_tile.path);
      if (frame_node == nullptr) {
        // 本地没有这块地砖的帧（地图引用了本端不存在的 tS）：跳过。
        continue;
      }
      auto frame_z =
          static_cast<wz::Property<int>*>(frame_node->get_child(u"z"))->get();

      g_tile.z = frame_z * 100000 + load_z * 10 + zm;

      TileGameInstance::data_[map_layer].emplace(g_tile.z, g_tile);
    }
    map_layer++;
  }
}

void TileGameInstance::Load(uint32_t map_id) {
  auto map_node = WzResource::LoadMapNode(map_id);
  if (map_node == nullptr) {
    return;
  }
  Load(map_node);
}

}  // namespace sdlms
