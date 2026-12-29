#include "src/client/system/ui/quick_slot_ui_system.h"

#include "src/client/game/game_input.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/chat_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/keyboard_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/input/keyboard_input_system.h"
#include "src/client/system_instance/game_save_system_instance.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/buff_ui_system.h"
#include "src/client/system/ui/package_ui_system.h"
#include "src/client/system/ui/tooltip_ui_system.h"
#include "src/client/window/window.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <flat_map>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace sdlms {

namespace {

// 快捷键字样：QuickSlot.img/key/<pc>，pc 是 PC set-1 扫描码（和
// maplegd KeyMapData / WZ 的编号一致）。
SDL_Texture* LoadKeyLabel(int pc) {
  const std::string number = std::to_string(pc);
  std::u16string path = u"QuickSlot.img/key/";
  for (char c : number) {
    path.push_back(static_cast<char16_t>(c));
  }
  auto* node = WzResource::ui_->find(path);
  return node == nullptr ? nullptr : WzResource::LoadTexture(node);
}

// PC set-1 扫描码 → SDL scancode（maplegd KEY_NAMES 的 69 个键）。
const std::flat_map<int, SDL_Scancode>& PcSdlTable() {
  static const std::flat_map<int, SDL_Scancode> table = {
      {2, SDL_SCANCODE_1},     {3, SDL_SCANCODE_2},     {4, SDL_SCANCODE_3},
      {5, SDL_SCANCODE_4},     {6, SDL_SCANCODE_5},     {7, SDL_SCANCODE_6},
      {8, SDL_SCANCODE_7},     {9, SDL_SCANCODE_8},     {10, SDL_SCANCODE_9},
      {11, SDL_SCANCODE_0},    {12, SDL_SCANCODE_MINUS}, {13, SDL_SCANCODE_EQUALS},
      {16, SDL_SCANCODE_Q},    {17, SDL_SCANCODE_W},    {18, SDL_SCANCODE_E},
      {19, SDL_SCANCODE_R},    {20, SDL_SCANCODE_T},    {21, SDL_SCANCODE_Y},
      {22, SDL_SCANCODE_U},    {23, SDL_SCANCODE_I},    {24, SDL_SCANCODE_O},
      {25, SDL_SCANCODE_P},    {26, SDL_SCANCODE_LEFTBRACKET},
      {27, SDL_SCANCODE_RIGHTBRACKET}, {29, SDL_SCANCODE_LCTRL},
      {30, SDL_SCANCODE_A},    {31, SDL_SCANCODE_S},    {32, SDL_SCANCODE_D},
      {33, SDL_SCANCODE_F},    {34, SDL_SCANCODE_G},    {35, SDL_SCANCODE_H},
      {36, SDL_SCANCODE_J},    {37, SDL_SCANCODE_K},    {38, SDL_SCANCODE_L},
      {39, SDL_SCANCODE_SEMICOLON}, {40, SDL_SCANCODE_APOSTROPHE},
      {41, SDL_SCANCODE_GRAVE}, {42, SDL_SCANCODE_LSHIFT},
      {43, SDL_SCANCODE_BACKSLASH}, {44, SDL_SCANCODE_Z},
      {45, SDL_SCANCODE_X},    {46, SDL_SCANCODE_C},    {47, SDL_SCANCODE_V},
      {48, SDL_SCANCODE_B},    {49, SDL_SCANCODE_N},    {50, SDL_SCANCODE_M},
      {51, SDL_SCANCODE_COMMA}, {52, SDL_SCANCODE_PERIOD},
      {56, SDL_SCANCODE_LALT}, {57, SDL_SCANCODE_SPACE},
      {59, SDL_SCANCODE_F1},   {60, SDL_SCANCODE_F2},   {61, SDL_SCANCODE_F3},
      {62, SDL_SCANCODE_F4},   {63, SDL_SCANCODE_F5},   {64, SDL_SCANCODE_F6},
      {65, SDL_SCANCODE_F7},   {66, SDL_SCANCODE_F8},   {67, SDL_SCANCODE_F9},
      {68, SDL_SCANCODE_F10},  {70, SDL_SCANCODE_SCROLLLOCK},
      {71, SDL_SCANCODE_HOME}, {73, SDL_SCANCODE_PAGEUP},
      {79, SDL_SCANCODE_END},  {81, SDL_SCANCODE_PAGEDOWN},
      {82, SDL_SCANCODE_INSERT}, {83, SDL_SCANCODE_DELETE},
      {87, SDL_SCANCODE_F11},  {88, SDL_SCANCODE_F12},
  };
  return table;
}

// 键名（maplegd QuickSlotKeysDialog.KEY_NAMES，英文，和 WZ 的英文 UI 一致）。
const std::flat_map<int, const char16_t*>& KeyNameTable() {
  static const std::flat_map<int, const char16_t*> table = {
      {2, u"1"}, {3, u"2"}, {4, u"3"}, {5, u"4"}, {6, u"5"}, {7, u"6"},
      {8, u"7"}, {9, u"8"}, {10, u"9"}, {11, u"0"}, {12, u"-"}, {13, u"="},
      {16, u"Q"}, {17, u"W"}, {18, u"E"}, {19, u"R"}, {20, u"T"}, {21, u"Y"},
      {22, u"U"}, {23, u"I"}, {24, u"O"}, {25, u"P"}, {26, u"["}, {27, u"]"},
      {29, u"Ctrl"}, {30, u"A"}, {31, u"S"}, {32, u"D"}, {33, u"F"},
      {34, u"G"}, {35, u"H"}, {36, u"J"}, {37, u"K"}, {38, u"L"}, {39, u";"},
      {40, u"'"},
      {41, u"`"},
      {42, u"Shift"},
      {43, u"\\"},
      {44, u"Z"},
      {45, u"X"},
      {46, u"C"},
      {47, u"V"},
      {48, u"B"},
      {49, u"N"},
      {50, u"M"},
      {51, u","},
      {52, u"."},
      {56, u"Alt"},
      {57, u"Space"},
      {59, u"F1"},
      {60, u"F2"},
      {61, u"F3"},
      {62, u"F4"},
      {63, u"F5"},
      {64, u"F6"},
      {65, u"F7"},
      {66, u"F8"},
      {67, u"F9"},
      {68, u"F10"},
      {70, u"Scroll Lock"},
      {71, u"Home"},
      {73, u"Page Up"},
      {79, u"End"},
      {81, u"Page Down"},
      {82, u"Insert"},
      {83, u"Delete"},
      {87, u"F11"},
      {88, u"F12"},
  };
  return table;
}

// 槽位间距（maplegd SLOT_PITCH）与图标格相对画布左上角的偏移。
constexpr float kSlotPitchX = 35.0f;
constexpr float kSlotPitchY = 34.0f;
constexpr float kSlotOriginX = 7.0f;
// 画布 151x114：2 行模式两行在 y 42/76；3 行模式多出来的一行在最上面（y 8），
// 数据行 r 画到可视行 (r + 1) % 3（maplegd QuickSlotWindow：8-11 格在最上面）。
constexpr float kSlotOriginY = 42.0f;
constexpr float kSlotTopY = 8.0f;
// 显示/隐藏的滑动距离与时长（maplegd WINDOW_SIZE.y / hideAnimDuration）。
constexpr float kSlideDistance = 114.0f;
constexpr float kSlideDuration = 200.0f;

// 快捷栏按键按角色存在 options 表里（旧存档仍回退读全局 quickslot/key*）。
std::u16string QuickSlotOptionPrefix() {
  const auto& name = CharacterGameInstance::self_.name;
  if (name.empty()) {
    return u"quickslot/";
  }
  return std::u16string{u"quickslot/"} + name + u"/";
}

}  // namespace


