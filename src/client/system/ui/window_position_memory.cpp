#include "src/client/system/ui/window_position_memory.h"

#include "src/client/game_instance/camera_game_instance.h"

#include <algorithm>
#include <flat_map>

namespace sdlms {

namespace {

std::flat_map<const void*, SDL_FPoint>& Positions() {
  static std::flat_map<const void*, SDL_FPoint> positions;
  return positions;
}

}  // namespace

std::optional<SDL_FPoint> WindowPositionMemory::Load(WindowKey window, float w,
                                                     float h) {
  const auto* key = reinterpret_cast<const void*>(window);
  auto it = Positions().find(key);
  if (it == Positions().end()) {
    return std::nullopt;
  }
  const auto& camera = CameraGameInstance::camera_;
  SDL_FPoint p = it->second;
  p.x = std::clamp(p.x, 0.0f, std::max(0.0f, camera.w - w));
  p.y = std::clamp(p.y, 0.0f, std::max(0.0f, camera.h - h));
  return p;
}

void WindowPositionMemory::Save(WindowKey window, SDL_FPoint pos) {
  Positions()[reinterpret_cast<const void*>(window)] = pos;
}

void WindowPositionMemory::Clear() { Positions().clear(); }

}  // namespace sdlms
