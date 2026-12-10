#include "src/client/system/ui/party_hp_ui_system.h"

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/party_game_instance.h"
#include "src/client/system/logic/cursor_logic_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/render/character_render_system.h"
#include "src/client/system/ui/user_list_ui_system.h"
#include "src/client/system/system.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_heartbeat_instance.h"
#include "src/server/server_main.h"

#include <SDL3/SDL_render.h>

#include <algorithm>
#include <cmath>
#include <ranges>
#include <string>

namespace sdlms {

namespace {

// 参考图量取（窗口坐标，含 7px 边框）：
//   名字字形第一行 y=17，行距 24 → 17/41/65/89
//   HP 条外框 y=16（13 高），红色内层从 19 起
//   图标 ✚ y=17..23，★ 15x14 居中于名字行
constexpr float kRowH = 24;       // 行距
constexpr float kTopPad = 3;      // 顶部留白
constexpr float kBottomPad = 8;   // 底部留白（含下边框）
constexpr float kIconX = 8;       // 图标左边缘
constexpr float kNameX = 29;      // 名字左边缘
constexpr float kBarGap = 10;     // 名字与 HP 条之间的间距
constexpr float kBarW = 93;       // HP 条宽度
constexpr float kBarH = 13;
constexpr float kBarRight = 8;    // HP 条距窗口右边
constexpr float kMinW = 150;      // 窗口最小宽度

}  // namespace

SDL_FPoint PartyHpUiSystem::LoadWh() {
  float name_w = 60.0f;
  size_t count = 0;
  if (PartyGameInstance::data_.has_value()) {
    const auto& party = PartyGameInstance::data_.value();
    count = party.members.size();
    Freetype::LoadSize(12);
    for (const auto& m : party.members) {
      if (m.player.character == nullptr) {
        continue;
      }
      std::u16string name{m.player.character->name.begin(),
                          m.player.character->name.end()};
      name_w = std::max(name_w, Freetype::LoadW(name));
    }
  }
  const float needed = kNameX + name_w + kBarGap + kBarW + kBarRight;
  const float w = std::max(kMinW, needed);
  const float h = kTopPad + kRowH * static_cast<float>(count) + kBottomPad;
  return {w, h};
}

namespace {

// PartyHP.img 九宫格背景（c 中心平铺，n/s/w/e 拉伸，四角原样）
void RenderBackgrnd(float x, float y, float w, float h) {
  static auto nw = WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/nw"));
  static auto n = WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/n"));
  static auto ne = WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/ne"));
  static auto sw = WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/sw"));
  static auto s = WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/s"));
  static auto se = WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/se"));
  static auto wst = WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/w"));
  static auto est = WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/e"));
  static auto c = WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/c"));
  if (nw == nullptr || c == nullptr) {
    return;
  }
  auto blit = [](SDL_Texture* tex, float px, float py, float pw = 0, float ph = 0) {
    if (tex == nullptr) {
      return;
    }
    SDL_FRect r{px, py, pw > 0 ? pw : static_cast<float>(tex->w),
                ph > 0 ? ph : static_cast<float>(tex->h)};
    Window::Render(tex, nullptr, &r);
  };
  const float iw = w - static_cast<float>(nw->w) - static_cast<float>(ne->w);
  const float ih = h - static_cast<float>(nw->h) - static_cast<float>(sw->h);
  blit(nw, x, y);
  blit(n, x + nw->w, y, iw, static_cast<float>(n->h));
  blit(ne, x + w - ne->w, y);
  blit(wst, x, y + nw->h, static_cast<float>(wst->w), ih);
  blit(c, x + nw->w, y + nw->h, iw, ih);
  blit(est, x + w - est->w, y + ne->h, static_cast<float>(est->w), ih);
  blit(sw, x, y + h - sw->h);
  blit(s, x + sw->w, y + h - s->h, iw, static_cast<float>(s->h));
  blit(se, x + w - se->w, y + h - se->h);
}

// 队员行：图标 + 名字 + GaugeBar 血条
void RenderMembers() {
  if (!PartyGameInstance::data_.has_value()) {
    return;
  }
  const auto& party = PartyGameInstance::data_.value();
  static auto boss_on = WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/bossOn"));
  static auto boss_off = WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/bossOff"));
  static auto user_on = WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/userOn"));
  static auto user_off = WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/userOff"));
  static auto bar = WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/GaugeBar/bar"));
  static auto gauge = WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/GaugeBar/gauge"));
  static auto grad = WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/GaugeBar/graduation"));

  auto blit = [](SDL_Texture* tex, float px, float py, float pw = 0, float ph = 0) {
    if (tex == nullptr) {
      return;
    }
    SDL_FRect r{px, py, pw > 0 ? pw : static_cast<float>(tex->w),
                ph > 0 ? ph : static_cast<float>(tex->h)};
    Window::Render(tex, nullptr, &r);
  };

  Freetype::LoadSize(12);

  float max_name_w = 0.0f;
  for (const auto& mm : party.members) {
    if (mm.player.character == nullptr) {
      continue;
    }
    std::u16string n{mm.player.character->name.begin(),
                     mm.player.character->name.end()};
    max_name_w = std::max(max_name_w, Freetype::LoadW(n));
  }
  const float bar_x = PartyHpUiSystem::pos_.x + kNameX + max_name_w + kBarGap;
  for (size_t i = 0; i < party.members.size(); ++i) {
    const auto& m = party.members[i];
    const float row_y = PartyHpUiSystem::pos_.y + kTopPad +
                        kRowH * static_cast<float>(i);
    const bool captain = m.player.client_id == party.captain_id;
    // 星标(15x14) 和 ✚(7x7) 中心 x 对齐到同一个图标槽（宽 15）
    const float icon_cx = PartyHpUiSystem::pos_.x + kIconX + 7.5f;
    if (captain) {
      auto* tex = m.online ? boss_on : boss_off;
      const float iw = tex != nullptr ? static_cast<float>(tex->w) : 15.0f;
      blit(tex, std::round(icon_cx - iw / 2.0f), row_y + 9);
    } else {
      auto* tex = m.online ? user_on : user_off;
      const float iw = tex != nullptr ? static_cast<float>(tex->w) : 7.0f;
      blit(tex, std::round(icon_cx - iw / 2.0f), row_y + 11);
    }
    std::u16string name;
    if (m.player.character != nullptr) {
      name.assign(m.player.character->name.begin(),
                  m.player.character->name.end());
    }
    if (m.online) {
      Freetype::LoadColor(0, 0, 0, 255);
    } else {
      Freetype::LoadColor(130, 130, 130, 255);
    }
    Freetype::DrawLine(name, PartyHpUiSystem::pos_.x + kNameX, row_y + 7);

    // HP 条：bar（底槽）→ gauge（按比例）→ graduation（外框压最上）
    const float bar_y = row_y + 8;
    float ratio = m.max_hp > 0 ? static_cast<float>(m.hp) /
                                     static_cast<float>(m.max_hp)
                               : 0.0f;
    ratio = std::clamp(ratio, 0.0f, 1.0f);
    // 是否和自己同一张地图：不在 others_ 里说明不同地图（自己恒为同图）
    const bool same_map =
        m.online && (m.player.client_id == ServerMain::local_addr_ ||
                     CharacterGameInstance::others_.contains(m.player.client_id));
    blit(bar, bar_x + 3, bar_y + 3, kBarW - 6, 7);
    // 同地图才画红色 gauge；不同地图只留 bar 的灰色底（095 表现）
    if (gauge != nullptr && m.online && ratio > 0.0f && same_map) {
      blit(gauge, bar_x + 3, bar_y + 3, (kBarW - 6) * ratio, 7);
    }
    blit(grad, bar_x, bar_y, kBarW, kBarH);
  }
}

}  // namespace

bool PartyHpUiSystem::Render() {
  // 队伍窗口里 Display HP 取消勾选时不显示队伍血条窗口
  if (!UserListUiSystem::show_hp_) {
    return true;
  }
  if (!ServerHeartbeatInstance::client_started) {
    return true;
  }
  // 队友头顶的 GaugeBar2 血条（实现在 CharacterRenderSystem 里）
  CharacterRenderSystem::RenderPartyHpBars();
  if (!PartyGameInstance::data_.has_value()) {
    return true;
  }
  const auto [w, h] = LoadWh();
  RenderBackgrnd(pos_.x, pos_.y, w, h);
  RenderMembers();
  return true;
}

bool PartyHpUiSystem::Event(SDL_Event* event) {
  // Must mirror Render(): a hidden panel has to swallow nothing.
  if (!UserListUiSystem::show_hp_) {
    return true;
  }
  if (!ServerHeartbeatInstance::client_started) {
    return true;
  }
  switch (event->type) {
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (event->button.button != SDL_BUTTON_LEFT) {
        break;
      }
      // 没有队伍 / 队伍为空时不显示窗口，也不响应拖拽
      if (!PartyGameInstance::data_.has_value() ||
          PartyGameInstance::data_->members.empty()) {
        break;
      }
      // 整块面板都能拖（高度至少 60，避免成员少时拖不到）
      const auto [w, h] = LoadWh();
      const float hit_h = std::max(h, 60.0f);
      SDL_FRect panel{pos_.x, pos_.y, w, hit_h};
      SDL_FPoint mp{event->button.x, event->button.y};
      if (SDL_PointInRectFloat(&mp, &panel)) {
        // 只在还没置顶时调用一次；反复 erase/insert 会破坏后续事件分发
        if (System::event_systems_.empty() ||
            System::event_systems_.front() != &Event) {
          EventTop();
        }
        drag_ = {pos_.x - event->button.x, pos_.y - event->button.y};
        // 点在 PartyHpUiSystem 面板内：消费掉这次点击，不让事件穿透到下层 UI
        return false;
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      const bool was_dragging = drag_.has_value();
      drag_ = std::nullopt;
      if (was_dragging) {
        return false;  // 拖拽结束事件也消费掉，避免下层 UI 收到
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      if (drag_.has_value()) {
        pos_ = {event->motion.x + drag_->x, event->motion.y + drag_->y};
        return false;  // 拖拽中的移动事件不往下传
      }
      // 鼠标悬停在面板内时也不让下层 UI 收到移动（避免它们误判 hover）
      {
        const auto [mw, mh] = LoadWh();
        SDL_FRect area{pos_.x, pos_.y, mw, std::max(mh, 60.0f)};
        SDL_FPoint mp{event->motion.x, event->motion.y};
        if (SDL_PointInRectFloat(&mp, &area)) {
          return false;
        }
      }
      break;
    }
    default:
      break;
  }
  return true;
}

void PartyHpUiSystem::EventTop() {
  // 参考 SkillUiSystem::EventTop：
  // 渲染插到光标之前，事件插到事件链最前面
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  auto it = std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
  }
}

void PartyHpUiSystem::Open() {
  auto it = std::ranges::find(System::render_systems_, &Render);
  if (it != System::render_systems_.end()) {
    return;
  }
  it = std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
    AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
  }
}

void PartyHpUiSystem::Close() {
  const bool was_open = std::ranges::contains(System::render_systems_, &Render);
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  drag_ = std::nullopt;
  if (was_open) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
  }
}

void PartyHpUiSystem::Toggle() {
  if (std::ranges::contains(System::render_systems_, &Render)) {
    Close();
  } else {
    Open();
  }
}

}  // namespace sdlms
