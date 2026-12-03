#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/system/ui/npc_dlg_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/script/script.h"

#include <cstdint>
#include <functional>
#include <string>
#include <utility>

namespace sdlms {

namespace {

// 传送/出口 NPC 脚本。
//
// 本地 WZ 无船票道具（Consume.img 中无 4031xxx 票类道具），
// 脚本采用直接扣金币+传送模式（类似出租车 cab 脚本）。
//
// NPC 对照：
//   NPC 322  sell_ticket        弓箭手村码头售票（去 Orbis）
//   NPC 323  get_ticket         弓箭手村码头检票登船
//   NPC 324  goOutWaitingRoom   船上离开（回弓箭手村）
//   NPC 418  the_ticket_gate   Orbis 站检票闸门
//   NPC 419  exit_419           Orbis 站出口
//   NPC 1000 sell_ticket        Orbis 站售票（去 Victoria Island）
//   NPC 1001 getAboard_1001     Orbis 站平台引导
//   NPC 1004 get_ticket         Orbis 站检票登船
//   NPC 1006 goOutWaitingRoom   船上离开（回 Orbis 站）

inline constexpr uint32_t kHenesys = 10001000;
inline constexpr uint32_t kShipInterior = 200000112;
inline constexpr uint32_t kOrbisJetty = 200000111;

inline constexpr uint64_t kOrbisFare = 5000;
inline constexpr uint64_t kVictoriaFare = 5000;

void CloseDialog() { NpcDlgUiSystem::Close(); }

// 通用对话页（单页）。kYesNo 时用 on_yes_/on_no_，kOk 时用 on_ok_。
void ShowScript(const std::u16string& npc_id,
                const std::u16string& text,
                NpcDlgUiSystem::NpcDlgButton btn =
                    NpcDlgUiSystem::NpcDlgButton::kOk,
                std::function<void()> on_ok = CloseDialog,
                std::function<void()> on_yes = nullptr,
                std::function<void()> on_no = nullptr) {
  NpcDlgUiSystem::Close();
  NpcDlgUiSystem::npc_id_ = npc_id;
  NpcDlgUiSystem::type_ = NpcDlgUiSystem::NpcDlgEnum::kScript;
  NpcDlgUiSystem::index_ = 0;
  NpcDlgUiSystem::max_index_ = 0;
  NpcDlgUiSystem::select_ = 0;
  NpcDlgUiSystem::max_select_ = 0;
  NpcDlgUiSystem::buttons_ = btn;
  NpcDlgUiSystem::on_yes_ = std::move(on_yes);
  NpcDlgUiSystem::on_no_ = std::move(on_no);
  NpcDlgUiSystem::on_ok_ = std::move(on_ok);
  NpcDlgUiSystem::cb_ = nullptr;
  NpcDlgUiSystem::time_ = Window::dt_now_;
  NpcDlgUiSystem::text_ = text;
  NpcDlgUiSystem::Open();
}

std::u16string Num(uint64_t v) {
  const auto s = std::to_string(v);
  return {s.begin(), s.end()};
}

// 结算船费并传送（类似 cab::RideCab）。
void RideShip(uint32_t map, uint64_t cost, const std::u16string& npc_id) {
  if (PackageGameInstance::meso_ < cost) {
    ShowScript(npc_id, u"金币好像不够。\n抱歉，没有金币就坐不了船了。",
               NpcDlgUiSystem::NpcDlgButton::kOk);
    return;
  }
  PackageGameInstance::meso_ -= cost;
  NpcDlgUiSystem::Close();
  SceneSystemInstance::EnterPrepare(map, u"sp", 0);
}

// ---------- sell_ticket（售票） ----------

void SellTicket(std::any) {
  // 同名脚本区分 NPC：322=去 Orbis，1000=去 Victoria Island。
  const auto& npc_id = NpcDlgUiSystem::npc_id_;
  const bool to_orbis = (npc_id == u"0000322");
  const uint64_t cost = to_orbis ? kOrbisFare : kVictoriaFare;
  const std::u16string dest = to_orbis ? u"奥比斯车站" : u"维多利亚岛";
  ShowScript(npc_id,
             u"需要购买船票才能乘坐前往" + dest + u"的船。\n"
             u"车费是 " + Num(cost) + u" 金币，要买一张吗？",
             NpcDlgUiSystem::NpcDlgButton::kYesNo, nullptr,
             [npc_id, cost] { RideShip(kShipInterior, cost, npc_id); },
             CloseDialog);
}

// ---------- get_ticket（检票登船） ----------

void GetTicket(std::any) {
  const auto& npc_id = NpcDlgUiSystem::npc_id_;
  const bool from_orbis = (npc_id == u"0000323");
  const std::u16string dest = from_orbis ? u"奥比斯车站" : u"维多利亚岛";
  ShowScript(npc_id,
             u"想乘坐前往" + dest + u"的船，请给我看看船票。\n"
             u"船的容量有限，请尽快登船，船马上就要出发了。",
             NpcDlgUiSystem::NpcDlgButton::kOk,
             [npc_id] { RideShip(kShipInterior, 0, npc_id); });
}

// ---------- goOutWaitingRoom（下船离开） ----------

void GoOutWaitingRoom(std::any) {
  const auto& npc_id = NpcDlgUiSystem::npc_id_;
  const bool from_orbis = (npc_id == u"0000324");
  const uint32_t return_map = from_orbis ? kHenesys : kOrbisJetty;
  const std::u16string return_name = from_orbis ? u"弓箭手村" : u"奥比斯码头";
  ShowScript(npc_id,
             u"旅途中有任何困扰吗？希望您旅途愉快。\n"
             u"想下船返回" + return_name + u"的话，请来和我说话。",
             NpcDlgUiSystem::NpcDlgButton::kYesNo, nullptr,
             [npc_id, return_map] {
               NpcDlgUiSystem::Close();
               SceneSystemInstance::EnterPrepare(return_map, u"sp", 0);
             },
             CloseDialog);
}

// ---------- the_ticket_gate_418（检票闸门） ----------

void TicketGate(std::any) {
  const std::u16string npc_id = u"0000418";
  ShowScript(npc_id,
             u"请出示船票通过检票闸门。\n"
             u"前往奥比斯站台的旅客请通过。",
             NpcDlgUiSystem::NpcDlgButton::kOk,
             [npc_id] {
               NpcDlgUiSystem::Close();
               SceneSystemInstance::EnterPrepare(kOrbisJetty, u"sp", 0);
             });
}

// ---------- exit_419（出口） ----------

void ExitOrbis(std::any) {
  const std::u16string npc_id = u"0000419";
  ShowScript(npc_id, u"你已离开奥比斯车站。",
             NpcDlgUiSystem::NpcDlgButton::kOk,
             [npc_id] {
               NpcDlgUiSystem::Close();
               SceneSystemInstance::EnterPrepare(kHenesys, u"sp", 0);
             });
}

// ---------- getAboard_1001（平台引导） ----------

void GetAboard(std::any) {
  const std::u16string npc_id = u"0001001";

  std::u16string text =
      u"奥比斯车站很大，我带你去站台。\n"
      u"不同目的地对应不同站台，通过我来使用站台吧！";
  // 目的地列表（#L0#...#l 格式，与出租车选项页一致）。
  text += u"\n#L0#前往维多利亚岛#l";

  NpcDlgUiSystem::Close();
  NpcDlgUiSystem::npc_id_ = npc_id;
  NpcDlgUiSystem::type_ = NpcDlgUiSystem::NpcDlgEnum::kSelect;
  NpcDlgUiSystem::index_ = 0;
  NpcDlgUiSystem::max_index_ = 0;
  NpcDlgUiSystem::select_ = 0;
  NpcDlgUiSystem::max_select_ = 0;
  NpcDlgUiSystem::buttons_ = NpcDlgUiSystem::NpcDlgButton::kDefault;
  NpcDlgUiSystem::on_yes_ = nullptr;
  NpcDlgUiSystem::on_no_ = nullptr;
  NpcDlgUiSystem::on_ok_ = nullptr;
  NpcDlgUiSystem::text_ = text;
  NpcDlgUiSystem::time_ = Window::dt_now_;
  NpcDlgUiSystem::cb_ = [npc_id] {
    NpcDlgUiSystem::Close();
    SceneSystemInstance::EnterPrepare(kShipInterior, u"sp", 0);
  };
  NpcDlgUiSystem::Open();
}

}  // namespace

[[maybe_unused]] static const bool r = [] {
  auto& fns = Script::fns();
  fns[u"sell_ticket"] = SellTicket;
  fns[u"get_ticket"] = GetTicket;
  fns[u"goOutWaitingRoom"] = GoOutWaitingRoom;
  fns[u"the_ticket_gate_418"] = TicketGate;
  fns[u"exit_419"] = ExitOrbis;
  fns[u"getAboard_1001"] = GetAboard;
  return true;
}();

}  // namespace sdlms
