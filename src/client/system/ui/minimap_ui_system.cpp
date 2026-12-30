#include "src/client/system/ui/minimap_ui_system.h"

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/map_info_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/npc_game_instance.h"
#include "src/client/game_instance/portal_game_instance.h"
#include "src/client/game_instance/party_game_instance.h"
#include "src/client/game_instance/text_game_instance.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/client/system/ui/tooltip_ui_system.h"
#include "src/client/system/ui/window_position_memory.h"
#include "src/client/system/ui/worldmap_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <wz/Node.h>
#include <wz/Property.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <flat_map>
#include <ranges>
#include <string>
#include <vector>

namespace sdlms {

void MinimapUiSystem::RenderMini() {
  static auto w =
      WzResource::LoadTexture(WzResource::ui_->find(u"MiniMap.img/Min/w"));
  static auto c =
      WzResource::LoadTexture(WzResource::ui_->find(u"MiniMap.img/Min/c"));
  static auto e =
      WzResource::LoadTexture(WzResource::ui_->find(u"MiniMap.img/Min/e"));
  auto map_id = SceneSystemInstance::map_id_;
  auto MapName = LoadMapName(map_id);
  auto s1 = MapName.street_name;
  auto s2 = MapName.map_name;
  auto s = s1 + u":" + s2;
  Freetype::LoadSize(14);
  Freetype::LoadColor(0, 0, 0, 255);
  auto l = LoadWh().x;
  SDL_FRect pos_rect{
      pos_.x,
      pos_.y,
      static_cast<float>(w->w),
      static_cast<float>(w->h),
  };
  SDL_SetTextureAlphaMod(w, 162);
  Window::Render(w, nullptr, &pos_rect);

  pos_rect.x += w->w;
  pos_rect.w = l - w->w - e->w;
  SDL_SetTextureAlphaMod(c, 162);
  Window::Render(c, nullptr, &pos_rect);
  Freetype::DrawLine(s, pos_rect.x, pos_rect.y);

  pos_rect.x = pos_.x + l - e->w;
  pos_rect.w = e->w;
  SDL_SetTextureAlphaMod(e, 162);
  Window::Render(e, nullptr, &pos_rect);
}

static SDL_FPoint backgrnd_min_wh;

static SDL_FPoint backgrnd_max_wh;

SDL_Texture* MinimapUiSystem::LoadCanvasTexture() {
  auto map_node = WzResource::LoadMapNode(SceneSystemInstance::map_id_);
  if (auto minimap_node = map_node->get_child(u"miniMap")) {
    return WzResource::LoadTexture(minimap_node->get_child(u"canvas"));
  }
  return nullptr;
}

bool MinimapUiSystem::HasCanvas() { return LoadCanvasTexture() != nullptr; }

void MinimapUiSystem::RenderMinBackgrnd() {
  static auto node = WzResource::ui_->find(u"MiniMap.img/MinMap");
  static auto c = WzResource::LoadTexture(node->get_child(u"c"));
  static auto e = WzResource::LoadTexture(node->get_child(u"e"));
  static auto ne = WzResource::LoadTexture(node->get_child(u"ne"));
  static auto n = WzResource::LoadTexture(node->get_child(u"n"));
  static auto nw = WzResource::LoadTexture(node->get_child(u"nw"));
  static auto w = WzResource::LoadTexture(node->get_child(u"w"));
  static auto sw = WzResource::LoadTexture(node->get_child(u"sw"));
  static auto s = WzResource::LoadTexture(node->get_child(u"s"));
  static auto se = WzResource::LoadTexture(node->get_child(u"se"));

  SDL_FRect pos_rect;
  // 左上
  pos_rect = {pos_.x, pos_.y, (float)nw->w, (float)nw->h};
  Window::Render(nw, nullptr, &pos_rect);
  // 左下
  pos_rect = {pos_.x, pos_.y + (float)backgrnd_max_wh.y - sw->h, (float)sw->w,
              (float)sw->h};
  Window::Render(sw, nullptr, &pos_rect);
  // 右上
  pos_rect = {pos_.x + (float)backgrnd_max_wh.x - ne->w, pos_.y, (float)ne->w,
              (float)ne->h};
  Window::Render(ne, nullptr, &pos_rect);
  // 右下
  pos_rect = {pos_.x + (float)backgrnd_max_wh.x - se->w,
              pos_.y + (float)backgrnd_max_wh.y - se->h, (float)se->w,
              (float)se->h};
  Window::Render(se, nullptr, &pos_rect);

  // 竖着的两边
  pos_rect = {pos_.x, pos_.y + nw->h, (float)w->w,
              (float)backgrnd_max_wh.y - nw->h - se->h};
  Window::Render(w, nullptr, &pos_rect);
  pos_rect = {pos_.x + (float)backgrnd_max_wh.x - e->w, pos_.y + nw->h,
              (float)e->w, (float)backgrnd_max_wh.y - nw->h - se->h};
  Window::Render(e, nullptr, &pos_rect);

  // 横着的两边
  pos_rect = {pos_.x + nw->w, pos_.y, (float)backgrnd_max_wh.x - nw->w * 2,
              (float)n->h};
  Window::Render(n, nullptr, &pos_rect);

  pos_rect = {pos_.x + sw->w, pos_.y + (float)backgrnd_max_wh.y - s->h,
              (float)backgrnd_max_wh.x - sw->w * 2, (float)s->h};
  Window::Render(s, nullptr, &pos_rect);

  //
  pos_rect = {pos_.x + nw->w, pos_.y + nw->h,
              (float)backgrnd_max_wh.x - nw->w * 2,
              (float)backgrnd_max_wh.y - nw->h - se->h};
  SDL_SetRenderDrawColor(Window::renderer_, 0, 0, 0, 100);
  SDL_SetRenderDrawBlendMode(Window::renderer_, SDL_BLENDMODE_BLEND);
  Window::FillRect(&pos_rect);

  // 标题
  static auto title =
      WzResource::LoadTexture(WzResource::ui_->find(u"MiniMap.img/title"));
  // 中文标题用与背包栏“背包”相同的 12px 宋体；白色标题栏 y=5..18 上下各留 1px。
  pos_rect = {pos_.x + 6, pos_.y + 6, (float)title->w, (float)title->h};
  Window::Render(title, nullptr, &pos_rect);
}

void MinimapUiSystem::RenderMaxBackgrnd() {
  static auto node = WzResource::ui_->find(u"MiniMap.img/MaxMap");
  static auto e = WzResource::LoadTexture(node->get_child(u"e"));
  static auto ne = WzResource::LoadTexture(node->get_child(u"ne"));
  static auto n = WzResource::LoadTexture(node->get_child(u"n"));
  static auto nw = WzResource::LoadTexture(node->get_child(u"nw"));
  static auto w = WzResource::LoadTexture(node->get_child(u"w"));
  static auto sw = WzResource::LoadTexture(node->get_child(u"sw"));
  static auto s = WzResource::LoadTexture(node->get_child(u"s"));
  static auto se = WzResource::LoadTexture(node->get_child(u"se"));

  SDL_FRect pos_rect;
  // 左上
  pos_rect = {pos_.x, pos_.y, (float)nw->w, (float)nw->h};
  Window::Render(nw, nullptr, &pos_rect);
  // 左下
  pos_rect = {pos_.x, pos_.y + (float)backgrnd_max_wh.y - sw->h, (float)sw->w,
              (float)sw->h};
  Window::Render(sw, nullptr, &pos_rect);
  // 右上
  pos_rect = {pos_.x + (float)backgrnd_max_wh.x - ne->w, pos_.y, (float)ne->w,
              (float)ne->h};
  Window::Render(ne, nullptr, &pos_rect);
  // 右下
  pos_rect = {pos_.x + (float)backgrnd_max_wh.x - se->w,
              pos_.y + (float)backgrnd_max_wh.y - se->h, (float)se->w,
              (float)se->h};
  Window::Render(se, nullptr, &pos_rect);

  // 竖着的两边
  pos_rect = {pos_.x, pos_.y + nw->h, (float)w->w,
              (float)backgrnd_max_wh.y - nw->h - se->h};
  Window::Render(w, nullptr, &pos_rect);
  pos_rect = {pos_.x + (float)backgrnd_max_wh.x - e->w, pos_.y + nw->h,
              (float)e->w, (float)backgrnd_max_wh.y - nw->h - se->h};
  Window::Render(e, nullptr, &pos_rect);

  // 横着的两边
  pos_rect = {pos_.x + nw->w, pos_.y, (float)backgrnd_max_wh.x - nw->w * 2,
              (float)n->h};
  Window::Render(n, nullptr, &pos_rect);

  pos_rect = {pos_.x + sw->w, pos_.y + (float)backgrnd_max_wh.y - s->h,
              (float)backgrnd_max_wh.x - sw->w * 2, (float)s->h};
  Window::Render(s, nullptr, &pos_rect);

  //
  pos_rect = {pos_.x + nw->w, pos_.y + nw->h,
              (float)backgrnd_max_wh.x - nw->w * 2,
              (float)backgrnd_max_wh.y - nw->h - se->h};
  SDL_SetRenderDrawColor(Window::renderer_, 0, 0, 0, 100);
  SDL_SetRenderDrawBlendMode(Window::renderer_, SDL_BLENDMODE_BLEND);
  Window::FillRect(&pos_rect);

  // 标题
  static auto title =
      WzResource::LoadTexture(WzResource::ui_->find(u"MiniMap.img/title"));
  pos_rect = {pos_.x + 6, pos_.y + 6, (float)title->w, (float)title->h};
  Window::Render(title, nullptr, &pos_rect);
}

UIComponents& MinimapUiSystem::GetComponent() {
  components_.clear();
  const static std::array buttons_nodes = {
      WzResource::ui_->find(u"MiniMap.img/BtMap"),
      WzResource::ui_->find(u"MiniMap.img/BtMin"),
      WzResource::ui_->find(u"MiniMap.img/BtMax"),
  };
  std::array buttons_rect = {
      SDL_FRect{backgrnd_max_wh.x - 72, 6, 12, 12},
      SDL_FRect{backgrnd_max_wh.x - 58, 6, 12, 12},
  };
  // 小地图是常驻界面：任何模态窗（NPC 对话框/Esc 菜单/背包…）打开时它的按钮都
  // 不该再有 hover 高亮，否则鼠标划过时后层会亮起来（095 的模态窗会挡住下层）。
  const bool focused = !CursorGameInstance::modal_overlay_;
  if (disable_) {
    auto wh = LoadWh();
    const bool enable = LoadCanvasTexture() != nullptr;
    // 最小化标题条与最大化使用同一组按钮布局。
    // BtMap 的 WORLD 已汉化为宋体 12 号“大地图”：原 36x12 放不下 35x12 的
    // 字面及 1px 边框，橙色按钮右边缘不动、向左扩 2px，上下各扩 1px
    // 为 38x14，恰好占满标题白带 y=5..18；点击矩形同步。
    components_.push_back(
        Button{.node = buttons_nodes[0],
               .rect = SDL_FRect{wh.x - 44 + pos_.x, 5 + pos_.y, 38, 14},
               .callback = EventWorldMap,
               .enable = enable,
               .focused = focused});
    components_.push_back(
        Button{.node = buttons_nodes[1],
               .rect = SDL_FRect{wh.x - 72 + pos_.x, 6 + pos_.y, 12, 12},
               .callback = EventMin,
               .enable = enable,
               .focused = focused});
    components_.push_back(
        Button{.node = buttons_nodes[2],
               .rect = SDL_FRect{wh.x - 58 + pos_.x, 6 + pos_.y, 12, 12},
               .callback = EventMax,
               .enable = enable,
               .focused = focused});
  } else {
    components_.push_back(Button{
        .node = buttons_nodes[0],
        .rect = SDL_FRect{backgrnd_max_wh.x - 44 + pos_.x, 5 + pos_.y, 38, 14},
        .callback = EventWorldMap,
        .focused = focused});
    components_.push_back(
        Button{.node = buttons_nodes[1],
               .rect = SDL_FRect{buttons_rect[0].x + pos_.x,
                                 buttons_rect[0].y + pos_.y, 12, 12},
               .callback = EventMin,
               .focused = focused});
    components_.push_back(
        Button{.node = buttons_nodes[2],
               .rect = SDL_FRect{buttons_rect[1].x + pos_.x,
                                 buttons_rect[1].y + pos_.y, 12, 12},
               .callback = EventMax,
               .focused = focused});
  }
  return components_;
}

SDL_FPoint MinimapUiSystem::LoadCanvasPoint(SDL_FPoint point, int8_t ox,
                                            int8_t oy) {
  struct MapMinimapInfo {
    int32_t width;
    int32_t height;
    int32_t center_x;
    int32_t center_y;
    int8_t mag;
    int8_t scale;
  };
  static std::flat_map<uint32_t, MapMinimapInfo> map_minimap_cache;
  auto map_id = SceneSystemInstance::map_id_;
  if (!map_minimap_cache.contains(map_id)) {
    MapMinimapInfo m_info;
    auto map_node = WzResource::LoadMapNode(SceneSystemInstance::map_id_);
    auto minimap_node = map_node->get_child(u"miniMap");
    m_info.width =
        static_cast<wz::Property<int>*>(minimap_node->get_child(u"width"))
            ->get();
    m_info.height =
        static_cast<wz::Property<int>*>(minimap_node->get_child(u"height"))
            ->get();
    m_info.center_x =
        static_cast<wz::Property<int>*>(minimap_node->get_child(u"centerX"))
            ->get();
    m_info.center_y =
        static_cast<wz::Property<int>*>(minimap_node->get_child(u"centerY"))
            ->get();
    m_info.mag =
        static_cast<wz::Property<int>*>(minimap_node->get_child(u"mag"))->get();
    m_info.scale = std::pow(2, m_info.mag);
    map_minimap_cache[map_id] = m_info;
  }
  auto m_info = map_minimap_cache.at(map_id);

  SDL_FPoint position = {m_info.center_x + point.x, m_info.center_y + point.y};

  position.x = (position.x / m_info.scale) + ox;
  position.y = (position.y / m_info.scale) + oy;

  return position;
}

SDL_FPoint MinimapUiSystem::LoadCanvasWh() {
  SDL_FPoint r;
  if (max_) {
    static auto node = WzResource::ui_->find(u"MiniMap.img/MaxMap");
    static auto nw = WzResource::LoadTexture(node->get_child(u"nw"));
    static auto se = WzResource::LoadTexture(node->get_child(u"se"));
    r.x = backgrnd_max_wh.x - nw->w * 2;
    r.y = backgrnd_max_wh.y - nw->h - se->h;
  } else {
    static auto node = WzResource::ui_->find(u"MiniMap.img/MinMap");
    static auto nw = WzResource::LoadTexture(node->get_child(u"nw"));
    static auto se = WzResource::LoadTexture(node->get_child(u"se"));
    r.x = backgrnd_min_wh.x - nw->w * 2;
    r.y = backgrnd_min_wh.y - nw->h - se->h;
  }
  return r;
}

SDL_FPoint MinimapUiSystem::LoadCanvasO() {
  SDL_FPoint r;
  auto canvas_texture = LoadCanvasTexture();
  auto canvas_wh = LoadCanvasWh();
  if (max_) {
    static auto node = WzResource::ui_->find(u"MiniMap.img/MaxMap");
    static auto nw = WzResource::LoadTexture(node->get_child(u"nw"));
    r.x = nw->w;
    r.x += std::max(0.0f, (canvas_wh.x - canvas_texture->w) / 2);
    r.y = nw->h;
    r.y += std::max(0.0f, (canvas_wh.y - canvas_texture->h) / 2);
  } else {
    static auto node = WzResource::ui_->find(u"MiniMap.img/MinMap");
    static auto nw = WzResource::LoadTexture(node->get_child(u"nw"));
    r.x = nw->w;
    r.x += std::max(0.0f, (canvas_wh.x - canvas_texture->w) / 2);
    r.y = nw->h;
    r.y += std::max(0.0f, (canvas_wh.y - canvas_texture->h) / 2);
  }
  return r;
}

SDL_FPoint MinimapUiSystem::LoadCanvasLt() {
  SDL_FPoint r;
  auto canvas_texture = LoadCanvasTexture();
  auto canvas_wh = LoadCanvasWh();
  if (max_) {
    static auto node = WzResource::ui_->find(u"MiniMap.img/MaxMap");
    static auto nw = WzResource::LoadTexture(node->get_child(u"nw"));
    r.x = nw->w;
    r.y = nw->h;
  } else {
    static auto node = WzResource::ui_->find(u"MiniMap.img/MinMap");
    static auto nw = WzResource::LoadTexture(node->get_child(u"nw"));
    r.x = nw->w;
    r.y = nw->h;
  }
  return r;
}

SDL_FRect MinimapUiSystem::LoadCanvasViewport() {
  SDL_FRect viewport;
  auto& self = CharacterGameInstance::self_;
  // 获取人在小地图的偏移
  auto self_pos = LoadCanvasPoint(self.pos, -2, -4);
  auto canvas_wh = LoadCanvasWh();
  auto canvas_texture = LoadCanvasTexture();

  viewport.w = std::min((float)canvas_texture->w, canvas_wh.x);
  viewport.h = std::min((float)canvas_texture->h, canvas_wh.y);

  viewport.x = std::max(self_pos.x - viewport.w / 2, (float)0);
  viewport.y = std::max(self_pos.y - viewport.h / 2, (float)0);

  viewport.x = std::min(viewport.x, canvas_texture->w - viewport.w);
  viewport.y = std::min(viewport.y, canvas_texture->h - viewport.h);

  return viewport;
}

void MinimapUiSystem::RenderCanvasLife() {
  auto canvas_wh = LoadCanvasWh();
  auto canvas_lt = LoadCanvasLt();
  SDL_Rect clip_r = {static_cast<int>(pos_.x + canvas_lt.x),
                     static_cast<int>(pos_.y + canvas_lt.y),
                     static_cast<int>(canvas_wh.x),
                     static_cast<int>(canvas_wh.y)};
  SDL_SetRenderClipRect(Window::renderer_, &clip_r);

  const auto backgrnd_w = backgrnd_min_wh.x;
  const auto backgrnd_h = backgrnd_min_wh.y;
  static auto npc_texture = WzResource::LoadTexture(
      WzResource::map_->find(u"MapHelper.img/minimap/npc"));
  static auto npc_texture2 = WzResource::LoadTexture(
      WzResource::map_->find(u"MapHelper.img/minimap/startnpc"));
  static auto npc_texture3 = WzResource::LoadTexture(
      WzResource::map_->find(u"MapHelper.img/minimap/endnpc"));
  static auto por_texture = WzResource::LoadTexture(
      WzResource::map_->find(u"MapHelper.img/minimap/portal"));
  static auto user_texture = WzResource::LoadTexture(
      WzResource::map_->find(u"MapHelper.img/minimap/user"));
  static auto other_texture = WzResource::LoadTexture(
      WzResource::map_->find(u"MapHelper.img/minimap/another"));
  static auto party_texture = WzResource::LoadTexture(
      WzResource::map_->find(u"MapHelper.img/minimap/party"));
  static auto party_master_texture = WzResource::LoadTexture(
      WzResource::map_->find(u"MapHelper.img/minimap/partymaster"));
  // render npc
  auto canvas_o = LoadCanvasO();
  auto canvas_viewport = LoadCanvasViewport();
  for (auto& npcs : NpcGameInstance::data_) {
    for (auto& npc : npcs) {
      auto npc_pos = LoadCanvasPoint(npc.pos, 4, 2);
      if (!SDL_PointInRectFloat(&npc_pos, &canvas_viewport)) {
        continue;
      }
      SDL_Texture* texture = npc_texture;
      auto progress_complete =
          NpcGameInstance::LoadProgressCompleteQuest(npc.id);
      if (!progress_complete.empty()) {
        texture = npc_texture3;
      } else {
        auto avaliable = NpcGameInstance::LoadAvaliableQuest(npc.id);
        if (!avaliable.empty()) {
          texture = npc_texture2;
        }
      }

      npc_pos.x = npc_pos.x - canvas_viewport.x;
      npc_pos.y = npc_pos.y - canvas_viewport.y;
      SDL_FRect pos_rect = {
          pos_.x + npc_pos.x + canvas_o.x - (float)texture->w,
          pos_.y + npc_pos.y + canvas_o.y - (float)texture->h,
          (float)texture->w,
          (float)texture->h,
      };
      Window::Render(texture, nullptr, &pos_rect);
    }
  }
  // render portal
  for (auto& portal : PortalGameInstance::data_ | std::views::values) {
    if (portal.pt != 2) {
      continue;
    }
    auto portal_pos = LoadCanvasPoint(portal.pos, 4, 2);
    if (!SDL_PointInRectFloat(&portal_pos, &canvas_viewport)) {
      continue;
    }
    portal_pos.x = portal_pos.x - (canvas_viewport.x);
    portal_pos.y = portal_pos.y - (canvas_viewport.y);
    SDL_FRect pos_rect = {
        pos_.x + portal_pos.x + canvas_o.x - (float)por_texture->w,
        pos_.y + portal_pos.y + canvas_o.y - (float)por_texture->h,
        (float)por_texture->w, (float)por_texture->h};
    Window::Render(por_texture, nullptr, &pos_rect);
  }
  // // render others
  for (auto& [client_id, other] : CharacterGameInstance::others_) {
    auto& o_character = other.g_character;
    auto character_pos = LoadCanvasPoint(o_character.pos, 4, 2);
    if (!SDL_PointInRectFloat(&character_pos, &canvas_viewport)) {
      continue;
    }
    // 队友的小地图标记用 party（队长 partymaster），不是普通的 another。
    // 判定按 client_id 对齐 PartyGameInstance::data_ 的成员列表。
    SDL_Texture* marker_texture = other_texture;
    const auto& party = PartyGameInstance::data_;
    if (party.has_value()) {
      for (const auto& member : party->members) {
        if (member.player.client_id != client_id) {
          continue;
        }
        marker_texture = party->captain_id == client_id
                             ? party_master_texture
                             : party_texture;
        break;
      }
    }
    if (marker_texture == nullptr) {
      marker_texture = other_texture;
    }
    character_pos.x = character_pos.x - (canvas_viewport.x);
    character_pos.y = character_pos.y - (canvas_viewport.y);
    SDL_FRect pos_rect = {
        pos_.x + character_pos.x + canvas_o.x - (float)marker_texture->w,
        pos_.y + character_pos.y + canvas_o.y - (float)marker_texture->h,
        (float)marker_texture->w,
        (float)marker_texture->h,
    };
    Window::Render(marker_texture, nullptr, &pos_rect);
  }
  // // render self
  auto& self = CharacterGameInstance::self_;
  auto self_pos = LoadCanvasPoint(self.pos, 4, 2);
  self_pos.x = self_pos.x - (canvas_viewport.x);
  self_pos.y = self_pos.y - (canvas_viewport.y);
  SDL_FRect pos_rect = {
      pos_.x + self_pos.x + canvas_o.x - (float)user_texture->w,
      pos_.y + self_pos.y + canvas_o.y - (float)user_texture->h,
      (float)user_texture->w,
      (float)user_texture->h,
  };
  Window::Render(user_texture, nullptr, &pos_rect);

  SDL_SetRenderClipRect(Window::renderer_, NULL);
}

namespace {

// maplegd MinimapWindow._get_portal_target：这个小地图传送门提示要显示的
// 目标地图名；返回空就不显示（无目标 / hideTooltip / market 前缀 / 特例）。
std::u16string MinimapPortalTooltip(uint32_t map_id, const GamePortal& portal) {
  if (portal.tm == 999999999 || portal.hide_tooltip) {
    return u"";
  }
  if (portal.pn.starts_with(u"market")) {
    return u"";
  }
  if ((map_id == 130000200 && portal.pn == u"st00") ||
      (map_id == 80002000 && portal.pn == u"out00")) {
    return u"";
  }
  return MinimapUiSystem::LoadMapName(static_cast<uint32_t>(portal.tm))
      .map_name;
}

}  // namespace

void MinimapUiSystem::RenderHoverTooltip() {
  if (disable_ || CursorGameInstance::cursor_ui_ != Render) {
    return;
  }
  if (LoadCanvasTexture() == nullptr) {
    return;
  }
  const auto canvas_o = LoadCanvasO();
  const auto viewport = LoadCanvasViewport();
  const SDL_FRect view_rect{
      pos_.x + canvas_o.x, pos_.y + canvas_o.y, viewport.w, viewport.h};
  const SDL_FPoint mouse = Window::mouse_pos_;
  if (!SDL_PointInRectFloat(&mouse, &view_rect)) {
    return;
  }
  // 鼠标在 canvas 图里的坐标（屏幕 → 画布，加上 viewport 的滚动）。
  const SDL_FPoint at{mouse.x - view_rect.x + viewport.x,
                      mouse.y - view_rect.y + viewport.y};
  // NPC：maplegd 的 NPC_HOVER = (-7,-11,9,12)。sdlMS 的 marker 点带
  // LoadCanvasPoint(..., 4, 2) 的偏移，换算后是相对点的 (-11,-13)。
  for (const auto& npcs : NpcGameInstance::data_) {
    for (const auto& npc : npcs) {
      const auto p = LoadCanvasPoint(npc.pos, 4, 2);
      const SDL_FRect box{p.x - 11.0f, p.y - 13.0f, 9.0f, 12.0f};
      if (!SDL_PointInRectFloat(&at, &box)) {
        continue;
      }
      const auto name = NpcGameInstance::LoadNpcText(npc.id, u"name");
      if (name.empty()) {
        continue;
      }
      // NPC 只显示一行名字，不带 func 职能；框和传送门完全一样。
      TooltipUiSystem::RenderMinimapName(mouse.x, mouse.y, name);
      return;
    }
  }
  // 传送门：只对画在地图上的 pt 2 生效；PORTAL_HOVER = (-8,-12,12,12)
  // 加 (4,2) 偏移后是相对点的 (-12,-14)。
  for (const auto& portal : PortalGameInstance::data_ | std::views::values) {
    if (portal.pt != 2) {
      continue;
    }
    const auto p = LoadCanvasPoint(portal.pos, 4, 2);
    const SDL_FRect box{p.x - 12.0f, p.y - 14.0f, 12.0f, 12.0f};
    if (!SDL_PointInRectFloat(&at, &box)) {
      continue;
    }
    const auto target =
        MinimapPortalTooltip(SceneSystemInstance::map_id_, portal);
    if (target.empty()) {
      continue;
    }
    TooltipUiSystem::RenderMinimapName(mouse.x, mouse.y, target);
    return;
  }
}

void MinimapUiSystem::RenderMark() {
  auto info_node = MapInfoGameInstance::Load(SceneSystemInstance::map_id_);
  auto* mark = info_node != nullptr ? info_node->get_child(u"mapMark")
                                    : nullptr;
  if (mark == nullptr || mark->type != wz::Type::String) {
    return;  // 这张图没有地图标记（移植地图常见）：不画标记，别解空
  }
  auto mark_str = static_cast<wz::Property<std::u16string>*>(mark)->get();
  auto mark_node = WzResource::map_->find(u"MapHelper.img/mark/" + mark_str);
  if (mark_node == nullptr) {
    return;
  }
  auto mark_texture = WzResource::LoadTexture(mark_node);
  if (mark_texture == nullptr) {
    return;
  }

  SDL_FRect pos_rect{pos_.x + 6, pos_.y + 24,
                     static_cast<float>(mark_texture->w),
                     static_cast<float>(mark_texture->h)};
  Window::Render(mark_texture, nullptr, &pos_rect);
}

MinimapUiSystem::MapName MinimapUiSystem::LoadMapName(uint32_t map_id) {
  static std::flat_map<uint32_t, MapName> cache;
  static bool built = false;
  if (!built) {
    built = true;
    auto node = WzResource::LoadStringNode(u"Map.img");
    if (node != nullptr) {
      for (auto [k, v] : *node->get_children()) {
        if (v.empty() || v[0] == nullptr) {
          continue;
        }
        for (auto [k2, v2] : *v[0]->get_children()) {
          if (v2.empty() || v2[0] == nullptr) {
            continue;
          }
          // 只认纯数字的 map id，避免某条数据不是数字时 stoi 抛异常。
          const bool digits =
              !k2.empty() && std::ranges::all_of(k2, [](char16_t c) {
                return c >= u'0' && c <= u'9';
              });
          if (!digits) {
            continue;
          }
          auto* street = v2[0]->get_child(u"streetName");
          auto* name = v2[0]->get_child(u"mapName");
          if (street == nullptr || name == nullptr) {
            continue;
          }
          auto id = std::stoul(std::string{k2.begin(), k2.end()});
          MapName desc;
          desc.street_name =
              static_cast<wz::Property<std::u16string>*>(street)->get();
          desc.map_name =
              static_cast<wz::Property<std::u16string>*>(name)->get();
          if (auto d = v2[0]->get_child(u"mapDesc")) {
            desc.map_desc = TextGameInstance::LoadRstr(d);
          }
          cache[static_cast<uint32_t>(id)] = desc;
        }
      }
    }
  }
  // 移植地图的传送门可能指向本端不存在的目标图（例如 095 的 101000000）：
  // 查不到名字就返回空名，不能用 flat_map::at 抛 out_of_range（会 terminate）。
  auto it = cache.find(map_id);
  return it != cache.end() ? it->second : MapName{};
}

void MinimapUiSystem::RenderName() {
  auto map_id = SceneSystemInstance::map_id_;
  auto map_d = LoadMapName(map_id);
  Freetype::LoadSize(14);
  auto w = Freetype::LoadW(map_d.street_name);
  auto h = Freetype::LoadLh();
  Freetype::LoadColor(0, 0, 0, 255);
  auto x = pos_.x + 49;
  auto y = pos_.y + 25;
  Freetype::DrawLine(map_d.street_name, x, y);
  x = pos_.x + 48;
  y = pos_.y + 24;
  Freetype::LoadColor(255, 255, 255, 255);
  Freetype::DrawLine(map_d.street_name, x, y);

  Freetype::LoadColor(0, 0, 0, 255);
  x = pos_.x + 49;
  y += h;
  Freetype::DrawLine(map_d.map_name, x, y);

  x = pos_.x + 48;
  y -= 1;
  Freetype::LoadColor(255, 255, 255, 255);
  Freetype::DrawLine(map_d.map_name, x, y);
}

void MinimapUiSystem::RenderCanvas() {
  auto canvas_texture = LoadCanvasTexture();
  auto canvas_viewport = LoadCanvasViewport();
  SDL_FRect src_rect{
      canvas_viewport.x,
      canvas_viewport.y,
      static_cast<float>(canvas_viewport.w),
      static_cast<float>(canvas_viewport.h),
  };

  auto canvas_o = LoadCanvasO();
  SDL_FRect pos_rect{
      pos_.x + canvas_o.x,
      pos_.y + canvas_o.y,
      static_cast<float>(canvas_viewport.w),
      static_cast<float>(canvas_viewport.h),
  };

  Window::Render(canvas_texture, &src_rect, &pos_rect);
}

bool MinimapUiSystem::Render() {
  if (Window::picture_mode_) {
    return true;
  }
  if (!disable_) {
    if (max_) {
      RenderMaxBackgrnd();
      RenderMark();
      RenderName();
    } else {
      RenderMinBackgrnd();
    }
    RenderCanvas();
    RenderCanvasLife();
  } else {
    RenderMini();
  }
  RenderUI();
  RenderHoverTooltip();
  return true;
}

bool MinimapUiSystem::CursorIn() {
  SDL_FRect pos_rect;
  if (disable_) {
    auto wh = LoadWh();
    pos_rect = {pos_.x, pos_.y, wh.x, wh.y};
  } else if (!max_) {
    pos_rect = {pos_.x, pos_.y, backgrnd_min_wh.x, backgrnd_min_wh.y};
  } else {
    pos_rect = {pos_.x, pos_.y, backgrnd_max_wh.x, backgrnd_max_wh.y};
  }
  return SDL_PointInRectFloat(&Window::mouse_pos_, &pos_rect);
}

void MinimapUiSystem::EventWorldMap() {
  WorldmapUiSystem::Toggle();
  return;
}

void MinimapUiSystem::EventMin() {
  if (disable_) {
    if (LoadCanvasTexture() == nullptr) {
      return;
    }
    disable_ = false;
    max_ = false;
  } else if (max_) {
    max_ = false;
  } else {
    disable_ = true;
  }
  auto& camera = CameraGameInstance::camera_;
  auto [w, h] = LoadWh();
  pos_.x = std::clamp(pos_.x, (float)0, camera.w - w);
  pos_.y = std::clamp(pos_.y, (float)0, camera.h - h);
  return;
}

void MinimapUiSystem::EventMax() {
  if (disable_) {
    if (LoadCanvasTexture() == nullptr) {
      return;
    }
    disable_ = false;
    max_ = false;
  } else {
    max_ = true;
  }
  auto& camera = CameraGameInstance::camera_;
  auto [w, h] = LoadWh();
  pos_.x = std::clamp(pos_.x, (float)0, camera.w - w);
  pos_.y = std::clamp(pos_.y, (float)0, camera.h - h);
  return;
}

void MinimapUiSystem::Cycle() {
  // 与 095 的三态小地图一致：Max / Min / 关闭标题条。
  if (disable_) {
    if (LoadCanvasTexture() == nullptr) {
      return;
    }
    disable_ = false;
    max_ = true;
  } else if (max_) {
    max_ = false;
  } else {
    disable_ = true;
  }
  auto& camera = CameraGameInstance::camera_;
  auto [w, h] = LoadWh();
  pos_.x = std::clamp(pos_.x, (float)0, camera.w - w);
  pos_.y = std::clamp(pos_.y, (float)0, camera.h - h);
}

bool MinimapUiSystem::EventUI(SDL_Event* event) {
  return DispatchButtonClick(GetComponent(), true);
}

void MinimapUiSystem::EventTop() {
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
  }
}

