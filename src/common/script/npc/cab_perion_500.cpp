#include "src/common/script/npc/cab_common.h"
#include "src/common/script/script.h"

namespace sdlms {

// 095 1022001.js：勇士部落（NPC 500）的普通出租车。

static void CabPerion(std::any) {
  cab::RegularStart(cab::FindRegularCab(u"cab_perion_500"));
}

[[maybe_unused]] static const bool r = [] {
  auto& fns = Script::fns();
  fns[u"cab_perion_500"] = CabPerion;
  return true;
}();

}  // namespace sdlms
