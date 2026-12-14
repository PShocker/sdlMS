#include "src/client/system/ui/megaphone_dlg_ui_system.h"

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/system/input/keyboard_input_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/freetype/freetype.h"
#include "src/common/request/client_request.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>

#include <algorithm>
#include <string>

namespace sdlms {

namespace {

// 素材与版面照 maplegd（megaphone_dialog.gd）：普通/超级扩音器用
// Megaphone.img/Megaphone/backgrnd1（266x131）与 backgrnd2（266x156），
// 提示文字 (63, 22)，输入框 (20, 56) 224x18，按钮是 Basic 的 BtOK2/BtCancel2，
// 贴右下角（宽 - 106 / 宽 - 56，高 - 30）。
constexpr float kWinW = 266;
constexpr float kNormalH = 131;
constexpr float kSuperH = 156;
constexpr SDL_FRect kInput{20, 56, 224, 18};
constexpr float kBtnFromBottom = 30;
constexpr float kBtnOkFromRight = 106;
constexpr float kBtnCancelFromRight = 56;
constexpr float kPromptY = 22;

// 扩音器种类：itemId % 10（0 普通、1 超级、6 道具扩音器）。道具 id 是十进制
// 数字串，取末位即可，不用 stoul（避免非数字 id 抛异常）。
int MegaphoneKind(const std::u16string& item_id) {
  if (item_id.empty() || item_id.back() < u'0' || item_id.back() > u'9') {
    return 0;
  }
  return static_cast<int>(item_id.back() - u'0');
}

// 超级扩音器的框更高（backgrnd2 266x156）。
float WinHOf(int kind) { return kind == 1 ? kSuperH : kNormalH; }

}  // namespace

bool MegaphoneDlgUiSystem::IsOpen() {
  return std::ranges::contains(System::render_systems_, &Render);
}

bool MegaphoneDlgUiSystem::CursorIn() {
  SDL_FRect pos_rect{pos_.x, pos_.y, kWinW, WinHOf(MegaphoneKind(item_id_))};
  return SDL_PointInRectFloat(&Window::mouse_pos_, &pos_rect);
}

void MegaphoneDlgUiSystem::Open(const std::u16string& item_id) {
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it == System::render_systems_.end()) {
    return;
  }
  item_id_ = item_id;

  auto& camera = CameraGameInstance::camera_;
  pos_.x = static_cast<float>((camera.w - kWinW) / 2);
  pos_.y =
      static_cast<float>((camera.h - WinHOf(MegaphoneKind(item_id_))) / 2);

  input_ = TextInput{
      .max_size = 60,
      .text = u"",
      .composition = u"",
      .disable = false,
      .active = false,
      .r =
          SDL_Rect{
              static_cast<int>(pos_.x + kInput.x + 4),
              static_cast<int>(pos_.y + kInput.y + 2),
              static_cast<int>(kInput.w - 8),
              static_cast<int>(kInput.h - 4),
          },
      .pos = {0, 0},
      .font_color = {0, 0, 0, 255},
      .cur_color = {0, 0, 0, 255},
      .font_size = 12,
  };
  input_.type.set(TextInput::kDigit);
  input_.type.set(TextInput::kLetter);
  input_.type.set(TextInput::kSymbol);
  input_.type.set(TextInput::kIme);

  System::render_systems_.insert(it, Render);
  System::event_systems_.insert(System::event_systems_.begin(), Event);

  input_.Active();
  KeyboardInputSystem::Reset();
  std::erase(System::event_systems_, KeyboardInputSystem::Event);
}

void MegaphoneDlgUiSystem::RestoreKeyboard() {
  input_.Close();
  if (std::ranges::find(System::event_systems_, &KeyboardInputSystem::Event) ==
      System::event_systems_.end()) {
    System::event_systems_.push_back(KeyboardInputSystem::Event);
  }
}

void MegaphoneDlgUiSystem::Close() {
  RestoreKeyboard();
  item_id_.clear();
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
}

void MegaphoneDlgUiSystem::EventButtonOk() {
  if (input_.text.empty()) {
    Close();
    return;
  }
  if (!item_id_.empty()) {
    // 扩音器通过聊天系统广播：发 ClientCharacterChat，文本前缀标记扩音器类型。
    auto item_id_val = static_cast<uint32_t>(
        std::stoul(std::string{item_id_.begin(), item_id_.end()}));
    auto kind = item_id_val % 10;
    std::u16string prefix;
    if (kind == 0) {
      prefix = u"";
    } else if (kind == 1) {
      prefix =
          WzResource::LoadMSString(u"megaphone/super", u"[Super Megaphone] ");
    } else if (kind == 6) {
      prefix =
          WzResource::LoadMSString(u"megaphone/item", u"[Item Megaphone] ");
    }
    fbs::ClientCharacterChatT cct;
    cct.map_id = SceneSystemInstance::map_id_;
    cct.payload = std::make_unique<fbs::CharacterChatT>();
    cct.payload->type = fbs::ChatEnum_MAP;
    auto combined = prefix + input_.text;
    cct.payload->payload = {combined.begin(), combined.end()};
    ClientRequest::SendToHost(cct);
    AudioGameInstance::PlayNow(u"Game.img/UseShopItem");
    ItemGameInstance::DecItemById(item_id_);
  }
  Close();
}