void MinimapUiSystem::EventDragStart(SDL_Event* event) {
  auto w = LoadWh().x;
  SDL_FRect pos_rect = {pos_.x, pos_.y, w, 20};
  SDL_FPoint mouse_pos = {event->button.x, event->button.y};
  if (SDL_PointInRectFloat(&mouse_pos, &pos_rect)) {
    drag_ = {pos_.x - event->button.x, pos_.y - event->button.y};
  }
  return;
}

void MinimapUiSystem::EventDragEnd() {
  drag_ = std::nullopt;
  return;
}

SDL_FPoint MinimapUiSystem::LoadWh() {
  if (disable_) {
    auto map_id = SceneSystemInstance::map_id_;
    auto MapName = LoadMapName(map_id);
    auto s1 = MapName.street_name;
    auto s2 = MapName.map_name;
    auto s = s1 + u":" + s2;
    Freetype::LoadSize(14);
    // 最小化标题条额外加宽 20 像素，容纳 WorldMap/Min/Max 三个按钮。
    SDL_FPoint r{Freetype::LoadW(s) + 92, 20};
    return r;
  } else if (max_) {
    return backgrnd_max_wh;
  } else {
    return backgrnd_min_wh;
  }
}

void MinimapUiSystem::EventDragMove(SDL_Event* event) {
  if (drag_.has_value()) {
    const auto [w, h] = LoadWh();
    pos_ = WindowPositionMemory::Drag(
        &Render, {event->motion.x + drag_->x, event->motion.y + drag_->y}, w,
        h);
  }
  return;
}

