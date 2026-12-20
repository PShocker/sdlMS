#pragma once

#include "src/client/game/game_item.h"
#include "src/client/system/ui/component/ui_component.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>
#include <wz/Node.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

enum class EquipMouseIndex {
  kCap,
  kEarcc,
  kClothes,
  kPants,
  kShoes,
  kGloves,
  kCape,
  kShield,
  kWeapon,
  kRing0,
  kRing1,
  kRing2,
  kRing3,
  // 现金页的 faceacc / eyeacc：095 的饰品只有一个存储字段，画的时候按 islot 归位。
  kEyeAcc,
  kFaceAcc,
  // 宠物装备槽：数据里在现金页 petwear（101,188）。
  kPetEquip,
  // 宠物药剂槽（pethp / petmp）。
  kPetHpPotion,
  kPetMpPotion,
};

class EquipUiSystem : public UiComponentHost<EquipUiSystem> {
 private:
  // 一格在窗口里怎么画：
  //   kEquip    普通装备（装备页）
  //   kDeco     点装（现金页）
  //   kPetEquip 宠物装备（现金页 petwear，存储上是 GameEquipItem）
  //   kPotion   宠物药剂槽（现金页 pethp / petmp）
  enum class SlotKind : uint8_t { kEquip, kDeco, kPetEquip, kPotion };

  struct SlotView {
    EquipMouseIndex index;
    SlotKind kind;
    // 相对 Equipment.img 子窗口左上角（vector:childwnd_lt = (3,45)）的槽位。
    SDL_FPoint lt;
  };

  // 当前页的槽位表：从 Equipment.img/<page>/slots 的 vector 读出来，
  // 槽名到字段的映射见 kParts（和 maplegd EquipmentWindow.PARTS 一致）。
  static const std::vector<SlotView>& Slots(int page);
  static SDL_FPoint SlotPos(const SlotView& slot);
  static bool IsCashItem(const std::u16string& id);
  static bool PantsBlocked();
  static std::u16string PantsBlockedText();
  static int RingOrdinal(const std::optional<EquipMouseIndex>& index);

  static void RenderBackgrnd();
  static void RenderBackgrnd2();
  static void RenderPage();
  static void RenderBeautyPage();
  static std::u16string BeautySlotName(int index);
  static void EventBeautyAlbum();
  static void EventEffects();
  static void RenderSlot(const SlotView& slot);
  static void RenderItemIcon(const std::u16string& id, SDL_FPoint lt);
  static void RenderIcon(wz::Node* canvas_node, SDL_FPoint lt);
  static void RenderShadow(SDL_FPoint lt);
  static void RenderDisableTexture(SDL_FPoint lt);
  static void RenderWearDisabled(SDL_FPoint lt, const char16_t* page);
  static void RenderPetPotionSlot(int kind, SDL_FPoint lt, EquipMouseIndex i);
  static bool RenderInfo();

  static SDL_FPoint LoadWh();

  static void EventClose();

  static bool EventClickEquip(SDL_Event* event);

  static void EventMotion(SDL_Event* event);
  static bool EventUI(SDL_Event* event);
  static void EventTop();

  static void EventMotionBtAudio(SDL_Event* event);

  static void EventDragStart(SDL_Event* event);
  static void EventDragEnd();
  static void EventDragMove(SDL_Event* event);

  static inline std::optional<SDL_FPoint> drag_;
  static inline uint8_t active_tab_;
  // 美容页悬停的层（0 发型 / 1 脸型 / 2 肤色），-1 为没有。
  static inline int beauty_hover_ = -1;

 public:
  static UIComponents& GetComponent();
  static inline std::optional<EquipMouseIndex> mouse_index_;

  static inline SDL_FPoint pos_;

  static void Open();
  static void Close();
  // 登录界面选择角色后清空上一角色残留的界面状态。
  static void Reset();

  static bool Render();
  static bool Event(SDL_Event* event);

  static bool CursorIn();
  // 光标下的格子是否装着东西（maplegd EquipmentWindow.get_cursor_state 的
  // ITEM_SLOT：悬停已穿戴道具时用“取道具”手型）。
  static bool CursorOverItem();
  static void Toggle();
};

}  // namespace sdlms
