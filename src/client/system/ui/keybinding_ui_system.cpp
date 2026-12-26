#include "src/client/system/ui/keybinding_ui_system.h"

#include "src/client/game/game_input.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/chat_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/keyboard_game_instance.h"
#include "src/client/system/input/keyboard_input_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/client/system/ui/component/tab.h"
#include "src/client/system/ui/quick_slot_ui_system.h"
#include "src/client/system/ui/quick_slot_keys_ui_system.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system/ui/default_key_setting_ui_system.h"
#include "src/client/system/ui/tooltip_ui_system.h"
#include "src/client/system/ui/window_position_memory.h"
#include "src/client/system_instance/game_save_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <SDL3/SDL_scancode.h>

#include <algorithm>
#include <flat_map>
#include <optional>
#include <string>

namespace sdlms {

static std::flat_map<SDL_Scancode, GameInput> data_bak;

const static inline std::flat_map<SDL_Scancode, SDL_FPoint>
    mapped_scancode_position = {
        {SDL_SCANCODE_ESCAPE, {14, 27}},
        {SDL_SCANCODE_F1, {82, 27}},
        {SDL_SCANCODE_F2, {116, 27}},
        {SDL_SCANCODE_F3, {150, 27}},
        {SDL_SCANCODE_F4, {184, 27}},
        {SDL_SCANCODE_F5, {226, 27}},
        {SDL_SCANCODE_F6, {260, 27}},
        {SDL_SCANCODE_F7, {294, 27}},
        {SDL_SCANCODE_F8, {328, 27}},
        {SDL_SCANCODE_F9, {370, 27}},
        {SDL_SCANCODE_F10, {404, 27}},
        {SDL_SCANCODE_F11, {438, 27}},
        {SDL_SCANCODE_F12, {472, 27}},
        {SDL_SCANCODE_GRAVE, {14, 66}},
        {SDL_SCANCODE_1, {48, 66}},
        {SDL_SCANCODE_2, {82, 66}},
        {SDL_SCANCODE_3, {116, 66}},
        {SDL_SCANCODE_4, {150, 66}},
        {SDL_SCANCODE_5, {184, 66}},
        {SDL_SCANCODE_6, {218, 66}},
        {SDL_SCANCODE_7, {252, 66}},
        {SDL_SCANCODE_8, {286, 66}},
        {SDL_SCANCODE_9, {320, 66}},
        {SDL_SCANCODE_0, {354, 66}},
        {SDL_SCANCODE_MINUS, {388, 66}},
        {SDL_SCANCODE_EQUALS, {422, 66}},
        {SDL_SCANCODE_Q, {64, 99}},
        {SDL_SCANCODE_W, {98, 99}},
        {SDL_SCANCODE_E, {132, 99}},
        {SDL_SCANCODE_R, {166, 99}},
        {SDL_SCANCODE_T, {200, 99}},
        {SDL_SCANCODE_Y, {234, 99}},
        {SDL_SCANCODE_U, {268, 99}},
        {SDL_SCANCODE_I, {302, 99}},
        {SDL_SCANCODE_O, {336, 99}},
        {SDL_SCANCODE_P, {370, 99}},
        {SDL_SCANCODE_LEFTBRACKET, {404, 99}},
        {SDL_SCANCODE_RIGHTBRACKET, {438, 99}},
        {SDL_SCANCODE_BACKSLASH, {472, 99}},
        {SDL_SCANCODE_A, {81, 132}},
        {SDL_SCANCODE_S, {115, 132}},
        {SDL_SCANCODE_D, {149, 132}},
        {SDL_SCANCODE_F, {183, 132}},
        {SDL_SCANCODE_G, {217, 132}},
        {SDL_SCANCODE_H, {251, 132}},
        {SDL_SCANCODE_J, {285, 132}},
        {SDL_SCANCODE_K, {319, 132}},
        {SDL_SCANCODE_L, {353, 132}},
        {SDL_SCANCODE_SEMICOLON, {387, 132}},
        {SDL_SCANCODE_APOSTROPHE, {421, 132}},
        {SDL_SCANCODE_RSHIFT, {457, 165}},  // 左Shift
        {SDL_SCANCODE_LSHIFT, {38, 165}},   // 右Shift
        {SDL_SCANCODE_Z, {98, 165}},
        {SDL_SCANCODE_X, {132, 165}},
        {SDL_SCANCODE_C, {166, 165}},
        {SDL_SCANCODE_V, {200, 165}},
        {SDL_SCANCODE_B, {234, 165}},
        {SDL_SCANCODE_N, {268, 165}},
        {SDL_SCANCODE_M, {302, 165}},
        {SDL_SCANCODE_COMMA, {336, 165}},
        {SDL_SCANCODE_PERIOD, {370, 165}},
        {SDL_SCANCODE_LCTRL, {22, 198}},   // 左Ctrl
        {SDL_SCANCODE_RCTRL, {460, 198}},  // 右Ctrl
      {SDL_SCANCODE_LALT, {122, 198}},   // 左Alt
      {SDL_SCANCODE_RALT, {348, 198}},   // 右Alt
      {SDL_SCANCODE_SPACE, {232, 198}},
      // maplegd SLOT_POSITIONS 里 F12 右边还有 Scroll Lock（70）。
      {SDL_SCANCODE_SCROLLLOCK, {506, 27}},
      {SDL_SCANCODE_INSERT, {514, 66}},
        {SDL_SCANCODE_HOME, {548, 66}},
        {SDL_SCANCODE_PAGEUP, {582, 66}},
        {SDL_SCANCODE_DELETE, {514, 99}},
        {SDL_SCANCODE_END, {548, 99}},
        {SDL_SCANCODE_PAGEDOWN, {582, 99}},
        {SDL_SCANCODE_UP, {548, 165}},     // up
        {SDL_SCANCODE_DOWN, {548, 198}},   // down
        {SDL_SCANCODE_LEFT, {514, 198}},   // left
        {SDL_SCANCODE_RIGHT, {582, 198}},  // right

};

SDL_FPoint KeybindingUiSystem::LoadWh() {
  return {636, 445};
}

const static SDL_FPoint key_lt{5, 56};

static std::optional<SDL_Scancode> backgrnd_key;

void KeybindingUiSystem::RenderBackgrndKey() {
  auto keys = WzResource::ui_->find(u"KeyBindings.img/key");
  static const std::flat_map<SDL_Scancode, SDL_Texture*> key_textures = {
      {SDL_SCANCODE_ESCAPE, WzResource::LoadTexture(keys->get_child(u"1"))},
      {SDL_SCANCODE_1, WzResource::LoadTexture(keys->get_child(u"2"))},
      {SDL_SCANCODE_2, WzResource::LoadTexture(keys->get_child(u"3"))},
      {SDL_SCANCODE_3, WzResource::LoadTexture(keys->get_child(u"4"))},
      {SDL_SCANCODE_4, WzResource::LoadTexture(keys->get_child(u"5"))},
      {SDL_SCANCODE_5, WzResource::LoadTexture(keys->get_child(u"6"))},
      {SDL_SCANCODE_6, WzResource::LoadTexture(keys->get_child(u"7"))},
      {SDL_SCANCODE_7, WzResource::LoadTexture(keys->get_child(u"8"))},
      {SDL_SCANCODE_8, WzResource::LoadTexture(keys->get_child(u"9"))},
      {SDL_SCANCODE_9, WzResource::LoadTexture(keys->get_child(u"10"))},
      {SDL_SCANCODE_0, WzResource::LoadTexture(keys->get_child(u"11"))},
      {SDL_SCANCODE_MINUS, WzResource::LoadTexture(keys->get_child(u"12"))},
      {SDL_SCANCODE_EQUALS, WzResource::LoadTexture(keys->get_child(u"13"))},
      {SDL_SCANCODE_Q, WzResource::LoadTexture(keys->get_child(u"16"))},
      {SDL_SCANCODE_W, WzResource::LoadTexture(keys->get_child(u"17"))},
      {SDL_SCANCODE_E, WzResource::LoadTexture(keys->get_child(u"18"))},
      {SDL_SCANCODE_R, WzResource::LoadTexture(keys->get_child(u"19"))},
      {SDL_SCANCODE_T, WzResource::LoadTexture(keys->get_child(u"20"))},
      {SDL_SCANCODE_Y, WzResource::LoadTexture(keys->get_child(u"21"))},
      {SDL_SCANCODE_U, WzResource::LoadTexture(keys->get_child(u"22"))},
      {SDL_SCANCODE_I, WzResource::LoadTexture(keys->get_child(u"23"))},
      {SDL_SCANCODE_O, WzResource::LoadTexture(keys->get_child(u"24"))},
      {SDL_SCANCODE_P, WzResource::LoadTexture(keys->get_child(u"25"))},
      {SDL_SCANCODE_LEFTBRACKET,
       WzResource::LoadTexture(keys->get_child(u"26"))},
      {SDL_SCANCODE_RIGHTBRACKET,
       WzResource::LoadTexture(keys->get_child(u"27"))},
      {SDL_SCANCODE_LCTRL, WzResource::LoadTexture(keys->get_child(u"29"))},
      {SDL_SCANCODE_RCTRL, WzResource::LoadTexture(keys->get_child(u"29"))},
      {SDL_SCANCODE_A, WzResource::LoadTexture(keys->get_child(u"30"))},
      {SDL_SCANCODE_S, WzResource::LoadTexture(keys->get_child(u"31"))},
      {SDL_SCANCODE_D, WzResource::LoadTexture(keys->get_child(u"32"))},
      {SDL_SCANCODE_F, WzResource::LoadTexture(keys->get_child(u"33"))},
      {SDL_SCANCODE_G, WzResource::LoadTexture(keys->get_child(u"34"))},
      {SDL_SCANCODE_H, WzResource::LoadTexture(keys->get_child(u"35"))},
      {SDL_SCANCODE_J, WzResource::LoadTexture(keys->get_child(u"36"))},
      {SDL_SCANCODE_K, WzResource::LoadTexture(keys->get_child(u"37"))},
      {SDL_SCANCODE_L, WzResource::LoadTexture(keys->get_child(u"38"))},
      {SDL_SCANCODE_SEMICOLON, WzResource::LoadTexture(keys->get_child(u"39"))},
      {SDL_SCANCODE_APOSTROPHE,
       WzResource::LoadTexture(keys->get_child(u"40"))},
      {SDL_SCANCODE_GRAVE, WzResource::LoadTexture(keys->get_child(u"41"))},
      {SDL_SCANCODE_LSHIFT, WzResource::LoadTexture(keys->get_child(u"42"))},
      {SDL_SCANCODE_RSHIFT, WzResource::LoadTexture(keys->get_child(u"42"))},
      {SDL_SCANCODE_BACKSLASH, WzResource::LoadTexture(keys->get_child(u"43"))},
      {SDL_SCANCODE_Z, WzResource::LoadTexture(keys->get_child(u"44"))},
      {SDL_SCANCODE_X, WzResource::LoadTexture(keys->get_child(u"45"))},
      {SDL_SCANCODE_C, WzResource::LoadTexture(keys->get_child(u"46"))},
      {SDL_SCANCODE_V, WzResource::LoadTexture(keys->get_child(u"47"))},
      {SDL_SCANCODE_B, WzResource::LoadTexture(keys->get_child(u"48"))},
      {SDL_SCANCODE_N, WzResource::LoadTexture(keys->get_child(u"49"))},
      {SDL_SCANCODE_M, WzResource::LoadTexture(keys->get_child(u"50"))},
      {SDL_SCANCODE_COMMA, WzResource::LoadTexture(keys->get_child(u"51"))},
      {SDL_SCANCODE_PERIOD, WzResource::LoadTexture(keys->get_child(u"52"))},
      {SDL_SCANCODE_LALT, WzResource::LoadTexture(keys->get_child(u"56"))},
      {SDL_SCANCODE_RALT, WzResource::LoadTexture(keys->get_child(u"56"))},
      {SDL_SCANCODE_SPACE, WzResource::LoadTexture(keys->get_child(u"57"))},
      {SDL_SCANCODE_F1, WzResource::LoadTexture(keys->get_child(u"59"))},
      {SDL_SCANCODE_F2, WzResource::LoadTexture(keys->get_child(u"60"))},
      {SDL_SCANCODE_F3, WzResource::LoadTexture(keys->get_child(u"61"))},
      {SDL_SCANCODE_F4, WzResource::LoadTexture(keys->get_child(u"62"))},
      {SDL_SCANCODE_F5, WzResource::LoadTexture(keys->get_child(u"63"))},
      {SDL_SCANCODE_F6, WzResource::LoadTexture(keys->get_child(u"64"))},
      {SDL_SCANCODE_F7, WzResource::LoadTexture(keys->get_child(u"65"))},
      {SDL_SCANCODE_F8, WzResource::LoadTexture(keys->get_child(u"66"))},
      {SDL_SCANCODE_F9, WzResource::LoadTexture(keys->get_child(u"67"))},
      {SDL_SCANCODE_F10, WzResource::LoadTexture(keys->get_child(u"68"))},
      {SDL_SCANCODE_F11, WzResource::LoadTexture(keys->get_child(u"87"))},
      {SDL_SCANCODE_F12, WzResource::LoadTexture(keys->get_child(u"88"))},

      // 以下特殊按键的映射可能需要根据实际 SDL3 定义调整
      {SDL_SCANCODE_HOME,
       WzResource::LoadTexture(keys->get_child(u"71"))},  // Hm
      {SDL_SCANCODE_PAGEUP,
       WzResource::LoadTexture(keys->get_child(u"73"))},  // Pup
      {SDL_SCANCODE_END,
       WzResource::LoadTexture(keys->get_child(u"79"))},  // End
      {SDL_SCANCODE_PAGEDOWN,
       WzResource::LoadTexture(keys->get_child(u"81"))},  // Pdn
      {SDL_SCANCODE_INSERT,
       WzResource::LoadTexture(keys->get_child(u"82"))},  // Ins
      {SDL_SCANCODE_DELETE,
       WzResource::LoadTexture(keys->get_child(u"83"))},  // Del

      {SDL_SCANCODE_UP, WzResource::LoadTexture(keys->get_child(u"72"))},
      {SDL_SCANCODE_DOWN, WzResource::LoadTexture(keys->get_child(u"80"))},
      {SDL_SCANCODE_LEFT, WzResource::LoadTexture(keys->get_child(u"75"))},
      {SDL_SCANCODE_RIGHT, WzResource::LoadTexture(keys->get_child(u"77"))},
      {SDL_SCANCODE_SCROLLLOCK, WzResource::LoadTexture(keys->get_child(u"70"))},

  };
  backgrnd_key = std::nullopt;
  auto& mouse_pos = Window::mouse_pos_;
  for (auto [k, v] : key_textures) {
    if (!mapped_scancode_position.contains(k)) {
      continue;
    }
    auto key_pos = mapped_scancode_position.at(k);
    // render icon
    int x = pos_.x + key_pos.x + key_lt.x;
    int y = pos_.y + key_pos.y + key_lt.y;
    SDL_FRect pp{static_cast<float>(x), static_cast<float>(y), 32, 32};
    if (SDL_PointInRectFloat(&mouse_pos, &pp)) {
      backgrnd_key = k;
    }
    if (KeyboardGameInstance::data_.contains(k)) {
      const auto& input = KeyboardGameInstance::data_.at(k);
      QuickSlotUiSystem::RenderInputIcon(input, x - 1, y - 1);
    }
    // 键帽标签：键位 +(2,3)，Space 是 +(0,3)（maplegd LABEL_AT / SPACE_LABEL_AT）。
    const float label_dx = k == SDL_SCANCODE_SPACE ? -1.0f : 1.0f;
    SDL_FRect pos_rect{
        static_cast<float>(x) + label_dx,
        static_cast<float>(y) + 2.0f,
        static_cast<float>(v->w),
        static_cast<float>(v->h),
    };
    // pos_rect.w = 32;
    // pos_rect.h = 32;
    // SDL_RenderFillRect(window::renderer, &pos_rect);
    Window::Render(v, nullptr, &pos_rect);
  }
}

void KeybindingUiSystem::RenderBackgrnd() {
  static auto backgrnd = WzResource::LoadTexture(
      WzResource::ui_->find(u"KeyBindings.img/backgrnd"));
  SDL_FRect pos_rect{pos_.x, pos_.y, static_cast<float>(backgrnd->w),
                     static_cast<float>(backgrnd->h)};
  Window::Render(backgrnd, nullptr, &pos_rect);
  return;
}

void KeybindingUiSystem::RenderBackgrnd2() {
  static auto backgrnd2 = WzResource::LoadTexture(
      WzResource::ui_->find(u"KeyBindings.img/backgrnd_keyboard"));
  SDL_FPoint lt{9, 53};
  SDL_FRect pos_rect{
      pos_.x + lt.x,
      pos_.y + lt.y,
      static_cast<float>(backgrnd2->w),
      static_cast<float>(backgrnd2->h),
  };
  Window::Render(backgrnd2, nullptr, &pos_rect);
  return;
}


UIComponents& KeybindingUiSystem::GetComponent() {
  const static std::array<Button::Callback, 9> kCallbacks = {
      EventButtonClose,     EventButtonDefault,  EventButtonDelete,
      EventButtonQuickSlot, EventButtonPrePage1, EventButtonPrePage2,
      EventButtonPrePage3,  EventButtonSave,     EventButtonUndo,
  };

  components_.clear();
  const static std::array buttons_nodes = {
      WzResource::ui_->find(u"Basic.img/BtClose"),
      WzResource::ui_->find(u"KeyBindings.img/button:Default"),
      WzResource::ui_->find(u"KeyBindings.img/button:Delete"),
      WzResource::ui_->find(u"KeyBindings.img/button:quickslots"),

      WzResource::ui_->find(u"KeyBindings.img/button:presetPage1"),
      WzResource::ui_->find(u"KeyBindings.img/button:presetPage2"),
      WzResource::ui_->find(u"KeyBindings.img/button:presetPage3"),
      WzResource::ui_->find(u"KeyBindings.img/button:presetSave"),
      WzResource::ui_->find(u"KeyBindings.img/button:presetUndo"),
  };
  auto wh = LoadWh();
  const std::array buttons_rect = {
      SDL_FRect{wh.x - 18, 6, 12, 12},  //
      SDL_FRect{6, 421, 54, 16},        //
      SDL_FRect{65, 421, 54, 16},       //
      SDL_FRect{172, 59, 84, 16},       //

      SDL_FRect{74, 60, 25, 14},    //
      SDL_FRect{103, 60, 25, 14},   //
      SDL_FRect{132, 60, 25, 14},   //
      SDL_FRect{495, 419, 65, 19},  //
      SDL_FRect{564, 419, 65, 19},  //

  };

  for (size_t i = 0; i < buttons_nodes.size(); ++i) {
    SDL_FRect rect = buttons_rect[i];
    rect.x += pos_.x;
    rect.y += pos_.y;
    rect.x = (int)rect.x;
    rect.y = (int)rect.y;
    Button button{.node = buttons_nodes[i],
                  .rect = rect,
                  .enable = true,
                  .focused = CursorGameInstance::cursor_ui_ == Render &&
                             !CursorGameInstance::modal_overlay_};
    components_.push_back(button);
    if (i < kCallbacks.size()) {
      std::get<Button>(components_.back()).callback = kCallbacks[i];
    }
  }

  static auto tab_node = WzResource::ui_->find(u"KeyBindings.img/tab:kind");
  std::vector<SDL_FRect> tab_rects;
  for (uint8_t i = 0; i < 2; i++) {
    // tab:kind 的两张图都是 110x20，按 105px 间距并排：
    // 前一张右侧 5px 边框与后一张左侧重叠，正好铺满 lt(9,24)..rb(220,45)。
    tab_rects.push_back(SDL_FRect{
        static_cast<float>(int(pos_.x) + 9 + 105 * i),
        static_cast<float>(int(pos_.y) + 24),
        105,
        21,
    });
  }
  components_.push_back(
      Tab{tab_node, u"selected", u"normal", tab_rects, active_tab_});
  return components_;
}


static std::optional<uint32_t> remain_key;

void KeybindingUiSystem::RenderRemainKey() {
  remain_key = std::nullopt;
  // 功能面板：maplegd KeyBindings.img/pid/0..44 的 45 个功能，
  // 位置 (13 + 34*(k%18), 301 + 34*(k/18))，只画还没绑到键上的。
  const auto& palette = KeyboardGameInstance::PaletteFunctions();
  auto& mouse_pos = Window::mouse_pos_;
  for (int index = 0; index < static_cast<int>(palette.size()); ++index) {
    const auto& input = palette[static_cast<size_t>(index)];
    if (KeyboardGameInstance::FindKeyByVal(input.val)) {
      continue;
    }
    SDL_FRect pos_rect{
        static_cast<float>(static_cast<int>(pos_.x) + 13 + 34 * (index % 18)),
        static_cast<float>(static_cast<int>(pos_.y) + 301 + 34 * (index / 18)),
        32.0f,
        32.0f,
    };
    if (SDL_PointInRectFloat(&mouse_pos, &pos_rect)) {
      remain_key = static_cast<uint32_t>(index);
    }
    QuickSlotUiSystem::RenderInputIcon(
        input, static_cast<int>(pos_rect.x), static_cast<int>(pos_rect.y));
  }
}

bool KeybindingUiSystem::Render() {
  RenderBackgrnd();
  RenderBackgrnd2();
  RenderUI();
  RenderPresetChecked();
  RenderBackgrndKey();
  RenderRemainKey();

  return true;
}

// 当前预设的按钮换成 checked 贴图（maplegd：shown preset 的按钮用 "checked"
// 状态），避免玩家分不清现在在哪一套键位上、点了没反应。
void KeybindingUiSystem::RenderPresetChecked() {
  const int preset = KeyboardGameInstance::preset_;
  if (preset < 0 || preset >= 3) {
    return;
  }
  static const std::array<float, 3> kX = {74.0f, 103.0f, 132.0f};
  SDL_FRect rect{pos_.x + kX[static_cast<size_t>(preset)], pos_.y + 60.0f, 25.0f,
                 14.0f};
  // 鼠标悬停时让按钮自己的 mouseOver/pressed 显示（maplegd 也是换
  // texture_normal，悬停状态照常），所以悬停时不盖。
  if (SDL_PointInRectFloat(&Window::mouse_pos_, &rect)) {
    return;
  }
  const std::string index = std::to_string(preset + 1);
  std::u16string path = u"KeyBindings.img/button:presetPage";
  for (char c : index) {
    path.push_back(static_cast<char16_t>(c));
  }
  auto* node = WzResource::ui_->find(path + u"/checked/0");
  if (node == nullptr) {
    return;
  }
  auto* texture = WzResource::LoadTexture(node);
  if (texture == nullptr) {
    return;
  }
  Window::Render(texture, nullptr, &rect);
}

void KeybindingUiSystem::Open() {
  const bool was_open = std::ranges::contains(System::render_systems_, &Render);
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    auto wh = LoadWh();
    auto& camera = CameraGameInstance::camera_;
    if (auto last = WindowPositionMemory::Load(&Render, wh.x, wh.y)) {
      pos_ = *last;
    } else {
      pos_.x = (camera.w - wh.x) / 2;
      pos_.y = (camera.h - wh.y) / 2;
    }

    data_bak = KeyboardGameInstance::data_;
    quick_slots_bak_ = QuickSlotUiSystem::LoadKeys();
    quick_three_rows_bak_ =
        QuickSlotUiSystem::quick_slot_ == QuickSlotUiSystem::QuickSlot::kThree;

    System::render_systems_.insert(it, Render);
    // 悬浮提示需要紧跟在本窗口之后、鼠标之前渲染
    it =
        std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
    System::render_systems_.insert(it, RenderInfo);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
    if (!was_open) {
      AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
    }
  }
}

