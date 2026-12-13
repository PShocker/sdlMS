#include "src/client/system/logic/obj_logic_system.h"

#include "src/client/game/frame_anim.h"
#include "src/client/game_instance/obj_game_instance.h"
#include "src/client/window/window.h"
#include "src/common/wz/wz_resource.h"
#include "src/common/wz/wz_value.h"

#include <wz/Property.h>
#include <wz/Wz.h>

#include <algorithm>
#include <cstdint>
#include <ranges>
#include <string>

namespace sdlms {

void ObjLogicSystem::RunAnimate(GameObj& g_obj) {
  if (g_obj.ani_count <= 1 || g_obj.ani_frozen) {
    return;
  }
  auto* obj_node = LoadObjNode(g_obj.path);
  if (obj_node == nullptr) {
    return;
  }
  // 陷阱（obj_trap）：帧相位按全局时钟（服务器同步时间）重算，保证
  // 多客户端的陷阱状态（激光张开/收起等）在同一时刻一致。
  // 普通地图 obj 按 maplegd 的 SpriteAnimationPlayer 逐帧推进。
  if (g_obj.ani_cycle > 0 && g_obj.move.type >= 0) {
    auto offset = Window::dt_time_ % g_obj.ani_cycle;
    g_obj.ani_time = static_cast<uint32_t>(offset);
    // 累加各帧 delay 定位当前帧。
    uint32_t index = 0;
    uint32_t acc = 0;
    for (uint32_t i = 0; i < g_obj.ani_count; ++i) {
      auto delay = static_cast<uint32_t>(FrameDelayMs(obj_node, i));
      if (offset < acc + delay) {
        index = i;
        g_obj.ani_time = offset - acc;
        break;
      }
      acc += delay;
      index = i + 1;
    }
    g_obj.ani_index = g_obj.ani_count > 0 ? index % g_obj.ani_count : 0;
    return;
  }
  AdvanceFrame(obj_node, g_obj.ani_index, g_obj.ani_time, g_obj.ani_count,
               g_obj.looping, g_obj.loop_from, g_obj.zigzag, g_obj.ani_step,
               static_cast<uint32_t>(std::max(Window::delta_time_, 0)));
}

void ObjLogicSystem::RunAlpha(GameObj& g_obj) {
  auto* obj_node = LoadObjNode(g_obj.path);
  if (obj_node == nullptr) {
    return;
  }
  g_obj.alpha = static_cast<uint8_t>(
      FrameAlpha(obj_node, g_obj.ani_index,
                 g_obj.ani_frozen ? 0 : g_obj.ani_time));
}

bool ObjLogicSystem::Run() {
  for (auto& o : ObjGameInstance::data_) {
    for (auto& g_obj : o | std::views::values) {
      RunAnimate(g_obj);
      RunAlpha(g_obj);
    }
  }
  return true;
}

}  // namespace sdlms
