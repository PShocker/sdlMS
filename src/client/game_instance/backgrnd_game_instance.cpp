#include "src/client/game_instance/backgrnd_game_instance.h"

#include "src/client/game/frame_anim.h"
#include "src/client/game/game_backgrnd.h"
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

std::u16string ToU16(const std::string& text) {
  return std::u16string{text.begin(), text.end()};
}

}  // namespace

void BackgrndGameInstance::Load(wz::Node* image) {
  front_ = {};
  back_ = {};

  auto map_node = image;
  if (map_node == nullptr) {
    return;
  }
  auto* map_back_node = map_node->get_child(u"back");
  if (map_back_node == nullptr) {
    return;  // 这张图没有背景段
  }
  for (auto [key, val] : *map_back_node->get_children()) {
    auto* node = val[0];
    if (node == nullptr) {
      continue;
    }
    auto bs = WzGetString(node->get_child(u"bS")).value_or(std::u16string{});
    if (bs.empty()) {
      continue;  // 空背景段（医院地图就有这么一条）
    }
    GameBackgrnd g_backgrnd;
    g_backgrnd.id = std::stoi(std::string{key.begin(), key.end()});

    g_backgrnd.x = WzGetInt(node->get_child(u"x"), 0);
    g_backgrnd.y = WzGetInt(node->get_child(u"y"), 0);
    g_backgrnd.rx = WzGetInt(node->get_child(u"rx"), 0);
    g_backgrnd.ry = WzGetInt(node->get_child(u"ry"), 0);
    g_backgrnd.cx = WzGetInt(node->get_child(u"cx"), 0);
    g_backgrnd.cy = WzGetInt(node->get_child(u"cy"), 0);

    auto type = WzGetInt(node->get_child(u"type"), 0);
    g_backgrnd.type =
        static_cast<BackgrndType>(std::clamp(type, 0, 7));
    g_backgrnd.alpha = std::clamp(WzGetInt(node->get_child(u"a"), 255), 0, 255);
    g_backgrnd.front = WzGetInt(node->get_child(u"front"), 0) != 0;
    g_backgrnd.flipped = WzGetInt(node->get_child(u"f"), 0) != 0;
    g_backgrnd.animated = WzGetInt(node->get_child(u"ani"), 0) != 0;

    // flowX / flowY 只要存在就算 flow（即使是 0）。
    g_backgrnd.flow = node->get_child(u"flowX") != nullptr ||
                      node->get_child(u"flowY") != nullptr;
    g_backgrnd.flow_x = WzGetInt(node->get_child(u"flowX"), 0);
    g_backgrnd.flow_y = WzGetInt(node->get_child(u"flowY"), 0);

    auto no = WzGetInt(node->get_child(u"no"), 0);

    g_backgrnd.path = g_backgrnd.animated ? u"Back/" + bs + u".img/ani/" +
                                                ToU16(std::to_string(no))
                                          : u"Back/" + bs + u".img/back/" +
                                                ToU16(std::to_string(no));

    auto* art = WzResource::LoadMapAsset(g_backgrnd.path);
    if (art == nullptr) {
      // 两边都没有这张背景图：跳过，别让后面的解引用崩。
      continue;
    }

    // 资源节点上的整段属性：blend 加色混合；repeat / zigzag 循环方式。
    g_backgrnd.blending = WzGetInt(art->get_child(u"blend"), 0) == 1;
    if (g_backgrnd.animated) {
      uint8_t count = 0;
      while (WzGetFrame(art, count) != nullptr) {
        count++;
      }
      g_backgrnd.ani_count = std::max<uint8_t>(count, 1);
      g_backgrnd.zigzag = WzGetInt(art->get_child(u"zigzag"), 0) != 0;
      int32_t repeat = WzGetInt(art->get_child(u"repeat"), -2);
      if (g_backgrnd.ani_count > 1) {
        g_backgrnd.looping = repeat != -1;
        g_backgrnd.loop_from = static_cast<uint8_t>(
            repeat >= 0
                ? std::min<int32_t>(repeat, g_backgrnd.ani_count - 1)
                : 0);
      }
    } else {
      g_backgrnd.ani_count = 1;
    }

    ReadFrameMotion(art, g_backgrnd.move.type, g_backgrnd.move.w,
                    g_backgrnd.move.h, g_backgrnd.move.p, g_backgrnd.move.r,
                    g_backgrnd.move.center_start);
    // 滚动 / 运动宏的相位从进入地图的时刻起算。
    g_backgrnd.start_time = Window::dt_time_;

    if (g_backgrnd.front) {
      front_.insert_or_assign(g_backgrnd.id, g_backgrnd);
    } else {
      back_.insert_or_assign(g_backgrnd.id, g_backgrnd);
    }
  }
}

void BackgrndGameInstance::Load(uint32_t map_id) {
  auto map_node = WzResource::LoadMapNode(map_id);
  Load(map_node);
}

}  // namespace sdlms
