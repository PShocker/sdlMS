#include "src/client/system/ui/avatar_result_ui_system.h"

#include "src/client/game/game_npc.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/render/character_render_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/render/npc_render_system.h"
#include "src/client/system/ui/window_position_memory.h"
#include "src/client/system/system.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <SDL3/SDL_scancode.h>
#include <wz/Node.h>
#include <wz/Property.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace sdlms {

namespace {

struct AvatarResultLayout {
  SDL_FPoint size{417, 296};
  SDL_FPoint avatar_before{108, 227};
  SDL_FPoint avatar_after{314, 227};
  SDL_FPoint name_before{104, 236};
  SDL_FPoint name_after{311, 236};
  SDL_FPoint notice_lt{112, 37};
  SDL_FPoint notice_rb{389, 107};
  SDL_FPoint npc{54, 108};
  SDL_FPoint confirm{344, 269};
  SDL_FPoint confirm_size{65, 19};
};

const AvatarResultLayout& LoadLayout() {
  static const AvatarResultLayout layout = [] {
    AvatarResultLayout l;
    constexpr auto kBase = u"UtilDlgEx.img/UtilDlgEx_AvatarResult/";
    auto node = [](const char16_t* path) { return WzResource::ui_->find(path); };
    auto vec = [&](const char16_t* path, SDL_FPoint fallback) {
      auto* n = node(path);
      if (n != nullptr && n->type == wz::Type::Vector2D) {
        return WzResource::LoadFpoint(n);
      }
      return fallback;
    };
    l.avatar_before = vec(u"UtilDlgEx.img/UtilDlgEx_AvatarResult/vector:avatarBefore", l.avatar_before);
    l.avatar_after = vec(u"UtilDlgEx.img/UtilDlgEx_AvatarResult/vector:avatarAfter", l.avatar_after);
    l.name_before = vec(u"UtilDlgEx.img/UtilDlgEx_AvatarResult/vector:nameBefore", l.name_before);
    l.name_after = vec(u"UtilDlgEx.img/UtilDlgEx_AvatarResult/vector:nameAfter", l.name_after);
    l.notice_lt = vec(u"UtilDlgEx.img/UtilDlgEx_AvatarResult/vector:notice_lt", l.notice_lt);
    l.notice_rb = vec(u"UtilDlgEx.img/UtilDlgEx_AvatarResult/vector:notice_rb", l.notice_rb);
    l.npc = vec(u"UtilDlgEx.img/UtilDlgEx_AvatarResult/vector:npc", l.npc);

    if (auto* back = WzResource::LoadTexture(
            node(u"UtilDlgEx.img/UtilDlgEx_AvatarResult/backgrnd"))) {
      l.size = {static_cast<float>(back->w), static_cast<float>(back->h)};
    }
    if (auto* normal = WzResource::LoadTexture(
            node(u"UtilDlgEx.img/UtilDlgEx_AvatarResult/button:confirm/normal/0"))) {
      l.confirm_size = {static_cast<float>(normal->w),
                        static_cast<float>(normal->h)};
    }
    if (auto* btn = node(u"UtilDlgEx.img/UtilDlgEx_AvatarResult/button:confirm/normal/0")) {
      if (auto* o = btn->get_child(u"origin")) {
        auto v = WzResource::LoadFpoint(o);
        l.confirm = {-v.x, -v.y};
      }
    }
    (void)kBase;
    return l;
  }();
  return layout;
}

}  // namespace

SDL_FPoint AvatarResultUiSystem::LoadWh() { return LoadLayout().size; }

bool AvatarResultUiSystem::CursorIn() {
  auto wh = LoadWh();
  auto& mouse = Window::mouse_pos_;
  SDL_FRect rect{pos_.x, pos_.y, wh.x, wh.y};
  return SDL_PointInRectFloat(&mouse, &rect);
}

