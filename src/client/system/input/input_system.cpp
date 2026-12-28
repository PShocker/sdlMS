#include "src/client/system/input/input_system.h"

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/ui/character_info_ui_system.h"
#include "src/client/system/ui/cash_shop_ui_system.h"
#include "src/client/system/ui/trade_ui_system.h"
#include "src/client/system/ui/character_stat_ui_system.h"
#include "src/client/system/ui/craft_ui_system.h"
#include "src/client/system/ui/equip_ui_system.h"
#include "src/client/system/ui/keybinding_ui_system.h"
#include "src/client/system/ui/maple_chat_ui_system.h"
#include "src/client/system/ui/minimap_ui_system.h"
#include "src/client/system/ui/option_ui_system.h"
#include "src/client/system/ui/package_ui_system.h"
#include "src/client/system/ui/quick_slot_ui_system.h"
#include "src/client/system/ui/user_list_ui_system.h"
#include "src/client/system/ui/quest_ui_system.h"
#include "src/client/system/ui/skill_ui_system.h"
#include "src/client/system/ui/statusbar_menu_ui_system.h"
#include "src/client/system/ui/user_list_ui_system.h"
#include "src/client/system/ui/worldmap_ui_system.h"
#include "src/client/game_instance/keyboard_game_instance.h"
#include "src/client/window/window.h"

#include <flat_map>
#include <flat_set>
#include <format>
#include <string>

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_surface.h>

namespace sdlms {

namespace {

// 键盘设置面板里的几个功能（maplegd KeyBindings.img/pid 的 14/22/47/48/202/204-206）。
void OpenMenu() {
  StatusbarMenuUiSystem::menu_type_ =
      StatusbarMenuUiSystem::MenuEnums::kMenu;
  StatusbarMenuUiSystem::Toggle();
}

void OpenShortcutMenu() {
  StatusbarMenuUiSystem::menu_type_ =
      StatusbarMenuUiSystem::MenuEnums::kShortcut;
  StatusbarMenuUiSystem::Toggle();
}

void ToggleMute() {
  AudioGameInstance::ToggleMasterMute();
}

// 截图：把当前帧存成 ./Screenshot/<时间>.bmp。
void Screenshot() {
  auto* renderer = Window::renderer_;
  if (renderer == nullptr) {
    return;
  }
  // SDL3：SDL_RenderReadPixels 直接返回一帧的 surface。
  SDL_Surface* surface = SDL_RenderReadPixels(renderer, nullptr);
  if (surface == nullptr) {
    return;
  }
  SDL_CreateDirectory("Screenshot");
  const std::string path =
      std::format("./Screenshot/{}.bmp", Window::dt_time_);
  SDL_SaveBMP(surface, path.c_str());
  SDL_DestroySurface(surface);
}

void TogglePictureMode() { Window::picture_mode_ = !Window::picture_mode_; }

void KeySet1() { KeyboardGameInstance::SwitchPreset(0); }
void KeySet2() { KeyboardGameInstance::SwitchPreset(1); }
void KeySet3() { KeyboardGameInstance::SwitchPreset(2); }

}  // namespace

void InputSystem::HandleUiInput(GameInput& g_input) {
  // 交易留言框聚焦时，不允许用热键打开其它 UI 窗口
  if (TradeUiSystem::ChatFocused()) {
    return;
  }
  static const std::flat_map<std::string, void (*)()> fns = {
      {"worldMap", WorldmapUiSystem::Toggle},
      {"package", PackageUiSystem::Toggle},
      {"characterStat", CharacterStatUiSystem::Toggle},
      {"characterInfo", CharacterInfoUiSystem::Toggle},
      {"keyBind", KeybindingUiSystem::Toggle},
      {"skill", SkillUiSystem::Toggle},
      {"equip", EquipUiSystem::Toggle},
      {"craft", CraftUiSystem::Toggle},
      {"quest", QuestUiSystem::Toggle},
      {"option", OptionUiSystem::Toggle},
      {"menu", OpenMenu},
      {"miniMap", MinimapUiSystem::Cycle},
      {"buddy", UserListUiSystem::BuddyKey},
      {"toBuddy", UserListUiSystem::BuddyKey},
      {"party", UserListUiSystem::PartyKey},
      {"toParty", UserListUiSystem::PartyKey},
      {"mapleChat", MapleChatUiSystem::Toggle},
      {"quickSlot", QuickSlotUiSystem::Toggle},
      {"shortCut", OpenShortcutMenu},
      {"cashShop", CashShopUiSystem::Toggle},
      {"mute", ToggleMute},
      {"screenShot", Screenshot},
      {"picMode", TogglePictureMode},
      {"keyset1", KeySet1},
      {"keyset2", KeySet2},
      {"keyset3", KeySet3},
  };
  if (fns.contains(g_input.val)) {
    // 有自己打开音效的窗口（统一 BtMouseClick）不再叠一个通用点击声；
    // 关闭音效由各窗口的 Close() 统一播放。
    static const std::flat_set<std::string> kOwnWindowSound = {
        "worldMap", "menu",   "package", "characterStat", "keyBind",
        "skill",    "equip",  "craft",   "quest",         "option",
        "buddy",    "toBuddy", "party",  "toParty",       "mapleChat",
        "shortCut"};
    if (!kOwnWindowSound.contains(g_input.val)) {
      AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
    }
    fns.at(g_input.val)();
  }
}

void InputSystem::HandleItemInput(GameInput& g_input, bool press) {
  // 人物输入被锁（交易窗口开着等）：键盘指令不进人物输入集合
  if (CharacterInputLocked()) {
    return;
  }
  if (press) {
    CharacterLogicSystem::character_item_input_.insert(g_input);
  } else {
    CharacterLogicSystem::character_item_input_.erase(g_input);
  }
}

void InputSystem::HandleActionInput(GameInput& g_input, bool press) {
  if (CharacterInputLocked()) {
    return;
  }
  if (press) {
    CharacterLogicSystem::character_action_input_.insert(g_input.val);
  } else {
    CharacterLogicSystem::character_action_input_.erase(g_input.val);
  }
}

void InputSystem::HandleSkillInput(GameInput& g_input, bool press) {
  if (CharacterInputLocked()) {
    return;
  }
  if (press) {
    CharacterLogicSystem::character_skill_input_.insert(g_input.val);
  } else {
    CharacterLogicSystem::character_skill_input_.erase(g_input.val);
  }
}

void InputSystem::HandleFaceInput(GameInput& g_input, bool press) {
  if (CharacterInputLocked()) {
    return;
  }
  if (press) {
    CharacterLogicSystem::character_face_input_.insert(g_input.val);
  } else {
    CharacterLogicSystem::character_face_input_.erase(g_input.val);
  }
}

void InputSystem::Reset() {
  CharacterLogicSystem::character_item_input_.clear();
  CharacterLogicSystem::character_action_input_.clear();
  CharacterLogicSystem::character_skill_input_.clear();
  CharacterLogicSystem::character_face_input_.clear();
}

void InputSystem::LockCharacterInput() {
  ++character_input_lock_;
  // 锁上时把已经在按着的方向/技能键清掉：否则锁期间收不到 key-up，
  // 解锁后人物会一直朝那个方向走。
  Reset();
}

void InputSystem::UnlockCharacterInput() {
  if (character_input_lock_ > 0) {
    --character_input_lock_;
  }
  Reset();
}

bool InputSystem::CharacterInputLocked() {
  return character_input_lock_ > 0;
}

}  // namespace sdlms
