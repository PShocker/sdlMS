#include "src/common/script/npc/cab_common.h"
#include "src/common/script/script.h"

namespace sdlms {

// 魔法森林（NPC 301）的普通出租车。095 没有魔法森林车队脚本，
// 票价按其余车队对魔法森林的方向对称补齐（见 cab_common.h 票价表）。

static void CabEllinia(std::any) {
  cab::RegularStart(cab::FindRegularCab(u"cab_ellinia_301"));
}

[[maybe_unused]] static const bool r = [] {
  auto& fns = Script::fns();
  fns[u"cab_ellinia_301"] = CabEllinia;
  return true;
}();

}  // namespace sdlms
