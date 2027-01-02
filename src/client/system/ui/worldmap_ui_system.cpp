#include "src/client/system/ui/worldmap_ui_system.h"

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/party_game_instance.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/client/system/ui/minimap_ui_system.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system/ui/tooltip_ui_system.h"
#include "src/client/system/ui/window_position_memory.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/wz/wz_value.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_main.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>
#include <wz/Property.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <flat_map>
#include <flat_set>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

void WorldmapUiSystem::RenderBackgrnd() {
  auto wh = LoadWh();
  auto w = wh.x;
  auto h = wh.y;
  static auto bord_node = WzResource::ui_->find(u"WorldMap.img/Border");
  static auto lt = WzResource::LoadTexture(bord_node->get_child(u"0"));
  static auto t = WzResource::LoadTexture(bord_node->get_child(u"1"));
  static auto rt = WzResource::LoadTexture(bord_node->get_child(u"2"));
  static auto lm = WzResource::LoadTexture(bord_node->get_child(u"3"));
  static auto rm = WzResource::LoadTexture(bord_node->get_child(u"4"));
  static auto lb = WzResource::LoadTexture(bord_node->get_child(u"5"));
  static auto b = WzResource::LoadTexture(bord_node->get_child(u"6"));
  static auto rb = WzResource::LoadTexture(bord_node->get_child(u"7"));
  static auto title =
      WzResource::LoadTexture(WzResource::ui_->find(u"WorldMap.img/title"));

  SDL_FRect pos_rect = {pos_.x, pos_.y, (float)lt->w, (float)lt->h};
  Window::Render(lt, nullptr, &pos_rect);
  pos_rect = {pos_.x + 7, pos_.y, static_cast<float>(w - 14), (float)t->h};
  Window::Render(t, nullptr, &pos_rect);
  pos_rect = {pos_.x + w - 7, pos_.y, static_cast<float>(rt->w), (float)t->h};
  Window::Render(rt, nullptr, &pos_rect);
  pos_rect = {pos_.x, pos_.y + 32, static_cast<float>(lm->w),
              (float)h - b->h - 32};
  Window::Render(lm, nullptr, &pos_rect);
  pos_rect = {pos_.x + w - 7, pos_.y + 32, static_cast<float>(rm->w),
              (float)h - b->h - 32};
  Window::Render(rm, nullptr, &pos_rect);
  pos_rect = {pos_.x, pos_.y + h - b->h, static_cast<float>(lb->w),
              (float)lb->h};
  Window::Render(lb, nullptr, &pos_rect);
  pos_rect = {pos_.x + 7, pos_.y + h - b->h, static_cast<float>(w - 14),
              (float)b->h};
  Window::Render(b, nullptr, &pos_rect);
  pos_rect = {pos_.x + w - 7, pos_.y + h - b->h, static_cast<float>(rb->w),
              (float)rb->h};
  Window::Render(rb, nullptr, &pos_rect);
  // 与背包栏“背包”相同的 12px 宋体，白带 y=5..18 内上下各留 1px。
  pos_rect = {static_cast<float>((int32_t)pos_.x + 10),
              static_cast<float>((int32_t)pos_.y + 6),
              static_cast<float>(title->w), (float)title->h};
  Window::Render(title, nullptr, &pos_rect);
}

