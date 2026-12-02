#include "src/common/script/portal/portal_common.h"
#include "src/common/script/script.h"

#include <any>

namespace sdlms {

// 095 蚂蚁洞上层通道对门（pt8）：010002000 的 in03 进入 010002071，
// 落在对面回程门 down00 旁（本地 WZ 已核实两图与门名）。
static void EnterAntTunnelTop(std::any) {
  portal::Warp(10002071, u"down00");
}

[[maybe_unused]] static const bool r = [] {
  auto& fns = Script::fns();
  fns[u"pt_10002000_in03"] = EnterAntTunnelTop;
  return true;
}();

}  // namespace sdlms
