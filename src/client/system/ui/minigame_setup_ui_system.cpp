#include "src/client/system/ui/minigame_setup_ui_system.h"

#include "src/client/system/logic/room_request_logic_system.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/system/input/keyboard_input_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/window_position_memory.h"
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

// 布局按素材实测（backgrnd_omok 266x181）：
//   蓝色标题栏 y10..80（自带蘑菇图标和房间名白框 x24..243 / y48..66）
//   白色内容区 y80..139（背景里烤了英文提示，运行时先用白色盖掉再画）
//   底部灰条 y139..181（确定 / 取消）
constexpr float kWinW = 266;
constexpr float kOmokH = 181;
constexpr float kMatchH = 208;

struct SetupLayout {
  SDL_FPoint title;           // 标题
  SDL_FRect name_field;       // 房间名输入框（背景自带的那个白框）
  SDL_FRect lock;             // 锁图标
  SDL_FRect checkbox;         // 私密勾选框
  SDL_FRect private_hit;      // 背景英文提示的可点热区
  SDL_FPoint password_label;  // 密码标签
  SDL_FRect password_field;   // 密码输入框
};

// 五子棋（backgrnd_omok 266x181）与配对卡（backgrnd_match_cards 266x208）
// 两张背景的房间名框位置相同，私密/密码两行在配对卡上整体下移。
const SetupLayout& GetLayout(int game_type) {
  static const SetupLayout omok{
      .title = {64, 18},
      .name_field = {24, 48, 219, 18},
      .lock = {16, 96, 43, 40},
      .checkbox = {62, 94, 11, 11},
      .private_hit = {78, 93, 170, 14},
      .password_label = {62, 118},
      .password_field = {122, 117, 130, 17},
  };
  static const SetupLayout match_cards{
      .title = {64, 18},
      .name_field = {24, 48, 219, 18},
      // 背景里烤的私密提示在 y124..130，密码行在 146 左右；
      // 锁图标和勾选框对齐私密提示那一行（参考五子棋的排法）。
      .lock = {16, 121, 43, 40},
      .checkbox = {62, 122, 11, 11},
      .private_hit = {78, 121, 170, 14},
      .password_label = {62, 147},
      .password_field = {122, 146, 130, 17},
  };
  return game_type == 1 ? match_cards : omok;
}

constexpr SDL_FRect kButtonOk{166, 0, 47, 18};      // y 由底栏决定
constexpr SDL_FRect kButtonCancel{218, 0, 47, 18};  // y 由底栏决定

SDL_FRect ButtonOkRect(float h) { return {kButtonOk.x, h - 25.0f, kButtonOk.w, kButtonOk.h}; }
SDL_FRect ButtonCancelRect(float h) { return {kButtonCancel.x, h - 25.0f, kButtonCancel.w, kButtonCancel.h}; }

}  // namespace

SDL_FPoint MinigameSetupUiSystem::LoadWh() {
  return {kWinW, static_cast<float>(game_type_ == 1 ? kMatchH : kOmokH)};
}

bool MinigameSetupUiSystem::IsOpen() {
  return std::ranges::contains(System::render_systems_, &Render);
}

bool MinigameSetupUiSystem::CursorIn() {
  auto [w, h] = LoadWh();
  SDL_FRect pos_rect{pos_.x, pos_.y, w, h};
  return SDL_PointInRectFloat(&Window::mouse_pos_, &pos_rect);
}

void MinigameSetupUiSystem::Open(int game_type) {
  game_type_ = game_type;
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it == System::render_systems_.end()) {
    return;
  }
  auto& camera = CameraGameInstance::camera_;
  auto [w, h] = LoadWh();
  if (auto last = WindowPositionMemory::Load(&Render, w, h)) {
    pos_ = *last;
  } else {
    pos_.x = static_cast<float>((camera.w - w) / 2);
    pos_.y = static_cast<float>((camera.h - h) / 2);
  }

  use_password_ = false;

  auto make_input = [&](SDL_FRect field, int max_size) {
    TextInput input{};
    input.max_size = max_size;
    input.text = u"";
    input.composition = u"";
    input.r = SDL_Rect{
        static_cast<int>(pos_.x + field.x + 3),
        static_cast<int>(pos_.y + field.y + 2),
        static_cast<int>(field.w - 6),
        static_cast<int>(field.h - 4),
    };
    input.pos = {0, 0};
    input.font_color = {0, 0, 0, 255};
    input.cur_color = {0, 0, 0, 255};
    input.font_size = 12;
    input.type.set(TextInput::kIme);
    return input;
  };
  const auto& layout = GetLayout(game_type_);
  name_input_ = make_input(layout.name_field, 15);
  password_input_ = make_input(layout.password_field, 12);

  // 房间名默认就是当前角色名（参考图里输入框是空的，但预先填名字更好用）。
  name_input_.text = CharacterGameInstance::self_.name;
  name_input_.cur = name_input_.text.size();

  password_input_.Close();
  name_input_.Active();
  // 输入期间游戏键盘被摘掉，走路时按着的方向键收不到 key-up，关闭弹窗后
  // 人物会一直朝那个方向走；打开时先清掉残留按键。
  KeyboardInputSystem::Reset();
  std::erase(System::event_systems_, KeyboardInputSystem::Event);

  System::render_systems_.insert(it, Render);
  System::event_systems_.insert(System::event_systems_.begin(), Event);
}

