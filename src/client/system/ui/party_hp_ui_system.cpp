#include "src/client/system/ui/party_hp_ui_system.h"

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/party_game_instance.h"
#include "src/client/system/logic/cursor_logic_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/ui/user_list_ui_system.h"
#include "src/client/system/ui/window_position_memory.h"
#include "src/client/system/system.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_heartbeat_instance.h"
#include "src/server/server_main.h"

#include <SDL3/SDL_render.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <ranges>
#include <string>

namespace sdlms {

namespace {

using std::u16string;

// 版式基准照 maplegd（src/ui/party_hp_window.gd），按实机效果微调：
//   窗口 = max(150, 最宽名字 + 100) × (成员数 × 20 + 2)，最多 6 行。
//   一行的坐标都相对行顶（rowY = 行号 × 20）：
//     名字 (22, 1)、队长图标 (4, 4)、队员图标 (8, 8)、
//     血条 GaugeBar/bar (W-72, 8) 63x7、填充 gauge 同位置最多 64 宽、
//     外框 GaugeBar/graduation (W-75, 5) 69x13。
// 行高从 17 增加到 20，给 12 号字的上下留一点空隙。
constexpr float kRowH = 20.0f;
// 首行最上面的内容距窗口顶 4px（队长图标 y=4），末行最下面的内容距
// 行顶 18px；末尾只留 2px，使最后一行距窗口底也正好是 4px。
constexpr float kRowGap = 2.0f;  // 窗口高 = 行数 × 20 + 2
constexpr float kMinW = 150.0f;
constexpr float kNameMargin = 100.0f;
constexpr float kNameX = 22.0f;
// 12 号字（宋体）的字形可见区域中心在 DrawLine 的 y + 10 处；y=1 时
// 文字中心是 11，与左侧队长图标（4..18，中心 11）垂直居中对齐。
constexpr float kNameY = 1.0f;
constexpr float kLeaderX = 4.0f;
constexpr float kLeaderY = 4.0f;
constexpr float kMemberX = 8.0f;
constexpr float kMemberY = 8.0f;
constexpr float kBarFromRight = 72.0f;
constexpr float kBarY = 8.0f;
constexpr float kGradFromRight = 75.0f;
constexpr float kGradY = 5.0f;
constexpr int kFillWidth = 64;
constexpr size_t kMaxRows = 6;
// UiColors.AWAY_COLOR：不在同一张地图的成员用 #404040
constexpr uint8_t kAwayColor = 0x40;
// 首次出现的默认位置：屏幕右下角往回 (174, 218)。
constexpr float kDefaultFromCornerX = 174.0f;
constexpr float kDefaultFromCornerY = 218.0f;

SDL_Texture* LoadTex(const u16string& path) {
  auto* node = WzResource::ui_->find(path);
  return node != nullptr ? WzResource::LoadTexture(node) : nullptr;
}

void Blit(SDL_Texture* tex, float x, float y, float w = 0.0f, float h = 0.0f) {
  if (tex == nullptr) {
    return;
  }
  SDL_FRect r{x, y, w > 0.0f ? w : static_cast<float>(tex->w),
              h > 0.0f ? h : static_cast<float>(tex->h)};
  Window::Render(tex, nullptr, &r);
}

// PartyHP.img 九宫格：四角原样，n/s 横向拉伸，w/e/c 纵向拉伸。
// 实测图块尺寸：nw 5x7、n 1x7、ne 144x7、w 5x1、c 1x1、e 144x1、sw 5x7、s 1x7、se 144x7。
void RenderFrame(float x, float y, float w, float h) {
  static auto nw = LoadTex(u"PartyHP.img/nw");
  static auto n = LoadTex(u"PartyHP.img/n");
  static auto ne = LoadTex(u"PartyHP.img/ne");
  static auto wst = LoadTex(u"PartyHP.img/w");
  static auto c = LoadTex(u"PartyHP.img/c");
  static auto est = LoadTex(u"PartyHP.img/e");
  static auto sw = LoadTex(u"PartyHP.img/sw");
  static auto s = LoadTex(u"PartyHP.img/s");
  static auto se = LoadTex(u"PartyHP.img/se");
  if (nw == nullptr || ne == nullptr || sw == nullptr) {
    return;
  }
  const float left = static_cast<float>(nw->w);
  const float right = static_cast<float>(ne->w);
  const float top = static_cast<float>(nw->h);
  const float bottom = static_cast<float>(sw->h);
  // 窗口比四角还小时中间那一段会变成负数：裁成 0，别把纹理画反。
  const float mid_w = std::max(0.0f, w - left - right);
  const float mid_h = std::max(0.0f, h - top - bottom);
  Blit(nw, x, y);
  Blit(n, x + left, y, mid_w, static_cast<float>(n->h));
  Blit(ne, x + w - right, y);
  Blit(wst, x, y + top, static_cast<float>(wst->w), mid_h);
  Blit(c, x + left, y + top, mid_w, mid_h);
  Blit(est, x + w - right, y + top, static_cast<float>(est->w), mid_h);
  Blit(sw, x, y + h - bottom);
  Blit(s, x + left, y + h - bottom, mid_w, static_cast<float>(s->h));
  Blit(se, x + w - right, y + h - bottom);
}

// 血条填充宽度（maplegd PartyHpWindow.get_fill）：
//   自己按 HP 比例直取，别人先取整数百分比再换算（都是满格 64 像素）。
int FillWidth(uint32_t hp, uint32_t max_hp, bool own) {
  if (max_hp == 0) {
    return 0;
  }
  const uint32_t clamped = std::clamp(hp, 0u, max_hp);
  if (own) {
    return kFillWidth * static_cast<int>(clamped) / static_cast<int>(max_hp);
  }
  const int percent = 100 * static_cast<int>(clamped) / static_cast<int>(max_hp);
  return kFillWidth * percent / 100;
}

// 一行：图标 + 名字 + 血条 + 填充 + 外框。row_y 就是这一行的顶边。
void RenderRow(float wx, float row_y, float win_w, const GamePartyMember& member,
               bool leader) {
  const bool own = member.player.client_id == ServerMain::local_addr_;
  // 同图判断：自己在哪都在图里，别人看 others_ 里有没有（离线肯定没有）。
  const bool in_map =
      own || (member.online &&
              CharacterGameInstance::others_.contains(member.player.client_id));

  // 图标：队长 bossOn（在线）/ bossOff（离线）；队员 userOn（同图）/
  // userOff（离线）；在线但在别的图不画图标（maplegd 同）。
  const char16_t* icon = nullptr;
  if (leader) {
    icon = (in_map || member.online) ? u"bossOn" : u"bossOff";
  } else if (in_map) {
    icon = u"userOn";
  } else if (!member.online) {
    icon = u"userOff";
  }
  if (icon != nullptr) {
    auto* tex = LoadTex(u"PartyHP.img/" + u16string(icon));
    Blit(tex, wx + (leader ? kLeaderX : kMemberX),
         row_y + (leader ? kLeaderY : kMemberY));
  }

  // 名字：同图成员黑色，其余 #404040。
  u16string name;
  if (member.player.character != nullptr) {
    name.assign(member.player.character->name.begin(),
                member.player.character->name.end());
  }
  const uint8_t color = in_map ? 0 : kAwayColor;
  Freetype::LoadColor(color, color, color, 255);
  Freetype::DrawLine(name, wx + kNameX, row_y + kNameY);

  // 血条：底槽 → 填充（只有自己/同图成员有值）→ 外框压最上。
  const float bar_x = wx + win_w - kBarFromRight;
  static auto bar = LoadTex(u"PartyHP.img/GaugeBar/bar");
  static auto gauge = LoadTex(u"PartyHP.img/GaugeBar/gauge");
  static auto grad = LoadTex(u"PartyHP.img/GaugeBar/graduation");
  Blit(bar, bar_x, row_y + kBarY);
  const int fill = in_map ? FillWidth(member.hp, member.max_hp, own) : 0;
  if (fill > 0 && gauge != nullptr) {
    Blit(gauge, bar_x, row_y + kBarY, static_cast<float>(fill),
         static_cast<float>(gauge->h));
  }
  Blit(grad, wx + win_w - kGradFromRight, row_y + kGradY);
}

void RenderMembers(float wx, float wy, float win_w) {
  auto& data = PartyGameInstance::data_;
  if (!data.has_value()) {
    return;
  }
  const auto& party = data.value();
  Freetype::LoadSize(12);
  const size_t shown = std::min(party.members.size(), kMaxRows);
  for (size_t i = 0; i < shown; ++i) {
    const auto& m = party.members[i];
    const bool leader = m.player.client_id == party.captain_id;
    RenderRow(wx, wy + kRowH * static_cast<float>(i), win_w, m, leader);
  }
}

}  // namespace

SDL_FPoint PartyHpUiSystem::LoadWh() {
  float widest = 0.0f;
  size_t count = 0;
  if (PartyGameInstance::data_.has_value()) {
    const auto& party = PartyGameInstance::data_.value();
    count = std::min(party.members.size(), kMaxRows);
    Freetype::LoadSize(12);
    for (const auto& m : party.members) {
      if (m.player.character == nullptr) {
        continue;
      }
      const u16string name{m.player.character->name.begin(),
                           m.player.character->name.end()};
      widest = std::max(widest, Freetype::LoadW(name));
    }
  }
  const float w = std::max(kMinW, std::ceil(widest) + kNameMargin);
  const float h = static_cast<float>(count) * kRowH + kRowGap;
  return {w, h};
}

bool PartyHpUiSystem::Render() {
  // 队伍窗口里 Display HP 取消勾选时不显示队伍血条窗口
  if (!UserListUiSystem::show_hp_) {
    return true;
  }
  if (!ServerHeartbeatInstance::client_started) {
    return true;
  }
  if (!PartyGameInstance::data_.has_value() ||
      PartyGameInstance::data_->members.empty()) {
    return true;
  }
  const auto [w, h] = LoadWh();
  // 第一次出现时贴到屏幕右下角（maplegd DEFAULT_FROM_CORNER 174, 218），
  // 之后成员增减都不动位置，只跟着拖拽走。
  if (!placed_) {
    placed_ = true;
    const auto& cam = CameraGameInstance::camera_;
    pos_ = {static_cast<float>(cam.w) - kDefaultFromCornerX,
            static_cast<float>(cam.h) - kDefaultFromCornerY};
  }
  RenderFrame(pos_.x, pos_.y, w, h);
  RenderMembers(pos_.x, pos_.y, w);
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
      const auto [w, h] = LoadWh();
      SDL_FRect panel{pos_.x, pos_.y, w, h};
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
        const auto [w, h] = LoadWh();
        pos_ = WindowPositionMemory::Drag(
            &Render, {event->motion.x + drag_->x, event->motion.y + drag_->y}, w,
            h);
        return false;  // 拖拽中的移动事件不往下传
      }
      // 鼠标悬停在面板内时也不让下层 UI 收到移动（避免它们误判 hover）
      {
        const auto [mw, mh] = LoadWh();
        SDL_FRect area{pos_.x, pos_.y, mw, mh};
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