void QuickSlotUiSystem::RenderInputIcon(const GameInput& i, int x, int y,
                                        uint8_t alpha) {
  SDL_Texture* t = nullptr;
  std::u16string id;
  if (i.type == "skill") {
    id = {i.val.begin(), i.val.end()};
    auto ski_info = SkillGameInstance::LoadSkiNode(id);
    t = WzResource::LoadTexture(ski_info->get_child(u"icon"));
  } else if (i.type == "item") {
    id = {i.val.begin(), i.val.end()};
    auto item_info = ItemGameInstance::LoadItemInfo(id, 1);
    t = WzResource::LoadTexture(item_info->get_child(u"icon"));
  } else if (i.type == "action") {
    const static std::flat_map<std::string, SDL_Texture*> actions = {
        {"pick", WzResource::LoadTexture(
                     WzResource::ui_->find(u"KeyBindings.img/icon/50"))},
        {"sit", WzResource::LoadTexture(
                    WzResource::ui_->find(u"KeyBindings.img/icon/51"))},
        {"attack", WzResource::LoadTexture(
                       WzResource::ui_->find(u"KeyBindings.img/icon/52"))},
        {"jump", WzResource::LoadTexture(
                     WzResource::ui_->find(u"KeyBindings.img/icon/53"))},
        {"up", WzResource::LoadTexture(
                   WzResource::ui_->find(u"KeyBindings.img/icon/302"))},
        {"down", WzResource::LoadTexture(
                     WzResource::ui_->find(u"KeyBindings.img/icon/303"))},
        {"left", WzResource::LoadTexture(
                     WzResource::ui_->find(u"KeyBindings.img/icon/300"))},
        {"right", WzResource::LoadTexture(
                      WzResource::ui_->find(u"KeyBindings.img/icon/301"))},
        {"harvest", WzResource::LoadTexture(
                        WzResource::ui_->find(u"KeyBindings.img/icon/54"))},
    };
    if (actions.contains(i.val)) {
      t = actions.at(i.val);
    }
  } else if (i.type == "ui") {
    const static std::flat_map<std::string, SDL_Texture*> uis = {
        {"equip", WzResource::LoadTexture(
                      WzResource::ui_->find(u"KeyBindings.img/icon/0"))},
        {"package", WzResource::LoadTexture(
                        WzResource::ui_->find(u"KeyBindings.img/icon/1"))},
        {"characterStat", WzResource::LoadTexture(WzResource::ui_->find(
                              u"KeyBindings.img/icon/2"))},
        {"skill", WzResource::LoadTexture(
                      WzResource::ui_->find(u"KeyBindings.img/icon/3"))},
        {"buddy", WzResource::LoadTexture(
                      WzResource::ui_->find(u"KeyBindings.img/icon/4"))},
        {"worldMap", WzResource::LoadTexture(
                         WzResource::ui_->find(u"KeyBindings.img/icon/5"))},
        {"mapleChat", WzResource::LoadTexture(
                          WzResource::ui_->find(u"KeyBindings.img/icon/6"))},
        {"miniMap", WzResource::LoadTexture(
                        WzResource::ui_->find(u"KeyBindings.img/icon/7"))},
        {"quest", WzResource::LoadTexture(
                      WzResource::ui_->find(u"KeyBindings.img/icon/8"))},
        {"keyBind", WzResource::LoadTexture(
                        WzResource::ui_->find(u"KeyBindings.img/icon/9"))},
        {"toAll", WzResource::LoadTexture(
                      WzResource::ui_->find(u"KeyBindings.img/icon/10"))},
        {"whisper", WzResource::LoadTexture(
                        WzResource::ui_->find(u"KeyBindings.img/icon/11"))},
        {"toParty", WzResource::LoadTexture(
                        WzResource::ui_->find(u"KeyBindings.img/icon/12"))},
        {"toBuddy", WzResource::LoadTexture(
                        WzResource::ui_->find(u"KeyBindings.img/icon/13"))},
        {"shortCut", WzResource::LoadTexture(
                         WzResource::ui_->find(u"KeyBindings.img/icon/14"))},
        {"quickSlot", WzResource::LoadTexture(
                          WzResource::ui_->find(u"KeyBindings.img/icon/15"))},
        {"chat+", WzResource::LoadTexture(
                      WzResource::ui_->find(u"KeyBindings.img/icon/16"))},
        {"party", WzResource::LoadTexture(
                      WzResource::ui_->find(u"KeyBindings.img/icon/19"))},
        {"cashShop", WzResource::LoadTexture(
                         WzResource::ui_->find(u"KeyBindings.img/icon/22"))},
        {"changeChannel", WzResource::LoadTexture(WzResource::ui_->find(
                              u"KeyBindings.img/icon/45"))},
        {"menu", WzResource::LoadTexture(
                     WzResource::ui_->find(u"KeyBindings.img/icon/46"))},
        {"screenShot", WzResource::LoadTexture(
                           WzResource::ui_->find(u"KeyBindings.img/icon/47"))},
        {"mute", WzResource::LoadTexture(
                     WzResource::ui_->find(u"KeyBindings.img/icon/202"))},
        {"keyset1", WzResource::LoadTexture(
                        WzResource::ui_->find(u"KeyBindings.img/icon/204"))},
        {"keyset2", WzResource::LoadTexture(
                        WzResource::ui_->find(u"KeyBindings.img/icon/205"))},
        {"keyset3", WzResource::LoadTexture(
                        WzResource::ui_->find(u"KeyBindings.img/icon/206"))},
        {"picMode", WzResource::LoadTexture(
                        WzResource::ui_->find(u"KeyBindings.img/icon/48"))},
        {"craft", WzResource::LoadTexture(
                      WzResource::ui_->find(u"KeyBindings.img/icon/55"))},
        {"mailBox", WzResource::LoadTexture(
                        WzResource::ui_->find(u"KeyBindings.img/icon/58"))},
        {"ok", WzResource::LoadTexture(
                   WzResource::ui_->find(u"KeyBindings.img/icon/400"))},
    };
    if (uis.contains(i.val)) {
      t = uis.at(i.val);
    }
  } else if (i.type == "face") {
    const static std::flat_map<std::string, SDL_Texture*> faces = {
        {"hit", WzResource::LoadTexture(
                    WzResource::ui_->find(u"KeyBindings.img/icon/100"))},
        {"smile", WzResource::LoadTexture(
                      WzResource::ui_->find(u"KeyBindings.img/icon/101"))},
        {"troubled", WzResource::LoadTexture(
                         WzResource::ui_->find(u"KeyBindings.img/icon/102"))},
        {"cry", WzResource::LoadTexture(
                    WzResource::ui_->find(u"KeyBindings.img/icon/103"))},
        {"angry", WzResource::LoadTexture(
                      WzResource::ui_->find(u"KeyBindings.img/icon/104"))},
        {"bewildered", WzResource::LoadTexture(
                           WzResource::ui_->find(u"KeyBindings.img/icon/105"))},
        {"stunned", WzResource::LoadTexture(
                        WzResource::ui_->find(u"KeyBindings.img/icon/106"))},
    };
    if (faces.contains(i.val)) {
      t = faces.at(i.val);
    }
  }
  if (t == nullptr) {
    return;
  }
  SDL_FRect pos_rect{
      static_cast<float>(x),
      static_cast<float>(y),
      static_cast<float>(t->w),
      static_cast<float>(t->h),
  };
  if (i.type == "item") {
    pos_rect.x += (32 - pos_rect.w) / 2;
    pos_rect.y += (32 - pos_rect.h) / 2;
  }
  SDL_SetTextureAlphaMod(t, alpha);
  Window::Render(t, nullptr, &pos_rect);
  SDL_SetTextureAlphaMod(t, 255);
  if (i.type == "item") {
    // 快捷栏的数量上限 9999（maplegd KeySlot.MAX_COUNT）。
    auto num = PackageGameInstance::LoadItemNum(id);
    PackageUiSystem::RenderNumber(std::min<uint32_t>(num, 9999u), x, y + 16);
  }
}

