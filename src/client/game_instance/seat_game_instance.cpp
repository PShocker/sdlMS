#include "src/client/game_instance/seat_game_instance.h"

#include "src/common/wz/wz_resource.h"

#include <wz/Property.h>

namespace sdlms {

void SeatGameInstance::Load(uint32_t map_id) {
  data_ = {};
  auto map_node = WzResource::LoadMapNode(map_id);
  if (map_node == nullptr) {
    return;
  }
  auto map_seat_node = map_node->get_child(u"seat");
  if (map_seat_node != nullptr) {
    for (auto [key, val] : *map_seat_node->get_children()) {
      auto vec = static_cast<wz::Property<wz::WzVec2D>*>(val[0])->get();
      data_.push_back({static_cast<float>(vec.x), static_cast<float>(vec.y)});
    }
  }
}

}  // namespace sdlms
