#include "src/client/system/ui/default_key_setting_ui_system.h"

#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/keyboard_game_instance.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/component/button.h"
#include "src/client/system/ui/component/check_box.h"
#include "src/client/system/ui/keybinding_ui_system.h"
#include "src/client/system/ui/quick_slot_ui_system.h"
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

// 窗口 333x300（defaultKeySettingDlg/backgrnd）。
constexpr float kWidth = 333.0f;
constexpr float kHeight = 300.0f;
// 单选框：maplegd RADIO_AT (22,78) + 62k；Classic 默认选中。
constexpr float kRadioX = 22.0f;
constexpr float kRadioY = 78.0f;
constexpr float kRadioPitch = 62.0f;
// CONFIRM / CANCEL（画布 origin 取反 = 位置）。
constexpr float kConfirmX = 189.0f;
constexpr float kConfirmY = 273.0f;
constexpr float kButtonW = 65.0f;
constexpr float kButtonH = 19.0f;
constexpr float kCancelX = 258.0f;
// 说明文字：Arial 12，行高 16，折行宽度 290（maplegd LINE_HEIGHT/WRAP_WIDTH）。
constexpr uint8_t kFontSize = 12;
constexpr float kLineHeight = 16.0f;
constexpr float kWrapWidth = 290.0f;
constexpr uint8_t kTextDarkR = 0x24;
constexpr uint8_t kTextDarkG = 0x47;
constexpr uint8_t kTextDarkB = 0x6B;

struct TextEntry {
  const char16_t* vector;
  std::u16string text;
  bool bold;  // 风格名用粗黑体，说明用深蓝
};

// maplegd TEXT_LINES（SID_DEFAULTKEYSETTING_1..7）。
// 文案在 sdlMS.wz（keysetup/*），首次使用时读取，避免静态初始化早于 WZ 加载。
const std::vector<TextEntry>& KeySettingTexts() {
  static const std::vector<TextEntry> kTexts = {
      {u"vector:text1",
       WzResource::LoadMSString(u"keysetup/t0",
                                u"Please select the key settings you "
                                u"want.\nEach type may have different "
                                u"shortcut keys."),
       false},
      {u"vector:text2",
       WzResource::LoadMSString(u"keysetup/t1", u"Classic Style"), true},
      {u"vector:text3",
       WzResource::LoadMSString(u"keysetup/t2",
                                u"Traditional layout using Arrow keys for "
                                u"movement and the Ins/Del/Home "
                                u"cluster for Quickslots."),
       false},
      {u"vector:text4",
       WzResource::LoadMSString(u"keysetup/t3", u"Modern Style"), true},
      {u"vector:text5",
       WzResource::LoadMSString(
           u"keysetup/t4",
           u"Action-game layout using WASD for movement and QERT / ZXCV for "
           u"Quickslots."),
       false},
      {u"vector:text6",
       WzResource::LoadMSString(u"keysetup/t5", u"Compact Classic Style"),
       true},
      {u"vector:text7",
       WzResource::LoadMSString(
           u"keysetup/t6",
           u"Laptop-friendly layout using Arrow keys for movement without the "
           u"Ins/Del/Home cluster."),
       false},
  };
  return kTexts;
}

// 按词折行：返回每一行的文本（maplegd UiRichText.wrap）。
std::vector<std::u16string> Wrap(const std::u16string& text, float max_w) {
  std::vector<std::u16string> lines;
  std::u16string line;
  std::u16string word;
  auto flush_word = [&] {
    if (word.empty()) {
      return;
    }
    const std::u16string candidate = line.empty() ? word : line + u" " + word;
    if (!line.empty() && Freetype::LoadW(candidate) > max_w) {
      lines.push_back(line);
      line = word;
    } else {
      line = candidate;
    }
    word.clear();
  };
  for (char16_t c : text) {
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
  return lines;
}

}  // namespace


SDL_FRect DefaultKeySettingUiSystem::WindowRect() {
  return SDL_FRect{pos_.x, pos_.y, kWidth, kHeight};
}


SDL_FRect DefaultKeySettingUiSystem::RadioRect(int index) {
  return SDL_FRect{pos_.x + kRadioX,
                   pos_.y + kRadioY + kRadioPitch * static_cast<float>(index),
                   12.0f, 12.0f};
}


void DefaultKeySettingUiSystem::RenderBackgrnd() {
  static auto* backgrnd = WzResource::LoadTexture(
      WzResource::ui_->find(u"KeyBindings.img/defaultKeySettingDlg/backgrnd"));
  if (backgrnd == nullptr) {
    return;
  }
  SDL_FRect rect = WindowRect();
  rect.w = static_cast<float>(backgrnd->w);
  rect.h = static_cast<float>(backgrnd->h);
  Window::Render(backgrnd, nullptr, &rect);
}


