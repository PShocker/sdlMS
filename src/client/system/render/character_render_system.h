#pragma once

#include "src/client/game/game_party.h"

#include "src/client/game/game_character.h"

#include <SDL3/SDL_pixels.h>

#include <cstdint>

namespace sdlms {

class CharacterRenderSystem {
 private:
  static bool RenderAfterimage(GameCharacter& g_character);
  static void RenderTomb(GameCharacter& g_character);
  static bool RenderEffectFront(GameCharacter& g_character);
  static bool RenderEffectBack(GameCharacter& g_character);
  static void RenderChair(GameCharacter& g_character);
  static void RenderChair(GameCharacter& g_character, bool front);
  static void RenderMorph(GameCharacter& g_character);

 public:
  static void RenderChatballoon(GameCharacter& g_character);
  // 队伍成员头顶的 GaugeBar2 小血条（095 CUser::DrawPartyHP）
  static void RenderPartyHpBar(GameCharacter& g_character,
                               const GamePartyMember& member);
  // 遍历队伍成员，在所有队友头顶画 GaugeBar2（每帧调用一次）
  static void RenderPartyHpBars();
  static void RenderNametag(GameCharacter& g_character);
  static bool Render(GameCharacter& g_character);
  static bool RenderCharacter(GameCharacter& g_character);
};

}  // namespace sdlms
