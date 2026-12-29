#include "src/client/game_instance/keyboard_game_instance.h"

#include "src/client/game/game_input.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/system_instance/game_save_system_instance.h"

#include <SDL3/SDL_scancode.h>

#include <algorithm>
#include <format>
#include <optional>
#include <string>
#include <utility>

namespace sdlms {

void KeyboardGameInstance::Reset() {
  data_.clear();
  InsertInput(SDL_SCANCODE_ESCAPE, {.type = "ui", .val = "menu"});
  InsertInput(SDL_SCANCODE_F1, {.type = "face", .val = "hit"});
  InsertInput(SDL_SCANCODE_F2, {.type = "face", .val = "smile"});
  InsertInput(SDL_SCANCODE_F3, {.type = "face", .val = "troubled"});
  InsertInput(SDL_SCANCODE_F4, {.type = "face", .val = "cry"});
  InsertInput(SDL_SCANCODE_F5, {.type = "face", .val = "angry"});
  InsertInput(SDL_SCANCODE_F6, {.type = "face", .val = "bewildered"});
  InsertInput(SDL_SCANCODE_F7, {.type = "face", .val = "stunned"});
  InsertInput(SDL_SCANCODE_1, {.type = "ui", .val = "toAll"});
  InsertInput(SDL_SCANCODE_2, {.type = "ui", .val = "toParty"});
  InsertInput(SDL_SCANCODE_3, {.type = "ui", .val = "toBuddy"});
  InsertInput(SDL_SCANCODE_Q, {.type = "ui", .val = "quest"});
  InsertInput(SDL_SCANCODE_W, {.type = "ui", .val = "worldMap"});
  InsertInput(SDL_SCANCODE_E, {.type = "ui", .val = "equip"});
  InsertInput(SDL_SCANCODE_I, {.type = "ui", .val = "package"});
  InsertInput(SDL_SCANCODE_O, {.type = "ui", .val = "buddy"});
  InsertInput(SDL_SCANCODE_P, {.type = "ui", .val = "party"});
  InsertInput(SDL_SCANCODE_LEFTBRACKET, {.type = "ui", .val = "mapleChat"});
  InsertInput(SDL_SCANCODE_RIGHTBRACKET, {.type = "ui", .val = "quickSlot"});
  InsertInput(SDL_SCANCODE_BACKSLASH, {.type = "ui", .val = "keyBind"});
  InsertInput(SDL_SCANCODE_S, {.type = "ui", .val = "characterStat"});
  InsertInput(SDL_SCANCODE_H, {.type = "ui", .val = "whisper"});
  InsertInput(SDL_SCANCODE_K, {.type = "ui", .val = "skill"});
  InsertInput(SDL_SCANCODE_L, {.type = "ui", .val = "craft"});
  InsertInput(SDL_SCANCODE_SEMICOLON, {.type = "ui", .val = "mailBox"});
  InsertInput(SDL_SCANCODE_APOSTROPHE, {.type = "ui", .val = "chat+"});
  InsertInput(SDL_SCANCODE_Z, {.type = "action", .val = "pick"});
  InsertInput(SDL_SCANCODE_X, {.type = "action", .val = "sit"});
  InsertInput(SDL_SCANCODE_M, {.type = "ui", .val = "miniMap"});
  InsertInput(SDL_SCANCODE_COMMA, {.type = "ui", .val = "changeChannel"});
  InsertInput(SDL_SCANCODE_LCTRL, {.type = "action", .val = "attack"});
  InsertInput(SDL_SCANCODE_LALT, {.type = "action", .val = "jump"});
  InsertInput(SDL_SCANCODE_SPACE, {.type = "action", .val = "harvest"});
  InsertInput(SDL_SCANCODE_UP, {.type = "action", .val = "up"});
  InsertInput(SDL_SCANCODE_DOWN, {.type = "action", .val = "down"});
  InsertInput(SDL_SCANCODE_LEFT, {.type = "action", .val = "left"});
  InsertInput(SDL_SCANCODE_RIGHT, {.type = "action", .val = "right"});
}

void KeyboardGameInstance::ApplyDefaultSet(int set) {
  Reset();
  if (set != 1) {
    // Classic / Compact：方向键走路，其余同经典。
    return;
  }
  // Modern：WASD 走路（maplegd MODERN：W up / S down / A left / D right）；
  // 原来绑在这些键上的界面功能让位，玩家可以自己再绑。
  data_.erase(SDL_SCANCODE_UP);
  data_.erase(SDL_SCANCODE_DOWN);
  data_.erase(SDL_SCANCODE_LEFT);
  data_.erase(SDL_SCANCODE_RIGHT);
  InsertInput(SDL_SCANCODE_W, {.type = "action", .val = "up"});
  InsertInput(SDL_SCANCODE_S, {.type = "action", .val = "down"});
  InsertInput(SDL_SCANCODE_A, {.type = "action", .val = "left"});
  InsertInput(SDL_SCANCODE_D, {.type = "action", .val = "right"});
}

std::flat_map<SDL_Scancode, GameInput> KeyboardGameInstance::DefaultData() {
  // 经典键位（maplegd KeySettings 的默认套）。和 DefaultKeys 一样借 Reset()
  // 生成，再把自己原来的键位表还原回去。
  auto current = data_;
  Reset();
  auto r = data_;
  data_ = std::move(current);
  return r;
}

void KeyboardGameInstance::EnsureUsableKeys() {
  if (data_.empty()) {
    data_ = DefaultData();
  }
}

void KeyboardGameInstance::Load() {
  Reset();
  presets_ = {};
  presets_[0] = data_;
  preset_ = 0;
}

void KeyboardGameInstance::Load(const CharacterSaveData& cs) {
  presets_ = {};
  for (auto& k : cs.keys) {
    // 高 2 位是预设号（0~2），低 14 位是 SDL 扫描码。
    const int preset = (k.scan_code >> 14) & 0x3;
    const auto scan = static_cast<SDL_Scancode>(k.scan_code & 0x3FFF);
    presets_[static_cast<size_t>(preset)][scan] = {
        .type = k.type,
        .val = k.val,
        .sub_val = k.sub_val,
    };
  }
  // 没存过的预设（通常是 1 / 2）是空的：切过去就是一张空键位表，连打开键位
  // 窗口的 ui/keyBind 都没了，而且 preset_ 会跟着落盘 → 下次登录直接锁死。
  // 空预设一律用默认键位兜底。
  for (auto& preset : presets_) {
    if (preset.empty()) {
      preset = DefaultData();
    }
  }
  preset_ = 0;
  auto it = GameSaveSystemInstance::save_.options.find(u"keybind/preset");
  if (it != GameSaveSystemInstance::save_.options.end() && it->second >= 0 &&
      it->second < 3) {
    preset_ = it->second;
  }
  data_ = presets_[static_cast<size_t>(preset_)];
}

void KeyboardGameInstance::StoreActivePreset() {
  presets_[static_cast<size_t>(preset_)] = data_;
}

void KeyboardGameInstance::SwitchPreset(int preset) {
  if (preset < 0 || preset >= 3 || preset == preset_) {
    return;
  }
  StoreActivePreset();
  preset_ = preset;
  // 切到一套从没存过的预设（1 / 2）时它还是空的：空键位表等于一个键都按不了，
  // 先灌默认键位，切过去之后玩家至少还能打开键位窗口改。
  if (presets_[static_cast<size_t>(preset_)].empty()) {
    presets_[static_cast<size_t>(preset_)] = DefaultData();
  }
  data_ = presets_[static_cast<size_t>(preset_)];
  GameSaveSystemInstance::save_.options[u"keybind/preset"] = preset_;
}

std::vector<KeySave> KeyboardGameInstance::DefaultKeys() {
  auto current = data_;
  Reset();
  std::vector<KeySave> keys;
  keys.reserve(data_.size());
  for (auto&& [k, v] : data_) {
    keys.push_back({
        .scan_code = static_cast<uint16_t>(k),
        .type = v.type,
        .val = v.val,
        .sub_val = v.sub_val,
    });
  }
  data_ = std::move(current);
  return keys;
}

SDL_Scancode KeyboardGameInstance::FindKeyByVal(const std::string& target_val) {
  for (const auto& [scancode, binding] : data_) {
    if (binding.val == target_val) {
      return scancode;
    }
  }
  return SDL_SCANCODE_UNKNOWN;  // 未找到
}

GameInput KeyboardGameInstance::FindInputByCursor(int i) {
  const auto& palette = PaletteFunctions();
  if (i >= 0 && i < static_cast<int>(palette.size())) {
    return palette[static_cast<size_t>(i)];
  }
  return {};
}

const std::array<GameInput, 45>& KeyboardGameInstance::PaletteFunctions() {
  // 顺序 = KeyBindings.img/pid/<k> 的值（功能 id），maplegd 的面板用它摆位。
  static const std::array<GameInput, 45> palette = {{
      {.type = "ui", .val = "menu"},           // 46
      {.type = "ui", .val = "shortCut"},       // 14
      {.type = "ui", .val = "cashShop"},       // 22
      {.type = "ui", .val = "chat+"},          // 16
      {.type = "ui", .val = "whisper"},        // 11
      {.type = "ui", .val = "toAll"},          // 10
      {.type = "ui", .val = "toParty"},        // 12
      {.type = "ui", .val = "toBuddy"},        // 13
      {.type = "ui", .val = "keyBind"},        // 9
      {.type = "ui", .val = "equip"},          // 0
      {.type = "ui", .val = "package"},        // 1
      {.type = "ui", .val = "party"},          // 19
      {.type = "ui", .val = "buddy"},          // 4
      {.type = "ui", .val = "mapleChat"},      // 6
      {.type = "ui", .val = "quickSlot"},      // 15
      {.type = "ui", .val = "quest"},          // 8
      {.type = "ui", .val = "worldMap"},       // 5
      {.type = "ui", .val = "characterStat"},  // 2
      {.type = "ui", .val = "skill"},          // 3
      {.type = "ui", .val = "craft"},          // 55
      {.type = "ui", .val = "mailBox"},        // 58
      {.type = "ui", .val = "miniMap"},        // 7
      {.type = "ui", .val = "changeChannel"},  // 45
      {.type = "ui", .val = "screenShot"},     // 47
      {.type = "action", .val = "left"},       // 300
      {.type = "action", .val = "right"},      // 301
      {.type = "action", .val = "up"},         // 302
      {.type = "action", .val = "down"},       // 303
      {.type = "action", .val = "attack"},     // 52
      {.type = "action", .val = "jump"},       // 53
      {.type = "action", .val = "pick"},       // 50
      {.type = "action", .val = "sit"},        // 51
      {.type = "action", .val = "harvest"},    // 54
      {.type = "ui", .val = "picMode"},        // 48
      {.type = "ui", .val = "mute"},           // 202
      {.type = "ui", .val = "keyset1"},        // 204
      {.type = "ui", .val = "keyset2"},        // 205
      {.type = "ui", .val = "keyset3"},        // 206
      {.type = "face", .val = "hit"},          // 100
      {.type = "face", .val = "smile"},        // 101
      {.type = "face", .val = "troubled"},     // 102
      {.type = "face", .val = "cry"},          // 103
      {.type = "face", .val = "angry"},        // 104
      {.type = "face", .val = "bewildered"},   // 105
      {.type = "face", .val = "stunned"},      // 106
  }};
  return palette;
}


void KeyboardGameInstance::InsertInput(SDL_Scancode c, GameInput i) {
  EraseInput(c);
  EraseInput(i);
  switch (c) {
    case SDL_SCANCODE_LCTRL:
    case SDL_SCANCODE_RCTRL:
      data_[SDL_SCANCODE_LCTRL] = i;
      data_[SDL_SCANCODE_RCTRL] = i;
      break;
    case SDL_SCANCODE_LALT:
    case SDL_SCANCODE_RALT:
      data_[SDL_SCANCODE_LALT] = i;
      data_[SDL_SCANCODE_RALT] = i;
      break;
    case SDL_SCANCODE_LSHIFT:
    case SDL_SCANCODE_RSHIFT:
      data_[SDL_SCANCODE_LSHIFT] = i;
      data_[SDL_SCANCODE_RSHIFT] = i;
      break;
    default:
      data_[c] = i;
      break;
  }
}

void KeyboardGameInstance::EraseInput(SDL_Scancode c) {
  switch (c) {
    case SDL_SCANCODE_LCTRL:
    case SDL_SCANCODE_RCTRL:
      data_.erase(SDL_SCANCODE_LCTRL);
      data_.erase(SDL_SCANCODE_RCTRL);
      break;
    case SDL_SCANCODE_LALT:
    case SDL_SCANCODE_RALT:
      data_.erase(SDL_SCANCODE_LALT);
      data_.erase(SDL_SCANCODE_RALT);
      break;
    case SDL_SCANCODE_LSHIFT:
    case SDL_SCANCODE_RSHIFT:
      data_.erase(SDL_SCANCODE_LSHIFT);
      data_.erase(SDL_SCANCODE_RSHIFT);
      break;
    default:
      data_.erase(c);
      break;
  }
}

void KeyboardGameInstance::EraseInput(GameInput i) {
  std::erase_if(data_, [&](const auto& kv) {
    return kv.second == i;  // 举例字段
  });
}

std::optional<GameInput> KeyboardGameInstance::LoadCursorInput() {
  if (!CursorGameInstance::cursor_hand_.has_value()) {
    return std::nullopt;
  }
  auto& cursor_hand = CursorGameInstance::cursor_hand_.value();
  // 键位窗口里换位时带出来的“旧绑定”：直接就是它的内容。
  if (cursor_hand.input.has_value()) {
    return cursor_hand.input;
  }
  std::string id;
  switch (cursor_hand.type) {
    case CursorGameInstance::CursorHandType::kKeybind: {
      if (KeyboardGameInstance::data_.contains((SDL_Scancode)cursor_hand.val)) {
        return KeyboardGameInstance::data_.at((SDL_Scancode)cursor_hand.val);
      } else {
        return FindInputByCursor(cursor_hand.sub_val);
      }
      break;
    }
    case CursorGameInstance::CursorHandType::kPackage: {
      auto& item =
          PackageGameInstance::data_[cursor_hand.val][cursor_hand.sub_val];
      id = std::string{item->id.begin(), item->id.end()};
      // 按 maplegd KeyDrag.item_binding：Use 栏（2xxxxxx）除卷轴 204、
      // 箭矢 206、飞镖 207、技能书 228/229 和制作材料 2002005~2002010 外
      // 都能放上快捷键（回城卷轴 203xxxx 也在内）；椅子 0301 以及现金
      // 道具 0513/0516/0501/0568 也能放。背包里可能保存 7 位 ID，先补零
      // 再按数值段判断。
      std::string norm = id;
      if (norm.size() < 8) {
        norm.insert(0, 8 - norm.size(), '0');
      }
      int item_id = 0;
      try {
        item_id = std::stoi(norm);
      } catch (...) {
        break;
      }
      const int family = item_id / 10000;
      const int tab = item_id / 1000000;
      static constexpr int kUnbindableUse[] = {204, 206, 207, 228, 229};
      static constexpr int kUnbindableItems[] = {
          2002005, 2002006, 2002007, 2002008, 2002009, 2002010};
      const bool unbindable_use =
          std::find(std::begin(kUnbindableUse), std::end(kUnbindableUse),
                    family) != std::end(kUnbindableUse);
      const bool unbindable_item =
          std::find(std::begin(kUnbindableItems), std::end(kUnbindableItems),
                    item_id) != std::end(kUnbindableItems);
      const bool use_item =
          tab == 2 && !unbindable_use && !unbindable_item;
      const bool cash_or_chair = family == 301 || family == 513 ||
                                 family == 516 || family == 501 ||
                                 family == 568;
      if (use_item || cash_or_chair) {
        GameInput input{
            .type = "item",
            .val = id,
        };
        return input;
      }
      break;
    }
    case CursorGameInstance::CursorHandType::kSkill: {
      id = std::format("{:07d}", cursor_hand.sub_val);
      GameInput input{
          .type = "skill",
          .val = id,
      };
      return input;
      break;
    }
    default: {
      break;
    }
  }
  return std::nullopt;
}

}  // namespace sdlms