void KeybindingUiSystem::Close() {
  const bool was_open = std::ranges::contains(System::render_systems_, &Render);
  std::erase(System::render_systems_, Render);
  std::erase(System::render_systems_, RenderInfo);
  std::erase(System::event_systems_, Event);

  EventDragEnd();
  // Do not leave a dragged binding in hand: the next world click would erase
  // the binding that was just restored.
  CursorGameInstance::cursor_hand_ = std::nullopt;
  if (was_open) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
  }
}

void KeybindingUiSystem::Reset() {
  drag_.reset();
  active_tab_ = 0;
  quick_slots_bak_.fill(0);
  quick_three_rows_bak_ = false;
  pos_ = {0, 0};
  data_bak.clear();
}

bool KeybindingUiSystem::IsChanged() {
  if (KeyboardGameInstance::data_.size() != data_bak.size()) {
    return true;
  }
  for (const auto& [scan, input] : KeyboardGameInstance::data_) {
    auto it = data_bak.find(scan);
    if (it == data_bak.end() || it->second.type != input.type ||
        it->second.val != input.val) {
      return true;
    }
  }
  return false;
}


void KeybindingUiSystem::CloseKeep() {
  Close();
  // 改过的键位立刻落盘（maplegd 在 CONFIRM / 关闭时把改动发给服务器）。
  // 写不进去要提示，不然玩家以为存上了。
  GameSaveSystemInstance::SaveGameAndNotify();
}


