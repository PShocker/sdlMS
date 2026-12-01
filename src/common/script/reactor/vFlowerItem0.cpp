#include "src/common/script/reactor/reactor_common.h"
#include "src/common/script/script.h"

#include <any>
#include <cstdint>

namespace sdlms {

// 095 魔法森林植物（reactor 0000003，action vFlowerItem0；HeavenMS 1012000.js
// "Ellinia Plant"）。
// 参考掉落（reactordrops 表）：2000000(6) / 4000003(6) / 4031150(3, 任务 2067)
// + 金币（50%，20~40）。
// 本地 WZ 已核实缺 4031150，静默排除；金币因 Drop 协议无金币类型暂缺。
// 4000003 是本地任务 10123（需要 10 个）的收集物，095 表里 questid=-1
// 属普通掉落，不加任务门槛。

namespace {

constexpr reactor::ReactorItem kVFlowerItem0Drops[] = {
    {2000000, 6},  // Red Potion
    {4000003, 6},  // 任务 10123 的收集物
};

void VFlowerItem0(std::any data) {
  auto r = std::any_cast<ServerReactorState*>(data);
  reactor::DropReactorItems(*r, kVFlowerItem0Drops);
}

}  // namespace

[[maybe_unused]] static const bool r = [] {
  auto& fns = Script::fns();
  fns[u"vFlowerItem0"] = VFlowerItem0;
  return true;
}();

}  // namespace sdlms
