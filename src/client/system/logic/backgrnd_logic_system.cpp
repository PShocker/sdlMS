#include "src/client/system/logic/backgrnd_logic_system.h"

#include "src/client/game/frame_anim.h"
#include "src/client/game_instance/backgrnd_game_instance.h"
#include "src/client/window/window.h"
#include "src/common/wz/wz_resource.h"

#include <algorithm>
#include <cstdint>
#include <ranges>

namespace sdlms {

void BackgrndLogicSystem::RunAnimate(GameBackgrnd& g_backgrnd) {
  if (!g_backgrnd.animated || g_backgrnd.ani_count <= 1) {
    return;
  }
  auto* art = WzResource::LoadMapAsset(g_backgrnd.path);
  if (art == nullptr) {
    return;
  }
  // ani 背景按 maplegd SpriteAnimationPlayer 的规则推进（帧 delay / repeat /
  // zigzag），滚动与视差在渲染时按当前相机算，不再逐帧累加 offset。
  AdvanceFrame(art, g_backgrnd.ani_index, g_backgrnd.ani_time,
               g_backgrnd.ani_count, g_backgrnd.looping, g_backgrnd.loop_from,
               g_backgrnd.zigzag, g_backgrnd.ani_step,
               static_cast<uint32_t>(std::max(Window::delta_time_, 0)));
}

bool BackgrndLogicSystem::Run() {
  for (auto m : {&BackgrndGameInstance::front_, &BackgrndGameInstance::back_}) {
    for (auto& backgrnd : *m | std::views::values) {
      RunAnimate(backgrnd);
    }
  }
  return true;
}

}  // namespace sdlms
