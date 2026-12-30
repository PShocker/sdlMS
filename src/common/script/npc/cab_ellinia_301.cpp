#include "src/common/script/npc/cab_common.h"
#include "src/common/script/script.h"

namespace sdlms {

// 魔法密林（NPC 301）的普通出租车，与其它城镇一样：
// 点击司机直接进入目的地选择页，不再先询问“送到车站 / 叫车去别的城镇”。
// 目的地与票价仍来自 cab_common.h 的 cab_ellinia_301 表。

static void CabEllinia(std::any) {
  cab::RegularSelect(cab::FindRegularCab(u"cab_ellinia_301"));
}

[[maybe_unused]] static const bool r = [] {
  auto& fns = Script::fns();
  fns[u"cab_ellinia_301"] = CabEllinia;
  return true;
}();

}  // namespace sdlms
