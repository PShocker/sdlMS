#include "src/server/server_system/server_drop_system.h"

#include "src/client/window/window.h"
#include "src/common/flatbuffers/server.h"
#include "src/server/server_instance/server_drop_instance.h"
#include "src/server/server_instance/server_scene_instance.h"
#include "src/server/server_system/server_reliable_system.h"

#include <memory>
#include <vector>

namespace sdlms {

void ServerDropSystem::RunFade() {
  fbs::ServerDropFadeT sdf;
  auto& scene = ServerSceneInstance::scenes_;
  for (auto&& [map_id, sc] : scene) {
    sdf.drop_ids.clear();
    for (auto&& [random_id, dt] : sc.drops) {
      if (dt.destroy <= Window::dt_now_) {
        sdf.drop_ids.push_back(dt.dt.random_id);
      }
    }
    if (!sdf.drop_ids.empty()) {
      std::vector<uint64_t> client_ids(sc.clients.begin(), sc.clients.end());
      // 掉落消失是一次性结论：丢了别人就会一直看见它在地上。可靠投递。
      ServerReliableSystem::Publish(ServerReliableSystem::kDropFade, map_id,
                                    sdf.drop_ids.front(), 0, sdf, client_ids);
    }
  }
  return;
}

void ServerDropSystem::RunDestroy() {
  auto& scene = ServerSceneInstance::scenes_;
  for (auto&& [map_id, sc] : scene) {
    std::erase_if(sc.drops, [](const auto& pair) {
      const auto& [id, drop] = pair;
      return drop.destroy <= Window::dt_now_;
    });
  }
}

void ServerDropSystem::RunDelayDrops() {
  auto& scene = ServerSceneInstance::scenes_;
  for (auto&& [map_id, sc] : scene) {
    auto& delay_drops = sc.delay_drops;
    for (auto [k, v] : delay_drops) {
      if (k <= Window::dt_time_) {
        fbs::ServerCreateDropT scd;
        for (auto dt : v) {
          sc.drops.emplace(dt.dt.random_id, dt);
          scd.payload.emplace_back(std::make_unique<fbs::DropT>(dt.dt));
        }
        if (scd.payload.empty()) {
          continue;
        }
        std::vector<uint64_t> client_ids(sc.clients.begin(), sc.clients.end());
        // 掉落出现同样是一次性结论，可靠投递。
        ServerReliableSystem::Publish(ServerReliableSystem::kCreateDrop,
                                      map_id, scd.payload.front()->random_id, 0,
                                      scd, client_ids);
      }
    }
    std::erase_if(sc.delay_drops, [](const auto& pair) {
      const auto& [delay, drop] = pair;
      return delay <= Window::dt_time_;
    });
  }
}

bool ServerDropSystem::Run() {
  ServerDropInstance::RunHousekeeping();
  RunDelayDrops();
  RunFade();
  RunDestroy();
  return true;
}

}  // namespace sdlms
