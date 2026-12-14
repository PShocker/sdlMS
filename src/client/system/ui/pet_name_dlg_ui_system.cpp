#include "src/client/system/ui/pet_name_dlg_ui_system.h"

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/pet_game_instance.h"
#include "src/client/system/input/keyboard_input_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>

#include <algorithm>
#include <string>

namespace sdlms {

namespace {

// 095 CUtilDlgEx：窗口宽 529，最小高 190。素材 t/c/s 竖向三段拼接。
constexpr float kWinW = 529;
constexpr float kWinH = 190;
constexpr SDL_FRect kInput{25, 66, 479, 22};
constexpr SDL_FRect kBtnOk{413, 154, 46, 18};
constexpr SDL_FRect kBtnCancel{467, 154, 46, 18};
// maplegd Pets.MAX_NAME_LENGTH。
constexpr int kMaxNameLength = 12;

}  // namespace

bool PetNameDlgUiSystem::IsOpen() {
  return std::ranges::contains(System::render_systems_, &Render);
}

bool PetNameDlgUiSystem::CursorIn() {
  SDL_FRect pos_rect{pos_.x, pos_.y, kWinW, kWinH};
  return SDL_PointInRectFloat(&Window::mouse_pos_, &pos_rect);
}

void PetNameDlgUiSystem::Open(const std::u16string& item_id) {
  if (IsOpen()) {
    return;
  }
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it == System::render_systems_.end()) {
    return;
  }
  item_id_ = item_id;

  auto& camera = CameraGameInstance::camera_;
  pos_.x = static_cast<float>((camera.w - kWinW) / 2);
  pos_.y = static_cast<float>((camera.h - kWinH) / 2);

  input_ = TextInput{
      .max_size = kMaxNameLength,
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
      .font_color = {255, 255, 255, 255},
      .cur_color = {255, 255, 255, 255},
      .font_size = 12,
  };
  input_.type.set(TextInput::kDigit);
  input_.type.set(TextInput::kLetter);
  input_.type.set(TextInput::kSymbol);

  System::render_systems_.insert(it, Render);
  System::event_systems_.insert(System::event_systems_.begin(), Event);

  input_.Active();
  // 打开输入框时键盘系统会被摘掉（输入期间屏蔽游戏键盘），死亡/走路时按住的
  // 方向键收不到 key-up，关闭后人物会一直朝那个方向走；先清掉按键状态。
  KeyboardInputSystem::Reset();
  std::erase(System::event_systems_, KeyboardInputSystem::Event);
}

void PetNameDlgUiSystem::RestoreKeyboard() {
  input_.Close();
  if (std::ranges::find(System::event_systems_, &KeyboardInputSystem::Event) ==
      System::event_systems_.end()) {
    System::event_systems_.push_back(KeyboardInputSystem::Event);
  }
}

void PetNameDlgUiSystem::Close() {
  RestoreKeyboard();
  item_id_.clear();
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
}

void PetNameDlgUiSystem::EventButtonOk() {
  // 名字不合法时不关窗，让玩家改（maplegd 在这里弹 SP 1118）。
  if (!PetGameInstance::RenameActive(input_.text)) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ = WzResource::LoadMSString(
        u"petname/t0", u"This name cannot be used.\r\nPlease try again.");
    NoticeUiSystem::Open();
    return;
  }
  // 改名成功才扣命名牌（maplegd：服务端 consume 在改名之后）。
  if (!item_id_.empty()) {
    ItemGameInstance::DecItemById(item_id_);
    AudioGameInstance::PlayNow(u"Game.img/UseShopItem");
  }
  Close();
}

void PetNameDlgUiSystem::EventButtonCancel() { Close(); }

UIComponents& PetNameDlgUiSystem::GetComponent() {
  components_.clear();
  auto add_button = [&](const char16_t* path, SDL_FRect rect,
                        void (*callback)()) {
    Button b{
        .node = WzResource::ui_->find(path),
        .rect = rect,
        .callback = callback,
        .enable = true,
        .focused = CursorGameInstance::cursor_ui_ == Render,
    };
    b.rect.x += pos_.x;
    b.rect.y += pos_.y;
    components_.push_back(b);
  };
  add_button(u"UtilDlgEx.img/UtilDlgEx/BtOK", kBtnOk, EventButtonOk);
  add_button(u"UtilDlgEx.img/UtilDlgEx/BtNo", kBtnCancel, EventButtonCancel);
  return components_;
}

bool PetNameDlgUiSystem::EventUI(SDL_Event* event) {
  return DispatchButtonClick(GetComponent(), true);
}

void PetNameDlgUiSystem::RenderBackgrnd() {
  static auto t =
      WzResource::LoadTexture(WzResource::ui_->find(u"UtilDlgEx.img/UtilDlgEx/t"));
  static auto c =
      WzResource::LoadTexture(WzResource::ui_->find(u"UtilDlgEx.img/UtilDlgEx/c"));
  static auto s =
      WzResource::LoadTexture(WzResource::ui_->find(u"UtilDlgEx.img/UtilDlgEx/s"));

  SDL_FRect rect{
      pos_.x,
      pos_.y,
      static_cast<float>(t->w),
      static_cast<float>(t->h),
  };
  Window::Render(t, nullptr, &rect);

  rect = {
      pos_.x,
      pos_.y + t->h,
      static_cast<float>(c->w),
      kWinH - t->h - s->h,
  };
  Window::RenderTiled(c, nullptr, 1, &rect);

  rect = {
      pos_.x,
      pos_.y + kWinH - s->h,
      static_cast<float>(s->w),
      static_cast<float>(s->h),
  };
  Window::Render(s, nullptr, &rect);
}

void PetNameDlgUiSystem::RenderText() {
  Freetype::LoadSize(12);
  Freetype::LoadColor(255, 255, 255, 255);
  // maplegd PetClient.NAME_PROMPT（SP 1116）。
  std::u16string text =
      WzResource::LoadMSString(u"petname/t1", u"Please name your pet.");
  Freetype::DrawLine(text, pos_.x + (kWinW - Freetype::LoadW(text)) / 2,
                     pos_.y + 36);
}

void PetNameDlgUiSystem::RenderInput() {
  SDL_FRect rect{
      pos_.x + kInput.x,
      pos_.y + kInput.y,
      kInput.w,
      kInput.h,
  };
  SDL_SetRenderDrawColor(Window::renderer_, 0, 0, 0, 160);
  Window::FillRect(&rect);
  SDL_SetRenderDrawColor(Window::renderer_, 210, 210, 210, 255);
  Window::DrawRect(&rect);
  input_.Render();
}

bool PetNameDlgUiSystem::Render() {
  RenderBackgrnd();
  RenderText();
  RenderInput();
  RenderUI();
  return true;
}

bool PetNameDlgUiSystem::Event(SDL_Event* event) {
  // 095 CUtilDlgEx 是模态窗：事件不向下层透传。
  switch (event->type) {
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (event->button.button == SDL_BUTTON_LEFT && CursorIn()) {
        // 点在输入框内聚焦；点在其他位置时 TextInput 自己失焦。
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
