#include "src/common/script/portal/portal_common.h"
#include "src/common/script/script.h"
#include "src/client/game_instance/random_game_instance.h"

#include <any>
#include <random>

namespace sdlms {

// 095 HPQ（月妙任务）岔路：090040101/102/103 的 ch00~ch15 门共用
// rand_ola 脚本，随机传送到三张岔路图之一（本地 WZ 已核实三图都在；
// 入口图 090040100 本地不存在，不影响岔路互传）。
static void RandOla(std::any) {
  static constexpr uint32_t kMaps[] = {90040101, 90040102, 90040103};
  std::uniform_int_distribution<size_t> dist(0, std::size(kMaps) - 1);
  const uint32_t map = kMaps[dist(RandomGameInstance::gen_)];
  portal::Warp(map, u"sp");
}

[[maybe_unused]] static const bool r = [] {
  auto& fns = Script::fns();
  fns[u"rand_ola"] = RandOla;
  return true;
}();

}  // namespace sdlms