void DefaultKeySettingUiSystem::RenderTexts() {
  Freetype::LoadSize(kFontSize);
  for (const auto& entry : KeySettingTexts()) {
    const auto at = WzResource::LoadFpoint(WzResource::ui_->find(
        std::u16string(u"KeyBindings.img/defaultKeySettingDlg/") +
        entry.vector));
    Freetype::LoadBold(entry.bold);
    Freetype::LoadColor(entry.bold ? 0 : kTextDarkR, entry.bold ? 0 : kTextDarkG,
                        entry.bold ? 0 : kTextDarkB, 255);
    float y = pos_.y + at.y;
    for (const auto& line : Wrap(entry.text, kWrapWidth)) {
      Freetype::DrawLine(line, pos_.x + at.x, y);
      y += kLineHeight;
    }
  }
  Freetype::LoadBold(false);
}


UIComponents& DefaultKeySettingUiSystem::GetComponent() {
  components_.clear();
  const bool focused = !CursorGameInstance::modal_overlay_;
  components_.push_back(Button{
      .node = WzResource::ui_->find(
          u"KeyBindings.img/defaultKeySettingDlg/button:confirm"),
      .rect = SDL_FRect{pos_.x + kConfirmX, pos_.y + kConfirmY, kButtonW,
                        kButtonH},
      .callback = EventButtonConfirm,
      .enable = true,
      .focused = focused,
  });
  components_.push_back(Button{
      .node = WzResource::ui_->find(
          u"KeyBindings.img/defaultKeySettingDlg/button:cancel"),
      .rect = SDL_FRect{pos_.x + kCancelX, pos_.y + kConfirmY, kButtonW,
                        kButtonH},
      .callback = EventButtonCancel,
      .enable = true,
      .focused = focused,
  });
  for (int i = 0; i < 3; ++i) {
    CheckBox box;
    box.rect = RadioRect(i);
    box.checked = selected_ == i;
    components_.push_back(box);
  }
  return components_;
}


void DefaultKeySettingUiSystem::EventTop() {
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
  }
}


void DefaultKeySettingUiSystem::EventButtonConfirm() {
  // 选中的一套键位替换当前编辑的键位（maplegd：替换当前预设 + 快捷栏键）。
  KeyboardGameInstance::ApplyDefaultSet(selected_);
  // 快捷栏按键也按这一套换（maplegd DEFAULT_QUICK_SLOTS 的前 12 个）。
  static const std::array<std::array<int, 12>, 3> kQuickSlots = {{
      {42, 82, 71, 73, 29, 83, 79, 81, 2, 3, 4, 5},  // Classic
      {16, 18, 19, 20, 44, 45, 46, 47, 2, 3, 4, 5},  // Modern：Q/E/R/T + Z/X/C/V
      {16, 17, 18, 19, 30, 31, 32, 33, 2, 3, 4, 5},  // Compact：Q/W/E/R + A/S/D/F
  }};
  QuickSlotUiSystem::ApplySettings(
      kQuickSlots[static_cast<size_t>(selected_)],
      QuickSlotUiSystem::quick_slot_ == QuickSlotUiSystem::QuickSlot::kThree);
  Close();
}


void DefaultKeySettingUiSystem::EventButtonCancel() { Close(); }

void DefaultKeySettingUiSystem::EventButtonClose() { Close(); }


void DefaultKeySettingUiSystem::Open() {
  selected_ = 0;
  pos_.x = (CameraGameInstance::camera_.w - kWidth) / 2.0f;
  pos_.y = (CameraGameInstance::camera_.h - kHeight) / 2.0f;
  EventTop();
}


void DefaultKeySettingUiSystem::Close() {
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
}


bool DefaultKeySettingUiSystem::CursorIn() {
  const SDL_FRect rect = WindowRect();
  return SDL_PointInRectFloat(&Window::mouse_pos_, &rect);
}


bool DefaultKeySettingUiSystem::Render() {
  RenderBackgrnd();
  RenderUI();
  RenderTexts();
  return true;
}


bool DefaultKeySettingUiSystem::Event(SDL_Event* event) {
  if (event->type == SDL_EVENT_KEY_DOWN) {
    // Esc / Enter 都直接关掉（maplegd：不选）。
    if (event->key.scancode == SDL_SCANCODE_ESCAPE ||
        event->key.scancode == SDL_SCANCODE_RETURN ||
        event->key.scancode == SDL_SCANCODE_KP_ENTER) {
      Close();
    }
    return false;
  }
  const SDL_FRect rect = WindowRect();
  const bool inside = SDL_PointInRectFloat(&Window::mouse_pos_, &rect);
  if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
    if (inside) {
      EventTop();
      return false;
    }
    return true;
  }
  if (event->type == SDL_EVENT_MOUSE_BUTTON_UP) {
    if (!inside || event->button.button != SDL_BUTTON_LEFT) {
      return true;
    }
    // 单选：点中哪个就把 selected_ 换成哪个。
    for (int i = 0; i < 3; ++i) {
      CheckBox box{.rect = RadioRect(i), .checked = selected_ == i};
      if (box.Hover()) {
        selected_ = i;
      }
    }
    DispatchButtonClick(GetComponent(), true);
    return false;
  }
  return true;
}

}  // namespace sdlms