void MinigameSetupUiSystem::RestoreKeyboard() {
  name_input_.Close();
  password_input_.Close();
  // 插回原位（push_back 会把它挤到队尾，后面的系统就收不到事件了）。
  KeyboardInputSystem::Restore();
}

void MinigameSetupUiSystem::Close() {
  RestoreKeyboard();
  drag_ = std::nullopt;
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
}

void MinigameSetupUiSystem::RenderBackgrnd() {
  auto* node = WzResource::ui_->find(game_type_ == 1
                                        ? u"Minigame.img/Popup/backgrnd_match_cards"
                                        : u"Minigame.img/Popup/backgrnd_omok");
  if (node == nullptr) {
    return;
  }
  auto texture = WzResource::LoadTexture(node);
  if (texture == nullptr) {
    return;
  }
  SDL_FRect pos_rect{
      std::floor(pos_.x),
      std::floor(pos_.y),
      static_cast<float>(texture->w),
      static_cast<float>(texture->h),
  };
  Window::Render(texture, nullptr, &pos_rect);
}

void MinigameSetupUiSystem::RenderInputs() {
  const auto [w, h] = LoadWh();
  (void)w;
  const auto& layout = GetLayout(game_type_);

  // 公开/私房锁图标。
  if (auto* icon_node = WzResource::ui_->find(
          use_password_ ? u"Minigame.img/Popup/icon_private"
                        : u"Minigame.img/Popup/icon_public")) {
    auto icon = WzResource::LoadTexture(icon_node);
    if (icon == nullptr) {
      return;
    }
    SDL_FRect pos_rect{std::floor(pos_.x + layout.lock.x),
                       std::floor(pos_.y + layout.lock.y),
                       static_cast<float>(icon->w),
                       static_cast<float>(icon->h)};
    Window::Render(icon, nullptr, &pos_rect);
  }

  // 私密勾选框：白底灰边，勾上时画一个对勾。
  SDL_FRect box{std::floor(pos_.x + layout.checkbox.x),
                std::floor(pos_.y + layout.checkbox.y), layout.checkbox.w,
                layout.checkbox.h};
  SDL_SetRenderDrawColor(Window::renderer_, 255, 255, 255, 255);
  Window::FillRect(&box);
  SDL_SetRenderDrawColor(Window::renderer_, 150, 150, 150, 255);
  Window::DrawRect(&box);
  if (use_password_) {
    SDL_SetRenderDrawColor(Window::renderer_, 40, 90, 200, 255);
    Window::DrawLine(box.x + 2.0f, box.y + 5.0f, box.x + 4.0f,
                   box.y + 8.0f);
    Window::DrawLine(box.x + 4.0f, box.y + 8.0f, box.x + 9.0f,
                   box.y + 2.0f);
  }

  // 密码输入框（私密房才可用）。
  if (auto* input_node = WzResource::ui_->find(
          use_password_ ? u"Minigame.img/Popup/textinput_enabled"
                        : u"Minigame.img/Popup/textinput_disabled")) {
    auto input = WzResource::LoadTexture(input_node);
    if (input == nullptr) {
      return;
    }
    SDL_FRect pos_rect{std::floor(pos_.x + layout.password_field.x),
                       std::floor(pos_.y + layout.password_field.y),
                       static_cast<float>(input->w),
                       static_cast<float>(input->h)};
    Window::Render(input, nullptr, &pos_rect);
  }

  // 两个输入框的文字。
  name_input_.Render();
  if (use_password_) {
    password_input_.Render();
  }

  // 按钮条。
  auto draw_button = [&](const char16_t* path, SDL_FRect rect) {
    auto* node = WzResource::ui_->find(path);
    if (node == nullptr) {
      return;
    }
    std::u16string state = u"normal/0";
    SDL_FPoint mouse = Window::mouse_pos_;
    SDL_FRect hit{std::floor(pos_.x + rect.x), std::floor(pos_.y + rect.y),
                  rect.w, rect.h};
    if (SDL_PointInRectFloat(&mouse, &hit)) {
      state = (Window::mouse_state_ & SDL_BUTTON_LMASK) ? u"pressed/0"
                                                        : u"mouseOver/0";
    }
    // get_child 只认单个 key，这里要用 find 走 "normal/0" 这种路径。
    auto* state_node = node->find(state);
    if (state_node == nullptr) {
      state_node = node->find(u"normal/0");
    }
    if (state_node == nullptr) {
      return;
    }
    auto* tex = WzResource::LoadTexture(state_node);
    if (tex == nullptr) {
      return;
    }
    SDL_FRect dst{std::floor(pos_.x + rect.x), std::floor(pos_.y + rect.y),
                  static_cast<float>(tex->w), static_cast<float>(tex->h)};
    Window::Render(tex, nullptr, &dst);
  };
  draw_button(u"Basic.img/BtOK2", ButtonOkRect(h));
  draw_button(u"Basic.img/BtCancel2", ButtonCancelRect(h));
}