namespace {
// WorldMap 的 MapList/mapNo 里，同一批地图 ID 有时是 Int、有时是 Long
// （例如 WorldMap001 的浅滩/禁忌的入口等条目）。统一按数值读取。
std::optional<uint32_t> ReadMapNo(wz::Node* node) {
  if (node == nullptr) {
    return std::nullopt;
  }
  switch (node->type) {
    case wz::Type::Int:
      return static_cast<uint32_t>(
          static_cast<wz::Property<int32_t>*>(node)->get());
    case wz::Type::UnsignedShort:
      return static_cast<uint32_t>(
          static_cast<wz::Property<uint16_t>*>(node)->get());
    case wz::Type::Long: {
      const int64_t id = static_cast<wz::Property<int64_t>*>(node)->get();
      if (id < 0 || id > 0xFFFFFFFFLL) {
        return std::nullopt;
      }
      return static_cast<uint32_t>(id);
    }
    default:
      return std::nullopt;
  }
}

std::u16string FindWorldMapPath(uint32_t map_id) {
  static std::flat_map<uint32_t, std::u16string> cache;
  if (auto it = cache.find(map_id); it != cache.end()) {
    return it->second;
  }

  auto* root = WzResource::map_->find(u"WorldMap");
  if (root != nullptr && root->get_children() != nullptr) {
    for (const auto& [name, nodes] : *root->get_children()) {
      (void)nodes;
      auto* image = WzResource::map_->find(u"WorldMap/" + name);
      if (image == nullptr) {
        continue;
      }
      auto* list = image->find(u"MapList");
      if (list == nullptr || list->get_children() == nullptr) {
        continue;
      }
      for (const auto& [key, values] : *list->get_children()) {
        (void)key;
        if (values.empty() || values[0] == nullptr) {
          continue;
        }
        auto* map_no = values[0]->get_child(u"mapNo");
        if (map_no == nullptr) {
          continue;
        }
        if (const auto id = ReadMapNo(map_no); id.has_value()) {
          if (*id == map_id) {
            cache[map_id] = name;
            return name;
          }
          continue;
        }
        if (map_no->get_children() == nullptr) {
          continue;
        }
        for (const auto& [map_key, map_nodes] : *map_no->get_children()) {
          (void)map_key;
          if (map_nodes.empty() || map_nodes[0] == nullptr) {
            continue;
          }
          const auto id = ReadMapNo(map_nodes[0]);
          if (!id.has_value()) {
            continue;
          }
          if (*id == map_id) {
            cache[map_id] = name;
            return name;
          }
        }
      }
    }
  }
  cache[map_id] = u"WorldMap000.img";
  return u"WorldMap000.img";
}
}  // namespace

namespace {

struct WorldMapMarkerFrame {
  SDL_Texture* texture = nullptr;
  SDL_FPoint origin = {0.0f, 0.0f};
  uint32_t delay = 0;
};

// worldMap/curPos、worldMap/partyPos 都是逐帧换了 origin、同一张图上下浮动的
// 动画（095 CAnimationDisplayer::LoadLayer）。这里按 WZ 的顺序读出每帧的
// origin/delay（和 maplegd 的 SpriteAnimationData 一样），不再写死帧数/节奏。
std::vector<WorldMapMarkerFrame> LoadWorldMapMarkerFrames(
    const char16_t* name) {
  std::vector<WorldMapMarkerFrame> frames;
  auto* point_node = WzResource::map_->find(
      std::u16string(u"MapHelper.img/worldMap/") + name);
  if (point_node == nullptr || point_node->children_count() == 0) {
    return frames;
  }
  for (size_t i = 0; i < point_node->children_count(); ++i) {
    auto* node = point_node->get_child(std::to_string(i));
    if (node == nullptr) {
      continue;
    }
    auto* texture = WzResource::LoadTexture(node);
    if (texture == nullptr) {
      continue;
    }
    SDL_FPoint origin{0.0f, 0.0f};
    if (auto* origin_node = node->get_child(u"origin");
        origin_node != nullptr) {
      origin = WzResource::LoadFpoint(origin_node);
    }
    int32_t delay = WzGetInt(node->get_child(u"delay"), 200);
    if (delay <= 0) {
      delay = 200;
    }
    frames.push_back({texture, origin, static_cast<uint32_t>(delay)});
  }
  return frames;
}

// 按 WZ 帧 delay 循环播放一个动画 marker；origin 决定 marker 的哪一点对准
// spot。和 095 的 RelMove(spot - canvas.origin)、maplegd 的 at - frame.origin
// 用同一个锚点。
void RenderWorldMapMarker(const std::vector<WorldMapMarkerFrame>& frames,
                          SDL_FPoint point) {
  if (frames.empty()) {
    return;
  }
  uint64_t total = 0;
  for (const auto& frame : frames) {
    total += frame.delay;
  }
  if (total == 0) {
    return;
  }
  uint64_t t = Window::dt_now_ % total;
  const WorldMapMarkerFrame* frame = &frames.back();
  for (const auto& candidate : frames) {
    if (t < candidate.delay) {
      frame = &candidate;
      break;
    }
    t -= candidate.delay;
  }
  SDL_FRect pos_rect{
      point.x - frame->origin.x,
      point.y - frame->origin.y,
      static_cast<float>(frame->texture->w),
      static_cast<float>(frame->texture->h),
  };
  Window::Render(frame->texture, nullptr, &pos_rect);
}

// 队友（排除自己）当前所在的全部地图 ID。同一 spot 上只要有一个队友就画
// 一个 partyPos（095 是 wmi->ePosType = LIMITED_FIRST_CASH，每 spot 一个）。
std::flat_set<uint32_t> PartyMemberMapIds() {
  std::flat_set<uint32_t> maps;
  const auto& party = PartyGameInstance::data_;
  if (!party.has_value()) {
    return maps;
  }
  for (const auto& member : party->members) {
    if (!member.online || member.map_id == 0 ||
        member.player.client_id == ServerMain::local_addr_) {
      continue;
    }
    maps.insert(member.map_id);
  }
  return maps;
}

}  // namespace

