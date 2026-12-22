#pragma once

#include "src/client/game/game_input.h"
#include "src/client/game/game_save.h"

#include <SDL3/SDL_scancode.h>

#include <cstdint>
#include <array>
#include <flat_map>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

class KeyboardGameInstance {
 public:
  static void Reset();
  // maplegd KeySettingsData.DefaultSet：0=Classic，1=Modern（WASD 走路），
  // 2=Compact（方向键不变）。三套的快捷栏按键由界面层一并设置。
  static void ApplyDefaultSet(int set);

  static void Load(const CharacterSaveData& cs);
  static void Load();
  static std::vector<KeySave> DefaultKeys();
  // 经典默认键位（不改动 data_）。空预设/空键位表都用它兜底：一张空键位表
  // 等于所有按键（连打开键位窗口的 ui/keyBind）都失效，玩家再也救不回来。
  static std::flat_map<SDL_Scancode, GameInput> DefaultData();
  // 当前键位表是空的时候灌回默认键位（存盘前兜底，见 SaveGame）。
  static void EnsureUsableKeys();
  // 三套键位预设（maplegd KeySettings：preset 0/1/2，服务器各存一套）。
  // 本地存档用 KeyConfigSave.scan_code 的高 2 位区分预设。
  static inline std::array<std::flat_map<SDL_Scancode, GameInput>, 3> presets_;
  static inline int preset_ = 0;
  // 把当前编辑中的键位写回 presets_[preset_]（切预设 / 存档前调用）。
  static void StoreActivePreset();
  // 切换到第 preset 套（当前编辑先写回原预设）。
  static void SwitchPreset(int preset);
  static inline std::flat_map<SDL_Scancode, GameInput> data_;
  static SDL_Scancode FindKeyByVal(const std::string& target_val);
  static GameInput FindInputByCursor(int i);
  // 键位窗口下方的功能面板（maplegd KeyBindings.img/pid/0..44 的顺序，
  // 45 个功能：菜单 24 + 动作 10 + 画面/音量/预设 4 + 表情 7）。
  static const std::array<GameInput, 45>& PaletteFunctions();
  static std::optional<GameInput> LoadCursorInput();

  static void InsertInput(SDL_Scancode c, GameInput i);
  static void EraseInput(SDL_Scancode c);
  static void EraseInput(GameInput i);
};

}  // namespace sdlms