void KeybindingUiSystem::CloseRevert() {
  Close();
  KeyboardGameInstance::data_ = data_bak;
  QuickSlotUiSystem::ApplySettings(quick_slots_bak_, quick_three_rows_bak_);
  // 解绑/回滚时若正按着方向键，不重置会一直保持按下状态。
  KeyboardInputSystem::Reset();
}


void KeybindingUiSystem::SwitchPreset(int preset) {
  if (KeyboardGameInstance::preset_ == preset) {
    // 点的是当前这一套：三个按钮只隔 29px，连点时很容易点到已激活的那套。
    // 一声不吭会让人以为点击没生效，这里补一条提示。
    AnnouncePreset();
    return;
  }
  auto do_switch = [preset] {
    KeyboardGameInstance::StoreActivePreset();
    KeyboardGameInstance::SwitchPreset(preset);
    data_bak = KeyboardGameInstance::data_;
    KeyboardInputSystem::Reset();
    AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
    AnnouncePreset();
  };
  if (!IsChanged()) {
    do_switch();
    return;
  }
  // maplegd：切换预设前先问要不要保存当前这套。
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kConfirm;
  NoticeUiSystem::notice_text_ = WzResource::LoadMSString(
      u"keybind2/t0", u"Do you want to save your changes?");
  NoticeUiSystem::on_confirm_ = do_switch;
  NoticeUiSystem::on_cancel_ = [preset] {
    // 不保存：丢掉当前改动，直接切过去。
    KeyboardGameInstance::data_ =
        KeyboardGameInstance::presets_[static_cast<size_t>(
            KeyboardGameInstance::preset_)];
    KeyboardGameInstance::SwitchPreset(preset);
    data_bak = KeyboardGameInstance::data_;
    KeyboardInputSystem::Reset();
    AnnouncePreset();
  };
  NoticeUiSystem::Open();
}

