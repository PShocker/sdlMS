#include "src/common/script/reactor/reactor_common.h"
#include "src/common/script/script.h"

#include <any>
#include <cstdint>

namespace sdlms {

// 095 弗洛丽娜海滩椰子（reactor 0000006，action coconut1；HeavenMS
// 1102001.js "Florina Beach Coconut"）。
// 参考掉落（reactordrops 表）：4000136（Coconut，chance 1 必掉）。

namespace {

constexpr reactor::ReactorItem kCoconut1Drops[] = {
    {4000136, 1},  // 椰子
};

void Coconut1(std::any data) {
  auto r = std::any_cast<ServerReactorState*>(data);
  reactor::DropReactorItems(*r, kCoconut1Drops);
}

}  // namespace

[[maybe_unused]] static const bool r = [] {
  auto& fns = Script::fns();
  fns[u"coconut1"] = Coconut1;
  return true;
}();

}  // namespace sdlms