void MegaphoneDlgUiSystem::EventButtonCancel() { Close(); }

UIComponents& MegaphoneDlgUiSystem::GetComponent() {
  components_.clear();
  const float ok_x = pos_.x + kWinW - kBtnOkFromRight;
  const float cancel_x = pos_.x + kWinW - kBtnCancelFromRight;
  const float btn_y =
      pos_.y + WinHOf(MegaphoneKind(item_id_)) - kBtnFromBottom;
  auto add_button = [&](const char16_t* path, SDL_FRect rect,
                        void (*callback)()) {
    Button b{
        .node = WzResource::ui_->find(path),
        .rect = rect,
        .callback = callback,
        .enable = true,
        .focused = CursorGameInstance::cursor_ui_ == Render,
    };
    components_.push_back(b);
  };
  // 素材照 maplegd：Basic 的 BtOK2 / BtCancel2（各 47x18）。
  add_button(u"Basic.img/BtOK2", SDL_FRect{ok_x, btn_y, 47, 18},
             EventButtonOk);
  add_button(u"Basic.img/BtCancel2", SDL_FRect{cancel_x, btn_y, 47, 18},
             EventButtonCancel);
  return components_;
}

bool MegaphoneDlgUiSystem::EventUI(SDL_Event* event) {
  return DispatchButtonClick(GetComponent(), true);
}

void MegaphoneDlgUiSystem::RenderBackgrnd() {
  // 普通扩音器 backgrnd1（266x131）、超级扩音器 backgrnd2（266x156）。
  // 道具扩音器在 095 里没有独立素材（maplegd 用的 Megaphone.img/backgrnd 不在
  // 095 数据里），退回 backgrnd1。
  static auto normal = WzResource::LoadTexture(
      WzResource::ui_->find(u"Megaphone.img/Megaphone/backgrnd1"));
  static auto super = WzResource::LoadTexture(
      WzResource::ui_->find(u"Megaphone.img/Megaphone/backgrnd2"));
  SDL_Texture* t =
      MegaphoneKind(item_id_) == 1 && super != nullptr ? super : normal;
  if (t == nullptr) {
    return;
  }
  SDL_FRect rect{
      pos_.x,
      pos_.y,
      static_cast<float>(t->w),
      static_cast<float>(t->h),
  };
  Window::Render(t, nullptr, &rect);
}

void MegaphoneDlgUiSystem::RenderText() {
  Freetype::LoadSize(12);
  Freetype::LoadColor(255, 255, 255, 255);
  auto text =
      WzResource::LoadMSString(u"megaphonePrompt", u"Enter your message:");
  auto w = Freetype::LoadW(text);
  Freetype::DrawLine(text, pos_.x + (kWinW - w) / 2, pos_.y + kPromptY);
}

void MegaphoneDlgUiSystem::RenderInput() {
  // 输入框背景由素材自带（backgrnd1/2 的输入区），这里只画输入的文字与光标，
  // 文字为黑色（maplegd megaphone_dialog.gd）。
  input_.Render();
}

bool MegaphoneDlgUiSystem::Render() {
  RenderBackgrnd();
  RenderText();
  RenderInput();
  RenderUI();
  return true;
}

bool MegaphoneDlgUiSystem::Event(SDL_Event* event) {
  switch (event->type) {
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (event->button.button == SDL_BUTTON_LEFT && CursorIn()) {
        input_.Event(event);
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (event->button.button == SDL_BUTTON_LEFT && CursorIn()) {
        EventUI(event);
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      input_.Event(event);
      break;
    }
    case SDL_EVENT_TEXT_INPUT:
    case SDL_EVENT_TEXT_EDITING: {
      input_.Event(event);
      break;
    }
    case SDL_EVENT_KEY_DOWN: {
      auto scan_code = event->key.scancode;
      if (scan_code == SDL_SCANCODE_ESCAPE) {
        Close();
      } else if (scan_code == SDL_SCANCODE_RETURN) {
        EventButtonOk();
      } else if (input_.active) {
        input_.Event(event);
      }
      break;
    }
    default: {
      break;
    }
  }
  return false;
}

}  // namespace sdlms
