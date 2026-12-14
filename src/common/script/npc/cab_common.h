#pragma once

#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/system/ui/minimap_ui_system.h"
#include "src/client/system/ui/npc_dlg_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/wz/wz_resource.h"

#include <cstdint>
#include <functional>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>

// 095 出租车（cab）系列的共享实现，全部脚本由 Npc.wz info/script 数据引用：
//   NPC 104（立方港）/ NPC 302（魔法森林）→ cab_ant_104  VIP
//   出租车，直达蚂蚁洞公园 NPC 200（弓箭手村）  → cab_henesys_200 普通出租车
//   NPC 301（魔法森林）  → cab_ellinia_301     普通出租车
//   NPC 400（废弃都市）  → cab_kerningcity_400 普通出租车
//   NPC 500（勇士部落）  → cab_perion_500      普通出租车
//   NPC 600（密林）      → cab_sleepywood_600  普通出租车
// NPC 601（cab_antout_601，蚂蚁洞回程 VIP 出租车）在本 WZ 的任何地图 life
// 里都没有 摆放，按“缺数据静默降级”先不注册，摆进地图后再补实现。
//
// 本头文件放共享部分：对话页工具、扣款传送、普通出租车流程与各城票价表。
// 各脚本文件（cab_ant_104.cpp、cab_henesys_200.cpp 等）只写入口与注册。
//
// 票价与对话对齐 Maple.GD 的 CW 实测数据（各城 taxi 脚本 0000200/301/400/500/600）：
//   初心者（未转职）一律一折优惠（原价 / 10，即 90% off）；
//   VIP 出租车 10000 金币直达蚂蚁洞公园（初心者 1000）；
//   普通出租车在主城与密林之间运营，票价 800~2500，密林方向 2500。
// 城镇地图 id 是本地 WZ 的 9 位编号。

