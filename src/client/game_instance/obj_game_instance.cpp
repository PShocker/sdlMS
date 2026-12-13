#include "src/client/game_instance/obj_game_instance.h"

#include "src/client/game/frame_anim.h"
#include "src/client/game/game_obj.h"
#include "src/client/window/window.h"
#include "src/common/wz/wz_resource.h"
#include "src/common/wz/wz_value.h"

#include <SDL3/SDL_rect.h>
#include <wz/Property.h>
#include <wz/Wz.h>

#include <algorithm>
#include <cstdint>
#include <string>

namespace sdlms {

namespace {

// 资源节点里的数字帧数（从 0 开始、遇到第一个缺口就停，和 maplegd 的
// numbered_children 一致）；节点自身直接是 canvas 时算 1 帧。
uint8_t CountFrames(wz::Node* art) {
  if (art == nullptr) {
    return 0;
  }
  if (art->type == wz::Type::Canvas) {
    return 1;
  }
  uint8_t count = 0;
  while (true) {
    auto* frame = WzGetFrame(art, count);
    if (frame == nullptr || frame->type != wz::Type::Canvas) {
      break;
    }
    count++;
  }
  return count;
}

}  // namespace

void ObjGameInstance::Load(wz::Node* image) {
  data_ = {};
  if (image == nullptr) {
    return;
  }
  auto map_node = image;
  uint8_t map_layer = 0;
  for (auto i : {u"0", u"1", u"2", u"3", u"4", u"5", u"6", u"7"}) {
    auto layer_node = map_node->get_child(i);
    auto* obj_layer =
        layer_node != nullptr ? layer_node->get_child(u"obj") : nullptr;
    if (obj_layer == nullptr) {
      map_layer++;
      continue;  // 该层没有物件段
    }
    for (auto [key, val] : *obj_layer->get_children()) {
      GameObj g_obj;
      auto* obj_node = val[0];
      if (obj_node == nullptr) {
        continue;
      }
      auto os_node =
          WzGetString(obj_node->get_child(u"oS")).value_or(std::u16string{});
      if (os_node.empty() || os_node == u"obj_trap") {
        continue;
      }
      auto l0 = WzGetString(obj_node->get_child(u"l0")).value_or(u"");
      auto l1 = WzGetString(obj_node->get_child(u"l1")).value_or(u"");
      auto l2 = WzGetString(obj_node->get_child(u"l2")).value_or(u"");
      g_obj.path = u"Obj/" + os_node + u".img/" + l0 + u"/" + l1 + u"/" + l2;

      // maplegd MapObject 的初始可见性（map-rendering.md 1、4）：
      // "hide" 一律不画；有 "name" 的命名物件只在 showNamedObject 时显示，
      // dynamic 的物件先停在首帧显示。sdlMS 没有 field effect 去开关它们，
      // 所以按初始状态画。
      const bool hide = WzGetInt(obj_node->get_child(u"hide"), 0) != 0;
      auto obj_name = WzGetString(obj_node->get_child(u"name")).value_or(u"");
      const bool show_named =
          WzGetInt(obj_node->get_child(u"showNamedObject"), 0) != 0;
      const bool dynamic = WzGetInt(obj_node->get_child(u"dynamic"), 0) != 0;
      g_obj.visible = !hide && (obj_name.empty() || show_named || dynamic);
      // maplegd：命名且 dynamic 的物件先停在首帧，等 field effect 触发。
      g_obj.ani_frozen = dynamic && !obj_name.empty() && !show_named;

      auto x = WzGetInt(obj_node->get_child(u"x"), 0);
      auto y = WzGetInt(obj_node->get_child(u"y"), 0);
      auto z = WzGetInt(obj_node->get_child(u"z"), 0);
      auto flip = WzGetInt(obj_node->get_child(u"f"), 0);

      g_obj.pos = SDL_FPoint{static_cast<float>(x), static_cast<float>(y)};
      g_obj.base = g_obj.pos;
      g_obj.flip = static_cast<int8_t>(flip);

      auto load_z = std::stoi(std::string{key.begin(), key.end()});
      g_obj.z = z * 100000 + load_z * 10;

      auto* art = WzResource::LoadMapAsset(g_obj.path);
      if (art == nullptr) {
        // sdlMS.wz 和 Map.wz 都没有这套 obj 资源：跳过该物件，
        // 以前会直接解空指针闪退。
        continue;
      }
      // obj 资源节点上的整段属性和 maplegd 一样读（不是逐帧字段）：
      // blend = 加色混合；repeat / zigzag 决定循环方式。
      g_obj.blending = WzGetInt(art->get_child(u"blend"), 0) == 1;
      g_obj.zigzag = WzGetInt(art->get_child(u"zigzag"), 0) != 0;
      int32_t repeat = WzGetInt(art->get_child(u"repeat"), -2);

      g_obj.ani_count = std::max<uint8_t>(CountFrames(art), 1);
      if (g_obj.ani_count > 1) {
        g_obj.looping = repeat != -1;
        g_obj.loop_from = static_cast<uint8_t>(
            repeat >= 0 ? std::min<int32_t>(repeat, g_obj.ani_count - 1) : 0);
      }

      // 首帧的运动宏（moveType/moveW/moveH/moveP）：maplegd 的
      // MapObject 对所有物件都按它来回移动（医院的风扇、船上的灯等）。
      ReadFrameMotion(art, g_obj.move.type, g_obj.move.w, g_obj.move.h,
                      g_obj.move.p, g_obj.move.r, g_obj.move.center_start);
      // 运动宏相位从地图加载时刻开始（maplegd _start_ms）。
      g_obj.motion_start = Window::dt_time_;

      data_[map_layer].emplace(g_obj.z, g_obj);
    }
    map_layer++;
  }
}

void ObjGameInstance::Load(uint32_t map_id) {
  auto map_node = WzResource::LoadMapNode(map_id);
  if (map_node == nullptr) {
    return;
  }
  Load(map_node);
}

}  // namespace sdlms
