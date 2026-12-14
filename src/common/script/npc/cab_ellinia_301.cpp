#include "src/common/script/npc/cab_common.h"
#include "src/common/script/script.h"
#include "src/common/wz/wz_resource.h"

namespace sdlms {

// 魔法森林（NPC 301）的普通出租车。095 没有魔法森林车队脚本，
// 票价按其余车队对魔法森林的方向对称补齐（见 cab_common.h 票价表）。
//
// 本地数据里魔法密林站（10002090）没有从城镇进入的传送门，导致天空之城
// 航线整条不可达；这里让出租车额外提供"送到车站"的选项作为补路。

static void CabEllinia(std::any) {
  const std::u16string npc_id = u"0000301";
  NpcDlgUiSystem::Close();
  NpcDlgUiSystem::npc_id_ = npc_id;
  NpcDlgUiSystem::type_ = NpcDlgUiSystem::NpcDlgEnum::kSelect;
  NpcDlgUiSystem::index_ = 0;
  NpcDlgUiSystem::max_index_ = 0;
  NpcDlgUiSystem::select_ = 0;
  NpcDlgUiSystem::max_select_ = 1;
  NpcDlgUiSystem::buttons_ = NpcDlgUiSystem::NpcDlgButton::kDefault;
  NpcDlgUiSystem::on_yes_ = nullptr;
  NpcDlgUiSystem::on_no_ = nullptr;
  NpcDlgUiSystem::on_ok_ = nullptr;
  NpcDlgUiSystem::text_ =
      WzResource::LoadMSString(u"cab_ellinia_301/t0",
                               u"要去哪里？\n"
                               u"#L0#送我去魔法密林站（坐船去天空之城）#l\n"
                               u"#L1#叫车去别的城镇#l");
  NpcDlgUiSystem::time_ = Window::dt_now_;
  NpcDlgUiSystem::cb_ = [] {
    if (NpcDlgUiSystem::LoadSelect() == 0) {
      NpcDlgUiSystem::Close();
      SceneSystemInstance::EnterPrepare(10002090, u"sp", 0);
      return;
    }
    cab::RegularStart(cab::FindRegularCab(u"cab_ellinia_301"));
  };
  NpcDlgUiSystem::Open();
}

[[maybe_unused]] static const bool r = [] {
  auto& fns = Script::fns();
  fns[u"cab_ellinia_301"] = CabEllinia;
  return true;
}();

}  // namespace sdlms
