#include "src/client/system/ui/weather_dlg_ui_system.h"

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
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
#include <vector>

namespace sdlms {

namespace {

// maplegd ui/name_prompt_dialog.gd（NamePromptDialog）。天气道具的附加信息
// 输入框用这一套版面（ItemUseClient._ask_weather -> hud.ask_text）。
constexpr float kWinW = 266.0f;
constexpr float kHeightExtra = 97.0f;
constexpr float kPromptX = 18.0f;
constexpr float kPromptY = 21.0f;
constexpr float kPromptLineHeight = 18.0f;
constexpr float kPromptWrapWidth = 230.0f;
constexpr float kEditX = 21.0f;
constexpr float kEditFromBottom = 63.0f;
constexpr float kEditW = 222.0f;
constexpr float kEditH = 18.0f;
constexpr float kButtonW = 47.0f;
constexpr float kButtonH = 18.0f;
constexpr float kOkFromRight = 104.0f;
constexpr float kCancelFromRight = 55.0f;
constexpr float kButtonFromBottom = 31.0f;
// maplegd WeatherItems.MAX_LENGTH。
constexpr int kMaxMessageLength = 35;

std::u16string TrimMessage(const std::u16string& text) {
  size_t begin = 0;
  size_t end = text.size();
  auto is_space = [](char16_t c) {
    return c == u' ' || c == u'\t' || c == u'\r' || c == u'\n';
  };
  while (begin < end && is_space(text[begin])) {
    ++begin;
  }
  while (end > begin && is_space(text[end - 1])) {
    --end;
  }
  return text.substr(begin, end - begin);
}

// maplegd NamePromptDialog._wrap：按空格折行；显式换行照抄。
std::vector<std::u16string> WrapPrompt(const std::u16string& text) {
  Freetype::LoadSize(12);
  std::vector<std::u16string> lines;
  auto append_paragraph = [&](const std::u16string& paragraph) {
    std::u16string line;
    size_t p = 0;
    while (p <= paragraph.size()) {
      const size_t space = paragraph.find(u' ', p);
      const std::u16string word =
          paragraph.substr(p, space == std::u16string::npos
                                  ? std::u16string::npos
                                  : space - p);
      const std::u16string candidate =
          line.empty() ? word : line + u" " + word;
      if (!line.empty() && Freetype::LoadW(candidate) > kPromptWrapWidth) {
        lines.push_back(line);
        line = word;
      } else {
        line = candidate;
      }
      if (space == std::u16string::npos) {
        break;
      }
      p = space + 1;
    }
    lines.push_back(line);
  };

  size_t start = 0;
  while (true) {
    const size_t e = text.find_first_of(u"\r\n", start);
    if (e == std::u16string::npos) {
      append_paragraph(text.substr(start));
      break;
    }
    append_paragraph(text.substr(start, e - start));
    start = e + 1;
    if (text[e] == u'\r' && start < text.size() && text[start] == u'\n') {
      ++start;
    }
  }
  if (lines.empty()) {
    lines.push_back(u"");
  }
  return lines;
}

}  // namespace

bool WeatherDlgUiSystem::IsOpen() {
  return std::ranges::contains(System::render_systems_, &Render);
}

bool WeatherDlgUiSystem::CursorIn() {
  SDL_FRect pos_rect{pos_.x, pos_.y, kWinW, win_h_};
  return SDL_PointInRectFloat(&Window::mouse_pos_, &pos_rect);
}

void WeatherDlgUiSystem::Open(const std::u16string& item_id) {
  if (IsOpen()) {
    return;
  }
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it == System::render_systems_.end()) {
    return;
  }
  item_id_ = item_id;

  const std::u16string prompt = WzResource::LoadMSString(
      u"weatherPrompt", u"Please enter the attached message");
  prompt_lines_ = WrapPrompt(prompt);
  win_h_ = static_cast<float>(prompt_lines_.size()) * kPromptLineHeight +
           kHeightExtra;

  auto& camera = CameraGameInstance::camera_;
  pos_.x = static_cast<float>((camera.w - kWinW) / 2);
  pos_.y = static_cast<float>((camera.h - win_h_) / 2);

