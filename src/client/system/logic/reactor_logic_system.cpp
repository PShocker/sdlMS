#include "src/client/system/logic/reactor_logic_system.h"

#include "src/client/game/game_reactor.h"
#include "src/client/game_instance/reactor_game_instance.h"
#include "src/client/window/window.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_reactor_instance.h"

#include <wz/Property.h>
#include <wz/Types.h>
#include <wz/Wz.h>

#include <ranges>
#include <string>

namespace sdlms {

bool ReactorLogicSystem::RunAnimate(GameReactor& g_reactor) {
  bool finish = false;
  if (g_reactor.hit) {
    // link 反应堆（info/link）沿链解析到真实模板再读动画。
    auto node = WzResource::LoadLinkReactorNode(g_reactor.id);
    auto state_node =
        node != nullptr ? node->get_child(std::to_string(g_reactor.state))
                        : nullptr;
    if (state_node == nullptr) {
      return true;
    }
    node = state_node->get_child(u"hit");
    if (node == nullptr) {
      // 该状态没有 hit 动画（如木箱的中间状态）：视为动画立即播完，
      // 否则 hit 标志永远清不掉，客户端状态与服务端脱节。
      return true;
    }
    if (node->type == wz::Type::UOL) {
      node = static_cast<wz::Property<wz::WzUOL>*>(node)->get_uol();
    }
    if (node == nullptr) {
      return true;
    }
    auto count = node->children_count();
    auto* layer = node->get_child(std::to_string(g_reactor.ani_index));

    if (layer != nullptr && layer->type == wz::Type::UOL) {
      layer = static_cast<wz::Property<wz::WzUOL>*>(layer)->get_uol();
    }
    if (layer == nullptr) {
      return true;  // 帧数据缺失：直接结束，避免卡在 hit 状态
    }

    int32_t delay = 100;
    auto delay_node = layer->get_child(u"delay");
    if (delay_node != nullptr && delay_node->type == wz::Type::Int) {
      delay = static_cast<wz::Property<int32_t>*>(delay_node)->get();
    }
    g_reactor.ani_time += Window::delta_time_;
    if (g_reactor.ani_time > delay) {
      g_reactor.ani_time = 0;
      g_reactor.ani_index += 1;
      finish = g_reactor.ani_index >= count;
      g_reactor.ani_index = g_reactor.ani_index % count;
    }
  }
  return finish;
}

void ReactorLogicSystem::RunAlpha(GameReactor& g_reactor) {
  if (g_reactor.alpha < 255) {
    int alpha = g_reactor.alpha;
    alpha += Window::delta_time_;
    g_reactor.alpha = std::min(255, alpha);
  }
}

bool ReactorLogicSystem::Run() {
  for (auto& rs : ReactorGameInstance::data_) {
    for (auto& r : rs) {
      RunAlpha(r);
      if (RunAnimate(r)) {
        r.state = ServerReactorInstance::LoadNextState(r.id, r.state);
        r.ani_index = 0;
        r.ani_time = 0;
        r.hit = false;
      }
    }
  }
  return true;
}

}  // namespace sdlms