void MinigameSetupUiSystem::RenderTexts() {
  const auto [w, h] = LoadWh();
  (void)w;
  (void)h;
  const auto& layout = GetLayout(game_type_);
  Freetype::LoadSize(12);

  // 标题。
  Freetype::LoadColor(255, 255, 255, 255);
  Freetype::DrawLine(WzResource::LoadMSString(u"minigameRoomNamePrompt"),
                     std::floor(pos_.x + layout.title.x),
                     std::floor(pos_.y + layout.title.y));

  // 密码标签。
  Freetype::LoadColor(110, 110, 110, 255);
  Freetype::DrawLine(WzResource::LoadMSString(u"minigamePassword"),
                     std::floor(pos_.x + layout.password_label.x),
                     std::floor(pos_.y + layout.password_label.y));

}

UIComponents& MinigameSetupUiSystem::GetComponent() {
  components_.clear();
  const auto [w, h] = LoadWh();
  (void)w;
  auto add_button = [&](SDL_FRect rect, void (*callback)()) {
    Button b{.node = nullptr,
             .rect = SDL_FRect{std::floor(pos_.x + rect.x),
                               std::floor(pos_.y + rect.y), rect.w, rect.h},
             .enable = true,
             .focused = CursorGameInstance::cursor_ui_ == Render};
    b.callback = callback;
    components_.push_back(b);
  };
  const auto& layout = GetLayout(game_type_);
  // 勾选框 / 锁图标 / 私密提示都能切换。
  add_button(layout.checkbox, EventButtonToggle);
  add_button(layout.lock, EventButtonToggle);
  // 背景里烤的英文提示（WILL YOU MAKE THE GAME PRIVATE?）也可以点。
  add_button(layout.private_hit, EventButtonToggle);
  add_button(ButtonOkRect(h), EventButtonOk);
  add_button(ButtonCancelRect(h), EventButtonCancel);
  return components_;
}

bool MinigameSetupUiSystem::Render() {
  RenderBackgrnd();
  RenderInputs();
  RenderTexts();
  RenderUI();
  return true;
}

void MinigameSetupUiSystem::EventButtonToggle() {
  use_password_ = !use_password_;
  if (use_password_) {
    password_input_.Active();
    name_input_.Close();
  } else {
    password_input_.Close();
    password_input_.text.clear();
    password_input_.cur = 0;
    name_input_.Active();
  }
}

void MinigameSetupUiSystem::EventButtonOk() {
  // 确认：step0 进房/建房。chat=密码（空=公开房）；无房时自己成为房主。
  auto password = use_password_ ? password_input_.text : std::u16string{};
  // 房间名（095 气泡顶部显示的就是它，最多 15 字）。
  auto title = name_input_.text;
  if (title.size() > 15) {
    title.resize(15);
  }
  fbs::ClientCharacterMinigameT m;
  m.step = 0;
  m.x = static_cast<uint8_t>(game_type_);
  // chat 结构：[title_len][title...][password...]
  m.chat.push_back(static_cast<uint16_t>(title.size()));
  m.chat.insert(m.chat.end(), title.begin(), title.end());
  m.chat.insert(m.chat.end(), password.begin(), password.end());
  m.request_id = ClientRequest::NextRequestId();
  ClientRequest::SendToHost(m);
  Close();
}