static const SDL_FPoint map_offset = {6, 30};

static uint32_t spot_info_id;

void WorldmapUiSystem::RenderSpot() {
  struct WorldmapSpot {
    SDL_FPoint pos;
    uint8_t type;
    std::flat_set<uint32_t> map_id;
  };
  spot_info_id = 0;
  static std::flat_map<std::u16string, std::vector<WorldmapSpot>> spot_cache;
  if (!spot_cache.contains(path_)) {
    auto* spot_node =
        WzResource::map_->find(u"WorldMap/" + path_ + u"/MapList");
    if (spot_node == nullptr || spot_node->get_children() == nullptr) {
      return;
    }
    for (auto [k, v] : *spot_node->get_children()) {
      WorldmapSpot wsp;
      auto vec =
          static_cast<wz::Property<wz::WzVec2D>*>(v[0]->get_child(u"spot"))
              ->get();
      wsp.pos = {static_cast<float>(vec.x), static_cast<float>(vec.y)};
      wsp.type =
          static_cast<wz::Property<int>*>(v[0]->get_child("type"))->get();
      auto* map_no = v[0]->get_child(u"mapNo");
      if (map_no != nullptr) {
        if (const auto id = ReadMapNo(map_no); id.has_value()) {
          wsp.map_id.insert(*id);
        } else if (map_no->get_children() != nullptr) {
          for (auto [m, mid] : *map_no->get_children()) {
            if (mid.empty() || mid[0] == nullptr) {
              continue;
            }
            if (const auto id = ReadMapNo(mid[0]); id.has_value()) {
              wsp.map_id.insert(*id);
            }
          }
        }
      }
      spot_cache[path_].push_back(wsp);
    }
  }
  const auto& spots = spot_cache.at(path_);
  static auto texture_node = WzResource::map_->find("MapHelper.img/worldMap");
  static std::vector<SDL_Texture*> map_img_array;
  if (map_img_array.empty()) {
    auto* images = texture_node->find(u"mapImage");
    if (images != nullptr && images->get_children() != nullptr) {
      for (const auto& [key, values] : *images->get_children()) {
        (void)key;
        if (values.empty() || values[0] == nullptr) {
          map_img_array.push_back(nullptr);
          continue;
        }
        map_img_array.push_back(WzResource::LoadTexture(values[0]));
      }
    }
  }
  auto wh = LoadWh();
  auto map_ox = (wh.x - 12) / 2;
  auto map_oy = (wh.y - 44) / 2;

  auto& mouse_pos = Window::mouse_pos_;
  const auto party_maps = PartyMemberMapIds();
  struct SpotMarker {
    SDL_FPoint at;
    bool current;
  };
  std::vector<SpotMarker> markers;
  for (const auto& spot : spots) {
    if (spot.type >= map_img_array.size()) {
      continue;
    }
    auto* texture = map_img_array[spot.type];
    if (texture == nullptr) {
      continue;
    }
    SDL_FRect pos_rect = {
        static_cast<float>(int(pos_.x + map_ox + spot.pos.x + map_offset.x -
                               (float)texture->w / 2)),
        static_cast<float>(int(pos_.y + map_oy + spot.pos.y + map_offset.y -
                               (float)texture->h / 2)),
        static_cast<float>(texture->w), (float)texture->h};
    // 和原版 CWorldMapDlg/SetWorldMap 一样，marker 的锚点是 spot 图标
    // 顶边的中点；marker 自己的 origin 决定悬浮/指向。
    const SDL_FPoint marker_at = {
        pos_rect.x + static_cast<float>(texture->w) / 2,
        pos_rect.y,
    };
    Window::Render(texture, nullptr, &pos_rect);
    pos_rect.x -= 5;
    pos_rect.y -= 5;
    pos_rect.w += 5;
    pos_rect.h += 5;
    if (SDL_PointInRectFloat(&mouse_pos, &pos_rect)) {
      spot_info_id = *spot.map_id.begin();
    }
    // 095 每个 spot 只有一个 ePosType：自己的 LIMITED（curPos）优先，其次
    // 才是队友的 LIMITED_FIRST_CASH（partyPos）；同一 spot 多名队友只画
    // 一个 partyPos。这里必须收集到所有 spot 画完之后再画，不能让后面的
    // mapImage 把 marker 压在下面。
    if (spot.map_id.contains(SceneSystemInstance::map_id_)) {
      markers.push_back({marker_at, true});
    } else if (std::ranges::any_of(spot.map_id, [&](uint32_t id) {
                 return party_maps.contains(id);
               })) {
      markers.push_back({marker_at, false});
    }
  }
  for (const auto& marker : markers) {
    if (marker.current) {
      RenderCurPos(marker.at);
    } else {
      RenderPartyPos(marker.at);
    }
  }
}