void AvatarResultUiSystem::RenderBackgrnd() {
  static auto back = WzResource::LoadTexture(
      WzResource::ui_->find(u"UtilDlgEx.img/UtilDlgEx_AvatarResult/backgrnd"));
  SDL_FRect rect{
      std::floor(pos_.x),
      std::floor(pos_.y),
      static_cast<float>(back->w),
      static_cast<float>(back->h),
  };
  Window::Render(back, nullptr, &rect);
}

void AvatarResultUiSystem::RenderNpc() {
  if (npc_id_.empty()) {
    return;
  }
  const auto& layout = LoadLayout();
  const auto& camera = CameraGameInstance::camera_;
  GameNpc npc;
  npc.id = npc_id_;  // 8 位 NPC 模板 id
  npc.action = u"stand";
  npc.ani_index = 0;
  npc.pos.x = camera.x + std::floor(pos_.x) + layout.npc.x;
  npc.pos.y = camera.y + std::floor(pos_.y) + layout.npc.y;
  NpcRenderSystem::RenderNpc(npc);
}

void AvatarResultUiSystem::RenderAvatars() {
  const auto& layout = LoadLayout();
  const auto& camera = CameraGameInstance::camera_;
  const float px = std::floor(pos_.x);
  const float py = std::floor(pos_.y);

  before_.pos.x = camera.x + px + layout.avatar_before.x;
  before_.pos.y = camera.y + py + layout.avatar_before.y;
  CharacterRenderSystem::RenderCharacter(before_);

  after_.pos.x = camera.x + px + layout.avatar_after.x;
  after_.pos.y = camera.y + py + layout.avatar_after.y;
  CharacterRenderSystem::RenderCharacter(after_);
}

void AvatarResultUiSystem::RenderText() {
  const auto& layout = LoadLayout();
  const float px = std::floor(pos_.x);
  const float py = std::floor(pos_.y);

  Freetype::LoadSize(12);

  // NPC 台词：画在 notice_lt..notice_rb 的白框里。
  // 手动逐词换行后用 DrawLine 画（DrawStr 在这套渲染状态里不出字）。
  if (!text_.empty()) {
    const float w = layout.notice_rb.x - layout.notice_lt.x;
    const float line_h = Freetype::LoadLh() * 1.3f;

    std::vector<std::u16string> lines;
    std::u16string line;
    std::u16string word;
    auto flush_line = [&]() {
      if (!line.empty()) {
        lines.push_back(line);
        line.clear();
      }
    };
    for (char16_t c : text_) {
      if (c == u'\n') {
        flush_line();
        continue;
      }
      word.push_back(c);
      if (c != u' ') {
        continue;
      }
      if (!line.empty() && Freetype::LoadW(line + word) > w) {
        lines.push_back(line);
        line = word;
      } else {
        line += word;
      }
      word.clear();
    }
    word += u" ";
    if (!word.empty() && !line.empty() && Freetype::LoadW(line + word) > w) {
      lines.push_back(line);
      line.clear();
    }
    line += word;
    flush_line();

    Freetype::LoadColor(0, 0, 0, 255);
    float ty = py + layout.notice_lt.y;
    for (const auto& text_line : lines) {
      Freetype::DrawLine(text_line, px + layout.notice_lt.x, ty);
      ty += line_h;
      if (ty > py + layout.notice_rb.y) {
        break;
      }
    }
  }

  // Before / After 两边的造型名字（灰色铭牌上，白色居中）。
  Freetype::LoadColor(255, 255, 255, 255);
  auto draw_name = [&](const std::u16string& name, SDL_FPoint at) {
    if (name.empty()) {
      return;
    }
    const float w = Freetype::LoadW(name);
    Freetype::DrawLine(name, px + at.x - w / 2, py + at.y - 2);
  };
  draw_name(name_before_, layout.name_before);
  draw_name(name_after_, layout.name_after);
}