void QuickSlotUiSystem::RenderCooldown(const GameInput& i, int x, int y) {
  int64_t left = 0;
  int64_t total = 0;
  const std::u16string id{i.val.begin(), i.val.end()};
  if (i.type == "item") {
    // 道具用完时只保留图标和数量 "0"，不继续画共享冷却遮罩；冷却数据
    // 本身仍保留，补货后若还在冷却中会重新显示。
    if (PackageGameInstance::LoadItemNum(id) == 0) {
      return;
    }
    if (!ItemGameInstance::LoadItemCooldown(id, &left, &total)) {
      return;
    }
  } else if (i.type == "skill") {
    if (!SkillGameInstance::LoadSkillCooldown(id, &left, &total)) {
      return;
    }
    // 只显示 ≥1 秒的冷却：120~600ms 的 reuse 间隔不画，否则每次出手都会
    // 闪一下扇形。
    if (total < 1000) {
      return;
    }
  } else {
    return;
  }
  // maplegd ui/key_slot.gd：快捷栏用 SkillIcon/CoolTime 的遮罩压在图标上，
  // 再贴剩余时间（>=60 秒整分钟、5~59 秒整秒）；遮罩和数字都盖在快捷键
  // 字样之上（KeySlot 的 "key label 在冷却之下" 的层次）。
  BuffUiSystem::RenderCoolTime(left, total, static_cast<float>(x),
                               static_cast<float>(y), true);
  BuffUiSystem::RenderLeftTime(left, static_cast<float>(x),
                               static_cast<float>(y), true);
}

