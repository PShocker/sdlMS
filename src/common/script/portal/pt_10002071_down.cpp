#include "src/common/script/portal/portal_common.h"
#include "src/common/script/script.h"

#include <any>

namespace sdlms {

// 北部森林树洞通道（010002071）底部的洞穴入口（pt8）：进入遗忘的入口 III
// （010006060），落在 east00 旁。maplegd pt_10002071_down.gd 同款：
// 010006060 的 east00 反向指回本图的 down00。
static void EnterForgottenEntrance3(std::any) {
  portal::Warp(10006060, u"east00");
}

[[maybe_unused]] static const bool r = [] {
  auto& fns = Script::fns();
  fns[u"pt_10002071_down"] = EnterForgottenEntrance3;
  return true;
}();

}  // namespace sdlms