void MinigameSetupUiSystem::EventButtonCancel() { Close(); }

bool MinigameSetupUiSystem::EventUI(SDL_Event* event) {
  return DispatchButtonClick(GetComponent(), true);
}

bool MinigameSetupUiSystem::Event(SDL_Event* event) {
  // modal 弹窗：所有事件在此处理，不透传给下层界面。
  switch (event->type) {
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (event->button.button == SDL_BUTTON_RIGHT) {
        // 右键只交给当前聚焦的输入框；TextInput 自己判断是否点在框内。
        if (name_input_.active) {
          name_input_.Event(event);
        } else if (password_input_.active) {
          password_input_.Event(event);
        }
        break;
      }
      if (event->button.button == SDL_BUTTON_LEFT && CursorIn()) {
        if (event->button.y - pos_.y < 20) {
          drag_ = {pos_.x - event->button.x, pos_.y - event->button.y};
        }
        // 点房间名输入框 / 密码输入框切换焦点。
        SDL_FPoint p{event->button.x, event->button.y};
        const auto& layout = GetLayout(game_type_);
        SDL_FRect name_rect{pos_.x + layout.name_field.x,
                            pos_.y + layout.name_field.y, layout.name_field.w,
                            layout.name_field.h};
        SDL_FRect pwd_rect{pos_.x + layout.password_field.x,
                           pos_.y + layout.password_field.y,
                           layout.password_field.w,
                           layout.password_field.h};
        if (SDL_PointInRectFloat(&p, &name_rect)) {
          password_input_.Close();
          name_input_.Active();
        } else if (use_password_ && SDL_PointInRectFloat(&p, &pwd_rect)) {
          name_input_.Close();
          password_input_.Active();
        }
        if (name_input_.active) {
          name_input_.Event(event);
        } else if (password_input_.active) {
          password_input_.Event(event);
        }
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        if (CursorIn()) {
          EventUI(event);
        }
        drag_ = std::nullopt;
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      if (drag_.has_value()) {
        const auto [w, h] = LoadWh();
        pos_ = WindowPositionMemory::Drag(
            &Render, {event->motion.x + drag_->x, event->motion.y + drag_->y}, w,
            h);
        WindowPositionMemory::Save(&Render, pos_);
        const auto& layout = GetLayout(game_type_);
        name_input_.r = SDL_Rect{
            static_cast<int>(pos_.x + layout.name_field.x + 3),
            static_cast<int>(pos_.y + layout.name_field.y + 2),
            static_cast<int>(layout.name_field.w - 6),
            static_cast<int>(layout.name_field.h - 4),
        };
        password_input_.r = SDL_Rect{
            static_cast<int>(pos_.x + layout.password_field.x + 3),
            static_cast<int>(pos_.y + layout.password_field.y + 2),
            static_cast<int>(layout.password_field.w - 6),
            static_cast<int>(layout.password_field.h - 4),
        };
      }
      if (name_input_.active) {
        name_input_.Event(event);
      } else if (password_input_.active) {
        password_input_.Event(event);
      }
      break;
    }
    case SDL_EVENT_TEXT_INPUT:
    case SDL_EVENT_TEXT_EDITING: {
      // TextInput::Event 处理 TEXT_INPUT 时不看 active，必须只喂给激活的那个，
      // 否则密码会同时写进房间名。
      if (name_input_.active) {
        name_input_.Event(event);
      } else if (password_input_.active) {
        password_input_.Event(event);
      }
      break;
    }
    case SDL_EVENT_KEY_DOWN: {
      auto scan_code = event->key.scancode;
      if (scan_code == SDL_SCANCODE_ESCAPE) {
        Close();
      } else if (scan_code == SDL_SCANCODE_RETURN ||
                 scan_code == SDL_SCANCODE_KP_ENTER) {
        EventButtonOk();
      } else if (name_input_.active) {
        name_input_.Event(event);
      } else if (password_input_.active) {
        password_input_.Event(event);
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
