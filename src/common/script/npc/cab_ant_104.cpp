#include "src/common/script/npc/cab_common.h"
#include "src/common/script/script.h"
#include "src/common/wz/wz_resource.h"

namespace sdlms {

// 095 VIP 出租车（cab_ant_104）：10000 金币直达蚂蚁洞公园（初心者 1000）。
// 同时挂在立方港（NPC 104）和魔法森林（NPC 302）的 VIP 出租车上。
// NPC 601（cab_antout_601，蚂蚁洞回程 VIP 出租车）在本 WZ 的任何地图 life 里
// 都没有摆放，按“缺数据静默降级”不注册，摆进地图后再补实现。

namespace {

// 脚本被点击时拿不到 NPC id，用当前所在城镇决定对话头像。
std::u16string VipNpcId() {
  if (SceneSystemInstance::map_id_ == cab::kEllinia) {
    return u"0000302";
  }
  return u"0000104";
}

void VipConfirm() {
  const std::u16string npc_id = VipNpcId();
  const uint64_t cost = cab::Fare(10000);  // 初心者 1000
  // 095 "The Ant Tunnel is located deep inside in the dungeon ... where the
  // 24 Hr Mobile Store is. Would you like to go there for #bN mesos#k?"
  std::u16string text =
      cab::IsBeginner() ? WzResource::LoadMSString(
                              u"cab_ant_104/t0",
                              u"初心者可以享受一折优惠。\n蚂蚁洞位于维多利亚岛"
                              u"中央的迷宫深处，那里有 24 小时移动商店。\n花 ")
                        : WzResource::LoadMSString(
                              u"cab_ant_104/t1",
                              u"老顾客按正常价收费。\n蚂蚁洞位于维多利亚岛中央"
                              u"的迷宫深处，那里有 24 小时移动商店。\n花 ");
  text += cab::Num(cost);
  text +=
      WzResource::LoadMSString(u"cab_ant_104/t2", u" 金币直接过去，可以吗？");
  cab::ShowScript(
      npc_id, text, NpcDlgUiSystem::NpcDlgButton::kYesNo, nullptr,
      [cost, npc_id] { cab::RideCab(cab::kAntTunnelPark, cost, npc_id); },
      [npc_id] {
        cab::ShowScript(
            npc_id,
            WzResource::LoadMSString(
                u"cab_ant_104/t3",
                u"这个城镇也有不少值得逛的地方。\n想去蚂蚁洞公园的时候，"
                u"随时来找我。"),
            NpcDlgUiSystem::NpcDlgButton::kOk);
      });
}

void VipStart(std::any) {
  // 095 "Hi there! This cab is for VIP customers only. ... for only 10,000
  // mesos, we'll take you safely to the Ant Tunnel."
  cab::ShowScript(
      VipNpcId(),
      WzResource::LoadMSString(
          u"cab_ant_104/t4",
          u"你好，这台出租车只服务 VIP 客人。\n不像普通出租车只能在城镇之间跑，"
          u"我们提供更高级的直达服务，收费稍微贵一点：\n只要 10000 金币，"
          u"就能把你安全地送到蚂蚁洞。"),
      NpcDlgUiSystem::NpcDlgButton::kOk, [] { VipConfirm(); });
}

}  // namespace

[[maybe_unused]] static const bool r = [] {
  auto& fns = Script::fns();
  fns[u"cab_ant_104"] = VipStart;
  return true;
}();

}  // namespace sdlms