namespace sdlms::cab {

// 本地 WZ 城镇地图 id（String.wz Map.img 核对）。
inline constexpr uint32_t kLithHarbor = 10000000;     // 010000000 立方港
inline constexpr uint32_t kHenesys = 10001000;        // 010001000 弓箭手村
inline constexpr uint32_t kEllinia = 10002000;        // 010002000 魔法森林
inline constexpr uint32_t kKerning = 10003000;        // 010003000 废弃都市
inline constexpr uint32_t kPerion = 10004000;         // 010004000 勇士部落
inline constexpr uint32_t kSleepywood = 10005000;  // 010005000 密林
inline constexpr uint32_t kAntTunnelPark = 10005070;  // 010005070 蚂蚁洞公园

struct CabDest {
  uint32_t map;
  uint64_t cost;
};

struct RegularCab {
  const char16_t* script;
  const char16_t* npc_id;  // 对话头像用的 NPC id
  CabDest dests[5];
  size_t count;
};

// 目的地统一按“立方港 → 弓箭手村 → 魔法森林 → 勇士部落 → 废弃都市”的顺序，
// 去掉出租车所在城市后展示。
inline constexpr RegularCab kRegularCabs[] = {
    // 驾车人 200（弓箭手村）：目的地与票价按 Maple.GD 0000200.gd（CW 实测）。
    {u"cab_henesys_200",
     u"0000200",
     {{kLithHarbor, 800},
      {kPerion, 1200},
      {kEllinia, 1000},
      {kKerning, 1200},
      {kSleepywood, 2500}},
     5},
    // 驾车人 301（魔法密林）。
    {u"cab_ellinia_301",
     u"0000301",
     {{kLithHarbor, 1200},
      {kPerion, 1000},
      {kHenesys, 1000},
      {kKerning, 1200},
      {kSleepywood, 2500}},
     5},
    // 驾车人 400（废弃都市）。
    {u"cab_kerningcity_400",
     u"0000400",
     {{kLithHarbor, 1000},
      {kPerion, 800},
      {kEllinia, 1200},
      {kHenesys, 1200},
      {kSleepywood, 2500}},
     5},
    // 驾车人 500（勇士部落）。
    {u"cab_perion_500",
     u"0000500",
     {{kLithHarbor, 1200},
      {kHenesys, 1200},
      {kEllinia, 1000},
      {kKerning, 800},
      {kSleepywood, 2500}},
     5},
    // 驾车人 600（密林）：四个主城各 2500。
    {u"cab_sleepywood_600",
     u"0000600",
     {{kHenesys, 2500}, {kEllinia, 2500}, {kKerning, 2500}, {kPerion, 2500}},
     4},
};

inline const RegularCab* FindRegularCab(std::u16string_view script) {
  for (const auto& cab : kRegularCabs) {
    if (std::u16string_view(cab.script) == script) {
      return &cab;
    }
  }
  return nullptr;
}

// 初心者（未一转）享受一折票价（CW "90% discount for beginners"，即只收 10%）。
inline bool IsBeginner() {
  const auto& job = CharacterGameInstance::self_.job;
  return job.empty() || job == u"000";
}

inline uint64_t Fare(uint64_t base) {
  return IsBeginner() ? base / 10 : base;
}

inline std::u16string Num(uint64_t v) {
  const auto s = std::to_string(v);
  return {s.begin(), s.end()};
}

// 目的地名字取自 String.wz（数据驱动，随本地 WZ 变化）。
inline std::u16string TownName(uint32_t map) {
  auto name = MinimapUiSystem::LoadMapName(map).map_name;
  if (name.empty()) {
    return u"";
  }
  return name;
}

inline void CloseDialog() {
  NpcDlgUiSystem::Close();
}

// 通用脚本对话页（单页）。kYesNo 时用 on_yes_/on_no_，kOk 时用 on_ok_。
inline void ShowScript(const std::u16string& npc_id, const std::u16string& text,
                       NpcDlgUiSystem::NpcDlgButton btn,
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
  NpcDlgUiSystem::on_ok_ = std::move(on_ok);
  NpcDlgUiSystem::on_yes_ = std::move(on_yes);
  NpcDlgUiSystem::on_no_ = std::move(on_no);
  NpcDlgUiSystem::cb_ = nullptr;
  NpcDlgUiSystem::time_ = Window::dt_now_;
  NpcDlgUiSystem::text_ = text;
  NpcDlgUiSystem::Open();
}

// 结算车费并传送到目的地的 sp 出生点。
inline void RideCab(uint32_t map, uint64_t cost, const std::u16string& npc_id) {
  // 结果页不可回退，这里再确认一次，避免动画期间状态变化导致扣款后无法传送。
  if (PackageGameInstance::meso_ < cost) {
    ShowScript(
        npc_id,
        WzResource::LoadMSString(
            u"RideCab/t0", u"金币好像不够。\n抱歉，没有金币就坐不了出租车了。"),
        NpcDlgUiSystem::NpcDlgButton::kOk);
    return;
  }
  PackageGameInstance::meso_ -= cost;
  NpcDlgUiSystem::Close();
  SceneSystemInstance::EnterPrepare(map, u"sp", 0);
}

// ---------- 普通出租车（城镇之间） ----------

inline void RegularConfirm(const RegularCab& cab, const CabDest& dest) {
  const uint64_t cost = Fare(dest.cost);
  const std::u16string name = TownName(dest.map);
  const std::u16string npc_id = cab.npc_id;
  ShowScript(
      npc_id,
      WzResource::LoadMSString(u"RegularConfirm/t0", u"这就出发去") + name +
          WzResource::LoadMSString(u"RegularConfirm/t1", u"吗？\n车费是 ") +
          Num(cost) +
          WzResource::LoadMSString(u"RegularConfirm/t2", u" 金币，没问题吧？"),
      NpcDlgUiSystem::NpcDlgButton::kYesNo, nullptr,
      [map = dest.map, cost, npc_id] { RideCab(map, cost, npc_id); },
      [npc_id] {
        ShowScript(
            npc_id,
            WzResource::LoadMSString(
                u"RegularConfirm/t3",
                u"这个城镇也有不少值得逛的地方。\n想去别的城镇时再来找我吧。"),
            NpcDlgUiSystem::NpcDlgButton::kOk);
      });
}

// 选项页确认（NEXT ▶）：取玩家当前选中的目的地。
inline void RegularChoose(const RegularCab* cab) {
  const auto count = static_cast<int>(cab->count);
  const int select = NpcDlgUiSystem::LoadSelect();
  if (select < 0 || select >= count) {
    return;  // 没有可选项：保持在选择页
  }
  RegularConfirm(*cab, cab->dests[select]);
}

// 目的地选择页（095 sendSimple：#L 列表 + 车费，初心者显示一折后的价）。
inline void RegularSelect(const RegularCab* cab) {
  std::u16string text;
  if (IsBeginner()) {
    // 095 "We have a special 90% discount for beginners."：只收一成车费。
    text += WzResource::LoadMSString(u"RegularSelect/t0",
                                     u"初心者可以享受一折优惠。");
  }
  // 095 "Choose your destination, for fees will change from place to place."
  text += WzResource::LoadMSString(u"RegularSelect/t1",
                                   u"要去哪里？车费因目的地而不同。\n");
  for (size_t i = 0; i < cab->count; ++i) {
    const auto& d = cab->dests[i];
    text += u"\n#L";
    text += static_cast<char16_t>(u'0' + i);
    text += u"#";
    text += TownName(d.map);
    text += u" (";
    text += Num(Fare(d.cost));
    text += WzResource::LoadMSString(u"RegularSelect/t2", u" 金币)#l");
  }

  NpcDlgUiSystem::Close();
  NpcDlgUiSystem::npc_id_ = cab->npc_id;
  NpcDlgUiSystem::type_ = NpcDlgUiSystem::NpcDlgEnum::kSelect;
  NpcDlgUiSystem::index_ = 0;
  NpcDlgUiSystem::max_index_ = 0;
  NpcDlgUiSystem::select_ = 0;
  NpcDlgUiSystem::max_select_ = static_cast<int8_t>(cab->count - 1);
  NpcDlgUiSystem::buttons_ = NpcDlgUiSystem::NpcDlgButton::kDefault;
  NpcDlgUiSystem::on_ok_ = nullptr;
  NpcDlgUiSystem::on_yes_ = nullptr;
  NpcDlgUiSystem::on_no_ = nullptr;
  NpcDlgUiSystem::text_ = text;
  NpcDlgUiSystem::time_ = Window::dt_now_;
  NpcDlgUiSystem::cb_ = [cab] { RegularChoose(cab); };
  NpcDlgUiSystem::Open();
}

// 对话入口：开场白后进入目的地选择。
inline void RegularStart(const RegularCab* cab) {
  if (cab == nullptr) {
    return;
  }
  const std::u16string npc_id = cab->npc_id;
  // 095 "Hello, I drive the Regular Cab. ..."
  ShowScript(
      npc_id,
      WzResource::LoadMSString(
          u"RegularStart/t0",
          u"你好，我是普通出租车的司机。\n想又快又安全地在城镇之间移动的话，"
          u"就来坐我的出租车吧，价格公道。"),
      NpcDlgUiSystem::NpcDlgButton::kOk, [cab] { RegularSelect(cab); });
}

}  // namespace sdlms::cab