void KeybindingUiSystem::AnnouncePreset() {
  GameChat chat{};
  chat.type = GameChatEnum::kSystem;
  const std::string index = std::to_string(KeyboardGameInstance::preset_ + 1);
  std::u16string text =
      WzResource::LoadMSString(u"keybinding/t0", u"键位预设已切换到 ");
  for (char c : index) {
    text.push_back(static_cast<char16_t>(c));
  }
  text += WzResource::LoadMSString(u"keybinding/t1", u"。");
  // 2/3 套默认是空的：说一句，免得切过去看到空白键盘以为出问题。
  if (KeyboardGameInstance::data_.empty()) {
    text += WzResource::LoadMSString(u"keybinding/t2",
                                     u"（这套预设还没有设置按键）");
  }
  chat.text = text;
  chat.time = Window::dt_time_;
  ChatGameInstance::chats_.push_back(std::move(chat));
}


void KeybindingUiSystem::EventButtonClose() {
  // 关闭 X：有改动就问“要保存吗”（maplegd SP 1756，Yes 保存 / No 回滚）。
  if (!IsChanged()) {
    Close();
    return;
  }
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kConfirm;
  NoticeUiSystem::notice_text_ = WzResource::LoadMSString(
      u"keybind2/t1", u"Do you want to save your changes?");
  NoticeUiSystem::on_confirm_ = [] { CloseKeep(); };
  NoticeUiSystem::on_cancel_ = [] { CloseRevert(); };
  NoticeUiSystem::Open();
}