void QuickSlotUiSystem::RenderQuickSlot() {
  mouse_key_ = std::nullopt;
  const SDL_FPoint p = LoadWindowPos();
  // 2 行 / 3 行各有自己的背景（画布都是 151x114，3 行的多一行在最上面）。
  auto* q = WzResource::LoadTexture(
      WzResource::ui_->find(quick_slot_ == QuickSlot::kThree
                                ? u"QuickSlot.img/layer:3row_background"
                                : u"QuickSlot.img/layer:backgrnd"));
  if (q == nullptr) {
    return;
  }
  SDL_FRect backgrnd{
      p.x,
      p.y,
      static_cast<float>(q->w),
      static_cast<float>(q->h),
  };
  Window::Render(q, nullptr, &backgrnd);

  for (const auto& slot : LoadSlots()) {
    const SDL_FPoint box = slot.box;
    SDL_FRect slot_rect{box.x, box.y, 32.0f, 32.0f};
    if (SDL_PointInRectFloat(&Window::mouse_pos_, &slot_rect)) {
      mouse_key_ = slot.code;
    }
    auto it = KeyboardGameInstance::data_.find(slot.code);
    if (it != KeyboardGameInstance::data_.end()) {
      const GameInput& input = it->second;
      const std::u16string id{input.val.begin(), input.val.end()};
      RenderInputIcon(input, static_cast<int>(box.x),
                      static_cast<int>(box.y));
      // 没学/不能用的技能：盖 SkillIcon/Disable（maplegd KeySlot）。
      if (input.type == "skill" && JobSkillGameInstance::LoadSkiLevel(id) == 0) {
        static auto* disable = WzResource::LoadTexture(
            WzResource::ui_->find(u"SkillIcon.img/Disable/1"));
        if (disable != nullptr) {
          SDL_FRect disable_rect{box.x, box.y, static_cast<float>(disable->w),
                                 static_cast<float>(disable->h)};
          Window::Render(disable, nullptr, &disable_rect);
        }
      }
    }
    // 快捷键字样：槽位左上角 + (2,2)，压在图标和数量之上、冷却之下。
    if (auto* label = LoadKeyLabel(slot.pc); label != nullptr) {
      SDL_FRect label_rect{box.x + 2, box.y + 2, static_cast<float>(label->w),
                           static_cast<float>(label->h)};
      Window::Render(label, nullptr, &label_rect);
    }
    // 冷却盖在图标与快捷键字样之上（maplegd KeySlot 的绘制顺序）。
    if (it != KeyboardGameInstance::data_.end()) {
      RenderCooldown(it->second, static_cast<int>(box.x),
                     static_cast<int>(box.y));
    }
  }
}

