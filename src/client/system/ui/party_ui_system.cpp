#include "src/client/system/ui/party_ui_system.h"

#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/party_game_instance.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/freetype/freetype.h"
#include "src/common/request/client_request.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <wz/Node.h>

#include <algorithm>

namespace sdlms {

namespace {

std::u16string U16FromNum(uint32_t num) {
  auto s = std::to_string(num);
  return {s.begin(), s.end()};
}

// 参考图量取（窗口坐标，含 7px 边框）：
//   名字字形第一行 y=17，行距 24 → 17/41/65/89
//   HP 条外框 y=16（13 高），红色内层从 19 起
//   图标 ✚ y=17..23，★ 15x14 居中于名字行
constexpr float kRowH = 24;       // 行距
constexpr float kTopPad = 3;      // 顶部留白
constexpr float kBottomPad = 8;   // 底部留白（含下边框）
constexpr float kIconX = 8;       // 图标左边缘（星标和 ✚ 都从这开始）
constexpr float kNameX = 29;      // 名字左边缘
constexpr float kBarGap = 10;     // 名字与 HP 条之间的间距
constexpr float kBarW = 93;       // HP 条宽度（graduation 横向拉伸）
constexpr float kBarH = 13;
constexpr float kBarRight = 8;    // HP 条距窗口右边
constexpr float kMinW = 150;      // 窗口最小宽度

}  // namespace

void PartyUiSystem::RenderBackgrnd(float x, float y, float w, float h) {
  // 095 CUIPartyHP：窗口用 UI/PartyHP.img 的 9 宫格拼出来。
  // 左 5px = nw/w/sw，右侧整块 = ne/e/se（144 宽，含右边框和内部底色），
  // n/s 用 1px 平铺补中间，c 填更宽时的空隙。
  const int ix = static_cast<int>(x);
  const int iy = static_cast<int>(y);
  const int iw = static_cast<int>(w);
  const int ih = static_cast<int>(h);
  static auto nw = WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/nw"));
  static auto n = WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/n"));
  static auto ne = WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/ne"));
  static auto sw = WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/sw"));
  static auto s_ = WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/s"));
  static auto se = WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/se"));
  static auto w_ = WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/w"));
  static auto e_ = WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/e"));
  static auto c_ = WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/c"));
  if (nw == nullptr || ne == nullptr) {
    return;
  }
  auto blit = [](SDL_Texture* tex, int px, int py) {
    if (tex == nullptr) {
      return;
    }
    SDL_FRect r{static_cast<float>(px), static_cast<float>(py),
                static_cast<float>(tex->w), static_cast<float>(tex->h)};
    SDL_RenderTexture(Window::renderer_, tex, nullptr, &r);
  };

  // 右上整块先铺（含内部底色），再补 n 平铺
  blit(nw, ix, iy);
  blit(ne, ix + iw - ne->w, iy);
  for (int px = ix + nw->w; px + n->w <= ix + iw - ne->w; px += n->w) {
    blit(n, px, iy);
  }
  // 底部
  blit(sw, ix, iy + ih - sw->h);
  blit(se, ix + iw - se->w, iy + ih - se->h);
  for (int px = ix + sw->w; px + s_->w <= ix + iw - se->w; px += s_->w) {
    blit(s_, px, iy + ih - s_->h);
  }
  // 左右两侧 + 内部底色（e 是 144 宽 1 高，逐行平铺即可铺满内部+右边框）
  for (int py = iy + nw->h; py + w_->h <= iy + ih - sw->h; py += w_->h) {
    blit(w_, ix, py);
  }
  for (int py = iy + ne->h; py + e_->h <= iy + ih - se->h; py += e_->h) {
    blit(e_, ix + iw - e_->w, py);
  }
  // 更宽时中间的空隙用 c 填
  for (int py = iy + nw->h; py + c_->h <= iy + ih - sw->h; py += c_->h) {
    for (int px = ix + w_->w; px + c_->w <= ix + iw - e_->w; px += c_->w) {
      blit(c_, px, py);
    }
  }
}

void PartyUiSystem::RenderMembers() {
  if (!PartyGameInstance::data_.has_value()) {
    return;
  }
  const auto& party = PartyGameInstance::data_.value();
  static auto boss_on =
      WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/bossOn"));
  static auto boss_off =
      WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/bossOff"));
  static auto user_on =
      WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/userOn"));
  static auto user_off =
      WzResource::LoadTexture(WzResource::ui_->find(u"PartyHP.img/userOff"));
  static auto bar = WzResource::LoadTexture(
      WzResource::ui_->find(u"PartyHP.img/GaugeBar/bar"));
  static auto gauge = WzResource::LoadTexture(
      WzResource::ui_->find(u"PartyHP.img/GaugeBar/gauge"));
  static auto grad = WzResource::LoadTexture(
      WzResource::ui_->find(u"PartyHP.img/GaugeBar/graduation"));

  auto blit = [](SDL_Texture* tex, float px, float py, float pw = 0,
                 float ph = 0) {
    if (tex == nullptr) {
      return;
    }
    SDL_FRect r{px, py, pw > 0 ? pw : static_cast<float>(tex->w),
                ph > 0 ? ph : static_cast<float>(tex->h)};
    SDL_RenderTexture(Window::renderer_, tex, nullptr, &r);
  };

  Freetype::LoadSize(12);
  Freetype::LoadAligned(true);

  const float w = LoadWh().x;
  // HP 条紧跟在最长名字右侧（不再固定在最右边）
  float max_name_w = 0.0f;
  for (const auto& mm : party.members) {
    if (mm.player.character == nullptr) {
      continue;
    }
    std::u16string n{mm.player.character->name.begin(),
                     mm.player.character->name.end()};
    max_name_w = std::max(max_name_w, Freetype::LoadW(n));
  }
  const float bar_x = pos_.x + kNameX + max_name_w + kBarGap;
  for (size_t i = 0; i < party.members.size(); ++i) {
    const auto& m = party.members[i];
    const float row_y = pos_.y + kTopPad + kRowH * static_cast<float>(i);
    const bool captain = m.player.client_id == party.captain_id;

    // 图标槽：队长画星标，普通队员画在线标记（掉线画 Off 版）
    if (captain) {
      blit(m.online ? boss_on : boss_off, pos_.x + kIconX, row_y + 9);
    } else {
      blit(m.online ? user_on : user_off, pos_.x + kIconX, row_y + 11);
    }

    // 名字：在线黑字、掉线灰字（095 FONT_BASIC_BLACK / FONT_BASIC_GRAY）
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
    Freetype::DrawLine(name, pos_.x + kNameX, row_y + 7);

    // HP 条：右对齐，graduation 拉伸成外框，bar 打底，gauge 按比例填充
    const float bar_y = row_y + 8;
    // 095 的层序：bar（深色底）→ gauge（红色按比例）→ graduation（圆角外框压在最上）
    float ratio = m.max_hp > 0
                      ? static_cast<float>(m.hp) / static_cast<float>(m.max_hp)
                      : 0.0f;
    ratio = std::clamp(ratio, 0.0f, 1.0f);
    blit(bar, bar_x + 3, bar_y + 3, kBarW - 6, 7);
    if (gauge != nullptr && m.online && ratio > 0.0f) {
      blit(gauge, bar_x + 3, bar_y + 3, (kBarW - 6) * ratio, 7);
    }
    blit(grad, bar_x, bar_y, kBarW, kBarH);
  }
}

SDL_FPoint PartyUiSystem::LoadWh() {
  // 宽度 = 名字左边缘 + 最长名字 + 间距 + HP 条 + 右边距（HP 条紧跟名字）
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

bool PartyUiSystem::Render() {
  if (!PartyGameInstance::data_.has_value()) {
    return true;
  }
  auto [w, h] = LoadWh();
  RenderBackgrnd(pos_.x, pos_.y, w, h);
  RenderMembers();
  return true;
}

void PartyUiSystem::Open() {
  auto it = std::ranges::find(System::render_systems_, &Render);
  if (it != System::render_systems_.end()) {
    return;
  }
  it = std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    // 095 CUIPartyHP：默认停在左上角（聊天框下方）。
    pos_ = {10, 130};
    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
  }
}

void PartyUiSystem::Close() {
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
}

void PartyUiSystem::EventTop() {
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
  }
}

