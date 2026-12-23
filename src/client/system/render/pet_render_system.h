#pragma once

#include "src/client/game/game_pet.h"

namespace sdlms {

class PetRenderSystem {
 public:
  // 按页绘制这一页的宠物：hanging=false 画在角色之前（在主人身后），
  // hanging=true 画在角色之后。主人在绳子/梯子上时，宠物挂在背上
  // （pet.hang_back），固定走 hanging=true 这一趟（先人物、后宠物）。
  static bool Render(uint8_t page, bool hanging);

  // 宠物说话气泡：在地图最后和角色气泡同一趟末尾画，避免被人物遮挡。
  static void RenderChatballoons();
  static void RenderChatballoon(GamePet& pet);

  // 095 CPet::OnNameChanged -> CLife::MakeNameTag：宠物脚下的名字。
  // 模板 info/nameTag 有值时用 UI/NameTag.img 里对应配色的名签，否则用普通黑底。
  static void RenderNametag(const GamePet& pet);
};

}  // namespace sdlms
