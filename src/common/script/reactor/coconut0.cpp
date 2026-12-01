#include "src/common/script/reactor/reactor_common.h"
#include "src/common/script/script.h"

#include <any>
#include <cstdint>

namespace sdlms {

// 095 弗洛丽娜海滩椰子（reactor 0000005，action coconut0；HeavenMS
// 1102000.js "Florina Beach Coconut"）。
// 参考掉落（reactordrops 表）：4000136（Coconut，chance 1 必掉）。

namespace {

constexpr reactor::ReactorItem kCoconut0Drops[] = {
    {4000136, 1},  // 椰子
};

void Coconut0(std::any data) {
  auto r = std::any_cast<ServerReactorState*>(data);
  reactor::DropReactorItems(*r, kCoconut0Drops);
}

}  // namespace

[[maybe_unused]] static const bool r = [] {
  auto& fns = Script::fns();
  fns[u"coconut0"] = Coconut0;
  return true;
}();

}  // namespace sdlms