void PartyUiSystem::EventDragStart(SDL_Event* event) {
  auto [w, h] = LoadWh();
  SDL_FRect pos_rect = {pos_.x, pos_.y, w, 20};
  SDL_FPoint mouse_pos = {event->button.x, event->button.y};
  if (SDL_PointInRectFloat(&mouse_pos, &pos_rect)) {
    drag_ = {pos_.x - event->button.x, pos_.y - event->button.y};
  }
  return;
}

void PartyUiSystem::EventDragEnd() {
  drag_ = std::nullopt;
  return;
}

void PartyUiSystem::EventDragMove(SDL_Event* event) {
  if (drag_.has_value()) {
    pos_ = {event->motion.x + drag_->x, event->motion.y + drag_->y};
    auto& camera = CameraGameInstance::camera_;
    auto [w, h] = LoadWh();
    pos_.x = std::clamp(pos_.x, (float)0, camera.w - w);
    pos_.y = std::clamp(pos_.y, (float)0, camera.h - h);
  }
  return;
}

void PartyUiSystem::EventButtonLeave() {
  // 退队（095 SendWithdrawPartyMsg → CP 145 step2）。
  fbs::ClientCharacterPartyT cp;
  cp.step = 3;
  ClientRequest::SendToHost(cp);
}

void PartyUiSystem::Toggle() {
  auto fn = &Render;
  if (std::ranges::contains(System::render_systems_, fn)) {
    Close();
  } else {
    Open();
    // 没有队伍时按 P 直接打开邀请面板（095 CUIPartySearch 的入口）。
  }
}

bool PartyUiSystem::CursorIn() {
  auto [w, h] = LoadWh();
  auto& mouse = Window::mouse_pos_;
  SDL_FRect pos_rect{pos_.x, pos_.y, w, h};
  return SDL_PointInRectFloat(&mouse, &pos_rect);
}

bool PartyUiSystem::Event(SDL_Event* event) {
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
        }
        EventDragEnd();
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      EventDragMove(event);
      break;
    }
    case SDL_EVENT_KEY_DOWN: {
      // 右键成员 / 无队伍时按 P 已由键位系统 Toggle；
      // 这里处理：在队伍中按 ESC 附近无动作，保持简单。
      break;
    }
    default: {
      break;
    }
  }

  return r;
}

}  // namespace sdlms