#include "src/common/script/npc/cab_common.h"
#include "src/common/script/script.h"

namespace sdlms {

// 095 1012000.js：弓箭手村（NPC 200）的普通出租车。
// 点击司机直接进入目的地选择页，不再先显示开场白。

static void CabHenesys(std::any) {
  cab::RegularSelect(cab::FindRegularCab(u"cab_henesys_200"));
}

[[maybe_unused]] static const bool r = [] {
  auto& fns = Script::fns();
  fns[u"cab_henesys_200"] = CabHenesys;
  return true;
}();

}  // namespace sdlms
