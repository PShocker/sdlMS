#pragma once

#include "src/client/system/ui/component/ui_component.h"
#include "src/client/game/game_item.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>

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
  // 宠物装备槽（095 CPet::GetItemSlot：宠物装备挂在角色身上）
  kPetEquip,
  // 宠物药剂槽（maplegd EquipmentWindow：pethp / petmp）
  kPetHpPotion,
  kPetMpPotion,
};

class EquipUiSystem : public UiComponentHost<EquipUiSystem> {
 private:
  static void RenderBackgrnd();
  static void RenderBackgrnd2();
  static void RenderEquip();
  static void RenderDeco();
  static void RenderDisableTexture(SDL_FPoint slot);
  // 穿着但当前不生效的装备的红罩（maplegd 的 unusable_ids / WearDisabled）。
  // page 是 Equipment.img 下的页名（"equip" / "cash"）。
  static void RenderWearDisabledTexture(SDL_FPoint slot,
                                        const char16_t* page = u"equip");
  // 宠物药剂槽（kind：0 = HP 药、1 = MP 药）：图标 + 消耗栏总数，
  // 宠物不在场或没有对应技能位时盖红罩。
  static void RenderPetPotionSlot(int kind, SDL_FPoint slot, EquipMouseIndex i);
  static void RenderEquipTexture(std::optional<GameEquipItem>& equip,
                                 SDL_FPoint slot, EquipMouseIndex i);
  static void RenderDecoTexture(std::optional<GameDecoItem>& deco,
                                SDL_FPoint slot, EquipMouseIndex i);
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


 public:
  static UIComponents& GetComponent();
  static inline std::optional<EquipMouseIndex> mouse_index_;

  static inline SDL_FPoint pos_;

  static void Open();
  static void Close();

  static bool Render();
  static bool Event(SDL_Event* event);

  static bool CursorIn();
  static void Toggle();
};

}  // namespace sdlms
