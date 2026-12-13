#pragma once

#include "src/client/game/game_input.h"
#include "src/common/flatbuffers/common.h"

#include <cstdint>
#include <optional>
#include <string>

namespace sdlms {

class CursorGameInstance {
 public:
  static inline std::u16string cursor_type_ = u"0";
  static inline uint8_t cursor_index_;
  static inline uint32_t cursor_time_;

  static inline bool (*cursor_ui_)(void);
  static inline bool cursor_vscr_;
  static inline bool (*modal_overlay_)(void);

  // 点击装备,背包,技能,键盘按钮
  enum class CursorHandType {
    kEquipment,
    kDeco,
    kPackage,
    kSkill,
    kKeybind,
  };
  enum class CursorKeybindType {  // sub_val
    kKeybindUiMenu,
    kKeybindFaceHit,
    kKeybindFaceSmile,
    kKeybindFaceTroubled,
    kKeybindFaceCry,
    kKeybindFaceAngry,
    kKeybindFaceBewildered,
    kKeybindFaceStunned,
    kKeybindUiToAll,
    kKeybindUiToParty,
    kKeybindUiQuest,
    kKeybindUiWorldMap,
    kKeybindUiEquip,
    kKeybindUiPackage,
    kKeybindUiBuddy,
    kKeybindUiParty,
    kKeybindUiMapleChat,
    kKeybindUiQuickSlot,
    kKeybindUiKeyBind,
    kKeybindUiCharacterStat,
    kKeybindUiWhisper,
    kKeybindUiSkill,
    kKeybindUiCraft,
    kKeybindUiMailBox,
    kKeybindUiChatPlus,
    kKeybindUiMiniMap,
    kKeybindUiChangeChannel,
    kKeybindUiOk,
    kKeybindActionPick,
    kKeybindActionSit,
    kKeybindActionAttack,
    kKeybindActionJump,
    kKeybindActionHarvest,
    kKeybindActionUp,
    kKeybindActionDown,
    kKeybindActionLeft,
    kKeybindActionRight,
    kKeybindFaceVomit,
  };
  struct CursorHandData {
    CursorHandType type;
    uint32_t val;
    uint32_t sub_val;
    // 直接携带的绑定内容：键位窗口里把 A 键的绑定拖到 B 键上时，B 键原来的
    // 绑定要跟着光标走（maplegd KeyBindingWindow 的 _drop_on），这种“孤儿”
    // 绑定不属于任何键，只能存在这里。
    std::optional<GameInput> input;
  };
  enum class CursorHandNetType {
    kDrop,
  };
  struct CursorHandNetData {
    CursorHandNetType type;
    uint64_t id;
  };

  static inline std::optional<CursorHandNetData> cursor_hand_net_;
  static inline std::optional<CursorHandData> cursor_hand_;
};

}  // namespace sdlms