bool QuickSlotUiSystem::Render() {
  if (Window::picture_mode_) {
    return true;
  }
  // 显示/隐藏：maplegd QuickSlotWindow 的 hideAnimDuration 滑动，整窗下滑。
  const float target = shown_ ? 0.0f : 1.0f;
  if (slide_ != target) {
    const float step =
        std::clamp(static_cast<float>(Window::delta_time_) / kSlideDuration,
                   0.0f, 1.0f);
    slide_ = slide_ < target ? std::min(target, slide_ + step)
                             : std::max(target, slide_ - step);
  }
  if (slide_ < 1.0f) {
    RenderQuickSlot();
  }
  return true;
}

SDL_FPoint QuickSlotUiSystem::LoadWindowPos() {
  auto screen_w = CameraGameInstance::camera_.w;
  auto screen_h = CameraGameInstance::camera_.h;
  auto base_x = (screen_w - 808) / 2;
  auto base_y = (screen_h - 73);
  // maplegd QuickSlotWindow.place：状态栏原点 + vector:offset(596,-107)，背景
  // 画布 origin(-58,0) 再右移 58，得到画布左上角 (base_x + 654, base_y - 107)。
  return SDL_FPoint{
      base_x + 654,
      base_y - 107 + slide_ * kSlideDistance,
  };
}

