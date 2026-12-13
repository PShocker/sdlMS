#include "src/client/game_instance/tile_game_instance.h"

#include "src/client/game/game_tile.h"
#include "src/common/wz/wz_resource.h"
#include "src/common/wz/wz_value.h"

#include <wz/Property.h>

#include <algorithm>
#include <cstdint>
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
    auto* info_node =
        layer_node != nullptr ? layer_node->get_child(u"info") : nullptr;
    auto ts_node =
        info_node != nullptr ? info_node->get_child(u"tS") : nullptr;
    if (ts_node == nullptr || layer_node->get_child(u"tile") == nullptr) {
      map_layer++;
      continue;
    }
    auto ts = WzGetString(ts_node).value_or(std::u16string{});
    if (ts.empty()) {
      map_layer++;
      continue;
    }
    for (auto [key, val] : *layer_node->get_child(u"tile")->get_children()) {
      GameTile g_tile;
      auto* tile_node = val[0];
      if (tile_node == nullptr) {
        continue;
      }
      auto u =
          WzGetString(tile_node->get_child(u"u")).value_or(std::u16string{});
      if (u.empty()) {
        continue;
      }
      auto no = WzGetInt(tile_node->get_child(u"no"), 0);
      auto x = WzGetInt(tile_node->get_child(u"x"), 0);
      auto y = WzGetInt(tile_node->get_child(u"y"), 0);

      g_tile.pos = SDL_FPoint{static_cast<float>(x), static_cast<float>(y)};

      auto no2 = std::to_string(no);
      auto no3 = std::u16string{no2.begin(), no2.end()};
      g_tile.path = u"Tile/" + ts + u".img/" + u + u"/" + no3;

      auto zm = WzGetInt(tile_node->get_child(u"zM"), 0);

      auto load_z = std::stoi(std::string{key.begin(), key.end()});
      auto* frame_node = WzResource::LoadMapAsset(g_tile.path);
      if (frame_node == nullptr) {
        // 本地没有这块地砖的帧（地图引用了本端不存在的 tS）：跳过。
        continue;
      }
      auto frame_z = WzGetInt(frame_node->get_child(u"z"), 0);

      // maplegd 的绘制顺序：canvas z − 10·zM（map-rendering.md 13，
      // v83 0x63A5C4 的 30000·page + 17990 + z − 10·zM），同序按地图里
      // 的摆放顺序。以前是 z·100000 + 顺序·10 + zM，zM 越大反而画得越前，
      // 和平铺/遮挡关系相反。
      g_tile.z = static_cast<int64_t>(frame_z - 10 * zm) * 100000 + load_z;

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
