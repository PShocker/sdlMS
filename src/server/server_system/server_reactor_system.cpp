#include "src/server/server_system/server_reactor_system.h"

#include "src/client/window/window.h"
#include "src/common/flatbuffers/server.h"
#include "src/common/response/server_response.h"
#include "src/common/script/reactor/reactor_common.h"
#include "src/common/script/script.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_reactor_instance.h"
#include "src/server/server_instance/server_scene_instance.h"

#include <wz/Property.h>

#include <cstdint>
#include <limits>
#include <utility>

namespace sdlms {

// 永不复活（reactorTime <= 0 的反应堆，如奥比斯大门）。
inline constexpr uint64_t kNeverRevive = std::numeric_limits<uint64_t>::max();

// 普通推进：命中落地（hit_time 到点）且上一次命中动画播完（hit_cd 到点）时，
// 广播当前状态的 hit 动画并推进到下一状态；推进到没有 event 的终态时，
// 这次命中同时就是破碎（掉落 + 复活计时）。
void ServerReactorSystem::RunHit(ServerSceneState& scene,
                                 ServerReactorState& r) {
  if (r.hit_time == 0 || r.hit_time > Window::dt_time_ ||
      r.hit_cd > Window::dt_time_) {
    return;
  }
  auto next_state = ServerReactorInstance::LoadNextState(r.id, r.state);
  if (r.state == next_state) {
    return;  // 无后继状态：破碎逻辑在 RunScript
  }

  fbs::ServerReactorT srt;
  srt.payload = std::make_unique<fbs::ReactorT>();
  srt.payload->reactor_index = r.index;
  srt.payload->state = r.state;
  srt.payload->action = "hit";
  for (auto c : scene.clients) {
    ServerResponse::SendToClient(c, srt);
  }

  // 冷却按“正在播放的旧状态”的 hit 帧长算，再进入下一状态。
  r.hit_cd = ServerReactorInstance::LoadHitCd(r);
  r.state = next_state;
  r.hit_time = 0;

  // 终态没有 event，客户端不会再上报命中，破碎只能在这里结算。
  if (!ServerReactorInstance::HasEvent(r.id, r.state)) {
    RunBroken(r);
  }
}

// 破碎结算：执行 action 脚本（掉落等），随后按地图数据的 reactorTime 排复活，
// <= 0 的不复活。进入终态和终态被脚本/道具推进时共用。
void ServerReactorSystem::RunBroken(ServerReactorState& r) {
  r.revive = r.respawn > 0 ? Window::dt_time_ + r.respawn : kNeverRevive;

  // maplegd: 优先从 ReactorDrop.img 统一掉落（金币 + 道具 + min_items 补齐）。
  // 有 WZ 掉落数据时不再走脚本的硬编码掉落表。
  auto* drop_data = reactor::LoadReactorDrops(r.id);
  if (drop_data != nullptr) {
    reactor::DropReactorLoot(r, r.id);
    return;
  }

  auto script = ServerReactorInstance::LoadScript(r.id);
  if (!script.empty()) {
    const auto& fns = Script::fns();
    // 数据里引用了尚未实现的反应堆脚本时直接跳过，避免 std::out_of_range。
    if (auto it = fns.find(script); it != fns.end()) {
      it->second(&r);
    }
  }
}

// 兜底：当前状态已无后继（如脚本把反应堆直接推到终态）时，命中落地即破碎。
// 正常攻击链路在“推进到终态”的那一次命中的 RunHit 里就结算了。
void ServerReactorSystem::RunScript(ServerSceneState& scene,
                                    ServerReactorState& r) {
  if (r.revive != 0) {
    return;
  }
  if (r.hit_time == 0 || r.hit_time > Window::dt_time_ ||
      r.hit_cd > Window::dt_time_) {
    return;
  }
  auto next_state = ServerReactorInstance::LoadNextState(r.id, r.state);
  if (r.state != next_state) {
    return;  // 还有后继状态：普通推进即可
  }

  r.hit_time = 0;
  RunBroken(r);
}

// 复活：到点后广播 state 0 让客户端渐显重生。
void ServerReactorSystem::RunRevive(ServerSceneState& scene,
                                    ServerReactorState& r) {
  if (r.revive == 0 || r.revive == kNeverRevive) {
    return;
  }
  if (Window::dt_time_ < r.revive) {
    return;
  }

  fbs::ServerReactorT srt;
  srt.payload = std::make_unique<fbs::ReactorT>();
  srt.payload->reactor_index = r.index;
  srt.payload->state = 0;
  srt.payload->action = "revive";
  for (auto c : scene.clients) {
    ServerResponse::SendToClient(c, srt);
  }

  r.revive = 0;
  r.state = 0;
  r.hit_cd = 0;
  r.hit_time = 0;
}

bool ServerReactorSystem::Run() {
  auto& scenes = ServerSceneInstance::scenes_;
  // 广播直接用正在遍历的场景，不按 map_id 回查 scenes_（组队 64 位场景键
  // 落地后回查会错发，回查 operator[] 还会误建空场景）。
  for (auto&& [key, sc] : scenes) {
    if (sc.clients.empty()) {
      continue;
    }
    // 供 q90008 等掉落脚本取当前物理地图 id。
    map_id_ = sc.map_id;
    for (auto& r : sc.reactors) {
      RunHit(sc, r);
      RunScript(sc, r);
      RunRevive(sc, r);
    }
  }

  return true;
}

}  // namespace sdlms
