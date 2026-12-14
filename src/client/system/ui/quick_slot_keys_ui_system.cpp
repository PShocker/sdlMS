#include "src/client/system/ui/quick_slot_keys_ui_system.h"

#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/component/button.h"
#include "src/client/system/ui/component/check_box.h"
#include "src/client/system/ui/keybinding_ui_system.h"
#include "src/client/system/ui/notice_ui_system.h"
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

// 窗口 418x157（KeyBindings.img/quickslot/backgrnd）。
constexpr float kWidth = 418.0f;
constexpr float kHeight = 157.0f;
// 按键按钮 97x16：x = 12 + 99*列，行顺序和快捷栏一样（顶部是 8~11 号）。
constexpr float kSlotX = 12.0f;
constexpr float kSlotPitchX = 99.0f;
constexpr float kSlotW = 97.0f;
constexpr float kSlotH = 16.0f;
constexpr int kSlotRowY[3] = {51, 79, 98};
// 勾选框与标签（maplegd CHECK_AT / LABEL_POS）。
constexpr float kCheckX = 25.0f;
constexpr float kCheckY = 35.0f;
constexpr float kCheckBoxSize = 12.0f;
// CONFIRM / CANCEL / 关闭按钮。
constexpr float kConfirmX = 275.0f;
constexpr float kConfirmY = 131.0f;
constexpr float kButtonW = 65.0f;
constexpr float kButtonH = 19.0f;
constexpr float kCancelX = 344.0f;
constexpr float kCloseFromRight = 19.0f;
constexpr float kCloseY = 6.0f;
constexpr float kCloseSize = 12.0f;
// 文字：按钮里的键名 12 号（maplegd FONT_SIZE / TEXT_HEIGHT），标签 11 号。
constexpr uint8_t kSlotFontSize = 12;
constexpr uint8_t kLabelFontSize = 11;
constexpr const char16_t* kSetKey = u"Set Key";
// StringPool 1091 / 1092（WZ 英文 UI，和 QuickSlot.img 的英文文案一致）。
// 文案在 sdlMS.wz（quickslot/*），首次使用时读取。
const std::u16string& AskSwapText() {
  static const std::u16string text = WzResource::LoadMSString(
      u"quickslotMsg/t0",
      u"The key is already assigned to another quick slot. Do you want to swap "
      u"the assignments?");
  return text;
}

const std::u16string& AskRevertText() {
  static const std::u16string text = WzResource::LoadMSString(
      u"quickslotMsg/t1",
      u"Do you want to cancel the edit and revert the changes?");
  return text;
}
constexpr int kTopRowFrom = 8;

// 快捷栏号 → 按键按钮的 id（button:slot%d），以及按钮在对话框里的位置。
std::u16string SlotNode(int index) {
  const std::string digits = std::to_string(index);
  std::u16string path = u"KeyBindings.img/quickslot/button:slot";
  for (char c : digits) {
    path.push_back(static_cast<char16_t>(c));
  }
  return path;
}

// 读节点上的字符串（wz::Type::String），没有时返回空。
std::u16string LoadText(wz::Node* node) {
  if (node == nullptr || node->type != wz::Type::String) {
    return u"";
  }
  return static_cast<wz::Property<std::u16string>*>(node)->get();
}

}  // namespace


SDL_FRect QuickSlotKeysUiSystem::WindowRect() {
  return SDL_FRect{pos_.x, pos_.y, kWidth, kHeight};
}


SDL_FRect QuickSlotKeysUiSystem::CheckRect() {
  return SDL_FRect{pos_.x + kCheckX, pos_.y + kCheckY,
                   kCheckBoxSize, kCheckBoxSize};
}


SDL_FRect QuickSlotKeysUiSystem::SlotRect(int index) {
  // 数据槽 0-3 画在中间行、4-7 在底行、8-11 在顶行（和快捷栏一致）。
  const int row = ((index / 4) + 1) % 3;
  const float col = static_cast<float>(index % 4);
  return SDL_FRect{pos_.x + kSlotX + kSlotPitchX * col,
                   pos_.y + static_cast<float>(kSlotRowY[row]), kSlotW, kSlotH};
}


void QuickSlotKeysUiSystem::RenderBackgrnd() {
  static auto* backgrnd = WzResource::LoadTexture(
      WzResource::ui_->find(u"KeyBindings.img/quickslot/backgrnd"));
  if (backgrnd == nullptr) {
    return;
  }
  SDL_FRect rect = WindowRect();
  rect.w = static_cast<float>(backgrnd->w);
  rect.h = static_cast<float>(backgrnd->h);
  Window::Render(backgrnd, nullptr, &rect);
}


