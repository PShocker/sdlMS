#include "src/client/system/ui/effect_settings_ui_system.h"

#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/component/button.h"
#include "src/client/system/ui/component/check_box.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/client/system/ui/equip_ui_system.h"
#include "src/client/system/ui/window_position_memory.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <wz/Node.h>
#include <wz/Property.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace sdlms {

namespace {

// 窗口 229x255；标题已由 sdlMS.wz 的本地化背景画成“特效设置”，客户端只补
// "WEAPON" 小标题、五行标签、说明文字、勾选框和按钮。按钮图同样来自
// sdlMS.wz 的本地化覆盖。
// 行顺序 = EffectOptions 位序（maplegd EffectSettingsWindow.ROWS）。
// 文案都在 sdlMS.wz（effectset/*），首次使用时读取，避免静态初始化早于 WZ
// 加载。
struct EffectRow {
  int flag;
  const char16_t* check;
  const char16_t* vector;
  std::u16string label;
};

inline std::vector<EffectRow> LoadEffectRows() {
  return {
      {0, u"check:wepon_normal", u"vector:normal",
       WzResource::LoadMSString(u"effectset/t0", u"Default Effects")},
      {1, u"check:wepon_jump", u"vector:jump",
       WzResource::LoadMSString(u"effectset/t1", u"Jump Effects")},
      {2, u"check:wepon_special", u"vector:special",
       WzResource::LoadMSString(u"effectset/t2", u"Special Effects")},
      {3, u"check:wepon_cape", u"vector:cape",
       WzResource::LoadMSString(u"effectset/4", u"Cape")},
      {4, u"check:cap", u"vector:hat",
       WzResource::LoadMSString(u"effectset/5", u"Hat")},
  };
}

inline const std::vector<EffectRow>& EffectRows() {
  static const std::vector<EffectRow> rows = LoadEffectRows();
  return rows;
}

const int kRowCount = 5;
constexpr float kWidth = 229.0f;
constexpr float kHeight = 255.0f;
// 顶部标题栏拖动区（和装备窗同高）。
constexpr float kDragHeight = 25.0f;

inline const char16_t* EffectTitle() {
  static const std::u16string title =
      WzResource::LoadMSString(u"effectset/title", u"WEAPON");
  return title.c_str();
}

inline const char16_t* EffectNote() {
  static const std::u16string note = WzResource::LoadMSString(
      u"effectset/note",
      u"Certain decoration items might not have the effects above applied to "
      u"them.");
  return note.c_str();
}

// 说明文字字号以 UI.wz 的 font:desc 为准；sdlMS.wz 将它覆盖为 12 号。
inline int EffectNoteFontSize() {
  static const int size = [] {
    auto* node = WzResource::ui_->find(
        u"Equipment.img/effects/font:desc/fontSize");
    if (node != nullptr && node->type == wz::Type::Int) {
      const int value = static_cast<wz::Property<int>*>(node)->get();
      if (value > 0) {
        return value;
      }
    }
    return 12;
  }();
  return size;
}

// 12 号时整行中文宽 216px；左移 1px，右边仍留在背景的白色内容区内
// （x=4..224），不会压到 x=225 的边框。
constexpr float kNoteX = 9.0f;
constexpr float kNoteY = 182.0f;
constexpr float kNoteW = 216.0f;
constexpr float kNoteLine = 14.0f;

}  // namespace


void EffectSettingsUiSystem::RenderBackgrnd() {
  static auto* backgrnd = WzResource::LoadTexture(
      WzResource::ui_->find(u"Equipment.img/effects/backgrnd"));
  if (backgrnd == nullptr) {
    return;
  }
  SDL_FRect rect{pos_.x, pos_.y, static_cast<float>(backgrnd->w),
                 static_cast<float>(backgrnd->h)};
  Window::Render(backgrnd, nullptr, &rect);
}


