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
  // 影分身（4111001）：用 Skill/411.img/skill/4111001/special 里的分身素材，
  // 按角色当前动作/帧同步绘制。
  static void RenderShadowPartner(const GameCharacter& g_character);
  static bool Render(GameCharacter& g_character);
  static bool RenderCharacter(GameCharacter& g_character);
  // 商城试穿效果道具（501xxxx）时的环绕特效：和角色身上"已启用"的效果道具
  // 同一套画法（Item/Cash/0501.img/<id>/effect/default），只是这里画的是
  // 指定的那一件（还没启用）。0 = 不画。
  static void RenderEffectItemPreview(GameCharacter& g_character,
                                      uint32_t item_id);
};

}  // namespace sdlms
