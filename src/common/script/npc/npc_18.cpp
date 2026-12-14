#include "src/client/game_instance/npc_game_instance.h"
#include "src/client/game_instance/quest_game_instance.h"
#include "src/client/system/ui/npc_dlg_ui_system.h"
#include "src/client/window/window.h"
#include "src/common/script/script.h"
#include "src/common/wz/wz_resource.h"

namespace sdlms {

// npc_18（Pio，阿默斯特）：参考 Maple.GD 0000018.gd。
// 完成任务 1012 "收集废品" 之前是两页关于阿默斯特/南港的对话，
// 之后改说 String 的 d1。
namespace {

// 两页对话文案在 sdlMS.wz 的 String_cn/String_en.img（npc_18/t0..t1）；
// 首次使用时读取，避免静态初始化早于 WZ 加载。
const std::u16string* Pages() {
  static const std::u16string kPages[] = {
      WzResource::LoadMSString(
          u"npc_18/t0",
          u"这里是地图岛东北部的小镇阿默斯特。\n"
          u"这里有武器店和杂货店；南港那边有港口，停着叫维多利亚号的大船，"
          u"还能找到防具店。"),
      WzResource::LoadMSString(
          u"npc_18/t1",
          u"前几天我向武器店的西德借了一把锤子，结果锤子断了。\n"
          u"我该怎么办才好啊？"),
  };
  return kPages;
}

void State() {
  NpcDlgUiSystem::text_ = Pages()[NpcDlgUiSystem::index_];
  NpcDlgUiSystem::time_ = Window::dt_now_;
}

}  // namespace

static void Npc18(std::any) {
  NpcDlgUiSystem::Close();
  NpcDlgUiSystem::type_ = NpcDlgUiSystem::NpcDlgEnum::kTalk;
  NpcDlgUiSystem::index_ = 0;
  NpcDlgUiSystem::npc_id_ = u"0000018";
  NpcDlgUiSystem::buttons_ = NpcDlgUiSystem::NpcDlgButton::kOk;
  NpcDlgUiSystem::on_ok_ = nullptr;
  NpcDlgUiSystem::on_yes_ = nullptr;
  NpcDlgUiSystem::on_no_ = nullptr;

  if (QuestGameInstance::complete_quests_.contains(u"1012.img")) {
    NpcDlgUiSystem::max_index_ = 0;
    NpcDlgUiSystem::cb_ = nullptr;
    NpcDlgUiSystem::text_ = NpcGameInstance::LoadNpcText(u"0000018", u"d1");
  } else {
    NpcDlgUiSystem::max_index_ = 1;
    NpcDlgUiSystem::cb_ = State;
    State();
  }
  NpcDlgUiSystem::time_ = Window::dt_now_;
  NpcDlgUiSystem::Open();
}

[[maybe_unused]] static const bool r = [] {
  auto& fns = Script::fns();
  fns[u"npc_18"] = Npc18;
  return true;
}();

}  // namespace sdlms
