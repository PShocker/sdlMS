#include "src/client/system/input/input_system.h"

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/ui/character_info_ui_system.h"
#include "src/client/system/ui/trade_ui_system.h"
#include "src/client/system/ui/character_stat_ui_system.h"
#include "src/client/system/ui/craft_ui_system.h"
#include "src/client/system/ui/equip_ui_system.h"
#include "src/client/system/ui/keybinding_ui_system.h"
#include "src/client/system/ui/maple_chat_ui_system.h"
#include "src/client/system/ui/minimap_ui_system.h"
#include "src/client/system/ui/option_ui_system.h"
#include "src/client/system/ui/package_ui_system.h"
#include "src/client/system/ui/user_list_ui_system.h"
#include "src/client/system/ui/quest_ui_system.h"
#include "src/client/system/ui/skill_ui_system.h"
#include "src/client/system/ui/statusbar_menu_ui_system.h"
#include "src/client/system/ui/user_list_ui_system.h"
#include "src/client/system/ui/worldmap_ui_system.h"

#include <flat_map>
#include <flat_set>
#include <string>

namespace sdlms {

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
      {"menu", StatusbarMenuUiSystem::Toggle},
      {"miniMap", MinimapUiSystem::Cycle},
      {"buddy", UserListUiSystem::BuddyKey},
      {"toBuddy", UserListUiSystem::BuddyKey},
      {"party", UserListUiSystem::PartyKey},
      {"toParty", UserListUiSystem::PartyKey},
      {"mapleChat", MapleChatUiSystem::Toggle},
  };
  if (fns.contains(g_input.val)) {
    // 有自己打开音效的窗口（统一 BtMouseClick）不再叠一个通用点击声；
    // 关闭音效由各窗口的 Close() 统一播放。
    static const std::flat_set<std::string> kOwnWindowSound = {
        "worldMap", "menu",   "package", "characterStat", "keyBind",
        "skill",    "equip",  "craft",   "quest",         "option",
        "buddy",    "toBuddy", "party",  "toParty",       "mapleChat"};
    if (!kOwnWindowSound.contains(g_input.val)) {
      AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
    }
    fns.at(g_input.val)();
  }
}

void InputSystem::HandleItemInput(GameInput& g_input, bool press) {
  // 交易窗口打开时，角色不接受键盘输入（移动/攻击/技能都屏蔽）
  if (TradeUiSystem::IsOpen()) {
    return;
  }
  if (press) {
    CharacterLogicSystem::character_item_input_.insert(g_input);
  } else {
    CharacterLogicSystem::character_item_input_.erase(g_input);
  }
}

void InputSystem::HandleActionInput(GameInput& g_input, bool press) {
  if (TradeUiSystem::IsOpen()) {
    return;
  }
  if (press) {
    CharacterLogicSystem::character_action_input_.insert(g_input.val);
  } else {
    CharacterLogicSystem::character_action_input_.erase(g_input.val);
  }
}

void InputSystem::HandleSkillInput(GameInput& g_input, bool press) {
  if (TradeUiSystem::IsOpen()) {
    return;
  }
  if (press) {
    CharacterLogicSystem::character_skill_input_.insert(g_input.val);
  } else {
    CharacterLogicSystem::character_skill_input_.erase(g_input.val);
  }
}

void InputSystem::HandleFaceInput(GameInput& g_input, bool press) {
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

}  // namespace sdlms