void QuickSlotKeysUiSystem::RenderTexts() {
  // "Enable 3 Rows" 标签：文字/位置/字号都来自数据（label:check）。
  static auto* label = WzResource::ui_->find(u"KeyBindings.img/quickslot/label:check");
  if (label != nullptr) {
    const auto at = WzResource::LoadFpoint(label->get_child(u"pos"));
    const auto text = LoadText(label->get_child(u"text"));
    auto* size = label->get_child(u"customFont/fontSize");
    const int font_size =
        size != nullptr ? static_cast<int>(
                              static_cast<wz::Property<int>*>(size)->get())
                        : 11;
    Freetype::LoadBold(false);
    Freetype::LoadSize(static_cast<uint8_t>(font_size));
    Freetype::LoadColor(0, 0, 0, 255);
    Freetype::DrawLine(text, pos_.x + at.x, pos_.y + at.y);
  }

  // 每个按键按钮上的键名（等待时显示 "Set Key"，2 行模式时顶行灰掉）。
  Freetype::LoadBold(false);
  Freetype::LoadSize(kSlotFontSize);
  for (int i = 0; i < 12; ++i) {
    const bool enabled = i < kTopRowFrom || three_rows_;
    const bool waiting = i == waiting_;
    const std::u16string text =
        waiting ? kSetKey
                : QuickSlotUiSystem::KeyName(keys_[static_cast<size_t>(i)]);
    if (text.empty()) {
      continue;
    }
    const bool gray = waiting || !enabled;
    Freetype::LoadColor(gray ? 0x9D : 0, gray ? 0x9D : 0, gray ? 0x9D : 0, 255);
    const SDL_FRect rect = SlotRect(i);
    const float width = Freetype::LoadW(text);
    Freetype::DrawLine(
        text, rect.x + (kSlotW - width) / 2.0f,
        rect.y + static_cast<float>((static_cast<int>(kSlotH) - 12) / 2 - 1));
  }
}


UIComponents& QuickSlotKeysUiSystem::GetComponent() {
  components_.clear();
  const bool focused = !CursorGameInstance::modal_overlay_;

  // 12 个按键按钮：2 行模式下顶行（8~11）禁用（maplegd refresh）。
  for (int i = 0; i < 12; ++i) {
    const bool enabled = i < kTopRowFrom || three_rows_;
    int slot = i;
    components_.push_back(Button{
        .node = WzResource::ui_->find(SlotNode(i)),
        .rect = SlotRect(i),
        .callback = [slot] { waiting_ = slot; },
        .enable = enabled,
        .focused = focused,
    });
  }
  components_.push_back(Button{
      .node = WzResource::ui_->find(u"KeyBindings.img/quickslot/button:confirm"),
      .rect = SDL_FRect{pos_.x + kConfirmX, pos_.y + kConfirmY, kButtonW,
                        kButtonH},
      .callback = EventButtonConfirm,
      .enable = true,
      .focused = focused,
  });
  components_.push_back(Button{
      .node = WzResource::ui_->find(u"KeyBindings.img/quickslot/button:cancel"),
      .rect = SDL_FRect{pos_.x + kCancelX, pos_.y + kConfirmY, kButtonW,
                        kButtonH},
      .callback = EventButtonCancel,
      .enable = true,
      .focused = focused,
  });
  components_.push_back(Button{
      .node = WzResource::ui_->find(u"Basic.img/BtClose"),
      .rect = SDL_FRect{pos_.x + kWidth - kCloseFromRight, pos_.y + kCloseY,
                        kCloseSize, kCloseSize},
      .callback = EventButtonClose,
      .enable = true,
      .focused = focused,
  });

  CheckBox box;
  box.rect = CheckRect();
  box.checked = three_rows_;
  components_.push_back(box);

  return components_;
}


void QuickSlotKeysUiSystem::EventTop() {
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    System::render_systems_.insert(it, Render);
    // 按键捕获要先于键盘设置窗口拿到 keydown。
    System::event_systems_.insert(System::event_systems_.begin(), Event);
  }
}


void QuickSlotKeysUiSystem::EventButtonConfirm() {
  QuickSlotUiSystem::ApplySettings(keys_, three_rows_);
  Close();
}


