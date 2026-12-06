#include "src/client/system/ui/npc_dlg_ui_system.h"
#include "src/client/window/window.h"
#include "src/common/script/script.h"

namespace sdlms {

// npc_19（Rain，阿默斯特）：参考 Maple.GD 0000019.gd，三页介绍
// 阿默斯特、南港和维多利亚岛/佩里昂。
namespace {

const char16_t* const kPages[] = {
    u"这里是地图岛东北部的小镇阿默斯特。\n"
    u"地图岛是新手冒险家待的地方，周围只有弱小的怪物，真是太好了。",
    u"想变强的话，就去南港吧。那里有港口，可以坐上巨大的维多利亚号，"
    u"前往维多利亚岛——那座岛比这个小地方大得多。",
    u"在维多利亚岛可以转职。有个地方叫……佩里昂？那是战士们住的荒凉高地。\n"
    u"不知道是个什么样的地方呢？",
};

void State() {
  NpcDlgUiSystem::text_ = kPages[NpcDlgUiSystem::index_];
  NpcDlgUiSystem::time_ = Window::dt_now_;
}

}  // namespace

static void Npc19(std::any) {
  NpcDlgUiSystem::Close();
  NpcDlgUiSystem::type_ = NpcDlgUiSystem::NpcDlgEnum::kTalk;
  NpcDlgUiSystem::index_ = 0;
  NpcDlgUiSystem::max_index_ = 2;
  NpcDlgUiSystem::npc_id_ = u"0000019";
  NpcDlgUiSystem::buttons_ = NpcDlgUiSystem::NpcDlgButton::kOk;
  NpcDlgUiSystem::on_ok_ = nullptr;
  NpcDlgUiSystem::on_yes_ = nullptr;
  NpcDlgUiSystem::on_no_ = nullptr;
  NpcDlgUiSystem::cb_ = State;
  State();
  NpcDlgUiSystem::Open();
}

[[maybe_unused]] static const bool r = [] {
  auto& fns = Script::fns();
  fns[u"npc_19"] = Npc19;
  return true;
}();

}  // namespace sdlms