  input_ = TextInput{
      .max_size = kMaxMessageLength,
      .text = u"",
      .composition = u"",
      .disable = false,
      .active = false,
      .r =
          SDL_Rect{
              static_cast<int>(pos_.x + kEditX + 3),
              static_cast<int>(pos_.y + win_h_ - kEditFromBottom),
              static_cast<int>(kEditW - 6),
              static_cast<int>(kEditH),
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
  input_.cur = 0;

  System::render_systems_.insert(it, Render);
  System::event_systems_.insert(System::event_systems_.begin(), Event);

  input_.Active();
  // 打开输入框时键盘系统会被摘掉（输入期间屏蔽游戏键盘），死亡/走路时按住的
  // 方向键收不到 key-up，关闭后人物会一直朝那个方向走；先清掉按键状态。
  KeyboardInputSystem::Reset();
  std::erase(System::event_systems_, KeyboardInputSystem::Event);
}

void WeatherDlgUiSystem::RestoreKeyboard() {
  input_.Close();
  // 插回原位（push_back 会把它挤到队尾，后面的系统就收不到事件了）。
  KeyboardInputSystem::Restore();
}

void WeatherDlgUiSystem::Close() {
  RestoreKeyboard();
  item_id_.clear();
  prompt_lines_.clear();
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
}

void WeatherDlgUiSystem::EventButtonOk() {
  const std::u16string message = TrimMessage(input_.text);
  const std::u16string item_id = item_id_;
  // maplegd：NamePromptDialog 先关窗；空文本的 ask_text 回调什么都不做。
  Close();
  if (message.empty() || item_id.empty()) {
    return;
  }
  fbs::ClientCharacterWeatherT m;
  m.map_id = SceneSystemInstance::map_id_;
  m.item_id = static_cast<uint32_t>(
      std::stoul(std::string{item_id.begin(), item_id.end()}));
  m.message = {message.begin(), message.end()};
  ClientRequest::SendToHost(m);
  AudioGameInstance::PlayNow(u"Game.img/UseShopItem");
  // 现金道具使用即消耗（095 服务端 CP 消耗后回包；本地存档同步扣除）。
  ItemGameInstance::DecItemById(item_id);
}

void WeatherDlgUiSystem::EventButtonCancel() { Close(); }

UIComponents& WeatherDlgUiSystem::GetComponent() {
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
  add_button(u"Basic.img/BtOK2",
             SDL_FRect{kWinW - kOkFromRight,
                       win_h_ - kButtonFromBottom, kButtonW, kButtonH},
             EventButtonOk);
  add_button(u"Basic.img/BtCancel2",
             SDL_FRect{kWinW - kCancelFromRight,
                       win_h_ - kButtonFromBottom, kButtonW, kButtonH},
             EventButtonCancel);
  return components_;
}

bool WeatherDlgUiSystem::EventUI(SDL_Event* event) {
  return DispatchButtonClick(GetComponent(), true);
}

void WeatherDlgUiSystem::RenderBackgrnd() {
  static auto t =
      WzResource::LoadTexture(WzResource::ui_->find(u"PopupWindow.img/Notice1/t"));
  static auto c =
      WzResource::LoadTexture(WzResource::ui_->find(u"PopupWindow.img/Notice1/c"));
  static auto s =
      WzResource::LoadTexture(WzResource::ui_->find(u"PopupWindow.img/Notice1/s"));
  if (t == nullptr || c == nullptr || s == nullptr) {
    return;
  }
  SDL_FRect rect{
      pos_.x,
      pos_.y,
      static_cast<float>(t->w),
      static_cast<float>(t->h),
  };
  Window::Render(t, nullptr, &rect);

  // maplegd NamePromptDialog 用 TextureRect 拉伸 c 段。
  rect = {
      pos_.x,
      pos_.y + static_cast<float>(t->h),
      static_cast<float>(c->w),
      win_h_ - static_cast<float>(t->h) - static_cast<float>(s->h),
  };
  Window::Render(c, nullptr, &rect);

  rect = {
      pos_.x,
      pos_.y + win_h_ - static_cast<float>(s->h),
      static_cast<float>(s->w),
      static_cast<float>(s->h),
  };
  Window::Render(s, nullptr, &rect);
}

void WeatherDlgUiSystem::RenderText() {
  Freetype::LoadSize(12);
  Freetype::LoadColor(255, 255, 255, 255);
  for (size_t i = 0; i < prompt_lines_.size(); ++i) {
    Freetype::DrawLine(
        prompt_lines_[i], pos_.x + kPromptX,
        pos_.y + kPromptY + static_cast<float>(i) * kPromptLineHeight);
  }
}

void WeatherDlgUiSystem::RenderInput() {
  // UiTheme.BOXED_EDIT：底色 #EEEEEE，1px 边框 #A5A198，黑字。
  SDL_FRect box{
      pos_.x + kEditX,
      pos_.y + win_h_ - kEditFromBottom,
      kEditW,
      kEditH,
  };
  SDL_SetRenderDrawColor(Window::renderer_, 0xEE, 0xEE, 0xEE, 255);
  Window::FillRect(&box);
  SDL_SetRenderDrawColor(Window::renderer_, 0xA5, 0xA1, 0x98, 255);
  Window::DrawRect(&box);
  input_.Render();
}

bool WeatherDlgUiSystem::Render() {
  RenderBackgrnd();
  RenderText();
  RenderInput();
  RenderUI();
  return true;
}

bool WeatherDlgUiSystem::Event(SDL_Event* event) {
  // 模态窗：事件不向下层透传。
  switch (event->type) {
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if ((event->button.button == SDL_BUTTON_LEFT ||
           event->button.button == SDL_BUTTON_RIGHT) &&
          CursorIn()) {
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
      } else if (scan_code == SDL_SCANCODE_RETURN ||
                 scan_code == SDL_SCANCODE_KP_ENTER) {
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