void QuickSlotKeysUiSystem::AskRevert() {
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kConfirm;
  NoticeUiSystem::notice_text_ = AskRevertText();
  NoticeUiSystem::on_confirm_ = [] { Close(); };
  NoticeUiSystem::on_cancel_ = nullptr;
  NoticeUiSystem::Open();
}


void QuickSlotKeysUiSystem::EventButtonCancel() {
  if (keys_ == original_ && three_rows_ == original_three_rows_) {
    Close();
    return;
  }
  AskRevert();
}


void QuickSlotKeysUiSystem::EventButtonClose() { EventButtonCancel(); }


bool QuickSlotKeysUiSystem::EventWaitKey(SDL_Event* event) {
  if (event->type != SDL_EVENT_KEY_DOWN || event->key.repeat) {
    return false;
  }
  if (event->key.scancode == SDL_SCANCODE_ESCAPE) {
    waiting_ = -1;
    return true;
  }
  const int pc = QuickSlotUiSystem::SdlToPc(event->key.scancode);
  if (pc == 0 || QuickSlotUiSystem::KeyName(pc).empty()) {
    // 不认识的键直接忽略，继续等（maplegd 一样）。
    return true;
  }
  const int slot = waiting_;
  auto other = std::find(keys_.begin(), keys_.end(), pc);
  if (other == keys_.end() ||
      static_cast<int>(std::distance(keys_.begin(), other)) == slot) {
    keys_[static_cast<size_t>(slot)] = pc;
    waiting_ = -1;
    return true;
  }
  // 这个键已经在别的槽位上：问一句要不要交换（SP 1091）。
  const int other_index = static_cast<int>(std::distance(keys_.begin(), other));
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kConfirm;
  NoticeUiSystem::notice_text_ = AskSwapText();
  NoticeUiSystem::on_confirm_ = [slot, other_index, pc] {
    const int old = keys_[static_cast<size_t>(slot)];
    keys_[static_cast<size_t>(other_index)] = old;
    keys_[static_cast<size_t>(slot)] = pc;
    waiting_ = -1;
  };
  NoticeUiSystem::on_cancel_ = [] { waiting_ = -1; };
  NoticeUiSystem::Open();
  return true;
}


void QuickSlotKeysUiSystem::Open() {
  keys_ = QuickSlotUiSystem::LoadKeys();
  original_ = keys_;
  three_rows_ = QuickSlotUiSystem::quick_slot_ == QuickSlotUiSystem::QuickSlot::kThree;
  original_three_rows_ = three_rows_;
  waiting_ = -1;
  // 居中盖在键盘设置窗口上面（maplegd 由 host 居中）。
  auto& key_window = KeybindingUiSystem::pos_;
  pos_.x = key_window.x + (636.0f - kWidth) / 2.0f;
  pos_.y = key_window.y + (445.0f - kHeight) / 2.0f;
  auto& camera = CameraGameInstance::camera_;
  pos_.x = std::clamp(pos_.x, 0.0f, std::max(0.0f, camera.w - kWidth));
  pos_.y = std::clamp(pos_.y, 0.0f, std::max(0.0f, camera.h - kHeight));
  EventTop();
}


void QuickSlotKeysUiSystem::Close() {
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  waiting_ = -1;
}


bool QuickSlotKeysUiSystem::CursorIn() {
  const SDL_FRect rect = WindowRect();
  return SDL_PointInRectFloat(&Window::mouse_pos_, &rect);
}


bool QuickSlotKeysUiSystem::Render() {
  // 键盘设置窗口关掉时对话框跟着关。
  if (!std::ranges::contains(System::render_systems_,
                             &KeybindingUiSystem::Render)) {
    Close();
    return true;
  }
  RenderBackgrnd();
  RenderUI();
  RenderTexts();
  return true;
}


bool QuickSlotKeysUiSystem::Event(SDL_Event* event) {
  if (waiting_ >= 0 && EventWaitKey(event)) {
    return false;
  }
  if (event->type == SDL_EVENT_KEY_DOWN) {
    if (event->key.scancode == SDL_SCANCODE_ESCAPE) {
      EventButtonCancel();
      return false;
    }
    return true;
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
    // 勾选框：勾上/取消 3 行（顶行按键按钮随之启用或灰掉）。
    if (CheckBox box{.rect = CheckRect(), .checked = three_rows_};
        box.Hover()) {
      three_rows_ = !three_rows_;
    }
    DispatchButtonClick(GetComponent(), true);
    return false;
  }
  return true;
}

}  // namespace sdlms
