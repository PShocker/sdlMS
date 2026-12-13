#pragma once

#include "src/client/game/game_item_buff.h"
#include "src/client/game/game_skill.h"

#include <SDL3/SDL_events.h>

#include <cstdint>

namespace sdlms {

class BuffUiSystem {
 private:
  static void RenderUi();
  static void RenderUi(GameSkill& sk, float x, float y);
  static void RenderUi(GameItemBuff& gb, float x, float y);
  static void EventMotion(SDL_Event* event);

 public:
  // 冷却遮罩与剩余时间（maplegd buff_tray.gd / key_slot.gd 同一套贴图）：
  // 快捷栏的道具冷却也复用这两个，保证和 buff 栏看起来一致。
  // left/length 都是毫秒；(x, y) 是 32x32 图标格左上角。
  // quick_slot=true 按“已过去比例”画（扇形缩小），false 按剩余比例（buff 栏）。
  static void RenderCoolTime(int64_t left, int64_t length, float x, float y,
                             bool quick_slot = false);
  // quick_slot=true 时整分钟右对齐到槽右上角 (31, 1)（maplegd KeySlot 的位置），
  // 否则跟 buff 栏一样贴在图标格左下角（ItemNo 的 (0, 20)）。
  static void RenderLeftTime(int64_t left, float x, float y,
                             bool quick_slot = false);

  static bool RenderUiInfo();
  static bool Render();
  static bool Event(SDL_Event* event);
};

}  // namespace sdlms
