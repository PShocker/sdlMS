#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/ship_ride_game_instance.h"
#include "src/client/system/ui/npc_dlg_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/script/script.h"
#include "src/common/wz/wz_resource.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>

namespace sdlms {

namespace {

// 天空之城（Orbis）航线脚本。
//
// 本地数据里相关地图都存在（8 位地图 id）：
//   10002090  魔法密林站（Ellinia Station）    NPC 322 售票 / 323 检票
//   20000010  天空之城售票处                 NPC 1000 售票 / 1001 站台引导
//   20000012  天空之城站                     NPC 1004 检票
//   20000013  起飞前站台                     NPC 1006 出口
//   20000000  天空之城
// 船内地图（20000022/20000023）没有定时航行系统，因此这里把"买票/检票"
// 简化为直接到达对岸车站（票价 5000），而不是让玩家卡在空的船舱里。

inline constexpr uint32_t kElliniaStation = 10002090;
inline constexpr uint32_t kOrbisTicketBooth = 20000010;
inline constexpr uint32_t kOrbisStation = 20000012;
inline constexpr uint32_t kOrbisBeforeTakeoff = 20000013;
inline constexpr uint32_t kOrbisTown = 20000000;
// 艾尔纳斯（雪原城镇）：三转教官所在城镇。
inline constexpr uint32_t kElNath = 20001000;

// 废弃都市（Kerning City）地铁：售票亭 010003060 里 417 Jake 卖票、418 是
// 检票闸门；票是 3 线工地 B1/B2/B3 的入场券，对应 010003100 / 010003103 /
// 010003106，工地里的出口 NPC 是 419。
inline constexpr uint32_t kSubwayBooth = 10003060;
inline constexpr uint32_t kSubwayB1 = 10003100;
inline constexpr uint32_t kSubwayB2 = 10003103;
inline constexpr uint32_t kSubwayB3 = 10003106;

// 船内地图（航行途中）与航行秒数。
inline constexpr uint32_t kShipToOrbis = 20000022;
inline constexpr uint32_t kShipToEllinia = 20000023;
inline constexpr int kRideSeconds = 30;

inline constexpr uint64_t kOrbisFare = 5000;

void CloseDialog() { NpcDlgUiSystem::Close(); }

// 通用对话页（单页）。kYesNo 时用 on_yes_/on_no_，kOk 时用 on_ok_。
void ShowScript(const std::u16string& npc_id, const std::u16string& text,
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

// 从背包里扣 count 个（跨分页），与 npc_misc.cpp 的 TakeItemCount 同一写法。
// 调用前用 PackageGameInstance::LoadItemNum 校验过数量。
void TakeItemCount(const char16_t* id, uint32_t count) {
  const std::u16string key(id);
  uint32_t left = count;
  for (auto& tab : PackageGameInstance::data_) {
    for (auto it = tab.begin(); it != tab.end(); ++it) {
      if ((*it)->id != key) {
        continue;
      }
      const uint32_t have = ItemGameInstance::LoadItemNum(*it);
      const uint32_t take = std::min(have, left);
      ItemGameInstance::DecItemNum(*it, static_cast<int>(take));
      left -= take;
      if (left == 0) {
        return;
      }
    }
  }
}

// 目标地图是否存在（防止进入空场景）。
bool MapExists(uint32_t map_id) {
  std::string id = std::to_string(map_id);
  while (id.size() < 9) {
    id.insert(id.begin(), '0');
  }
  const std::string path =
      "Map/Map" + std::to_string(map_id / 100000000) + "/" + id + ".img";
  const std::u16string p(path.begin(), path.end());
  return WzResource::map_ != nullptr && WzResource::map_->find(p) != nullptr;
}

// 传送到目标地图；地图缺失时给出提示而不是进入空场景。
void WarpOrNotice(uint32_t map, const std::u16string& npc_id) {
  if (!MapExists(map)) {
    ShowScript(
        npc_id,
        WzResource::LoadMSString(u"transport/t0",
                                 u"这条航线还没有开放。\n抱歉，请改天再来吧。"),
        NpcDlgUiSystem::NpcDlgButton::kOk);
    return;
  }
  NpcDlgUiSystem::Close();
  SceneSystemInstance::EnterPrepare(map, u"sp", 0);
}

// 结算船费并登船（进入船内地图开始航行）。
void RideShip(uint32_t ship_map, uint32_t dest_map, uint64_t cost,
              const std::u16string& npc_id) {
  if (!MapExists(ship_map) || !MapExists(dest_map)) {
    ShowScript(
        npc_id,
        WzResource::LoadMSString(u"transport/t1",
                                 u"这条航线还没有开放。\n抱歉，请改天再来吧。"),
        NpcDlgUiSystem::NpcDlgButton::kOk);
    return;
  }
  if (PackageGameInstance::meso_ < cost) {
    ShowScript(
        npc_id,
        WzResource::LoadMSString(
            u"transport/t2", u"金币好像不够。\n抱歉，没有金币就坐不了船了。"),
        NpcDlgUiSystem::NpcDlgButton::kOk);
    return;
  }
  PackageGameInstance::meso_ -= cost;
  NpcDlgUiSystem::Close();
  ShipRideGameInstance::Board(ship_map, dest_map, kRideSeconds);
}

// ---------- sell_ticket（售票） ----------
// 322 在魔法密林站（去天空之城）；1000 在天空之城售票处（去魔法密林）。
void SellTicket(std::any) {
  const auto& npc_id = NpcDlgUiSystem::npc_id_;
  const bool to_orbis = (npc_id == u"0000322" || npc_id == u"0000323");
  const uint64_t cost = kOrbisFare;
  const std::u16string dest =
      to_orbis ? WzResource::LoadMSString(u"transport/t3", u"天空之城")
               : WzResource::LoadMSString(u"transport/t4", u"魔法密林");
  ShowScript(
      npc_id,
      WzResource::LoadMSString(u"transport/t5", u"需要购买船票才能乘坐前往") +
          dest +
          WzResource::LoadMSString(u"transport/t6",
                                   u"的船。\n"
                                   u"船票是 ") +
          Num(cost) +
          WzResource::LoadMSString(u"transport/t7", u" 金币，要买一张吗？"),
      NpcDlgUiSystem::NpcDlgButton::kYesNo, nullptr,
      [npc_id, cost, to_orbis] {
        RideShip(to_orbis ? kShipToOrbis : kShipToEllinia,
                 to_orbis ? kOrbisStation : kElliniaStation, cost, npc_id);
      },
      CloseDialog);
}

// ---------- get_ticket（检票登船） ----------
void GetTicket(std::any) {
  const auto& npc_id = NpcDlgUiSystem::npc_id_;
  const bool from_ellinia = (npc_id == u"0000323");
  const std::u16string dest =
      from_ellinia ? WzResource::LoadMSString(u"transport/t8", u"天空之城")
                   : WzResource::LoadMSString(u"transport/t9", u"魔法密林");
  ShowScript(npc_id,
             WzResource::LoadMSString(u"transport/t10", u"想乘坐前往") + dest +
                 WzResource::LoadMSString(
                     u"transport/t11",
                     u"的船，请给我看看船票。\n"
                     u"船的容量有限，请尽快登船，船马上就要出发了。"),
             NpcDlgUiSystem::NpcDlgButton::kOk, [npc_id, from_ellinia] {
               RideShip(from_ellinia ? kShipToOrbis : kShipToEllinia,
                        from_ellinia ? kOrbisStation : kElliniaStation, 0,
                        npc_id);
             });
}

// ---------- goOutWaitingRoom（离开候船室/下船） ----------
// 324 在魔法密林码头，1006 在天空之城起飞前站台。
void GoOutWaitingRoom(std::any) {
  const auto& npc_id = NpcDlgUiSystem::npc_id_;
  const bool at_ellinia = (npc_id == u"0000324");
  const uint32_t return_map = at_ellinia ? kElliniaStation : kOrbisStation;
  const std::u16string return_name =
      at_ellinia ? WzResource::LoadMSString(u"transport/t12", u"魔法密林站")
                 : WzResource::LoadMSString(u"transport/t13", u"天空之城站");
  ShowScript(
      npc_id,
      WzResource::LoadMSString(u"transport/t14",
                               u"旅途中有任何困扰吗？希望您旅途愉快。\n"
                               u"想离开的话，请来和我说话，我会送你回") +
          return_name + WzResource::LoadMSString(u"transport/t15", u"。"),
      NpcDlgUiSystem::NpcDlgButton::kYesNo, nullptr,
      [npc_id, return_map] { WarpOrNotice(return_map, npc_id); }, CloseDialog);
}

// ---------- the_ticket_gate_418（废弃都市地铁检票闸门） ----------
// 418 站在 010003060「地铁售票亭」里，隔壁就是 417 Jake。他把 3 线工地的票
// 插进这道闸门才能进去，所以这里按手上的票放进对应的工地：
//   04031038 B3(40 级) → 010003106
//   04031037 B2(30 级) → 010003103
//   04031036 B1(20 级) → 010003100
// 参考 Maple.GD 0000418.gd：票要被闸机收走（take_item）才放行，
// 所以确认通过时先扣票再传送；目标地图不存在时只提示、不扣票。
// 没票就提示先去找 417 买票。
void TicketGate(std::any) {
  const std::u16string npc_id = u"0000418";
  struct Gate {
    const char16_t* item;
    uint32_t map;
    const char16_t* name;
  };
  static const Gate kGates[] = {
      {u"04031038", kSubwayB3, u"B3"},
      {u"04031037", kSubwayB2, u"B2"},
      {u"04031036", kSubwayB1, u"B1"},
  };
  for (const auto& gate : kGates) {
    if (PackageGameInstance::LoadItemNum(gate.item) == 0) {
      continue;
    }
    ShowScript(
        npc_id,
        WzResource::LoadMSString(u"transport/t16", u"确认到#b") +
            std::u16string(gate.name) +
            WzResource::LoadMSString(
                u"transport/t17", u" 施工工地#k的车票。\n闸门打开了，请通过。"),
        NpcDlgUiSystem::NpcDlgButton::kOk,
        [item = gate.item, map = gate.map] {
          if (!MapExists(map)) {
            WarpOrNotice(map, u"0000418");  // 会提示「这条航线还没有开放」
            return;
          }
          TakeItemCount(item, 1);
          WarpOrNotice(map, u"0000418");
        });
    return;
  }
  ShowScript(npc_id,
             WzResource::LoadMSString(u"transport/t18",
                                      u"没有车票是过不去的。\n"
                                      u"先去右边的#b#p417##k那里买一张吧。"),
             NpcDlgUiSystem::NpcDlgButton::kOk);
}

// ---------- exit_419（工地出口） ----------
// 419 在 3 线工地 B1/B2/B3（0100031xx）里，负责把人送回地铁售票亭。
void ExitSubway(std::any) {
  const std::u16string npc_id = u"0000419";
  ShowScript(
      npc_id,
      WzResource::LoadMSString(u"transport/t19", u"要回到地铁售票亭吗？"),
      NpcDlgUiSystem::NpcDlgButton::kOk,
      [npc_id] { WarpOrNotice(kSubwayBooth, npc_id); });
}

// ---------- getAboard_1001（站台引导） ----------
// 本地数据缺少"天空之城 → 艾尔纳斯"的常规传送门，这里在站台引导里加一个
// 前往艾尔纳斯的选项，保证三转教官可达。
void GetAboard(std::any) {
  const std::u16string npc_id = u"0001001";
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
      WzResource::LoadMSString(u"transport/t20",
                               u"天空之城站很大，我带你去站台。\n"
                               u"#L0#前往魔法密林站台（去魔法密林）#l\n"
                               u"#L1#前往艾尔纳斯（雪原城镇）#l");
  NpcDlgUiSystem::time_ = Window::dt_now_;
  NpcDlgUiSystem::cb_ = [npc_id] {
    if (NpcDlgUiSystem::LoadSelect() == 0) {
      WarpOrNotice(kOrbisBeforeTakeoff, npc_id);
      return;
    }
    WarpOrNotice(kElNath, npc_id);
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
  fns[u"exit_419"] = ExitSubway;
  fns[u"getAboard_1001"] = GetAboard;
  return true;
}();

}  // namespace sdlms
