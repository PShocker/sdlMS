#pragma once

#include "src/client/game/game_input.h"
#include "src/client/game/game_item.h"

#include <SDL3/SDL_events.h>

#include <cstdint>
#include <string>

namespace sdlms {

class TooltipUiSystem {
 private:
  static int LoadEquipWidth(const std::u16string& id);

  static void RenderBackgrnd(float x, float y, float w, float h);
  static void RenderEquipReq(uint32_t req, uint32_t val,
                             const std::u16string& path, float x, float y);
  static void RenderEquipJob(const std::u16string& id, float x, float y);
  static void RenderEquipBottomInc(std::u16string label, std::u16string val,
                                   float x, float& y);

  static void RenderEquipBottom(GameEquipItem& equip, float x, float y);
  static float LoadEquipBottomH(GameEquipItem& equip);

  static void RenderDecoBottom(GameDecoItem& deco, float x, float y);
  static float LoadDecoBottomH(GameDecoItem& deco);

  static void RenderSkillBottom(const std::u16string& id, uint8_t level,
                                float x, float y);
  static float LoadSkillBottomH(const std::u16string& id, uint8_t level);

  // 提示框尺寸, 用于贴边时翻转/夹住位置
  static SDL_FPoint LoadSkillWh(const std::u16string& id, uint8_t level);
  static SDL_FPoint LoadItemWh(const GameItem& item, bool sale = false);
  static SDL_FPoint LoadStrWh(const std::u16string& str);

 public:
  static void RenderDeco(GameDecoItem& deco, float x, float y);
  static void RenderEquip(GameEquipItem& equip, float x, float y);
  // 宠物记录按道具自己的实例号（GameCashItem::serial）取，调用方不用另外传。
  static void RenderItem(GameItem& item, float x, float y, bool sale = false);
  static void RenderInstall(GameInstallItem& ins, float x, float y);
  static void RenderSkill(const std::u16string& id, uint8_t level, float x,
                          float y);
  static void RenderWorldMapInfo(uint32_t id, float x, float y);
  // 小地图 hover 提示：NPC 名字 / 传送门目标地图名共用同一种框
  // （高 29、按文字长度定宽、文字居中于 y=10），框在光标右下 20px 处
  // 并按屏幕夹住。
  static void RenderMinimapName(float x, float y, const std::u16string& name);
  static void RenderInput(const GameInput& input, float x, float y);
  static void RenderStr(const std::u16string& str, float x, float y);
  static bool Event(SDL_Event* event);
};

}  // namespace sdlms
