#pragma once

#include <string>
#include <vector>

namespace sdlms {

class CharacterChooseSystemInstance {
 public:
  // 读档并铺好选角页的数据。返回 false = 这个账号的存档读不出来/版本不兼容，
  // 调用方必须提示并拒掉这次登录（这时 save_ 里没有可写账号，进不了游戏）。
  static bool EnterPrepare(const std::string& login);

  static void Enter();
  static void Enter(const std::string& login);
};

}  // namespace sdlms