void EffectSettingsUiSystem::RenderTexts() {
  Freetype::LoadBold(true);
  Freetype::LoadSize(12);
  Freetype::LoadColor(0, 0, 0, 255);
  Freetype::DrawLine(EffectTitle(), pos_.x + 9, pos_.y + 29);

  Freetype::LoadBold(false);
  Freetype::LoadSize(12);
  for (int i = 0; i < kRowCount; ++i) {
    auto at = WzResource::LoadFpoint(WzResource::ui_->find(
        std::u16string(u"Equipment.img/effects/") + EffectRows()[i].vector));
    const std::u16string label = EffectRows()[i].label;
    const float width = Freetype::LoadW(label);
    Freetype::LoadColor(255, 255, 255, 255);
    Freetype::DrawLine(label, pos_.x + at.x - width / 2.0f, pos_.y + at.y);
  }

  // 说明文字按词换行（maplegd UiRichText.wrap），行距 14。
  Freetype::LoadSize(static_cast<uint8_t>(EffectNoteFontSize()));
  Freetype::LoadColor(0, 0, 0, 255);
  std::vector<std::u16string> lines;
  std::u16string line;
  std::u16string word;
  auto flush_word = [&] {
    if (word.empty()) {
      return;
    }
    const std::u16string candidate = line.empty() ? word : line + u" " + word;
    if (!line.empty() && Freetype::LoadW(candidate) > kNoteW) {
      lines.push_back(line);
      line = word;
    } else {
      line = candidate;
    }
    word.clear();
  };
  const std::u16string note = EffectNote();
  for (char16_t c : note) {
    if (c == u' ') {
      flush_word();
    } else {
      word.push_back(c);
    }
  }
  flush_word();
  if (!line.empty()) {
    lines.push_back(line);
  }
  for (size_t i = 0; i < lines.size(); ++i) {
    Freetype::DrawLine(lines[i], pos_.x + kNoteX,
                       pos_.y + kNoteY + kNoteLine * static_cast<float>(i));
  }
}


SDL_FRect EffectSettingsUiSystem::RowBox(int index) {
  // 勾选框的位置来自数据里的 check:*/lt、rb（16x14 的框）。
  static const std::array<SDL_FRect, kRowCount> boxes = [] {
    std::array<SDL_FRect, kRowCount> result{};
    for (int i = 0; i < kRowCount; ++i) {
      const std::u16string base =
          std::u16string(u"Equipment.img/effects/") + EffectRows()[i].check;
      const auto lt =
          WzResource::LoadFpoint(WzResource::ui_->find(base + u"/lt"));
      const auto rb =
          WzResource::LoadFpoint(WzResource::ui_->find(base + u"/rb"));
      result[i] = SDL_FRect{lt.x, lt.y, rb.x - lt.x, rb.y - lt.y};
    }
    return result;
  }();
  SDL_FRect rect = boxes[index];
  rect.x += pos_.x;
  rect.y += pos_.y;
  return rect;
}


void EffectSettingsUiSystem::EventTop() {
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
  }
}


void EffectSettingsUiSystem::EventButtonOk() {
  CharacterGameInstance::self_.effect_options = options_ & 0x1F;
  Close();
}


void EffectSettingsUiSystem::EventButtonCancel() { Close(); }


void EffectSettingsUiSystem::EventButtonClose() { Close(); }


void EffectSettingsUiSystem::EventDragStart(SDL_Event* event) {
  const SDL_FRect drag_rect{pos_.x, pos_.y, kWidth, kDragHeight};
  const SDL_FPoint mouse{event->button.x, event->button.y};
  if (SDL_PointInRectFloat(&mouse, &drag_rect)) {
    drag_ = {pos_.x - event->button.x, pos_.y - event->button.y};
  }
}


void EffectSettingsUiSystem::EventDragEnd() { drag_ = std::nullopt; }


void EffectSettingsUiSystem::EventDragMove(SDL_Event* event) {
  if (!drag_.has_value()) {
    return;
  }
  pos_ = {event->motion.x + drag_->x, event->motion.y + drag_->y};
  auto& camera = CameraGameInstance::camera_;
  pos_.x = std::clamp(pos_.x, 0.0f, std::max(0.0f, camera.w - kWidth));
  pos_.y = std::clamp(pos_.y, 0.0f, std::max(0.0f, camera.h - kHeight));
  WindowPositionMemory::Save(&Render, pos_);
}


