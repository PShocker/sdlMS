#pragma once

#include "src/client/system/ui/component/ui_component.h"
#include "src/client/game/game_character.h"
#include "src/client/game/game_item.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace sdlms {

class CharacterInfoUiSystem : public UiComponentHost<CharacterInfoUiSystem> {
  friend class WindowPositionMemory;
 private:
  static void RenderBackgrnd();
  static void RenderCharacter();
  static void RenderText();
  static void RenderItems();
  static bool RenderItemsInfo();
  // PetInfo 页（CharacterInfo.img/PetInfo）：贴在窗口内 (8,7) 的详情面板。
  static void RenderPetInfo();

  static SDL_FPoint LoadWh();
  static void EventTop();
  static void EventDragStart(SDL_Event* event);
  static void EventDragEnd();
  static void EventDragMove(SDL_Event* event);


  static void EventButtonParty();
  static void EventButtonTrade();
  static void EventButtonToggleitem();
  static void EventButtonToggleitemHide();
  static void EventButtonCitizenship();
  static void EventButtonUpFame();
  static void EventButtonDowmFame();
  static void EventButtonShowPet();
  static void EventButtonHidePet();
  static void EventClose();

  static void EventMotionBtAudio(SDL_Event* event);
  static void EventMotion(SDL_Event* event);

  static bool EventUI(SDL_Event* event);

  static void EventWheel(SDL_Event* event);



  static bool Run();

  static inline std::optional<SDL_FPoint> drag_;

  static inline bool item_;
  static inline uint8_t item_page_;
  static inline std::optional<std::variant<GameEquipItem, GameDecoItem>>
      item_info_;

  static inline bool pet_;


 public:
  static UIComponents& GetComponent();
  // 正在查看的玩家 client_id（自己为 0）；用于 TRADE 按钮发起交易
  static inline uint64_t client_id_ = 0;
  static inline GameCharacter character_;

  static inline SDL_FPoint pos_;

  static bool CursorIn();

  static void Toggle();

  static void Open();
  static void Close();
  static bool Render();
  static bool Event(SDL_Event* event);
};

}  // namespace sdlms