void KeybindingUiSystem::EventButtonDefault() {
  // maplegd：打开 Default 对话框选 Classic / Modern / Compact。
  DefaultKeySettingUiSystem::Open();
  return;
}

void KeybindingUiSystem::EventButtonDelete() {
  // 全部清除：先确认（maplegd SP 1757）。
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kConfirm;
  NoticeUiSystem::notice_text_ = WzResource::LoadMSString(
      u"keybind2/t2", u"Would you like to clear all key bindings?");
  NoticeUiSystem::on_confirm_ = [] {
    KeyboardGameInstance::data_.clear();
    // Unbinding while a direction key is held would otherwise latch the action.
    KeyboardInputSystem::Reset();
  };
  NoticeUiSystem::on_cancel_ = nullptr;
  NoticeUiSystem::Open();
}

void KeybindingUiSystem::EventButtonQuickSlot() {
  // maplegd：这个按钮打开「Quick Slot Keys」对话框（3 行开关 + 12 个按键）。
  QuickSlotKeysUiSystem::Open();
  return;
}

void KeybindingUiSystem::EventButtonPrePage1() {
  SwitchPreset(0);
  return;
}

void KeybindingUiSystem::EventButtonPrePage2() {
  SwitchPreset(1);
  return;
}

void KeybindingUiSystem::EventButtonPrePage3() {
  SwitchPreset(2);
  return;
}

