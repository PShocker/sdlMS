#pragma once

#include <SDL3/SDL_events.h>

namespace sdlms {

// 皇家美容院（VIP 理发券 / 整容券）：素材 UI/RoyalSalon.img。
//
// 窗口 593x600，顶部 脸型 / 发型 页签、名称/ID 搜索、5x4 造型预览格、
// 翻页、应用按钮和确认框都由 RoyalSalon.img 的 Config 与 Txt 驱动。
// 从美容 NPC 的券选择页进入；窗口只展示该 NPC 对应的一类（理发 NPC 只出
// 发型，整容 NPC 只出脸型），不能切换到另一类。普通（Mystery）券仍走
// 原来的随机造型流程。
class RoyalSalonUiSystem {
 public:
  static bool IsOpen();
  static void Open(bool hair_tab);
  static void Close();

  static bool Render();
  static bool Event(SDL_Event* event);
  static bool CursorIn();
};

}  // namespace sdlms