void WorldmapUiSystem::RenderMap() {
  auto* back_node =
      WzResource::map_->find(u"WorldMap/" + path_ + u"/BaseImg/0");
  if (back_node == nullptr) {
    return;
  }
  auto* texture = WzResource::LoadTexture(back_node);
  if (texture == nullptr) {
    return;
  }
  SDL_FRect pos_rect = {pos_.x + map_offset.x, pos_.y + map_offset.y,
                        static_cast<float>(texture->w), (float)texture->h};
  Window::Render(texture, nullptr, &pos_rect);
}

void WorldmapUiSystem::RenderCurPos(SDL_FPoint point) {
  static const auto frames = LoadWorldMapMarkerFrames(u"curPos");
  RenderWorldMapMarker(frames, point);
}

void WorldmapUiSystem::RenderPartyPos(SDL_FPoint point) {
  static const auto frames = LoadWorldMapMarkerFrames(u"partyPos");
  RenderWorldMapMarker(frames, point);
}

bool WorldmapUiSystem::RenderSpotInfo() {
  if (CursorGameInstance::modal_overlay_ == nullptr &&
      CursorGameInstance::cursor_ui_ == Render && spot_info_id != 0) {
    const auto& mouse_pos = Window::mouse_pos_;
    TooltipUiSystem::RenderWorldMapInfo(spot_info_id, mouse_pos.x, mouse_pos.y);
  }
  return true;
}

UIComponents& WorldmapUiSystem::GetComponent() {
  const static std::array<Button::Callback, 1> kCallbacks = {
      EventClose,
  };

  components_.clear();
  // 构建按钮列表
  std::vector<wz::Node*> nodes = {
      WzResource::ui_->find(u"Basic.img/BtClose"),
  };
  auto [w, h] = LoadWh();
  std::vector<SDL_FRect> rects = {
      {w - 18, 6, 12, 12},  //
  };
  // 渲染所有按钮

  for (size_t i = 0; i < nodes.size(); ++i) {
    SDL_FRect rect = rects[i];
    rect.x += (int)pos_.x;
    rect.y += (int)pos_.y;
    Button button{.node = nodes[i],
                  .rect = rect,
                  .enable = true,
                  .focused = CursorGameInstance::cursor_ui_ == Render &&
                             !CursorGameInstance::modal_overlay_};
    components_.push_back(button);
    if (i < kCallbacks.size()) {
      std::get<Button>(components_.back()).callback = kCallbacks[i];
    }
  }
  return components_;
}



bool WorldmapUiSystem::Render() {
  RenderBackgrnd();
  RenderMap();
  RenderSpot();
  RenderUI();
  return true;
}

SDL_FPoint WorldmapUiSystem::LoadWh() {
  static std::flat_map<std::u16string, SDL_FPoint> whs;
  if (!whs.contains(path_)) {
    auto* back_node =
        WzResource::map_->find(u"WorldMap/" + path_ + u"/BaseImg/0");
    auto* texture =
        back_node == nullptr ? nullptr : WzResource::LoadTexture(back_node);
    if (texture == nullptr) {
      whs[path_] = SDL_FPoint{800.0f, 600.0f};
    } else {
      whs[path_] = SDL_FPoint{static_cast<float>(texture->w + 12),
                              static_cast<float>(texture->h + 44)};
    }
  }
  return whs.at(path_);
}

