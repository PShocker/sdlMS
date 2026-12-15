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
#include <format>
#include <string>
#include <vector>

namespace sdlms {

namespace {

// maplegd ui/name_prompt_dialog.gd（NamePromptDialog）：
// PopupWindow.img/Notice1 的 t/c/s 拼出宽 266 的框，高 = 提示行数*18 + 97；
// 提示 Arial 12 白色，从 (18,21) 起每行 18px；输入框在 (21,h-63)、222x18；
// Basic BtOK2 / BtCancel2 在 (w-104,h-31) / (w-55,h-31)。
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
// maplegd Pets.MAX_NAME_LENGTH。
constexpr int kMaxNameLength = 12;

std::u16string TrimName(const std::u16string& text) {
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

// 按 maplegd NamePromptDialog 的规则在空格处折行；中文等没有空格的文字
// 不会拆开（提示本身很短）。显式换行（\r\n / \n）保留。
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

bool PetNameDlgUiSystem::IsOpen() {
  return std::ranges::contains(System::render_systems_, &Render);
}

bool PetNameDlgUiSystem::CursorIn() {
  SDL_FRect pos_rect{pos_.x, pos_.y, kWinW, win_h_};
  return SDL_PointInRectFloat(&Window::mouse_pos_, &pos_rect);
}

void PetNameDlgUiSystem::Open(const std::u16string& item_id) {
  if (flow_active_ || IsOpen()) {
    return;
  }
  auto* state = PetGameInstance::ActivePet();
  if (state == nullptr) {
    return;
  }
  flow_active_ = true;
  item_id_ = item_id;

  // maplegd：宠物已经有自定义名字时，先问一句要不要改（SP 1115）。
  std::u16string kind_id;
  {
    const auto text = std::format("{:08d}", state->item_id);
    kind_id.assign(text.begin(), text.end());
  }
  if (!state->name.empty() &&
      state->name != PetGameInstance::LoadPetName(kind_id)) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kConfirm;
    NoticeUiSystem::notice_text_ = WzResource::LoadMSString(
        u"petname/t2", u"The pet already has a name.\r\nWill you change it?");
    NoticeUiSystem::on_confirm_ = [] { PetNameDlgUiSystem::OpenPrompt(); };
    NoticeUiSystem::on_cancel_ = [] { PetNameDlgUiSystem::EndFlow(); };
    NoticeUiSystem::Open();
    return;
  }
  OpenPrompt();
}

void PetNameDlgUiSystem::OpenPrompt() {
  if (IsOpen()) {
    return;
  }
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it == System::render_systems_.end()) {
    EndFlow();
    return;
  }

  prompt_ =
      WzResource::LoadMSString(u"petname/t1", u"Please name your pet.");
  prompt_lines_ = WrapPrompt(prompt_);
  win_h_ = static_cast<float>(prompt_lines_.size()) * kPromptLineHeight +
           kHeightExtra;

  auto& camera = CameraGameInstance::camera_;
  pos_.x = static_cast<float>((camera.w - kWinW) / 2);
  pos_.y = static_cast<float>((camera.h - win_h_) / 2);

  input_ = TextInput{
      .max_size = kMaxNameLength,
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
  // 宠物名允许中文（玩家要求），同时保留数字/字母/符号输入。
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

void PetNameDlgUiSystem::RestoreKeyboard() {
  input_.Close();
  if (std::ranges::find(System::event_systems_, &KeyboardInputSystem::Event) ==
      System::event_systems_.end()) {
    System::event_systems_.push_back(&KeyboardInputSystem::Event);
  }
}

void PetNameDlgUiSystem::CloseDialog() {
  RestoreKeyboard();
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
}

void PetNameDlgUiSystem::EndFlow() {
  CloseDialog();
  flow_active_ = false;
  item_id_.clear();
  pending_name_.clear();
}

void PetNameDlgUiSystem::Close() { EndFlow(); }

void PetNameDlgUiSystem::EventButtonOk() {
  const std::u16string name = TrimName(input_.text);
  // NamePromptDialog 先关窗，再在回调里校验/追问（maplegd 的三步流程）。
  CloseDialog();
  SubmitName(name);
}

void PetNameDlgUiSystem::EventButtonCancel() { EndFlow(); }

void PetNameDlgUiSystem::SubmitName(const std::u16string& name) {
  if (!PetGameInstance::IsValidPetName(name)) {
    EndFlow();
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ = WzResource::LoadMSString(
        u"petname/t0", u"This name cannot be used.\r\nPlease try again.");
    NoticeUiSystem::on_confirm_ = nullptr;
    NoticeUiSystem::on_cancel_ = nullptr;
    NoticeUiSystem::Open();
    return;
  }
  ConfirmName(name);
}

void PetNameDlgUiSystem::ConfirmName(const std::u16string& name) {
  pending_name_ = name;
  std::u16string text = WzResource::LoadMSString(
      u"petname/t3",
      u"'%s'\r\nDo you want to name your pet this?\r\n"
      u"(Only one space is allowed.)");
  const size_t placeholder = text.find(u"%s");
  if (placeholder != std::u16string::npos) {
    text.replace(placeholder, 2, name);
  }
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kConfirm;
  NoticeUiSystem::notice_text_ = text;
  NoticeUiSystem::on_confirm_ = [] {
    PetNameDlgUiSystem::CommitName(PetNameDlgUiSystem::pending_name_);
  };
  NoticeUiSystem::on_cancel_ = [] { PetNameDlgUiSystem::EndFlow(); };
  NoticeUiSystem::Open();
}

void PetNameDlgUiSystem::CommitName(const std::u16string& name) {
  // 改名成功才扣命名牌（maplegd 也是服务端校验成功后才 consume）。
  if (PetGameInstance::RenameActive(name)) {
    if (!item_id_.empty()) {
      ItemGameInstance::DecItemById(item_id_);
      AudioGameInstance::PlayNow(u"Game.img/UseShopItem");
    }
  }
  EndFlow();
}

UIComponents& PetNameDlgUiSystem::GetComponent() {
  components_.clear();
  const float ok_x = pos_.x + kWinW - kOkFromRight;
  const float cancel_x = pos_.x + kWinW - kCancelFromRight;
  const float btn_y = pos_.y + win_h_ - kButtonFromBottom;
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
  add_button(u"Basic.img/BtOK2", SDL_FRect{ok_x, btn_y, kButtonW, kButtonH},
             EventButtonOk);
  add_button(u"Basic.img/BtCancel2",
             SDL_FRect{cancel_x, btn_y, kButtonW, kButtonH}, EventButtonCancel);
  return components_;
}

bool PetNameDlgUiSystem::EventUI(SDL_Event* event) {
  return DispatchButtonClick(GetComponent(), true);
}

void PetNameDlgUiSystem::RenderBackgrnd() {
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

void PetNameDlgUiSystem::RenderText() {
  Freetype::LoadSize(12);
  Freetype::LoadColor(255, 255, 255, 255);
  for (size_t i = 0; i < prompt_lines_.size(); ++i) {
    Freetype::DrawLine(
        prompt_lines_[i], pos_.x + kPromptX,
        pos_.y + kPromptY + static_cast<float>(i) * kPromptLineHeight);
  }
}

void PetNameDlgUiSystem::RenderInput() {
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

bool PetNameDlgUiSystem::Render() {
  RenderBackgrnd();
  RenderText();
  RenderInput();
  RenderUI();
  return true;
}

bool PetNameDlgUiSystem::Event(SDL_Event* event) {
  // 模态窗：事件不向下层透传。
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
        EndFlow();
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
