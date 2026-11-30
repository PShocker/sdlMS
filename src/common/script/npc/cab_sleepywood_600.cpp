#include "src/common/script/npc/cab_common.h"
#include "src/common/script/script.h"

namespace sdlms {

// 095 1052016.js：密林（NPC 600）的普通出租车。

static void CabSleepywood(std::any) {
  cab::RegularStart(cab::FindRegularCab(u"cab_sleepywood_600"));
}

[[maybe_unused]] static const bool r = [] {
  auto& fns = Script::fns();
  fns[u"cab_sleepywood_600"] = CabSleepywood;
  return true;
}();

}  // namespace sdlms
