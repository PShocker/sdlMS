#pragma once

#include "src/client/game/game_party.h"

#include "src/client/game/game_character.h"

#include <SDL3/SDL_pixels.h>

#include <cstdint>

namespace sdlms {

class CharacterRenderSystem {
 private:
  // 角色本体（部位、脸、饰品；extras 时连同效果道具层和穿戴道具特效）。
  static bool RenderCharacterBody(GameCharacter& g_character, bool extras);
  // 残影效果道具（Item/Cash/0501.img/<id>/effect/spectrum）的采样与绘制。
  static void UpdateEffectItemSpectrum(GameCharacter& g_character);
  static void UpdateEffectItemSpectrumState(GameCharacter& g_character,
                                            bool preview, uint32_t item_id);
  static void RenderEffectItemSpectrumGhosts(bool preview,
                                             uint64_t character_id = 0);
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
  // 若 g_character 是当前地图中的队友，就在它的名字牌之后画它的头顶血条。
  static void RenderPartyHpBarFor(GameCharacter& g_character);
  static void RenderNametag(GameCharacter& g_character);
  // 影分身（4111001）：用 Skill/411.img/skill/4111001/special 里的分身素材，
  // 按角色当前动作/帧同步绘制。
  static void RenderShadowPartner(const GameCharacter& g_character);
  static bool Render(GameCharacter& g_character);
  static bool RenderCharacter(GameCharacter& g_character);
  // 商城试穿效果道具（501xxxx）：普通效果画 effect/default，spectrum 残影
  // 用试穿小人自身生成快照并画在人物身后。item_id = 0 时清掉预览状态。
  static void RenderEffectItemPreview(GameCharacter& g_character,
                                      uint32_t item_id);
};

}  // namespace sdlms