SDL_Scancode QuickSlotUiSystem::PcToSdl(int pc) {
  auto it = PcSdlTable().find(pc);
  return it == PcSdlTable().end() ? SDL_SCANCODE_UNKNOWN : it->second;
}

int QuickSlotUiSystem::SdlToPc(SDL_Scancode scan) {
  // 右侧的 Shift / Ctrl / Alt 复用左侧键（maplegd KeyMapData.SHARED_KEYS）。
  switch (scan) {
    case SDL_SCANCODE_RSHIFT:
      return 42;
    case SDL_SCANCODE_RCTRL:
      return 29;
    case SDL_SCANCODE_RALT:
      return 56;
    default:
      break;
  }
  for (const auto& [pc, sdl] : PcSdlTable()) {
    if (sdl == scan) {
      return pc;
    }
  }
  return 0;
}

std::u16string QuickSlotUiSystem::KeyName(int pc) {
  auto it = KeyNameTable().find(pc);
  return it == KeyNameTable().end() ? std::u16string{} : it->second;
}

std::vector<QuickSlotUiSystem::Slot> QuickSlotUiSystem::LoadSlots() {
  const SDL_FPoint p = LoadWindowPos();
  std::vector<Slot> slots;
  const bool three_rows = quick_slot_ == QuickSlot::kThree;
  const int count = three_rows ? 12 : 8;
  slots.reserve(static_cast<size_t>(count));
  for (int i = 0; i < count; ++i) {
    const float col = static_cast<float>(i % 4);
    const float row = static_cast<float>(i / 4);
    // 3 行模式：数据行 r 画到可视行 (r + 1) % 3，多出来的一行在最上面。
    const int visual_row = three_rows ? ((i / 4) + 1) % 3 : (i / 4);
    const float y0 = three_rows ? kSlotTopY : kSlotOriginY;
    const int pc = keys_[static_cast<size_t>(i)];
    slots.push_back(Slot{
        .pc = pc,
        .code = PcToSdl(pc),
        .box = SDL_FPoint{p.x + kSlotOriginX + kSlotPitchX * col,
                          p.y + y0 + kSlotPitchY * static_cast<float>(visual_row)},
    });
  }
  return slots;
}

void QuickSlotUiSystem::Open() {
  shown_ = true;
}

void QuickSlotUiSystem::Close() {
  shown_ = false;
}

void QuickSlotUiSystem::Toggle() {
  shown_ = !shown_;
}

void QuickSlotUiSystem::ApplySettings(const std::array<int, 12>& keys,
                                      bool three_rows) {
  keys_ = keys;
  quick_slot_ = three_rows ? QuickSlot::kThree : QuickSlot::kTwo;
  // 跟 maplegd 的 KeySettings 一样按角色存（走存档的 options 表）。
  auto& saved = GameSaveSystemInstance::save_.options;
  const auto prefix = QuickSlotOptionPrefix();
  saved[prefix + u"rows"] = three_rows ? 3 : 2;
  for (int i = 0; i < 12; ++i) {
    std::u16string key = prefix + u"key";
    const std::string index = std::to_string(i);
    for (char c : index) {
      key.push_back(static_cast<char16_t>(c));
    }
    saved[key] = keys_[static_cast<size_t>(i)];
  }
}

void QuickSlotUiSystem::LoadSettings() {
  quick_slot_ = QuickSlot::kTwo;
  keys_ = kDefaultKeys;
  auto& saved = GameSaveSystemInstance::save_.options;
  const auto prefix = QuickSlotOptionPrefix();
  const auto read = [&](const std::u16string& suffix) -> const int32_t* {
    if (auto it = saved.find(prefix + suffix); it != saved.end()) {
      return &it->second;
    }
    if (prefix != u"quickslot/") {
      if (auto it = saved.find(u"quickslot/" + suffix); it != saved.end()) {
        return &it->second;
      }
    }
    return nullptr;
  };
  if (const int32_t* rows = read(u"rows"); rows != nullptr && *rows >= 3) {
    quick_slot_ = QuickSlot::kThree;
  }
  for (int i = 0; i < 12; ++i) {
    std::u16string key = u"key";
    const std::string index = std::to_string(i);
    for (char c : index) {
      key.push_back(static_cast<char16_t>(c));
    }
    const int32_t* found = read(key);
    if (found == nullptr || PcToSdl(*found) == SDL_SCANCODE_UNKNOWN) {
      continue;
    }
    keys_[static_cast<size_t>(i)] = *found;
  }
}

