#pragma once

#include "src/server/server/server_reactor.h"
#include "src/server/server/server_scene.h"

namespace sdlms {

class ServerReactorSystem {
 private:
  static void RunScript(ServerSceneState& scene, ServerReactorState& r);
  static void RunRevive(ServerSceneState& scene, ServerReactorState& r);
  static void RunHit(ServerSceneState& scene, ServerReactorState& r);
  // 破碎结算：执行 action 脚本（掉落）并按地图的 reactorTime 排复活。
  static void RunBroken(ServerReactorState& r);

 public:
  static inline uint32_t map_id_ = 0;

  static bool Run();
};

}  // namespace sdlms
