#include "src/common/script/portal/portal_common.h"
#include "src/common/script/script.h"

#include <any>

namespace sdlms {

// 095 蚂蚁洞上层通道对门（pt8）：010002071 的 down00 下行回
// 010002000，落在对面入口门 in03 旁（本地 WZ 已核实两图与门名）。
static void LeaveAntTunnelTop(std::any) {
  portal::Warp(10002000, u"in03");
}

[[maybe_unused]] static const bool r = [] {
  auto& fns = Script::fns();
  fns[u"pt_10002071_down"] = LeaveAntTunnelTop;
  return true;
}();

}  // namespace sdlms