bool QuickSlotUiSystem::CursorIn() {
  if (slide_ >= 1.0f) {
    return false;
  }
  const SDL_FPoint p = LoadWindowPos();
  // 背景画布 + 每个槽位都算在窗口里（LoadWh 给的 151x78 只够上半截，
  // 第二行槽位在 78 以下，之前悬浮到第二行就收不到 tooltip）。
  if (auto* q = WzResource::LoadTexture(
          WzResource::ui_->find(quick_slot_ == QuickSlot::kThree
                                    ? u"QuickSlot.img/layer:3row_background"
                                    : u"QuickSlot.img/layer:backgrnd"));
      q != nullptr) {
    SDL_FRect backgrnd{p.x, p.y, static_cast<float>(q->w),
                       static_cast<float>(q->h)};
    if (SDL_PointInRectFloat(&Window::mouse_pos_, &backgrnd)) {
      return true;
    }
  }
  for (const auto& slot : LoadSlots()) {
    SDL_FRect slot_rect{slot.box.x, slot.box.y, 32.0f, 32.0f};
    if (SDL_PointInRectFloat(&Window::mouse_pos_, &slot_rect)) {
      return true;
    }
  }
  return false;
}

bool QuickSlotUiSystem::RenderInfo() {
  if (slide_ >= 1.0f) {
    return true;
  }
  if (CursorGameInstance::modal_overlay_) {
    return true;
  }
  if (CursorGameInstance::cursor_ui_ != Render) {
    return true;
  }
  if (CursorGameInstance::cursor_hand_.has_value()) {
    return true;
  }
  if (!mouse_key_.has_value() ||
      !KeyboardGameInstance::data_.contains(mouse_key_.value())) {
    return true;
  }
  auto& mouse_pos = Window::mouse_pos_;
  auto input = KeyboardGameInstance::data_.at(mouse_key_.value());
  // maplegd QuickSlotWindow.TOOL_TIP_FROM_MOUSE：光标下方 20px。
  TooltipUiSystem::RenderInput(input, mouse_pos.x + 15, mouse_pos.y + 20);
  return true;
}

void QuickSlotUiSystem::EventMotion(SDL_Event* event) {
  auto& sys = System::render_systems_;
  std::erase(sys, RenderInfo);
  auto it = std::ranges::find(sys, &CursorRenderSystem::Render);
  if (it != sys.end()) {
    sys.insert(it, RenderInfo);
  }
}

std::optional<SDL_Scancode> QuickSlotUiSystem::SlotAtCursor() {
  if (slide_ >= 1.0f) {
    return std::nullopt;
  }
  for (const auto& slot : LoadSlots()) {
    SDL_FRect slot_rect{slot.box.x, slot.box.y, 32.0f, 32.0f};
    if (SDL_PointInRectFloat(&Window::mouse_pos_, &slot_rect)) {
      return slot.code;
    }
  }
  return std::nullopt;
}

void QuickSlotUiSystem::BeginDragAtCursor() {
  if (CursorGameInstance::cursor_hand_.has_value()) {
    return;
  }
  auto code = SlotAtCursor();
  if (!code.has_value() || !KeyboardGameInstance::data_.contains(*code)) {
    return;
  }
  CursorGameInstance::cursor_hand_ = {
      .type = CursorGameInstance::CursorHandType::kKeybind,
      .val = static_cast<uint32_t>(*code),
  };
  AudioGameInstance::PlayNow(u"UI.img/DragStart");
}