void KeybindingUiSystem::EventButtonSave() {
  CloseKeep();
  return;
}

void KeybindingUiSystem::EventButtonUndo() {
  // CANCEL：有改动就问“要放弃修改吗”（maplegd SP 1758）。
  if (!IsChanged()) {
    Close();
    return;
  }
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kConfirm;
  NoticeUiSystem::notice_text_ = WzResource::LoadMSString(
      u"keybind2/t3",
      u"Do you want to cancel the edit and revert the changes?");
  NoticeUiSystem::on_confirm_ = [] { CloseRevert(); };
  NoticeUiSystem::on_cancel_ = nullptr;
  NoticeUiSystem::Open();
  return;
}

void KeybindingUiSystem::EventMotionBtAudio(SDL_Event* event) {
  static int8_t bt_audio = -1;
  int8_t bt_in = static_cast<int8_t>(ButtonHoverIndex(GetComponent()));
  if (bt_in != -1 && bt_audio != bt_in) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseOver");
  }
  bt_audio = bt_in;
}

void KeybindingUiSystem::EventBackgrndKey() {
  if (CursorGameInstance::cursor_hand_net_.has_value()) {
    return;
  }
  if (!backgrnd_key.has_value()) {
    return;
  }
  auto scan_code = backgrnd_key.value();
  auto& cursor_hand = CursorGameInstance::cursor_hand_;
  if (cursor_hand.has_value()) {
    auto input = KeyboardGameInstance::LoadCursorInput();
    if (!input.has_value()) {
      // 装备/卷轴/其他非法物品不能放进键位：直接清空手持
      CursorGameInstance::cursor_hand_ = std::nullopt;
      AudioGameInstance::PlayNow(u"UI.img/DragEnd");
      return;
    }
    // 目标键原来的绑定：换位后回到光标上（maplegd KeyDrag：旧绑定跟着走）。
    std::optional<GameInput> previous;
    if (auto old = KeyboardGameInstance::data_.find(scan_code);
        old != KeyboardGameInstance::data_.end()) {
      previous = old->second;
    }
    KeyboardGameInstance::InsertInput(scan_code, input.value());
    if (previous.has_value() &&
        !(previous->type == input->type && previous->val == input->val)) {
      CursorGameInstance::cursor_hand_ = {
          .type = CursorGameInstance::CursorHandType::kKeybind,
          .val = SDL_SCANCODE_UNKNOWN,
          .sub_val = 0,
          .input = previous,
      };
    } else {
      CursorGameInstance::cursor_hand_ = std::nullopt;
    }
    AudioGameInstance::PlayNow(u"UI.img/DragEnd");
  } else {
    if (KeyboardGameInstance::data_.contains(scan_code)) {
      CursorGameInstance::cursor_hand_ = {
          .type = CursorGameInstance::CursorHandType::kKeybind,
          .val = scan_code,
      };
      AudioGameInstance::PlayNow(u"UI.img/DragStart");
    }
  }
}

