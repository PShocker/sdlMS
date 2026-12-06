#include "src/common/script/script.h"
#include "src/server/server_main.h"
#include "src/server/server_system/server_party_quest_system.h"

#include <any>

namespace sdlms {

// 095 KPQ 的"下一阶段"传送门脚本（Map.wz portal 的 script 字段）。
// 当前阶段怪物清空才会放行，推进由服务端统一处理（含超时/通关）。
static void PqNextStage(std::any) {
  ServerPartyQuestSystem::NextStage(ServerMain::local_addr_);
}

[[maybe_unused]] static const bool r = [] {
  auto& fns = Script::fns();
  fns[u"PQ_01_nextstage_portal"] = PqNextStage;
  return true;
}();

}  // namespace sdlms
