#include "src/client/game_instance/reactor_game_instance.h"

#include "src/client/game/game_reactor.h"
#include "src/client/game_instance/foothold_game_instance.h"
#include "src/client/window/window.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <wz/Property.h>
#include <wz/Types.h>

#include <cstdint>
#include <string>

namespace sdlms {

uint8_t ReactorGameInstance::LoadReactorLayer(SDL_FPoint pos) {
  for (const auto& [key, val] : FootholdGameInstance::data_) {
    if (val.l <= pos.x && val.r >= pos.x && pos.y >= val.t && pos.y <= val.b) {
      return val.page;
    }
  }
  return 0;
}

void ReactorGameInstance::Load(uint32_t map_id) {
  data_ = {};

  auto map_node = WzResource::LoadMapNode(map_id);
  if (map_node == nullptr) {
    return;
  }
  auto map_reactor_node = map_node->get_child(u"reactor");
  if (map_reactor_node != nullptr) {
    uint8_t index = 0;
    for (auto [key, val] : *map_reactor_node->get_children()) {
      auto reactor_node = val.empty() ? nullptr : val[0];
      auto* id_node =
          reactor_node != nullptr ? reactor_node->get_child(u"id") : nullptr;
      auto* x_node =
          reactor_node != nullptr ? reactor_node->get_child(u"x") : nullptr;
      auto* y_node =
          reactor_node != nullptr ? reactor_node->get_child(u"y") : nullptr;
      // id/x/y 缺失的坏数据直接跳过，与服务端 ServerReactorInstance::LoadReactor
      // 保持同样的跳过规则，否则两端 reactor_index 会错位。
      if (id_node == nullptr || id_node->type != wz::Type::String ||
          x_node == nullptr || x_node->type != wz::Type::Int ||
          y_node == nullptr || y_node->type != wz::Type::Int) {
        continue;
      }
      GameReactor g_reactor;
      g_reactor.enter_time = Window::dt_now_;
      g_reactor.id = static_cast<wz::Property<std::u16string>*>(id_node)->get();
      g_reactor.index = index;
      auto x = static_cast<wz::Property<int>*>(x_node)->get();
      auto y = static_cast<wz::Property<int>*>(y_node)->get();
      g_reactor.pos = SDL_FPoint{static_cast<float>(x), static_cast<float>(y)};
      g_reactor.ani_index = 0;
      g_reactor.ani_time = 0;

      auto* f_node = reactor_node->get_child(u"f");
      g_reactor.f =
          f_node != nullptr && f_node->type == wz::Type::Int
              ? static_cast<wz::Property<int>*>(f_node)->get() != 0
              : false;
      auto layer = LoadReactorLayer(g_reactor.pos);

      ReactorGameInstance::data_[layer].emplace_back(g_reactor);
      index++;
    }
  }
}

}  // namespace sdlms
