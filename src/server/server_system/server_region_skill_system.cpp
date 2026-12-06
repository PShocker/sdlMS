#include "src/server/server_system/server_region_skill_system.h"

#include "src/client/window/window.h"
#include "src/server/server_instance/server_scene_instance.h"

#include <algorithm>

namespace sdlms {

bool ServerRegionSkillSystem::Run() {
  const auto now = Window::dt_time_;
  for (auto it = ServerSceneInstance::scenes_.begin();
       it != ServerSceneInstance::scenes_.end(); ++it) {
    auto& scene = it->second;
    std::erase_if(scene.rskis,
                  [now](const ServerRegionSkill& s) { return s.end <= now; });
  }
  return true;
}

}  // namespace sdlms