void KeybindingUiSystem::EventRemainKey() {
  if (CursorGameInstance::cursor_hand_net_.has_value()) {
    return;
  }
  // 手持绑定的落点由 EventBackgrndKey(键位) 与 EventCancelHand(其它区域) 处理,
  // 这里只负责从剩余功能图标拾取
  if (remain_key.has_value()) {
    CursorGameInstance::cursor_hand_ = {
        .type = CursorGameInstance::CursorHandType::kKeybind,
        .val = SDL_SCANCODE_UNKNOWN,
        .sub_val = remain_key.value(),
    };
    AudioGameInstance::PlayNow(u"UI.img/DragStart");
  }
}

// 手持按键/技能/物品时, 点在键位以外的区域即取消手持
bool KeybindingUiSystem::EventCancelHand() {
  if (CursorGameInstance::cursor_hand_net_.has_value()) {
    return false;
  }
  if (!CursorGameInstance::cursor_hand_.has_value()) {
    return false;
  }
  // 键位区域由 EventBackgrndKey 负责放置
  if (backgrnd_key.has_value()) {
    return false;
  }
  CursorGameInstance::cursor_hand_ = std::nullopt;
  AudioGameInstance::PlayNow(u"UI.img/DragEnd");
  return true;
}

bool KeybindingUiSystem::EventUI(SDL_Event* event) {
  auto& components = GetComponent();
  const SDL_FPoint mouse{event->button.x, event->button.y};
  for (auto& component : components) {
    auto* tab = std::get_if<Tab>(&component);
    if (tab == nullptr) {
      continue;
    }
    if (auto i = tab->Click(mouse)) {
      if (active_tab_ != *i) {
        active_tab_ = *i;
      }
      return true;
    }
  }
  // 按钮点击音效由 DispatchButtonClick 统一播放
  return DispatchButtonClick(components, true);
}


bool KeybindingUiSystem::Event(SDL_Event* event) {
  bool r = true;
  switch (event->type) {
    case SDL_EVENT_KEY_DOWN: {
      auto scan_code = event->key.scancode;
      switch (scan_code) {
        case SDL_SCANCODE_ESCAPE: {
          // Esc = CANCEL（maplegd：有改动先问要不要放弃）。
          EventButtonUndo();
          return false;
          break;
        }
        default: {
          break;
        }
      }
      break;
    }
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
      // 右键 / 双击键位 = 解绑（maplegd KeyBindingWindow）。
      // 只有落在键位上才拦截：窗口里的按钮彼此只隔 29px，SDL 默认 32px 的
      // 双击半径会把“快速连点相邻按钮”判成双击（clicks=2），第二次点击
      // 会被这里吃掉，表现就是点预设切换没反应。
      if (backgrnd_key.has_value()) {
        const bool has_binding =
            KeyboardGameInstance::data_.contains(*backgrnd_key);
        // 空键位 + 空手：单双击 / 右键都不应触发解绑音效或清空手、重置键盘
        // 之类的逻辑，直接吞掉这次点击。
        if (!has_binding && !CursorGameInstance::cursor_hand_.has_value()) {
          return false;
        }
        // 双击解绑还要求手里拿的正是这个键的绑定：快速把 A 键的绑定拖到
        // 相邻的 B 键时，第二次点击同样会被 SDL 判成双击，这时要放下换位，
        // 不能把 B 键原来的绑定当解绑清掉。
        const bool same_key_in_hand =
            CursorGameInstance::cursor_hand_.has_value() &&
            CursorGameInstance::cursor_hand_->type ==
                CursorGameInstance::CursorHandType::kKeybind &&
            CursorGameInstance::cursor_hand_->val ==
                static_cast<uint32_t>(*backgrnd_key);
        const bool unbind =
            event->button.button == SDL_BUTTON_RIGHT ||
            (event->button.button == SDL_BUTTON_LEFT &&
             event->button.clicks >= 2 &&
             (!CursorGameInstance::cursor_hand_.has_value() ||
              same_key_in_hand));
        if (unbind) {
          KeyboardGameInstance::EraseInput(*backgrnd_key);
          KeyboardInputSystem::Reset();
          CursorGameInstance::cursor_hand_ = std::nullopt;
          AudioGameInstance::PlayNow(u"UI.img/DragEnd");
          return false;
        }
      }
      // 右键点在键位以外：不落到按钮上，也不交给世界。
      if (event->button.button == SDL_BUTTON_RIGHT) {
        return true;
      }
      if (event->button.button == SDL_BUTTON_LEFT) {
        const bool on_ui = CursorGameInstance::cursor_ui_ == Render;
        if (!on_ui) {
          backgrnd_key = std::nullopt;
        }
        // 手持的是键位上的值，但没有点在键位上：
        // 清掉这个键位原来的绑定，并清空 cursor_hand。
        if (!backgrnd_key.has_value() &&
            CursorGameInstance::cursor_hand_.has_value() &&
            CursorGameInstance::cursor_hand_->type ==
                CursorGameInstance::CursorHandType::kKeybind) {
          const auto scan = static_cast<SDL_Scancode>(
              CursorGameInstance::cursor_hand_->val);
          if (scan != SDL_SCANCODE_UNKNOWN) {
            KeyboardGameInstance::EraseInput(scan);
          }
          CursorGameInstance::cursor_hand_ = std::nullopt;
          AudioGameInstance::PlayNow(u"UI.img/DragEnd");
        }
        if (on_ui) {
          // event_tab(event);
          EventBackgrndKey();
          // 手持绑定点在键位以外的区域: 取消手持
          if (!EventCancelHand()) {
            EventRemainKey();
          }
          r = !EventUI(event);
          // 刚从功能面板提起一个功能：这次点击要吞掉，否则别的系统会顺手把
          // 手持清掉（表现就是点了面板没反应）。
          if (CursorGameInstance::cursor_hand_.has_value()) {
            r = false;
          }
        }
        EventDragEnd();
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      EventMotion(event);
      EventDragMove(event);
      EventMotionBtAudio(event);
      break;
    }
    case SDL_EVENT_MOUSE_WHEEL: {
      break;
    }
    default: {
      break;
    }
  }

  return r;
}