UIComponents& AvatarResultUiSystem::GetComponent() {
  components_.clear();
  const auto& layout = LoadLayout();
  SDL_FRect rect{
      std::floor(pos_.x + layout.confirm.x),
      std::floor(pos_.y + layout.confirm.y),
      layout.confirm_size.x,
      layout.confirm_size.y,
  };
  Button button{
      .node = WzResource::ui_->find(
          u"UtilDlgEx.img/UtilDlgEx_AvatarResult/button:confirm"),
      .rect = rect,
      .callback = EventButtonConfirm,
      .enable = true,
      .focused = CursorGameInstance::cursor_ui_ == Render,
  };
  components_.push_back(button);
  return components_;
}

bool AvatarResultUiSystem::Render() {
  RenderBackgrnd();
  RenderNpc();
  RenderAvatars();
  RenderText();
  RenderUI();
  return true;
}

void AvatarResultUiSystem::Open(const GameCharacter& before,
                                const GameCharacter& after,
                                const std::u16string& name_before,
                                const std::u16string& name_after,
                                const std::u16string& npc_id,
                                const std::u16string& text) {
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it == System::render_systems_.end()) {
    return;
  }

  before_ = before;
  after_ = after;
  name_before_ = name_before;
  name_after_ = name_after;
  // maplegd 的 BeautyResultDialog 在没有指定说话 NPC 时用 9010000；
  // 这里保持一致，任务/脚本没传 id 时也不会把左边 NPC 画成空白。
  npc_id_ = npc_id.empty() ? u"9010000" : npc_id;
  text_ = text;

  // 预览角色统一用默认 colormod、默认表情、站立动作，面朝前。
  CharacterLogicSystem::ResetUiPreview(before_);
  CharacterLogicSystem::ResetUiPreview(after_);
  CharacterLogicSystem::RunStandAction(before_);
  CharacterLogicSystem::RunStandAction(after_);
  before_.flip = 0;
  after_.flip = 0;

  auto wh = LoadWh();
  const auto& camera = CameraGameInstance::camera_;
  if (auto last = WindowPositionMemory::Load(&Render, wh.x, wh.y)) {
    pos_ = *last;
  } else {
    pos_.x = std::floor((camera.w - wh.x) / 2);
    pos_.y = std::floor((camera.h - wh.y) / 2);
  }

  dragging_ = false;

  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  // The erases above may have invalidated it; re-find before inserting.
  it = std::ranges::find(System::render_systems_,
                         &CursorRenderSystem::Render);
  System::render_systems_.insert(it, Render);
  System::event_systems_.insert(System::event_systems_.begin(), Event);
}

void AvatarResultUiSystem::Close() {
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  dragging_ = false;
}

void AvatarResultUiSystem::EventButtonConfirm() { Close(); }

bool AvatarResultUiSystem::Event(SDL_Event* event) {
  switch (event->type) {
    case SDL_EVENT_KEY_DOWN: {
      if (event->key.scancode == SDL_SCANCODE_ESCAPE ||
          event->key.scancode == SDL_SCANCODE_RETURN ||
          event->key.scancode == SDL_SCANCODE_KP_ENTER) {
        Close();
        return false;
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        // 标题栏拖动
        auto wh = LoadWh();
        SDL_FRect bar{pos_.x, pos_.y, wh.x, 20};
        SDL_FPoint mouse{event->button.x, event->button.y};
        if (SDL_PointInRectFloat(&mouse, &bar)) {
          dragging_ = true;
          drag_offset_ = {pos_.x - mouse.x, pos_.y - mouse.y};
        }
        return false;
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      if (dragging_) {
        pos_ = {event->motion.x + drag_offset_.x,
                event->motion.y + drag_offset_.y};
        const auto& camera = CameraGameInstance::camera_;
        auto wh = LoadWh();
        pos_.x = std::clamp(pos_.x, 0.0f, camera.w - wh.x);
        pos_.y = std::clamp(pos_.y, 0.0f, camera.h - wh.y);
        WindowPositionMemory::Save(&Render, pos_);
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        const bool was_dragging = dragging_;
        dragging_ = false;
        if (!was_dragging) {
          DispatchButtonClick(GetComponent(), true);
        }
        return false;
      }
      break;
    }
    default: {
      break;
    }
  }
  return true;
}

}  // namespace sdlms
