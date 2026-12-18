#include "src/server/server_instance/server_reactor_instance.h"

#include "src/client/game/game_reactor.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/effect_game_instance.h"
#include "src/client/game_instance/reactor_game_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/server.h"
#include "src/common/response/server_response.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_client_instance.h"
#include "src/server/server_instance/server_drop_instance.h"
#include "src/server/server_instance/server_scene_instance.h"

#include <SDL3/SDL_rect.h>
#include <wz/Property.h>
#include <wz/Types.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace sdlms {

void ServerReactorInstance::LoadReactor(ServerSceneState& scene) {
  std::vector<ServerReactorState> data;
  auto map_id = scene.map_id;
  auto map_node = WzResource::LoadMapNode(map_id);
  if (map_node == nullptr) {
    return;
  }

  auto map_reactor_node = map_node->get_child(u"reactor");
  if (map_reactor_node != nullptr) {
    int i = 0;
    for (auto [key, val] : *map_reactor_node->get_children()) {
      auto reactor_node = val.empty() ? nullptr : val[0];
      auto* id_node =
          reactor_node != nullptr ? reactor_node->get_child(u"id") : nullptr;
      auto* x_node =
          reactor_node != nullptr ? reactor_node->get_child(u"x") : nullptr;
      auto* y_node =
          reactor_node != nullptr ? reactor_node->get_child(u"y") : nullptr;
      // id/x/y 缺失的坏数据直接跳过，与客户端 ReactorGameInstance::Load 保持
      // 同样的跳过规则，否则两端 reactor_index 会错位。
      if (id_node == nullptr || id_node->type != wz::Type::String ||
          x_node == nullptr || x_node->type != wz::Type::Int ||
          y_node == nullptr || y_node->type != wz::Type::Int) {
        continue;
      }
      ServerReactorState reactor;
      reactor.id = static_cast<wz::Property<std::u16string>*>(id_node)->get();
      // 095 reactorTime 为秒（HeavenMS setDelay(reactorTime * 1000)），
      // <= 0 表示破碎后不复活（如奥比斯大门 020001075 的 -1）。
      if (auto* t = reactor_node->get_child(u"reactorTime");
          t != nullptr && t->type == wz::Type::Int) {
        auto seconds = static_cast<wz::Property<int32_t>*>(t)->get();
        reactor.respawn =
            seconds > 0 ? static_cast<uint64_t>(seconds) * 1000 : 0;
      }
      auto x = static_cast<wz::Property<int32_t>*>(x_node)->get();
      auto y = static_cast<wz::Property<int32_t>*>(y_node)->get();
      reactor.pos = SDL_FPoint{static_cast<float>(x), static_cast<float>(y)};
      reactor.index = i;
      reactor.state = 0;
      data.emplace_back(reactor);
      i++;
    }
  }
  scene.reactors = data;
}

int ServerReactorInstance::LoadNextState(const std::u16string& id,
                                         uint8_t state) {
  // link 反应堆（info/link，如 0000002/0000008 复用 0000001）沿链解析到
  // 真实模板后再读状态机；任何一层缺数据都按“无后继状态”处理。
  auto node = WzResource::LoadLinkReactorNode(id);
  if (node == nullptr) {
    return state;
  }
  auto state_node = node->get_child(std::to_string(state));
  if (state_node == nullptr) {
    return state;
  }
  auto event = state_node->get_child(u"event");
  if (event != nullptr) {
    auto next = event->find(u"0/state");
    if (next != nullptr && next->type == wz::Type::Int) {
      return static_cast<wz::Property<int32_t>*>(next)->get();
    }
  }
  return state;
}

bool ServerReactorInstance::HasEvent(const std::u16string& id, uint8_t state) {
  auto node = WzResource::LoadLinkReactorNode(id);
  if (node == nullptr) {
    return false;
  }
  auto state_node = node->get_child(std::to_string(state));
  return state_node != nullptr && state_node->get_child(u"event") != nullptr;
}

std::u16string ServerReactorInstance::LoadScript(const std::u16string& id) {
  // action 挂在摆放的反应堆自己的 img 上（link 型反应堆会覆盖基模板的值，
  // 如 0000002 的 sBoxItem1），这里不沿 link 链走。
  std::u16string r;
  auto node = WzResource::reactor_->find(id + u".img");
  if (node == nullptr) {
    return r;
  }
  auto action = node->get_child(u"action");
  if (action != nullptr && action->type == wz::Type::String) {
    r = static_cast<wz::Property<std::u16string>*>(action)->get();
  }
  return r;
}