void KeybindingUiSystem::EventTop() {
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    it = System::render_systems_.insert(it, Render);
    // The tooltip layer has to stay directly above the window, like Open()
    // and EventMotion() keep it.
    System::render_systems_.insert(it + 1, RenderInfo);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
  }
}

void KeybindingUiSystem::EventDragStart(SDL_Event* event) {
  auto wh = LoadWh();
  SDL_FRect pos_rect = {pos_.x, pos_.y, wh.x, 20};
  SDL_FPoint mouse_pos = {event->button.x, event->button.y};
  if (SDL_PointInRectFloat(&mouse_pos, &pos_rect)) {
    drag_ = {pos_.x - event->button.x, pos_.y - event->button.y};
  }
  return;
}

void KeybindingUiSystem::EventDragEnd() {
  drag_ = std::nullopt;
  return;
}

void KeybindingUiSystem::EventDragMove(SDL_Event* event) {
  if (drag_.has_value()) {
    pos_ = {event->motion.x + drag_->x, event->motion.y + drag_->y};
    auto& camera = CameraGameInstance::camera_;
    auto [w, h] = LoadWh();
    pos_.x = std::clamp(pos_.x, (float)0, camera.w - w);
    pos_.y = std::clamp(pos_.y, (float)0, camera.h - h);
    WindowPositionMemory::Save(&Render, pos_);
  }
  return;
}

void KeybindingUiSystem::Toggle() {
  auto fn = &Render;
  if (std::ranges::contains(System::render_systems_, fn)) {
    Close();
  } else {
    Open();
  }
}

bool KeybindingUiSystem::CursorIn() {
  auto [w, h] = LoadWh();
  auto& mouse = Window::mouse_pos_;
  SDL_FRect pos_rect{pos_.x, pos_.y, w, h};
  return SDL_PointInRectFloat(&mouse, &pos_rect);
}

bool KeybindingUiSystem::RenderInfo() {
  if (CursorGameInstance::modal_overlay_) {
    return true;
  }
  if (CursorGameInstance::cursor_ui_ != Render) {
    return true;
  }
  if (CursorGameInstance::cursor_hand_.has_value()) {
    return true;
  }
  auto& mouse_pos = Window::mouse_pos_;
  SDL_FPoint show_pos = {mouse_pos.x + 15, mouse_pos.y + 15};
  if (remain_key.has_value()) {
    // 剩余功能图标: 操作 / 表情 / UI
    auto input = KeyboardGameInstance::FindInputByCursor(
        static_cast<int>(remain_key.value()));
    TooltipUiSystem::RenderInput(input, show_pos.x, show_pos.y);
  } else if (backgrnd_key.has_value() &&
             KeyboardGameInstance::data_.contains(backgrnd_key.value())) {
    // 键盘按键: 技能 / 物品 / 操作 / 表情 / UI
    auto input = KeyboardGameInstance::data_.at(backgrnd_key.value());
    TooltipUiSystem::RenderInput(input, show_pos.x, show_pos.y);
  }
  return true;
}

void KeybindingUiSystem::EventMotion(SDL_Event* event) {
  auto& sys = System::render_systems_;
  std::erase(sys, RenderInfo);
  auto it = std::ranges::find(sys, &CursorRenderSystem::Render);
  if (it != sys.end()) {
    sys.insert(it, RenderInfo);
  }
}

}  // namespace sdlms