void MinimapUiSystem::EventMotionBtAudio(SDL_Event* event) {
  static int8_t bt_audio = -1;
  int8_t bt_in = static_cast<int8_t>(ButtonHoverIndex(GetComponent()));
  if (bt_in != -1 && bt_audio != bt_in) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseOver");
  }
  bt_audio = bt_in;
}

bool MinimapUiSystem::Event(SDL_Event* event) {
  bool r = true;
  switch (event->type) {
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        if (CursorGameInstance::cursor_ui_ == Render) {
          EventTop();
          EventDragStart(event);
          r = false;
        }
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        if (CursorGameInstance::cursor_ui_ == Render) {
          r = !EventUI(event);
        }
        EventDragEnd();
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      EventMotionBtAudio(event);
      EventDragMove(event);
      break;
    }
    default: {
      break;
    }
  }

  return r;
}

void MinimapUiSystem::Load() {
  auto map_id = SceneSystemInstance::map_id_;
  WorldmapUiSystem::SetMap(map_id);

  auto MapName = LoadMapName(map_id);
  auto m_name = MapName.map_name;
  auto s_name = MapName.street_name;

  Freetype::LoadSize(14);
  auto m_w = Freetype::LoadW(m_name) + 53;
  auto s_w = Freetype::LoadW(s_name) + 53;

  auto w = std::max(m_w, s_w);
  backgrnd_max_wh.x = std::max(w, 240.0f);
  backgrnd_min_wh.x = std::max(w, 240.0f);

  if (auto texture = LoadCanvasTexture()) {
    backgrnd_max_wh.y = std::clamp(texture->h, 180, 220);
    backgrnd_min_wh.y = std::clamp(texture->h, 180, 220);
    max_ = true;
    disable_ = false;
  } else {
    max_ = false;
    disable_ = true;
  }
}

}  // namespace sdlms