void QuickSlotUiSystem::DropAtCursor() {
  if (!CursorGameInstance::cursor_hand_.has_value()) {
    return;
  }
  const auto hand = CursorGameInstance::cursor_hand_.value();
  const bool from_key = hand.type == CursorGameInstance::CursorHandType::kKeybind;
  auto target = SlotAtCursor();
  if (!target.has_value()) {
    // 丢在格子外：从快捷栏提起来的绑定解绑（maplegd KeyDrag 丢在窗口外）；
    // 从背包拖来的道具/技能不在这里处理，交给其它窗口/丢在地上的逻辑。
    if (from_key) {
      KeyboardGameInstance::data_.erase(static_cast<SDL_Scancode>(hand.val));
      KeyboardInputSystem::Reset();
      CursorGameInstance::cursor_hand_ = std::nullopt;
      AudioGameInstance::PlayNow(u"UI.img/DragEnd");
    }
    return;
  }
  auto input = KeyboardGameInstance::LoadCursorInput();
  if (!input.has_value()) {
    // 道具是否可绑定由 KeyboardGameInstance::LoadCursorInput 按
    // maplegd KeyDrag.item_binding 判断（Use 道具、椅子、部分现金道具、技能）。
    CursorGameInstance::cursor_hand_ = std::nullopt;
    AudioGameInstance::PlayNow(u"UI.img/DragEnd");
    return;
  }
  // 目标格原来的绑定：放下新绑定后跟着光标（maplegd KeyDrag 的换位）。
  std::optional<GameInput> previous;
  if (auto old = KeyboardGameInstance::data_.find(*target);
      old != KeyboardGameInstance::data_.end()) {
    previous = old->second;
  }
  // 同一个技能/道具只留一个快捷键（maplegd QuickSlotWindow._drop_on）。
  std::vector<SDL_Scancode> duplicated;
  for (const auto& [other, other_input] : KeyboardGameInstance::data_) {
    if (other == *target) {
      continue;
    }
    if (other_input.type == input->type && other_input.val == input->val) {
      duplicated.push_back(other);
    }
  }
  for (auto other : duplicated) {
    KeyboardGameInstance::data_.erase(other);
  }
  KeyboardGameInstance::InsertInput(*target, input.value());
  // 从别的快捷栏格子拖过来的：源格子解绑（移动而不是复制）。
  if (from_key && hand.val != static_cast<uint32_t>(*target)) {
    KeyboardGameInstance::data_.erase(static_cast<SDL_Scancode>(hand.val));
  }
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
}

void QuickSlotUiSystem::UnbindAtCursor() {
  if (slide_ >= 1.0f || CursorGameInstance::cursor_hand_.has_value()) {
    return;
  }
  for (const auto& slot : LoadSlots()) {
    SDL_FRect slot_rect{slot.box.x, slot.box.y, 32.0f, 32.0f};
    if (!SDL_PointInRectFloat(&Window::mouse_pos_, &slot_rect)) {
      continue;
    }
    // 右键解绑（maplegd KeySlot 的右键：清掉这个键的绑定）。
    if (KeyboardGameInstance::data_.erase(slot.code) > 0) {
      KeyboardInputSystem::Reset();
      AudioGameInstance::PlayNow(u"UI.img/DragEnd");
    }
    return;
  }
}

bool QuickSlotUiSystem::Event(SDL_Event* event) {
  bool r = true;
  switch (event->type) {
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        if (CursorGameInstance::cursor_hand_net_.has_value()) {
          break;
        }
        // maplegd QuickSlotWindow._gui_input：左键按下提起绑定，下一次左键
        // 按下才放下/解绑（不是松手就放回原位，否则单击永远“选不中”）。
        if (CursorGameInstance::cursor_hand_.has_value() &&
            CursorGameInstance::cursor_hand_->type ==
                CursorGameInstance::CursorHandType::kKeybind) {
          DropAtCursor();
          r = false;
          break;
        }
        if (CursorGameInstance::cursor_ui_ == Render) {
          // 未持有绑定时按下：把格子里选中的绑定提起来，等下一次按下再
          // 放到别的格子或解绑（maplegd QuickSlotWindow 的 KeyDrag）。
          BeginDragAtCursor();
          r = false;
        }
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (event->button.button == SDL_BUTTON_RIGHT) {
        UnbindAtCursor();
        break;
      }
      if (event->button.button == SDL_BUTTON_LEFT) {
        const bool over = CursorGameInstance::cursor_ui_ == Render;
        // 快捷栏绑定已在按下时处理（见上）；松手仍保留背包/技能拖入的放下。
        const bool dragging_key =
            CursorGameInstance::cursor_hand_.has_value() &&
            CursorGameInstance::cursor_hand_->type ==
                CursorGameInstance::CursorHandType::kKeybind;
        if (over && CursorGameInstance::cursor_hand_.has_value() &&
            !dragging_key) {
          DropAtCursor();
          r = false;
        }
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      EventMotion(event);
      break;
    }
    default: {
      break;
    }
  }

  return r;
}

}  // namespace sdlms