void WorldmapUiSystem::SetMap(uint32_t map_id) {
  path_ = FindWorldMapPath(map_id);
}
void WorldmapUiSystem::Open() {
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    if (!MinimapUiSystem::HasCanvas()) {
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kWorldmapDisable;
      NoticeUiSystem::Close();
      NoticeUiSystem::Open();
      return;
    }
    WorldmapUiSystem::path_ = FindWorldMapPath(SceneSystemInstance::map_id_);

    auto wh = LoadWh();
    auto& camera = CameraGameInstance::camera_;
    if (auto last = WindowPositionMemory::Load(&Render, wh.x, wh.y)) {
      pos_ = *last;
    } else {
      pos_.x = (camera.w - wh.x) / 2;
      pos_.y = (camera.h - wh.y) / 2;
    }

    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);

    EventMotion(nullptr);
    AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
  }
}

void WorldmapUiSystem::Close() {
  const bool was_open =
      std::ranges::contains(System::render_systems_, &Render);
  std::erase(System::render_systems_, Render);
  std::erase(System::render_systems_, RenderSpotInfo);
  std::erase(System::event_systems_, Event);

  EventDragEnd();
  if (was_open) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
  }
}

void WorldmapUiSystem::EventClose() {
  Close();
}

#ifndef NDEBUG
// 开发用：点大地图上的 spot 直接弹出"传送到该地图"的确认框，确认后跳图。
// 正式玩法里大地图只能看、不能传送，Release 构建整段不编译。
void WorldmapUiSystem::EventClickSpot() {
  if (spot_info_id != 0) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kWorldmapTeleport;
    NoticeUiSystem::data_ = spot_info_id;
    NoticeUiSystem::Close();
    NoticeUiSystem::Open();
  }
}
#endif  // !NDEBUG

bool WorldmapUiSystem::EventUI(SDL_Event* event) {
  if (DispatchButtonClick(GetComponent(), true)) {
    return true;
  }
#ifndef NDEBUG
  EventClickSpot();
#endif
  return false;
}


void WorldmapUiSystem::EventMotion(SDL_Event* event) {
  auto& sys = System::render_systems_;
  std::erase(sys, RenderSpotInfo);
  auto it = std::ranges::find(sys, &CursorRenderSystem::Render);
  if (it != sys.end()) {
    sys.insert(it, RenderSpotInfo);
  }
}

bool WorldmapUiSystem::Event(SDL_Event* event) {
  bool r = true;
  switch (event->type) {
    case SDL_EVENT_KEY_DOWN: {
      auto scan_code = event->key.scancode;
      switch (scan_code) {
        case SDL_SCANCODE_ESCAPE: {
          EventClose();
          return false;
          break;
        }
        default: {
          break;
        }
      }
      break;
    }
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
        r = !EventUI(event);
        EventDragEnd();
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      EventMotion(event);
      EventDragMove(event);
      break;
    }
    default: {
      break;
    }
  }

  return r;
}

bool WorldmapUiSystem::CursorIn() {
  auto wh = LoadWh();
  SDL_FRect pos_rect = {pos_.x, pos_.y, wh.x, wh.y};
  return SDL_PointInRectFloat(&Window::mouse_pos_, &pos_rect);
}

void WorldmapUiSystem::Toggle() {
  auto fn = &Render;
  if (std::ranges::contains(System::render_systems_, fn)) {
    Close();
  } else {
    Open();
  }
}

void WorldmapUiSystem::EventTop() {
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);

    EventMotion(nullptr);
  }
}

void WorldmapUiSystem::EventDragStart(SDL_Event* event) {
  auto wh = LoadWh();
  SDL_FRect pos_rect = {pos_.x, pos_.y, wh.x, 20};
  SDL_FPoint mouse_pos = {event->button.x, event->button.y};
  if (SDL_PointInRectFloat(&mouse_pos, &pos_rect)) {
    drag_ = {pos_.x - event->button.x, pos_.y - event->button.y};
  }
  return;
}

void WorldmapUiSystem::EventDragEnd() {
  drag_ = std::nullopt;
  return;
}

void WorldmapUiSystem::EventDragMove(SDL_Event* event) {
  if (drag_.has_value()) {
    const auto [w, h] = LoadWh();
    pos_ = WindowPositionMemory::Drag(
        &Render, {event->motion.x + drag_->x, event->motion.y + drag_->y}, w,
        h);
    WindowPositionMemory::Save(&Render, pos_);
  }
  return;
}

}  // namespace sdlms
