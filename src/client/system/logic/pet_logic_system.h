#pragma once

#include "src/client/game/game_character.h"
#include "src/client/game/game_pet.h"

namespace sdlms {

class PetLogicSystem {
 private:
  static void RunAnimate(GamePet& pet);
  static void RunFollow(GamePet& pet, const GameCharacter& owner, bool is_self);
  // 远端宠物：按服务器转发的移动轨迹段逐帧插值（同人物 RunOthersMv）。
  static void RunOthersMv(GamePet& pet);
  // 本地宠物：把本帧位置/动作变化写成移动轨迹段发给服务器。
  static void RunNetworkSync();
  static void RunPick(GamePet& pet);
  static void RunStateMachine(GamePet& pet, const GameCharacter& owner);
  // 与地形无关的定时部分：列表刷新、寿命到期、饱食度、药剂袋、
  // 随机说话、位置同步（sync_move=false 时不发位置包，商城用）。
  static void RunTimers(bool sync_move);

 public:
  static bool Run();
  // 商城预览台里的一只宠物：和地图 Run() 里"对自己的宠物"那一段完全一致
  // —— RunFollow（跟随物理 / 起跳 / 挂背 / 跟丢拉回 warp）+ RunStateMachine
  // + RunAnimate。只跳过 FindDropTarget / RunPick（商城里没有掉落物）。
  // 用的是 FootholdGameInstance::data_：商城进店时把它换成预览台的假地面。
  static void RunFollowOne(GamePet& pet);
  // 商城里的宠物 tick：只跑 RunTimers()（饥饿/寿命/药剂袋/随机说话），
  // 位置同步在预览台是合成坐标，故意不发。
  static void RunCashShopTick();
  // 商城预览台的"地图边界"（RunFollow 里 Physic 用，以及掉出底边的判定）。
  // 不设的话会用地图的 m_border —— 舞台坐标落在矮地图上会一直触发跟丢拉回。
  static void SetPreviewBorder(std::optional<SDL_FRect> border);
};

}  // namespace sdlms
