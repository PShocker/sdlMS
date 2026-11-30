#include "src/common/script/npc/cab_common.h"
#include "src/common/script/script.h"

namespace sdlms {

// 095 1032000.js：废弃都市（NPC 400）的普通出租车，对各城一律 1000。

static void CabKerning(std::any) {
  cab::RegularStart(cab::FindRegularCab(u"cab_kerningcity_400"));
}

[[maybe_unused]] static const bool r = [] {
  auto& fns = Script::fns();
  fns[u"cab_kerningcity_400"] = CabKerning;
  return true;
}();

}  // namespace sdlms
