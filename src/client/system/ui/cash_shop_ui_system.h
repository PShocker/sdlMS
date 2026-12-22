#pragma once

#include <SDL3/SDL_events.h>

namespace sdlms {

struct GameSaveData;

class CashShopUiSystem {
 private:
  static void RenderBackgrnd();
  static void RenderAvatar();

 public:
  // 试穿角色的逻辑：在试穿窗口的草地上左右走动。
  static bool Run();
  static bool Render();
  static bool Event(SDL_Event* event);

  // 作为覆盖层挂到当前地图的系统上，ESC 关闭并恢复地图现场。
  static void Open();
  static void Close();
  static void Toggle();
  // 商城是否真的在运行（按系统列表判断，不看 g_cash_shop_visible：
  // 服务器掉线踢回登录页时那个标记会残留，见 Toggle 的注释）。
  static bool IsOpen();
  // 商城开着（正在试穿）时被要求按"真实外观"处理（存盘 / 退出进程）：把试用
  // 的点装和装备还原回进店前，self.page 也从预览台的 0 还原。没开商城时空操作。
  static void RestoreTrialLook();

  // 现金仓库（Cash Locker）是账号级存档数据：读档后载入，存盘前写回。
  static void LoadCashLocker(const GameSaveData& save);
  static void SaveCashLocker(GameSaveData& save);
};

}  // namespace sdlms