uint64_t ServerReactorInstance::LoadHitCd(ServerReactorState& r) {
  auto res = Window::dt_time_;
  auto node = WzResource::LoadLinkReactorNode(r.id);
  if (node == nullptr) {
    return res;
  }
  auto state_node = node->get_child(std::to_string(r.state));
  if (state_node == nullptr) {
    return res;
  }
  auto hit = state_node->get_child(u"hit");
  // 后续状态的 hit 是 UOL（如木箱 1~3 指向 ../0/hit），先解析再读帧延时；
  // 否则这些状态的冷却加起来是 0，上一段命中动画没播完就能再次命中。
  if (hit != nullptr && hit->type == wz::Type::UOL) {
    hit = static_cast<wz::Property<wz::WzUOL>*>(hit)->get_uol();
  }
  if (hit != nullptr) {
    for (auto [k, v] : *hit->get_children()) {
      if (v.empty() || v[0] == nullptr) {
        continue;
      }
      auto* delay_node = v[0]->get_child(u"delay");
      if (delay_node != nullptr && delay_node->type == wz::Type::Int) {
        res += static_cast<wz::Property<int32_t>*>(delay_node)->get();
      }
    }
  }
  return res;
}

void ServerReactorInstance::HandleReactor(uint64_t client_id,
                                          fbs::ClientReactorT& r) {
  if (r.payload == nullptr) {
    return;
  }
  if (!ServerClientInstance::clients_.contains(client_id)) {
    return;
  }
  // find 而不是 at/operator[]：坏包不得误建空场景或抛异常。
  auto scene_it = ServerSceneInstance::scenes_.find(r.map_id);
  if (scene_it == ServerSceneInstance::scenes_.end()) {
    return;
  }
  auto& scene = scene_it->second;
  if (r.payload->reactor_index >= scene.reactors.size()) {
    return;
  }
  auto& reactor = scene.reactors[r.payload->reactor_index];
  if (reactor.revive != 0) {
    return;  // 已破碎
  }
  // 095 hitReactor 的 hitLock：动画播放中（hit_cd 未过）或已有命中待结算
  // 时直接丢弃，不排队。
  if (reactor.hit_time != 0 || Window::dt_time_ < reactor.hit_cd) {
    return;
  }
  // 协议里的 delay 和攻击/技能包同一约定：是“命中落地”的绝对时间戳
  // （客户端 AfterimageGameInstance::LoadBeatTime 返回 now + 出手帧延时）。
  // 不能再加一次 Window::dt_time_，否则落地时间被推到约两倍运行时长之后，
  // RunHit 永远等不到，木箱就完全没反应。
  reactor.hit_time = std::max(Window::dt_time_, r.payload->delay);
  return;
}

void ServerReactorInstance::HandleSReactor(const fbs::ReactorT& r) {
  GameReactor* reactor = nullptr;
  for (auto& rs : ReactorGameInstance::data_) {
    for (auto& gr : rs) {
      if (gr.index == r.reactor_index) {
        reactor = &gr;
        break;
      }
    }
  }
  if (reactor == nullptr) {
    return;
  }
  reactor->state = r.state;
  reactor->ani_index = 0;
  reactor->ani_time = 0;
  if (r.action == "hit") {
    reactor->hit = true;
    auto tmp_state = std::to_string(r.state);
    std::u16string tmp_state2{tmp_state.begin(), tmp_state.end()};

    auto view = reactor->id |
                std::views::drop_while([](char16_t c) { return c == u'0'; });
    std::u16string r(view.begin(), view.end());

    std::u16string path = u"Reactor.img/" + r + u"/" + tmp_state2 + u"/Hit";
    AudioGameInstance::PlayNow(path);
  } else if (r.action == "revive") {
    // Reviving restarts the enter fade (maplegd fades a reactor in over 800 ms).
    reactor->alpha = 0;
    reactor->enter_time = Window::dt_now_;
    reactor->hit = false;
  }
  return;
}

void ServerReactorInstance::HandleServerReactor(uint64_t client_id,
                                                fbs::ServerReactorT& r) {
  HandleSReactor(*r.payload);
  return;
}

void ServerReactorInstance::HandleServerReactorDrop(
    fbs::ServerReactorDropT& r) {
  // Drop
  for (const auto& dt : r.payload) {
    ServerDropInstance::HandleServerDt(*dt);
  }
}

}  // namespace sdlms
