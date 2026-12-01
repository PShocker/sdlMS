#include "src/common/script/reactor/reactor_common.h"
#include "src/common/script/script.h"

#include <any>
#include <cstdint>

namespace sdlms {

// 095 枫之岛木箱（reactor 0000001，action q90008；HeavenMS 2001.js）。
// 参考掉落（reactordrops 表，chance = 1/N 概率）：
//   2010009(2) / 2010000(4) / 2000000(4) / 2000001(7) / 2000002(10) /
//   2000003(15) + 金币（50%，8~15）+ 任务物品 4031161/4031162（任务 1008）。
// 本地 WZ 已核实缺 2010009、4031161、4031162，静默排除；
// 金币掉落因 Drop 协议无金币类型暂缺。
// 地图 000001010 的箱子额外掉任务 1012 的两封信（任务进行中且未集齐才掉）。

namespace {

constexpr reactor::ReactorItem kQ90008Drops[] = {
    {2010000, 4},   // Roger's Apple
    {2000000, 4},   // Red Potion
    {2000001, 7},   // Orange Potion
    {2000002, 10},  // White Potion
    {2000003, 15},  // Blue Potion
};

void Q90008(std::any data) {
  auto r = std::any_cast<ServerReactorState*>(data);
  reactor::DropReactorItems(*r, kQ90008Drops);
  // 地图 000001010：任务 1012（Check/1 需 4031003×3 + 4031004×3）的信件。
  if (ServerReactorSystem::map_id_ == 1010) {
    constexpr uint32_t kQuestLetters[] = {4031003, 4031004};
    reactor::DropQuestItems(*r, u"1012.img", kQuestLetters);
  }
}

}  // namespace

[[maybe_unused]] static const bool r = [] {
  auto& fns = Script::fns();
  fns[u"q90008"] = Q90008;
  return true;
}();

}  // namespace sdlms