UIComponents& EffectSettingsUiSystem::GetComponent() {
  components_.clear();
  // 窗口在最上层，点击都由它自己的 Event 先处理，按钮直接可点。
  const bool focused = !CursorGameInstance::modal_overlay_;

  struct ButtonDef {
    const char16_t* path;
    float x;
    float y;
    float w;
    float h;
    Button::Callback callback;
  };
  // 按钮位置来自数据里 normal/0 画布的 origin（=-position）。
  const ButtonDef buttons[] = {
      {u"Equipment.img/effects/button:ok", 88, 229, 65, 19, EventButtonOk},
      {u"Equipment.img/effects/button:cancel", 157, 229, 65, 19,
       EventButtonCancel},
      {u"Equipment.img/effects/button:close", 210, 7, 12, 12,
       EventButtonClose},
  };
  for (const auto& def : buttons) {
    components_.push_back(Button{
        .node = WzResource::ui_->find(def.path),
        .rect = SDL_FRect{pos_.x + def.x, pos_.y + def.y, def.w, def.h},
        .callback = def.callback,
        .enable = true,
        .focused = focused,
    });
  }

  for (int i = 0; i < kRowCount; ++i) {
    CheckBox box;
    box.rect = RowBox(i);
    box.checked = (options_ & (1 << EffectRows()[i].flag)) != 0;
    components_.push_back(box);
  }
  return components_;
}


void EffectSettingsUiSystem::Open() {
  options_ = CharacterGameInstance::self_.effect_options & 0x1F;
  auto& camera = CameraGameInstance::camera_;
  if (auto last = WindowPositionMemory::Load(&Render, kWidth, kHeight)) {
    pos_ = *last;
  } else {
    // 第一次打开放在装备窗左边（maplegd：placed left of it）；拖过之后
    // 再打开回到上次的位置。
    pos_.x = EquipUiSystem::pos_.x - kWidth - 4;
    pos_.y = EquipUiSystem::pos_.y;
  }
  pos_.x = std::clamp(pos_.x, 0.0f, std::max(0.0f, camera.w - kWidth));
  pos_.y = std::clamp(pos_.y, 0.0f, std::max(0.0f, camera.h - kHeight));
  EventTop();
}


void EffectSettingsUiSystem::Close() {
  drag_ = std::nullopt;
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
}


void EffectSettingsUiSystem::Toggle() {
  if (std::ranges::contains(System::render_systems_, &Render)) {
    Close();
  } else {
    Open();
  }
}


bool EffectSettingsUiSystem::CursorIn() {
  const SDL_FRect rect{pos_.x, pos_.y, kWidth, kHeight};
  return SDL_PointInRectFloat(&Window::mouse_pos_, &rect);
}


bool EffectSettingsUiSystem::Render() {
  RenderBackgrnd();
  RenderTexts();
  RenderUI();
  return true;
}


bool EffectSettingsUiSystem::Event(SDL_Event* event) {
  const SDL_FRect rect{pos_.x, pos_.y, kWidth, kHeight};
  const bool inside = SDL_PointInRectFloat(&Window::mouse_pos_, &rect);

  if (event->type == SDL_EVENT_KEY_DOWN) {
    if (event->key.scancode == SDL_SCANCODE_ESCAPE) {
      Close();
      return false;
    }
    return true;
  }
  if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
    if (inside) {
      EventTop();
      EventDragStart(event);
      return false;
    }
    return true;
  }
  if (event->type == SDL_EVENT_MOUSE_BUTTON_UP) {
    if (!inside || event->button.button != SDL_BUTTON_LEFT) {
      EventDragEnd();
      return true;
    }
    auto& components = GetComponent();
    int index = 0;
    for (auto& component : components) {
      auto* box = std::get_if<CheckBox>(&component);
      if (box == nullptr) {
        continue;
      }
      if (box->Hover()) {
        options_ ^= (1 << EffectRows()[index].flag);
      }
      ++index;
    }
    DispatchButtonClick(components, true);
    EventDragEnd();
    return false;
  }
  if (event->type == SDL_EVENT_MOUSE_MOTION) {
    EventDragMove(event);
    return true;
  }
  return true;
}

}  // namespace sdlms
