#include "src/client/game_instance/item_game_instance.h"

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/map_info_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/pet_game_instance.h"
#include "src/client/game_instance/quest_game_instance.h"
#include "src/client/game_instance/text_game_instance.h"
#include "src/client/game_instance/weather_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/system/ui/minigame_card_ui_system.h"
#include "src/client/system/ui/minigame_omok_ui_system.h"
#include "src/client/system/ui/minigame_setup_ui_system.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system/ui/package_ui_system.h"
#include "src/client/system/ui/player_shop_ui_system.h"
#include "src/client/system/ui/weather_dlg_ui_system.h"
#include "src/client/system/ui/megaphone_dlg_ui_system.h"
#include "src/client/system/ui/cash_shop_ui_system.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/request/client_request.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_character_instance.h"

#include <wz/Node.h>
#include <wz/Property.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <flat_map>
#include <format>
#include <ranges>
#include <string>
#include <utility>


namespace sdlms {

namespace {

// 小游戏桌（0408）系列：Item.wz/Etc/0408.img 里的安装类桌具
//（五子棋 04080000 / 卡片配对 04080100，名称在 String.wz/Etc.img/40800xx）。
bool IsMinigameTable(const std::u16string& id) {
  return id.starts_with(u"0408");
}

// 卡片配对桌（04080100~）。
bool IsMatchCardsTable(const std::u16string& id) {
  return id.starts_with(u"040801");
}

// 骑宠（095 TamingMob）：0190/0191/0193 系列坐骑（猪猪 Hog 等）。
// 名称/图标不在 WZ 里（精简客户端无 TamingMob 图像），代码合成。
bool IsMountItem(const std::u16string& id) {
  return id.starts_with(u"0190") || id.starts_with(u"0191") ||
         id.starts_with(u"0193");
}

// 骑宠形态 id（095：道具 → 载具形态，本项目用 TamingMob_000.wz 里实际存在的形态）。
// 01902000/01902001/01902002…：形态取道具后四位。
std::u16string LoadMountForm(const std::u16string& item_id) {
  if (item_id.size() < 8) {
    return u"1000";
  }
  // 01902000 → 1000；其余形态（0001~0025）由道具尾号指定。
  auto form = item_id.substr(4);
  return form;
}

}  // namespace

bool ItemGameInstance::CheckItem(const std::u16string& id) {
  auto r = id.substr(0, 2);
  if (r == u"01") {
    return false;
  }
  return true;
}

bool ItemGameInstance::IsTradeBlockItem(const std::u16string& id) {
  // 需求变更：去掉 TradeBlock 限制，所有道具按普通物品处理（可交易/卖店/存仓/宠物拾取）。
  (void)id;
  return false;
}

std::u16string ItemGameInstance::LoadItemText(const std::u16string& id,
                                              const std::u16string& val) {
  // 骑宠名称读 sdlMS.wz（item2/mountHog 等；本项目 String.wz 无此条目）。
  if (IsMountItem(id)) {
    if (val == u"name") {
      return id.starts_with(u"0190")
                 ? WzResource::LoadMSString(u"item2/mountHog", u"Hog 骑宠")
             : id.starts_with(u"0193")
                 ? WzResource::LoadMSString(u"item2/t0", u"Riding Mount")
                 : WzResource::LoadMSString(u"item2/t1", u"Taming Mob");
    }
    return WzResource::LoadMSString(u"item2/mountDesc",
                                    u"使用后骑乘；再次使用下骑。");
  }
  auto item_type = LoadItemType(id);
  // 装备/点装的文字在 String.wz/Eqp.img（EquipGameInstance 已封装），
  // 不走 Item 的 String/<类型>.img。
  if (item_type == u"Equip" || item_type == u"Deco") {
    auto equip_id = id;
    if (equip_id.size() < 8) {
      equip_id.insert(0, 8 - equip_id.size(), u'0');
    }
    return val == u"desc" ? EquipGameInstance::LoadEquipDesc(equip_id)
                          : EquipGameInstance::LoadEquipName(equip_id);
  }
  // 小游戏桌（0408）的使用类型是 Ins，但名称在 String.wz/Etc.img 下。
  auto str_type = IsMinigameTable(id) ? u"Etc" : item_type;
  auto str_node = WzResource::LoadStringNode(str_type + u".img");
  // 本地 WZ 里可能根本没有这条道具的文字条目（例如 sdlMS.wz 的掉落表里有
  // 04031129，但 CW 的 Item/String 数据里都没有它）。以前这里会一路解空指针，
  // 拾取提示一渲染就闪退；缺名字时返回空串，由调用方按无名道具处理。
  if (str_node == nullptr) {
    return u"";
  }
  if (str_type == u"Etc") {
    str_node = str_node->get_child(u"Etc");
    if (str_node == nullptr) {
      return u"";
    }
  }
  auto view = id | std::views::drop_while([](char16_t c) { return c == u'0'; });
  std::u16string result(view.begin(), view.end());
  auto* entry = str_node->get_child(result);
  if (entry == nullptr) {
    return u"";
  }
  auto* text = entry->get_child(val);
  if (text == nullptr) {
    return u"";
  }
  return TextGameInstance::LoadRstr(text);
}

std::u16string ItemGameInstance::LoadItemType(const std::u16string& id) {
  auto str = id;
  if (str.length() < 8) {
    str.insert(0, 8 - str.size(), u'0');
  }
  if (str == u"00000000") {
    // meso
    return u"Etc";
  }
  static const std::flat_map<std::u16string, std::u16string> types = {
      {u"05", u"Cash"}, {u"02", u"Consume"}, {u"04", u"Etc"},
      {u"03", u"Ins"},  {u"50", u"Pet"},     {u"09", u"Special"},
  };
  auto r = str.substr(0, 2);
  if (IsMinigameTable(str)) {
    // 095：小游戏桌按安装类（Setup）处理（使用=开房），但数据放在 Item.wz/Etc。
    return u"Ins";
  }
  if (IsMountItem(str)) {
    // 095：坐骑道具（190xxxxx：Hog/猪猪等），使用=上骑/下骑。
    return u"TamingMob";
  }
  // 装备（01 开头）和普通道具共用一个 id 段：Character.wz 的 info/cash 为
  // 点装（装饰栏 Deco），其余是普通装备（装备栏 Equip）。maplegd
  // ItemData.get_tab 就是按这个标记把现金装备分到 Deco 栏的。
  if (str.starts_with(u"01")) {
    return EquipGameInstance::IsCashEquip(str) ? u"Deco" : u"Equip";
  }
  if (auto it = types.find(r); it != types.end()) {
    // 宠物道具（05000000~）在现金栏里，但数据放在 Item.wz/Pet/<7 位 id>.img，
    // 名字在 String.wz/Pet.img 下，这里单独区分，避免按 Cash 找图/文字时崩。
    if (it->second == u"Cash" && str.starts_with(u"0500")) {
      return u"Pet";
    }
    return it->second;
  }
  // 旧存档可能存在无效/未知物品 ID，返回 Etc 避免读档直接抛异常。
  return u"Etc";
}

wz::Node* ItemGameInstance::LoadItemInfo(const std::u16string& id,
                                          uint32_t num) {
  wz::Node* node = nullptr;
  if (IsMountItem(id)) {
    // 骑宠（095 TamingMob）：精简客户端无坐骑图像，合成 info 节点
    //（icon 用现成画布），保证背包/Tooltip 渲染不踩空。
    static wz::Node* mount_info = [] {
      auto* n = new wz::Node(wz::Type::SubProperty, nullptr);
      auto* icon =
          WzResource::ui_->find(u"Minigame.img/Popup/icon_public");
      n->appendChild(u"icon", icon);
      n->appendChild(u"iconRaw", icon);
      return n;
    }();
    return mount_info;
  }
  if (id == u"00000000") {
    // 金币图标随数量变化：1-50 / 51-100 / 101-1000 / 1001+。
    std::u16string meso_id = u"09000000";
    if (num > 1000) {
      meso_id = u"09000003";
    } else if (num > 100) {
      meso_id = u"09000002";
    } else if (num > 50) {
      meso_id = u"09000001";
    }
    node = WzResource::item_->find(u"Special/0900.img/" + meso_id +
                                   u"/iconRaw");
    return node;
  }
  auto type = LoadItemType(id);
  if (type == u"Equip" || type == u"Deco") {
    // 装备的 info 在 Character.wz/<类别>/<id>.img/info（EquipGameInstance
    // 负责按 8 位 id 查表），点装同理。
    auto equip_id = id;
    if (equip_id.size() < 8) {
      equip_id.insert(0, 8 - equip_id.size(), u'0');
    }
    return EquipGameInstance::LoadEquipInfo(equip_id);
  }
  if (type == u"Ins") {
    type = u"Install";
  }
  // 小游戏桌：使用类型是 Install，但 item 数据放在 Item.wz/Etc 下。
  if (IsMinigameTable(id)) {
    type = u"Etc";
  }
  if (type == u"Consume" || type == u"Etc" || type == u"Install") {
    auto r = id.substr(0, 4) + u".img";
    if (auto image = WzResource::item_->find(type + u"/" + r);
        image != nullptr) {
      if (auto item = image->get_child(id); item != nullptr) {
        node = item->get_child(u"info");
      }
    }
  } else if (type == u"Cash") {
    auto r = id.substr(0, 4) + u".img";
    if (auto image = WzResource::item_->find(u"Cash/" + r); image != nullptr) {
      if (auto item = image->get_child(id); item != nullptr) {
        node = item->get_child(u"info");
      }
    }
  } else if (type == u"Pet") {
    // 095：宠物道具的影子数据在 Item.wz/Pet/<7 位 id>.img，info 里带
    // icon/iconRaw/life/pickupItem 等字段。
    auto view = id | std::views::drop_while([](char16_t c) {
      return c == u'0';
    });
    std::u16string key(view.begin(), view.end());
    if (key.size() < 7) {
      key.insert(0, 7 - key.size(), u'0');
    }
    if (auto image = WzResource::item_->find(u"Pet/" + key + u".img");
        image != nullptr) {
      node = image->get_child(u"info");
    }
  }
  return node;
}

bool ItemGameInstance::HasItemData(const std::u16string& id) {
  // 掉落表（sdlMS.wz/MobDrop.img）里混着 095 的道具 id，CW 本地数据可能没有：
  // 这类道具没有 String 名字、也没有图标，旧版会在拾取提示里解空指针崩掉。
  if (id == u"00000000") {
    return true;  // 金币
  }
  if (!CheckItem(id)) {
    // 装备/装饰：Character.wz 里有 <id>.img/info 才算存在。
    return EquipGameInstance::LoadEquipInfo(id) != nullptr;
  }
  return LoadItemInfo(id, 0) != nullptr;
}

int ItemGameInstance::LoadItemFloatType(const std::u16string& id) {
  // 095 CField::BlowWeather：天气现金道具的 info/floatType 决定 FloatNotice 底板。
  auto info = LoadItemInfo(id, 0);
  if (info == nullptr) {
    return 0;
  }
  auto* node = info->get_child(u"floatType");
  if (node == nullptr) {
    return 0;
  }
  return static_cast<wz::Property<int32_t>*>(node)->get();
}

bool ItemGameInstance::LoadItemWeather(const std::u16string& id,
                                       ItemWeatherInfo& out) {
  // 095 get_cashslot_item_type：id/10000 == 512 的现金道具是天气类（type 16），
  // 该批道具不一定带 floatType（05120000~05120002），底板序号缺省为 0。
  if (!id.starts_with(u"0512")) {
    return false;
  }
  auto info = LoadItemInfo(id, 0);
  if (info == nullptr) {
    return false;
  }
  out = ItemWeatherInfo{};
  auto load_int = [info](const char16_t* name) {
    auto* node = info->get_child(name);
    if (node == nullptr || node->type != wz::Type::Int) {
      return 0;
    }
    return static_cast<wz::Property<int32_t>*>(node)->get();
  };
  out.float_type = load_int(u"floatType");
  out.type = load_int(u"type");
  out.direction = load_int(u"direction");
  out.speed = load_int(u"speed");
  out.is_bgm = load_int(u"isBgmOrEffect");
  out.repeat = load_int(u"repeat");
  if (auto* path = info->get_child(u"path");
      path != nullptr && path->type == wz::Type::String) {
    out.path = static_cast<wz::Property<std::u16string>*>(path)->get();
  }
  if (auto* bgm = info->get_child(u"bgm");
      bgm != nullptr && bgm->type == wz::Type::String) {
    out.bgm = static_cast<wz::Property<std::u16string>*>(bgm)->get();
  }
  return true;
}

std::polymorphic<GameItem> ItemGameInstance::LoadItem(const std::u16string& id,
                                                      uint32_t num) {
  auto item_type = ItemGameInstance::LoadItemType(id);
  if (item_type == u"Equip" || item_type == u"Deco") {
    // 普通装备 → GameEquipItem，点装 → GameDecoItem，由 EquipGameInstance
    // 按 info/cash 统一决定（避免拾取/交易/任务奖励把点装塞进装备栏）。
    auto equip_id = id;
    if (equip_id.size() < 8) {
      equip_id.insert(0, 8 - equip_id.size(), u'0');
    }
    return EquipGameInstance::LoadItem(equip_id);
  }
  if (item_type == u"Cash") {
    GameCashItem cash;
    cash.id = id;
    cash.num = std::max<uint32_t>(1, num);
    return std::polymorphic<GameItem>(cash);
  } else if (item_type == u"Consume") {
    GameConsumeItem consume;
    consume.id = id;
    consume.num = num;
    return std::polymorphic<GameItem>(consume);
  } else if (item_type == u"Etc") {
    GameEtcItem etc;
    etc.id = id;
    etc.num = num;
    return std::polymorphic<GameItem>(std::in_place_type<GameEtcItem>, etc);
  } else if (item_type == u"Ins") {
    GameInstallItem install;
    install.id = id;
    return std::polymorphic<GameItem>(install);
  } else if (item_type == u"TamingMob") {
    // 骑宠道具进安装栏（与椅子同栏，双击上/下骑）。
    GameInstallItem install;
    install.id = id;
    return std::polymorphic<GameItem>(install);
  } else if (item_type == u"Pet" || item_type == u"Special") {
    GameCashItem cash;
    cash.id = id;
    return std::polymorphic<GameItem>(cash);
  }
  // 未知类型回退为 Etc，避免存档中残留数据生成空 polymorphic 对象。
  GameEtcItem etc;
  etc.id = id;
  etc.num = num;
  return std::polymorphic<GameItem>(etc);
}

int ItemGameInstance::LoadSlotMax(const std::u16string& id) {
  // 宠物道具（0500xxxx）必须一格一只，不能和普通现金道具一起堆叠。
  if (id.starts_with(u"0500")) {
    return 1;
  }
  int r = 200;
  auto info = LoadItemInfo(id, 0);
  if (info != nullptr && info->get_child(u"slotMax")) {
    r = static_cast<wz::Property<int>*>(info->get_child(u"slotMax"))->get();
  }
  return r;
}

bool ItemGameInstance::IsRechargeable(const std::u16string& id) {
  auto text = id;
  if (text.length() < 8) {
    text.insert(0, 8 - text.size(), u'0');
  }
  return text.starts_with(u"0207") || text.starts_with(u"0233");
}

namespace {

// 物品使用冷却：key 是 useCooldownSharedItemID（没有就是 item id），
// value = {结束时刻, 总时长}，单位 ms（与 Window::dt_now_ 一致）。
std::flat_map<std::u16string, std::pair<uint64_t, uint64_t>>
    g_item_cooldowns;
// 背包每帧都会问冷却组；缓存 id → 组 key / 秒数，避免反复走 WZ。
std::flat_map<std::u16string, std::u16string> g_cooldown_group_cache;
std::flat_map<std::u16string, int> g_cooldown_seconds_cache;

int LoadInfoInt(wz::Node* info, const char16_t* key) {
  if (info == nullptr) {
    return 0;
  }
  auto* node = info->get_child(key);
  return node != nullptr && node->type == wz::Type::Int
             ? static_cast<wz::Property<int>*>(node)->get()
             : 0;
}

std::u16string CooldownGroup(const std::u16string& id) {
  if (auto it = g_cooldown_group_cache.find(id);
      it != g_cooldown_group_cache.end()) {
    return it->second;
  }
  auto* info = ItemGameInstance::LoadItemInfo(id, 0);
  const int shared = LoadInfoInt(info, u"useCooldownSharedItemID");
  std::u16string group = id;
  if (shared > 0) {
    auto text = std::format("{:08d}", shared);
    group = {text.begin(), text.end()};
  }
  g_cooldown_group_cache[id] = group;
  return group;
}

}  // namespace

void ItemGameInstance::StartItemCooldown(const std::u16string& id) {
  int seconds = 0;
  if (auto it = g_cooldown_seconds_cache.find(id);
      it != g_cooldown_seconds_cache.end()) {
    seconds = it->second;
  } else {
    auto* info = LoadItemInfo(id, 0);
    seconds = LoadInfoInt(info, u"useCooldown");
    g_cooldown_seconds_cache[id] = seconds;
  }
  if (seconds <= 0) {
    return;
  }
  const uint64_t duration = static_cast<uint64_t>(seconds) * 1000;
  g_item_cooldowns[CooldownGroup(id)] = {Window::dt_now_ + duration, duration};
}

bool ItemGameInstance::IsItemCoolingDown(const std::u16string& id) {
  const auto key = CooldownGroup(id);
  auto it = g_item_cooldowns.find(key);
  if (it == g_item_cooldowns.end()) {
    return false;
  }
  if (it->second.first <= Window::dt_now_) {
    g_item_cooldowns.erase(it);
    return false;
  }
  return true;
}

int ItemGameInstance::GetItemCooldownFrame(const std::u16string& id) {
  const auto key = CooldownGroup(id);
  auto it = g_item_cooldowns.find(key);
  if (it == g_item_cooldowns.end()) {
    return -1;
  }
  const uint64_t now = Window::dt_now_;
  const uint64_t end = it->second.first;
  const uint64_t total = it->second.second;
  if (end <= now) {
    g_item_cooldowns.erase(it);
    return -1;
  }
  if (total == 0) {
    return -1;
  }
  const uint64_t remaining = end - now;
  // maplegd ItemWindow._get_cooldown_frame：15 帧，按“已过去比例”取帧。
  const int frame = std::clamp(
      static_cast<int>((total - remaining) * 15 / total), 0, 14);
  return frame;
}

bool ItemGameInstance::LoadItemCooldown(const std::u16string& id,
                                        int64_t* left_ms,
                                        int64_t* total_ms) {
  if (left_ms == nullptr || total_ms == nullptr) {
    return false;
  }
  const auto key = CooldownGroup(id);
  auto it = g_item_cooldowns.find(key);
  if (it == g_item_cooldowns.end()) {
    return false;
  }
  const uint64_t now = Window::dt_now_;
  const uint64_t end = it->second.first;
  const uint64_t total = it->second.second;
  if (end <= now || total == 0) {
    g_item_cooldowns.erase(it);
    return false;
  }
  *left_ms = static_cast<int64_t>(end - now);
  *total_ms = static_cast<int64_t>(total);
  return true;
}

int ItemGameInstance::LoadItemNum(std::polymorphic<GameItem>& itm) {
  int num = 0;
  switch (itm->type) {
    case ItemEnum::kConsume: {
      auto& consume = static_cast<GameConsumeItem&>(*itm);
      num = consume.num;
      break;
    }
    case ItemEnum::kEtc: {
      auto& etc = static_cast<GameEtcItem&>(*itm);
      num = etc.num;
      break;
    }
    case ItemEnum::kCash: {
      auto& cash = static_cast<GameCashItem&>(*itm);
      num = static_cast<int>(cash.num);
      break;
    }
    default: {
      break;
    }
  }
  return num;
}

void ItemGameInstance::SetItemNum(std::polymorphic<GameItem>& itm, int num) {
  switch (itm->type) {
    case ItemEnum::kConsume: {
      auto& consume = static_cast<GameConsumeItem&>(*itm);
      consume.num = num;
      break;
    }
    case ItemEnum::kEtc: {
      auto& etc = static_cast<GameEtcItem&>(*itm);
      etc.num = num;
      break;
    }
    case ItemEnum::kCash: {
      auto& cash = static_cast<GameCashItem&>(*itm);
      cash.num = static_cast<uint32_t>(std::max(0, num));
      break;
    }
    default: {
      break;
    }
  }
  QuestGameInstance::UpdateCheckItem();
  PetGameInstance::OnInventoryChanged();
  return;
}

void ItemGameInstance::AddItemNum(std::polymorphic<GameItem>& item, int num) {
  switch (item->type) {
    case ItemEnum::kConsume: {
      auto& consume = static_cast<GameConsumeItem&>(*item);
      consume.num += num;
      break;
    }
    case ItemEnum::kEtc: {
      auto& etc = static_cast<GameEtcItem&>(*item);
      etc.num += num;
      break;
    }
    case ItemEnum::kCash: {
      auto& cash = static_cast<GameCashItem&>(*item);
      cash.num += static_cast<uint32_t>(std::max(0, num));
      break;
    }
    default: {
      break;
    }
  }
  QuestGameInstance::UpdateCheckItem();
  PetGameInstance::OnInventoryChanged();
  return;
}

void ItemGameInstance::DecItemNum(std::polymorphic<GameItem>& item, int num) {
  switch (item->type) {
    case ItemEnum::kEquip: {
      item = std::polymorphic<GameItem>(GameEquipItem{});
      break;
    }
    case ItemEnum::kConsume: {
      auto& consume = static_cast<GameConsumeItem&>(*item);
      if (consume.num >= num) {
        consume.num = consume.num - num;
      } else {
        consume.num = 0;
      }
      if (consume.num == 0) {
        if (!item->id.starts_with(u"0207")) {
          item = std::polymorphic<GameItem>(GameConsumeItem{});
        }
      }
      break;
    }
    case ItemEnum::kEtc: {
      auto& etc = static_cast<GameEtcItem&>(*item);
      etc.num = std::max(0, static_cast<int>(etc.num) - static_cast<int>(num));
      if (etc.num == 0) {
        item = std::polymorphic<GameItem>(GameEtcItem{});
      }
      break;
    }
    case ItemEnum::kInstall: {
      item = std::polymorphic<GameItem>(GameInstallItem{});
      break;
    }
    case ItemEnum::kCash: {
      auto& cash = static_cast<GameCashItem&>(*item);
      cash.num = static_cast<uint32_t>(
          std::max(0, static_cast<int>(cash.num) - std::max(0, num)));
      if (cash.num == 0) {
        item = std::polymorphic<GameItem>(GameCashItem{});
      }
      break;
    }
    default: {
      break;
    }
  }
  QuestGameInstance::UpdateCheckItem();
  PetGameInstance::OnInventoryChanged();
  return;
}

void ItemGameInstance::DecItemById(const std::u16string& id) {
  auto& cash = PackageGameInstance::data_[static_cast<int>(ItemEnum::kCash)];
  for (auto& itm : cash) {
    if (itm->id == id) {
      DecItemNum(itm, 1);
      return;
    }
  }
}

void ItemGameInstance::UseMorphItem(const std::u16string& id,
                                    GameCharacter& g_character) {
  // 095：变身与骑乘互斥，骑乘中不能使用变身药水。
  if (!g_character.mount.empty()) {
    return;
  }
  auto info = ItemGameInstance::LoadItemInfo(id, 0);
  if (info == nullptr) {
    return;
  }
  info = info->find(u"../spec");
  if (info == nullptr) {
    return;
  }
  auto* morph_node = info->get_child(u"morph");
  if (morph_node == nullptr || morph_node->type != wz::Type::Int) {
    return;
  }
  auto morph =
      static_cast<wz::Property<int>*>(morph_node)->get();
  auto tmp = std::format("{:04d}", morph);
  g_character.morph = {tmp.begin(), tmp.end()};

  g_character.action_index = 0;
  g_character.action_time = 0;
  g_character.action_step = 1;
  if (&g_character == &CharacterGameInstance::self_) {
    CharacterLogicSystem::RunUnsitChair(g_character);

    fbs::StateT st;
    st.state = fbs::StateEnum_BUFF_ITEM;
    st.val = std::stoi(std::string{id.begin(), id.end()});
    st.sub_val = 1;
    CharacterLogicSystem::ccs_.payload.push_back(
        std::make_unique<fbs::StateT>(st));

    st.state = fbs::StateEnum_ITEM_USE;
    st.sub_val = 1;
    CharacterLogicSystem::ccs_.payload.push_back(
        std::make_unique<fbs::StateT>(st));

    ServerCharacterInstance::HandleMorphUse(g_character, true);
  }
}

void ItemGameInstance::UnuseMorphItem(const std::u16string& id,
                                      GameCharacter& g_character) {
  g_character.morph = u"";
  g_character.action_index = 0;
  g_character.action_time = 0;
  g_character.action_step = 1;

  if (&g_character == &CharacterGameInstance::self_) {
    fbs::StateT st;
    st.state = fbs::StateEnum_BUFF_ITEM;
    st.val = std::stoi(std::string{id.begin(), id.end()});
    st.sub_val = 0;

    auto& ccs = CharacterLogicSystem::ccs_;
    ccs.payload.push_back(std::make_unique<fbs::StateT>(st));

    st.state = fbs::StateEnum_ITEM_USE;
    st.sub_val = 0;
    CharacterLogicSystem::ccs_.payload.push_back(
        std::make_unique<fbs::StateT>(st));

    ServerCharacterInstance::HandleMorphUse(g_character, false);
  }
}

void ItemGameInstance::UnuseBuffItem(const std::u16string& id) {
  // 统一做“减法 + 夹到合法范围”：item_* 里有 uint32 字段（attack/magic/
  // acc/avd/exp），buff_ 与 item_* 万一不同步时 0 - n 会下溢成 ~42 亿。
  const auto sub_i64 = [](int64_t base, int64_t delta) {
    return std::max<int64_t>(0, base - delta);
  };
  const auto sub_u32 = [](uint32_t base, int32_t delta) {
    return static_cast<uint32_t>(
        std::clamp<int64_t>(static_cast<int64_t>(base) - delta, 0, UINT32_MAX));
  };
  const auto sub_i32 = [](int32_t base, int32_t delta) {
    return static_cast<int32_t>(std::clamp<int64_t>(
        static_cast<int64_t>(base) - delta, INT32_MIN, INT32_MAX));
  };
  for (auto& gib : buff_) {
    if (gib.id == id) {
      // 百分比属性按使用时的快照扣除，不依赖 item 数据能否解析。
      if (gib.mhp_bonus != 0) {
        CharacterStatGameInstance::SetItemHp(
            sub_i64(CharacterStatGameInstance::GetItemHp(), gib.mhp_bonus));
      }
      if (gib.mmp_bonus != 0) {
        CharacterStatGameInstance::SetItemMp(
            sub_i64(CharacterStatGameInstance::GetItemMp(), gib.mmp_bonus));
      }
      auto info = ItemGameInstance::LoadItemInfo(id, 0);
      if (info != nullptr) {
        info = info->find(u"../spec");
      }
      if (info == nullptr) {
        break;
      }
      if (info->get_child(u"pad")) {
        auto pad =
            static_cast<wz::Property<int>*>(info->get_child(u"pad"))->get();
        CharacterStatGameInstance::SetItemAttack(
            sub_u32(CharacterStatGameInstance::GetItemAttack(), pad));
      }
      if (info->get_child(u"mad")) {
        auto mad =
            static_cast<wz::Property<int>*>(info->get_child(u"mad"))->get();
        CharacterStatGameInstance::SetItemMagic(
            sub_u32(CharacterStatGameInstance::GetItemMagic(), mad));
      }
      if (info->get_child(u"acc")) {
        auto acc =
            static_cast<wz::Property<int>*>(info->get_child(u"acc"))->get();
        CharacterStatGameInstance::SetItemAcc(
            sub_u32(CharacterStatGameInstance::GetItemAcc(), acc));
      }
      if (info->get_child(u"eva")) {
        auto eva =
            static_cast<wz::Property<int>*>(info->get_child(u"eva"))->get();
        CharacterStatGameInstance::SetItemAvd(
            sub_u32(CharacterStatGameInstance::GetItemAvd(), eva));
      }
      if (info->get_child(u"speed")) {
        auto speed =
            static_cast<wz::Property<int>*>(info->get_child(u"speed"))->get();
        CharacterStatGameInstance::SetItemSpeed(
            sub_i32(CharacterStatGameInstance::GetItemSpeed(), speed));
      }
      if (info->get_child(u"jump")) {
        auto jump =
            static_cast<wz::Property<int>*>(info->get_child(u"jump"))->get();
        CharacterStatGameInstance::SetItemJump(
            sub_i32(CharacterStatGameInstance::GetItemJump(), jump));
      }
      if (info->get_child(u"pdd")) {
        auto pdd =
            static_cast<wz::Property<int>*>(info->get_child(u"pdd"))->get();
        CharacterStatGameInstance::SetItemDef(
            sub_i32(CharacterStatGameInstance::GetItemDef(), pdd));
      }
      if (info->get_child(u"mdd")) {
        auto mdd =
            static_cast<wz::Property<int>*>(info->get_child(u"mdd"))->get();
        CharacterStatGameInstance::SetItemMdef(
            sub_i32(CharacterStatGameInstance::GetItemMdef(), mdd));
      }
      if (info->get_child(u"mhp")) {
        auto mhp =
            static_cast<wz::Property<int>*>(info->get_child(u"mhp"))->get();
        CharacterStatGameInstance::SetItemHp(
            sub_i64(CharacterStatGameInstance::GetItemHp(), mhp));
      }
      if (info->get_child(u"mmp")) {
        auto mmp =
            static_cast<wz::Property<int>*>(info->get_child(u"mmp"))->get();
        CharacterStatGameInstance::SetItemMp(
            sub_i64(CharacterStatGameInstance::GetItemMp(), mmp));
      }
      if (info->get_child(u"crt")) {
        auto crt =
            static_cast<wz::Property<int>*>(info->get_child(u"crt"))->get();
        CharacterStatGameInstance::AddItemCritDamage(-crt);
      }
      if (info->get_child(u"damage")) {
        auto damage =
            static_cast<wz::Property<int>*>(info->get_child(u"damage"))->get();
        CharacterStatGameInstance::SetItemDamage(
            sub_i32(CharacterStatGameInstance::GetItemDamage(), damage));
      }
      if (info->get_child(u"expBuff")) {
        auto exp_buff =
            static_cast<wz::Property<int>*>(info->get_child(u"expBuff"))->get();
        CharacterStatGameInstance::SetItemExp(
            sub_u32(CharacterStatGameInstance::GetItemExp(), exp_buff));
      }
      if (info->get_child(u"morph")) {
        auto& sf = CharacterGameInstance::self_;
        UnuseMorphItem(id, sf);
      }
      break;
    }
  }
  std::erase_if(buff_, [id](const auto& buff) { return id == buff.id; });
}

bool ItemGameInstance::UseBuffItem(std::polymorphic<GameItem>& itm) {
  auto id = itm->id;
  auto info = ItemGameInstance::LoadItemInfo(id, 0);
  if (info == nullptr) {
    return false;
  }
  info = info->find(u"../spec");
  if (info == nullptr) {
    return false;
  }
  if (!info->get_child(u"time")) {
    return false;
  }
  bool r = false;

  // 095：同属性组的消耗类 buff 互斥（后用的覆盖先用的），
  // 否则 ATT/魔法/速度等药水会无限堆叠，变身还会在旧 buff 到期时被清掉。
  std::vector<std::u16string> conflicts;
  for (const auto& b : buff_) {
    auto* old = LoadItemInfo(b.id, 0);
    old = old != nullptr ? old->find(u"../spec") : nullptr;
    if (old == nullptr) {
      continue;
    }
    for (auto key : {u"pad", u"mad", u"acc", u"eva", u"speed", u"crt",
                     u"expBuff", u"morph", u"jump", u"pdd", u"mdd",
                     u"mhp", u"mmp", u"mhpR", u"mmpR", u"damage"}) {
      if (info->get_child(key) != nullptr && old->get_child(key) != nullptr) {
        conflicts.push_back(b.id);
        break;
      }
    }
  }
  for (const auto& conflict : conflicts) {
    UnuseBuffItem(conflict);
  }
  UnuseBuffItem(itm->id);
  auto time = static_cast<wz::Property<int>*>(info->get_child(u"time"))->get();
  if (info->get_child(u"pad")) {
    auto pad = static_cast<wz::Property<int>*>(info->get_child(u"pad"))->get();
    auto itm_atk = CharacterStatGameInstance::GetItemAttack();
    CharacterStatGameInstance::SetItemAttack(itm_atk + pad);
    r = true;
  }
  if (info->get_child(u"mad")) {
    auto mad = static_cast<wz::Property<int>*>(info->get_child(u"mad"))->get();
    auto itm_mag = CharacterStatGameInstance::GetItemMagic();
    CharacterStatGameInstance::SetItemMagic(itm_mag + mad);
    r = true;
  }
  if (info->get_child(u"acc")) {
    auto acc = static_cast<wz::Property<int>*>(info->get_child(u"acc"))->get();
    auto itm_acc = CharacterStatGameInstance::GetItemAcc();
    CharacterStatGameInstance::SetItemAcc(acc + itm_acc);
    r = true;
  }
  if (info->get_child(u"eva")) {
    auto eva = static_cast<wz::Property<int>*>(info->get_child(u"eva"))->get();
    auto itm_avd = CharacterStatGameInstance::GetItemAvd();
    CharacterStatGameInstance::SetItemAvd(itm_avd + eva);
    r = true;
  }
  if (info->get_child(u"speed")) {
    auto speed = static_cast<wz::Property<int>*>(info->get_child(u"speed"))->get();
    CharacterStatGameInstance::SetItemSpeed(
        CharacterStatGameInstance::GetItemSpeed() + speed);
    r = true;
  }
  if (info->get_child(u"jump")) {
    auto jump =
        static_cast<wz::Property<int>*>(info->get_child(u"jump"))->get();
    CharacterStatGameInstance::SetItemJump(
        CharacterStatGameInstance::GetItemJump() + jump);
    r = true;
  }
  if (info->get_child(u"pdd")) {
    auto pdd = static_cast<wz::Property<int>*>(info->get_child(u"pdd"))->get();
    CharacterStatGameInstance::SetItemDef(
        CharacterStatGameInstance::GetItemDef() + pdd);
    r = true;
  }
  if (info->get_child(u"mdd")) {
    auto mdd = static_cast<wz::Property<int>*>(info->get_child(u"mdd"))->get();
    CharacterStatGameInstance::SetItemMdef(
        CharacterStatGameInstance::GetItemMdef() + mdd);
    r = true;
  }
  if (info->get_child(u"mhp")) {
    auto mhp = static_cast<wz::Property<int>*>(info->get_child(u"mhp"))->get();
    CharacterStatGameInstance::SetItemHp(
        CharacterStatGameInstance::GetItemHp() + mhp);
    r = true;
  }
  if (info->get_child(u"mmp")) {
    auto mmp = static_cast<wz::Property<int>*>(info->get_child(u"mmp"))->get();
    CharacterStatGameInstance::SetItemMp(
        CharacterStatGameInstance::GetItemMp() + mmp);
    r = true;
  }
  int64_t mhp_bonus = 0;
  int64_t mmp_bonus = 0;
  if (info->get_child(u"mhpR")) {
    auto rate =
        static_cast<wz::Property<int>*>(info->get_child(u"mhpR"))->get();
    auto base = std::max<int64_t>(
        0, CharacterStatGameInstance::GetHpMax() -
               CharacterStatGameInstance::GetItemHp());
    mhp_bonus = base * rate / 100;
    if (mhp_bonus != 0) {
      CharacterStatGameInstance::SetItemHp(
          CharacterStatGameInstance::GetItemHp() + mhp_bonus);
    }
    r = true;
  }
  if (info->get_child(u"mmpR")) {
    auto rate =
        static_cast<wz::Property<int>*>(info->get_child(u"mmpR"))->get();
    auto base = std::max<int64_t>(
        0, CharacterStatGameInstance::GetMpMax() -
               CharacterStatGameInstance::GetItemMp());
    mmp_bonus = base * rate / 100;
    if (mmp_bonus != 0) {
      CharacterStatGameInstance::SetItemMp(
          CharacterStatGameInstance::GetItemMp() + mmp_bonus);
    }
    r = true;
  }
  if (info->get_child(u"crt")) {
    auto crt = static_cast<wz::Property<int>*>(info->get_child(u"crt"))->get();
    CharacterStatGameInstance::AddItemCritDamage(crt);
    r = true;
  }
  if (info->get_child(u"damage")) {
    auto damage =
        static_cast<wz::Property<int>*>(info->get_child(u"damage"))->get();
    CharacterStatGameInstance::SetItemDamage(
        CharacterStatGameInstance::GetItemDamage() + damage);
    r = true;
  }
  if (info->get_child(u"expBuff")) {
    auto exp_buff =
        static_cast<wz::Property<int>*>(info->get_child(u"expBuff"))->get();
    auto itm_exp = CharacterStatGameInstance::GetItemExp();
    CharacterStatGameInstance::SetItemExp(itm_exp + exp_buff);
    r = true;
  }
  if (info->get_child(u"morph")) {
    UseMorphItem(id, CharacterGameInstance::self_);
    r = true;
  }
  if (!r) {
    // spec 里只有 time 而没有可应用的属性：不进入 buff 列表，也不消耗道具。
    return false;
  }
  GameItemBuff gib;
  gib.destroy = Window::dt_now_ + time;
  gib.id = id;
  gib.mhp_bonus = mhp_bonus;
  gib.mmp_bonus = mmp_bonus;

  buff_.emplace_back(gib);
  return true;
}

bool ItemGameInstance::UseMobItem(std::polymorphic<GameItem>& itm) {
  bool r = false;
  if (CharacterLogicSystem::self_fh_ == 0) {
    return false;
  }
  auto info = ItemGameInstance::LoadItemInfo(itm->id, 0);
  if (info == nullptr) {
    return false;
  }
  info = info->find(u"../mob");
  if (info == nullptr) {
    return false;
  }
  auto& g_character = CharacterGameInstance::self_;
  for (auto [k, v] : *info->get_children()) {
    if (v[0] == nullptr) {
      continue;
    }
    auto* id_node = v[0]->get_child(u"id");
    if (id_node == nullptr) {
      continue;
    }
    auto mob_id = static_cast<wz::Property<int>*>(id_node)->get();
    auto mob_num = 1;
    if (auto* count = v[0]->get_child(u"count");
        count != nullptr && count->type == wz::Type::Int) {
      mob_num = std::max(1, static_cast<wz::Property<int>*>(count)->get());
    }
    fbs::ClientCreateMobT ccm;
    ccm.map_id = SceneSystemInstance::map_id_;
    for (int i = 0; i < mob_num; i++) {
      ccm.mobs.emplace_back(std::make_unique<fbs::MobT>());
      auto& mob = ccm.mobs.back();
      mob->mob_id = mob_id;
      mob->state = std::make_unique<fbs::LifeStateT>(fbs::LifeStateT{
          .x = g_character.pos.x + static_cast<float>(static_cast<int>(std::rand() % 161) - 80),
          .y = g_character.pos.y,
          .action_animate = true,
          .page = g_character.page,
          .flip = g_character.flip != 0,
      });
    }
    ClientRequest::SendToHost(ccm);
    r = true;
  }
  return r;
}

void ItemGameInstance::UseItem(std::polymorphic<GameItem>& itm) {
  auto item_type = ItemGameInstance::LoadItemType(itm->id);
  // 095：宠物道具的激活/收回没有使用冷却，连续点击可以立即切换。
  if (item_type == u"Pet") {
    // 照 maplegd ServerPets._toggle(slot)：按**现金栏格子号**激活那一格的宠物
    //（宠物状态挂在道具上，所以"在哪一格"就是它的定位方式）。
    const int32_t slot = PetGameInstance::PetSlotOfItem(itm);
    if (slot < 0) {
      return;  // 不在现金栏里（不该发生）
    }
    PetGameInstance::Toggle(itm->id, static_cast<uint32_t>(slot));
    return;
  }

  const uint64_t now = Window::dt_now_;
  if (now < item_use_cooldown_) {
    return;
  }
  // maplegd ItemWindow：物品/共享组冷却中，走 “You cannot use that item yet.”
  if (IsItemCoolingDown(itm->id)) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ =
        WzResource::LoadMSString(u"item2/t2", u"You cannot use that item yet.");
    NoticeUiSystem::Open();
    return;
  }
  // 095 的请求间隔按类型区分：药水 200ms，其余道具（状态/卷轴类）600ms。
  int64_t use_cooldown = 600;
  if (item_type == u"Consume") {
    auto* spec = LoadItemInfo(itm->id, 0);
    spec = spec != nullptr ? spec->find(u"../spec") : nullptr;
    if (spec != nullptr &&
        (spec->get_child(u"hp") != nullptr || spec->get_child(u"hpR") != nullptr ||
         spec->get_child(u"mp") != nullptr || spec->get_child(u"mpR") != nullptr)) {
      use_cooldown = 200;
    }
  }

  auto& g_character = CharacterGameInstance::self_;
  auto map_id = SceneSystemInstance::map_id_;
  auto cannot_here = [] {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ = WzResource::LoadMSString(u"cannotHere");
    NoticeUiSystem::Open();
  };
  // maplegd morph: 变身状态下不能使用椅子/骑乘（refuse_while_morphed）。
  if (!g_character.morph.empty() &&
      (item_type == u"Ins" || item_type == u"TamingMob")) {
    cannot_here();
    return;
  }
  // 095：死亡状态不能使用消耗/状态类道具。
  if (CharacterLogicSystem::LoadActionType(g_character) ==
      CharacterLogicSystem::ActionEnum::kDead) {
    return;
  }
  // maplegd ItemWindow._try_use：恢复 HP/MP 的药水在地图 fieldLimit bit10
  //（NO_POTIONS）禁用。
  if (item_type == u"Consume" && MapInfoGameInstance::IsPotionDisabled(map_id)) {
    auto* info = LoadItemInfo(itm->id, 0);
    auto* spec = info != nullptr ? info->find(u"../spec") : nullptr;
    auto* fields = spec != nullptr ? spec : info;
    if (fields != nullptr &&
        (fields->get_child(u"hp") != nullptr ||
         fields->get_child(u"hpR") != nullptr ||
         fields->get_child(u"mp") != nullptr ||
         fields->get_child(u"mpR") != nullptr)) {
      cannot_here();
      return;
    }
  }
  // 095 CheckUseRequirement：reqLevel 等级门槛（错误码 2）、reqField
  // 地图限定列表（错误码 3，如传送卷只能指定地图用）。字段缺失时跳过。
  {
    auto* info = LoadItemInfo(itm->id, 0);
    if (info != nullptr) {
      if (auto* lv = info->get_child(u"reqLevel");
          lv != nullptr && lv->type == wz::Type::Int) {
        const int require_lv =
            static_cast<wz::Property<int32_t>*>(lv)->get();
        if (static_cast<int>(g_character.level) < require_lv) {
          auto s = std::to_string(require_lv);
          NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
          NoticeUiSystem::notice_text_ =
              WzResource::LoadMSString(u"itemLevelTooLowPrefix") +
              std::u16string{s.begin(), s.end()} +
              WzResource::LoadMSString(u"itemLevelTooLowSuffix");
          NoticeUiSystem::Open();
          return;
        }
      }
      if (auto* fields = info->get_child(u"reqField");
          fields != nullptr && fields->get_children() != nullptr) {
        bool allowed = false;
        for (const auto& [k, v] : *fields->get_children()) {
          (void)k;
          if (v.empty() || v[0]->type != wz::Type::Int) {
            continue;
          }
          if (static_cast<uint32_t>(
                  static_cast<wz::Property<int32_t>*>(v[0])->get()) ==
              static_cast<uint32_t>(map_id)) {
            allowed = true;
            break;
          }
        }
        if (!allowed) {
          cannot_here();
          return;
        }
      }
    }
  }
  auto self_sit_cooldown = CharacterLogicSystem::self_sit_cooldown_;

  // 095 SendConsumeCashItemUseRequest：fieldLimit bit18 禁用现金道具。
  if (item_type == u"Cash" && MapInfoGameInstance::IsCashItemDisabled(map_id)) {
    cannot_here();
    return;
  }

  // 所有校验通过后，才设置使用冷却（095：请求间隔只在有效操作后生效）。
  item_use_cooldown_ = now + use_cooldown;
  // 物品自己的 useCooldown（秒）从此刻开始，背包里画 cooltime 遮罩。
  StartItemCooldown(itm->id);

  // 095 HiredShop：雇佣商人执照 0503000x → 摆摊设置窗（雇佣模式）。
  if (item_type == u"Cash" && itm->id.starts_with(u"0503")) {
    PlayerShopUiSystem::OpenHired(static_cast<uint32_t>(
        std::stoul(std::string{itm->id.begin(), itm->id.end()})));
    return;
  }

  // 095 SendConsumeCashItemUseRequest type=16：天气现金道具先弹输入框，
  // 由服务器 BlowWeather 广播后再显示 FloatNotice。
  // 095 TransientLayer_Exist：场上已有天气特效时拒绝再次使用。
  if (item_type == u"Cash" && itm->id.starts_with(u"0512")) {
    if (WeatherGameInstance::Exists()) {
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
      NoticeUiSystem::notice_text_ = WzResource::LoadMSString(u"weatherExist");
      NoticeUiSystem::Open();
      return;
    }
    WeatherDlgUiSystem::Open(itm->id);
    return;
  }

  // ---- 通用 Cash 道具分发器（0503/0512 之外的前缀路由）----
  if (item_type == u"Cash") {
    auto id_str = itm->id;
    // 效果道具 501xxxx：开关切换，持久化到服务端 QuestEx。
    if (id_str.starts_with(u"0501")) {
      UseEffectItem(itm);
      return;
    }
    // 重置卷轴 505xxxx：AP 重置（5050100）/ SP 重置（5051001）。
    if (id_str.starts_with(u"0505")) {
      UseStatReset(itm);
      return;
    }
    // 扩音器 507xxxx：弹出文本输入框，确认后广播。
    if (id_str.starts_with(u"0507")) {
      MegaphoneDlgUiSystem::Open(itm->id);
      return;
    }
    // 脚本道具 568xxxx：发送服务端，由服务端执行 give/random/choose 等。
    if (id_str.starts_with(u"0568")) {
      UseScriptItem(itm);
      return;
    }
    // 配色道具 578xxxx：简化版——消耗配色道具并提示。
    if (id_str.starts_with(u"0578")) {
      UsePalette(itm);
      return;
    }
    // 时尚箱 522xxxx：加权随机抽取 deco 道具。
    if (id_str.starts_with(u"0522")) {
      UseCrate(itm);
      return;
    }
    // 便携仓库 5450000：打开仓库 NPC 交互。
    if (id_str.starts_with(u"0545")) {
      UsePortableStorage(itm);
      return;
    }
    // Pet name tag / life water / pet skill items are Cash-classed by prefix,
    // so they must be handled here (the Consume branch never sees them).
    // 高级宠物食品 05249000：maplegd Pets.PREMIUM_FOOD，可把宠物喂到满，
    // spec 里没有宠物 id 列表（任何宠物都能吃），使用音效 UseShopItem。
    if (id_str == u"05249000") {
      if (PetGameInstance::Feed(id_str)) {
        AudioGameInstance::PlayNow(u"Game.img/UseShopItem");
        DecItemNum(itm, 1);
      }
      return;
    }
    if (itm->id == u"05170000") {
      PetGameInstance::UseNameTag(itm);
      return;
    }
    if (itm->id == u"05180000") {
      PetGameInstance::UseLifeWater(itm);
      return;
    }
    if (itm->id.starts_with(u"0519")) {
      PetGameInstance::UsePetSkillItem(itm);
      return;
    }
    // 其他 Cash 道具：暂不处理，静默返回。
    return;
  }

  if (item_type == u"TamingMob") {
    // 095：使用坐骑道具 = 上骑 / 再用下骑（SetRidingVehicle 语义）。
    if (CharacterLogicSystem::IsAlert()) {
      return;  // 受击/攻击中不能上骑（095 同款限制）
    }
    if (!g_character.mount.empty()) {
      CharacterLogicSystem::RunUnmount(g_character);
    } else {
      CharacterLogicSystem::RunMount(g_character, itm->id);
    }
    return;
  }

  if (item_type == u"Ins") {
    // 095 SendCreateMiniGameRequest：fieldLimit bit7 禁用小游戏。
    if ((IsMatchCardsTable(itm->id) || IsMinigameTable(itm->id)) &&
        MapInfoGameInstance::IsMinigameDisabled(map_id)) {
      cannot_here();
      return;
    }
    if (IsMatchCardsTable(itm->id)) {
      // 095 CMiniRoomBaseDlg：开房前先弹房间设置（公开/密码），确认后
      // 进入/创建房间，无同图空房时自己成为房主。
      MinigameSetupUiSystem::Open(1);
      return;
    }
    if (IsMinigameTable(itm->id)) {
      MinigameSetupUiSystem::Open(0);
      return;
    }
    if (itm->id.starts_with(u"0301") && self_sit_cooldown < Window::dt_now_) {
      // 095：alert 期间不能使用椅子。
      if (CharacterLogicSystem::IsAlert()) {
        return;
      }
      if (!g_character.morph.empty()) {
        return;
      }
      AudioGameInstance::PlayNow(u"Item.img/" + itm->id);
      auto action_type = CharacterLogicSystem::LoadActionType(g_character);
      switch (action_type) {
        case CharacterLogicSystem::ActionEnum::kStand: {
          CharacterLogicSystem::RunSitChair(g_character, itm->id);
          break;
        }
        case CharacterLogicSystem::ActionEnum::kSit: {
          CharacterLogicSystem::RunUnsitChair(g_character);
          break;
        }
        default: {
          break;
        }
      }
      return;
    }
  } else if (item_type == u"Consume") {
    // 宠物相关消耗品（maplegd pets.gd）：
    // 5170000 命名牌 → 改名宠物；5180000 生命之水 → 复活死亡宠物；
    // 519xxxx 宠物技能道具 → 给宠物加能力标志。
    // 0517/0518/0519 are classified as Cash by LoadItemType; see the Cash
    // dispatcher above (this branch is never reached for them).
    if (UseConsumeItem(itm)) {
      // maplegd Sfx.play_item_use：先找 Item/<id>/Use，没有就用
      // Item/<id/10000*10000>/Use（药水等共用 10000 段根音效）。
      std::u16string path = u"Item.img/" + itm->id + u"/Use";
      if (!AudioGameInstance::HasSound(path)) {
        const auto id_text = std::string{itm->id.begin(), itm->id.end()};
        const int base_id = std::stoi(id_text) / 10000 * 10000;
        auto base_text = std::to_string(base_id);
        if (base_text.size() < 8) {
          base_text.insert(0, 8 - base_text.size(), '0');
        }
        path = u"Item.img/" +
               std::u16string{base_text.begin(), base_text.end()} + u"/Use";
      }
      if (AudioGameInstance::HasSound(path)) {
        AudioGameInstance::PlayNow(path);
      }
      DecItemNum(itm, 1);
    }
  }
  // 道具使用后检查过期。
  ItemGameInstance::CheckExpire();
  return;
}

namespace {

// 普通消耗品的即时效果都在 info 的兄弟节点 spec 下（HP/MP 回复、moveTo、
// exp）；buff 药水与召唤怪分别由 UseBuffItem / UseMobItem 处理。
bool ApplyConsumeSpec(std::polymorphic<GameItem>& itm) {
  auto* info = ItemGameInstance::LoadItemInfo(itm->id, 0);
  if (info == nullptr) {
    return false;
  }
  auto* spec = info->find(u"../spec");
  // 旧数据里有把字段直接放在 info 下的道具，spec 缺失时退回 info。
  auto* fields = spec != nullptr ? spec : info;
  bool r = false;
  // 宠物食品（095：spec 里列出可喂的宠物 id + incRepleteness/incTameness）。
  {
    auto food_id = itm->id;
    if (food_id.size() < 8) {
      food_id.insert(0, 8 - food_id.size(), u'0');
    }
    if (PetGameInstance::Feed(food_id)) {
      r = true;
    }
  }
  // 百分比药水（hpR/mpR）按 MaxHP/MaxMP 算，而这两个上限只在 Update() 里重算；
  // 学 MaxHP/MP Increase 这类被动只改 ski_*_rate_，上限要等下一次 Update 才会
  // 更新。若用旧上限算，就正好“只回一半”（随后 SetHp 里的 Update 才把上限翻倍，
  // 血条停在 50%）。这里先刷新一次属性，保证按当前上限计算。
  CharacterStatGameInstance::Update();
  const int64_t hp_boost =
      100 + static_cast<int64_t>(CharacterStatGameInstance::GetHpRecoveryRate());
  const int64_t mp_boost =
      100 + static_cast<int64_t>(CharacterStatGameInstance::GetMpRecoveryRate());
  if (fields->get_child(u"hp")) {
    auto hp =
        static_cast<wz::Property<int>*>(fields->get_child(u"hp"))->get();
    auto sf_hp = CharacterStatGameInstance::GetHp();
    CharacterStatGameInstance::SetHp(
        sf_hp + static_cast<int32_t>(hp * hp_boost / 100));
    r = true;
  }
  if (fields->get_child(u"hpR")) {
    auto hp_ratio = std::clamp(
        static_cast<wz::Property<int>*>(fields->get_child(u"hpR"))->get(), 0,
        100);
    auto sf_hp_max = CharacterStatGameInstance::GetHpMax();
    auto sf_hp = CharacterStatGameInstance::GetHp();
    const int64_t heal =
        static_cast<int64_t>(sf_hp_max) * hp_ratio * hp_boost / 10000;
    CharacterStatGameInstance::SetHp(sf_hp + static_cast<int32_t>(heal));
    r = true;
  }
  if (fields->get_child(u"mp")) {
    auto mp =
        static_cast<wz::Property<int>*>(fields->get_child(u"mp"))->get();
    auto sf_mp = CharacterStatGameInstance::GetMp();
    CharacterStatGameInstance::SetMp(
        sf_mp + static_cast<int32_t>(mp * mp_boost / 100));
    r = true;
  }
  if (fields->get_child(u"mpR")) {
    auto mp_ratio = std::clamp(
        static_cast<wz::Property<int>*>(fields->get_child(u"mpR"))->get(), 0,
        100);
    auto sf_mp_max = CharacterStatGameInstance::GetMpMax();
    auto sf_mp = CharacterStatGameInstance::GetMp();
    const int64_t gain =
        static_cast<int64_t>(sf_mp_max) * mp_ratio * mp_boost / 10000;
    CharacterStatGameInstance::SetMp(sf_mp + static_cast<int32_t>(gain));
    r = true;
  }
  if (fields->get_child(u"moveTo")) {
    auto move_to =
        static_cast<wz::Property<int>*>(fields->get_child(u"moveTo"))->get();
    // maplegd ItemData.get_scroll_target：回城卷轴的 moveTo 为 999999999 时
    // 表示“最近的村庄”，要用当前地图的 returnMap 解析；不能把这个哨兵值
    // 当地图 id 发给服务端（会让 LoadMob 取不到地图而崩）。
    constexpr int kNearestTown = 999999999;
    const uint32_t current_map = SceneSystemInstance::map_id_;
    const bool nearest_town = move_to == kNearestTown;
    const int32_t field_limit =
        MapInfoGameInstance::LoadFieldLimit(current_map);
    // bit5：所有回城卷轴禁用；bit8：只禁用指定城镇的回城卷轴。
    bool refuse_map = (field_limit & (1 << 5)) != 0 ||
                      (!nearest_town && (field_limit & (1 << 8)) != 0);
    bool refuse_place = false;
    if (nearest_town) {
      const uint32_t return_map =
          MapInfoGameInstance::LoadReturnMap(current_map);
      if (return_map == 0 ||
          return_map == static_cast<uint32_t>(kNearestTown) ||
          return_map == current_map) {
        refuse_map = true;
      } else {
        move_to = static_cast<int>(return_map);
      }
    } else if (move_to == 0 ||
               static_cast<uint32_t>(move_to) == current_map) {
      refuse_map = true;
    }
    const uint32_t target = static_cast<uint32_t>(move_to);
    if (!refuse_map &&
        (target == 0 || target == static_cast<uint32_t>(kNearestTown) ||
         WzResource::LoadMapNode(target) == nullptr)) {
      refuse_place = true;
    }
    if (refuse_map || refuse_place) {
      const bool english = WzResource::GetLanguage() == WzLanguage::kEnglish;
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
      NoticeUiSystem::notice_text_ =
          refuse_map
              ? WzResource::LoadMSString(
                    u"returnScrollOnMap",
                    english ? u"You can't use that on this map."
                            : u"你无法在这张地图上使用。")
              : WzResource::LoadMSString(
                    u"returnScrollCannotGo",
                    english ? u"You cannot go to that place."
                            : u"你无法前往该地点。");
      NoticeUiSystem::Open();
      return false;
    }
    SceneSystemInstance::EnterPrepare(target, u"sp", 0);
    r = true;
  }
  if (fields->get_child(u"exp")) {
    auto exp =
        static_cast<wz::Property<int>*>(fields->get_child(u"exp"))->get();
    CharacterStatGameInstance::AddExp(exp);
    r = true;
  }
  return r;
}

}  // namespace

bool ItemGameInstance::UseConsumeItem(const std::u16string& id) {
  auto itm = LoadItem(id, 1);
  if (itm->id.empty()) {
    return false;
  }
  return UseConsumeItem(itm);
}

bool ItemGameInstance::UseConsumeItem(std::polymorphic<GameItem>& itm) {
  bool r = false;
  if (UseBuffItem(itm)) {
    r = true;
  }
  if (ApplyConsumeSpec(itm)) {
    r = true;
  }
  if (UseMobItem(itm)) {
    r = true;
  }
  return r;
}

// ============================================================
// Cash 道具子系统
// ============================================================

// 效果道具 501xxxx：开关切换（095 ServerEffectItems）。
// 当前已激活的效果道具 id；0 = 无。切换后发服务端持久化。
static inline std::u16string g_active_effect_item_;
// maplegd ItemUseClient.EFFECT_ITEM_GAP_MS：上次开启后 2 秒内不再响应。
static inline bool g_effect_item_on_at_recorded_ = false;
static inline uint64_t g_effect_item_on_at_ = 0;

void ItemGameInstance::ResetRuntime() {
  item_use_cooldown_ = 0;
  g_item_cooldowns.clear();
  g_effect_item_on_at_recorded_ = false;
  g_effect_item_on_at_ = 0;
}

uint32_t ItemGameInstance::GetActiveEffectItem() {
  if (g_active_effect_item_.empty()) {
    return 0;
  }
  return static_cast<uint32_t>(
      std::stoul(std::string{g_active_effect_item_.begin(),
                              g_active_effect_item_.end()}));
}

void ItemGameInstance::SetActiveEffectItem(uint32_t id) {
  if (id == 0) {
    g_active_effect_item_.clear();
  } else {
    auto text = std::format("{:08d}", id);
    g_active_effect_item_ = {text.begin(), text.end()};
  }
  // 渲染与网络同步都以 Character.effect_item_id 为准，这里保持自己角色一致。
  CharacterGameInstance::self_.effect_item_id = id;
}

bool ItemGameInstance::IsActiveEffectItem(const std::u16string& id) {
  const uint32_t active = GetActiveEffectItem();
  if (active == 0 || id.empty()) {
    return false;
  }
  uint32_t value = 0;
  for (char16_t c : id) {
    if (c < u'0' || c > u'9') {
      return false;
    }
    value = value * 10 + static_cast<uint32_t>(c - u'0');
  }
  return value == active;
}

void ItemGameInstance::UseEffectItem(std::polymorphic<GameItem>& itm) {
  auto& sf = CharacterGameInstance::self_;
  // 变身时不能使用效果道具。
  if (!sf.morph.empty()) {
    return;
  }
  constexpr uint64_t kEffectItemGapMs = 2000;
  const uint64_t now = Window::dt_now_;
  if (g_effect_item_on_at_recorded_ &&
      now - g_effect_item_on_at_ < kEffectItemGapMs) {
    return;
  }
  uint32_t item_id = static_cast<uint32_t>(
      std::stoul(std::string{itm->id.begin(), itm->id.end()}));
  // 已在激活状态则关闭，否则开启。
  uint32_t shown = (g_active_effect_item_ == itm->id) ? 0 : item_id;
  if (shown != 0) {
    g_effect_item_on_at_recorded_ = true;
    g_effect_item_on_at_ = now;
  }
  SetActiveEffectItem(shown);
  // 效果道具是常驻外观：把角色数据（含 effect_item_id）广播给同图其他玩家，
  // 否则别人只有切换地图/重新进图后才看得到。
  CharacterLogicSystem::cct_.map_id = SceneSystemInstance::map_id_;
  // 通过 ClientCharacterState 通知服务端持久化。
  fbs::StateT st;
  st.state = fbs::StateEnum_ITEM_USE;
  st.val = shown;
  st.sub_val = 1;
  CharacterLogicSystem::ccs_.payload.push_back(
      std::make_unique<fbs::StateT>(st));
  CharacterLogicSystem::ccs_.map_id = SceneSystemInstance::map_id_;
  ClientRequest::SendToHost(CharacterLogicSystem::ccs_);
  // maplegd ServerEffectItems：效果道具是开关型现金道具，不消耗。
}

// 重置卷轴 505xxxx：AP 重置（5050100）/ SP 重置（5051001）。
// 095 ServerStatReset：等级 10+ 且有 AP 可还 → AP 重置；有技能可清 → SP 重置。
void ItemGameInstance::UseStatReset(std::polymorphic<GameItem>& itm) {
  uint32_t item_id = static_cast<uint32_t>(
      std::stoul(std::string{itm->id.begin(), itm->id.end()}));
  auto& sf = CharacterGameInstance::self_;
  if (sf.level <= 0) {
    return;
  }
  if (item_id == 5050100) {
    // AP 重置：等级 10+，且有属性超过基础值 4。
    if (sf.level < 10) {
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
      NoticeUiSystem::notice_text_ = WzResource::LoadMSString(
          u"item2/t3", u"Level 10 or higher required.");
      NoticeUiSystem::Open();
      return;
    }
    auto str = CharacterStatGameInstance::GetStrAp();
    auto dex = CharacterStatGameInstance::GetDexAp();
    auto int_ = CharacterStatGameInstance::GetIntAp();
    auto luk = CharacterStatGameInstance::GetLukAp();
    auto hp_ap = CharacterStatGameInstance::GetHpAp();
    auto mp_ap = CharacterStatGameInstance::GetMpAp();
    if (str <= 4 && dex <= 4 && int_ <= 4 && luk <= 4 &&
        hp_ap == 0 && mp_ap == 0) {
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
      NoticeUiSystem::notice_text_ =
          WzResource::LoadMSString(u"item2/t4", u"Nothing to reset.");
      NoticeUiSystem::Open();
      return;
    }
    // 重置：每项保留基础 4 点，超出部分的 AP 回到 remain_ap_。
    CharacterStatGameInstance::ResetAp();
    DecItemById(itm->id);
  } else if (item_id == 5051001) {
    // SP 重置：有已学技能才有效。
    bool has_skill = false;
    auto job_id = sf.job;
    auto ski_tree = JobSkillGameInstance::LoadSkiTree(job_id);
    auto& skills = SkillGameInstance::Skis();
    for (auto ski_t : ski_tree) {
      auto job_skis = JobSkillGameInstance::LoadJobSkis(ski_t);
      for (auto [k, v] : job_skis) {
        auto ski_lv = JobSkillGameInstance::LoadSkiLevel(k);
        if (ski_lv > 0) {
          has_skill = true;
          break;
        }
      }
      if (has_skill) break;
    }
    if (!has_skill) {
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
      NoticeUiSystem::notice_text_ =
          WzResource::LoadMSString(u"item2/t5", u"No skills to reset.");
      NoticeUiSystem::Open();
      return;
    }
    // SP 重置：清空所有已学技能等级，SP 回到 remain_sp。
    for (auto ski_t : ski_tree) {
      auto job_skis = JobSkillGameInstance::LoadJobSkis(ski_t);
      for (auto [k, v] : job_skis) {
        auto ski_lv = JobSkillGameInstance::LoadSkiLevel(k);
        if (ski_lv > 0) {
          auto ski_id = std::stoul(std::string{k.begin(), k.end()});
          JobSkillGameInstance::skill_point_.erase(ski_id);
        }
      }
    }
    JobSkillGameInstance::RecalculateRemainSp();
    CharacterStatGameInstance::Update();
    DecItemById(itm->id);
  }
}

// 脚本道具 568xxxx：仓库栏扩充券与自选栏位扩充券在本地完成交互，其余
// 发送服务端执行（give/random/choose/points/read/journal 等）。
void ItemGameInstance::UseScriptItem(std::polymorphic<GameItem>& itm) {
  // 仓库栏5格扩充券（5680000）：和自选栏位扩充券一样走 NpcDlg 确认流程。
  if (itm->id == u"05680000") {
    PackageUiSystem::BeginStorageSlotCoupon();
    return;
  }
  // Selective 5-slot Coupon（5680001）：照 maplegd 对齐的页签菜单 → Yes/No
  // 确认 → +5 格（PackageUiSystem::BeginSlotCoupon）。
  if (itm->id == u"05680001") {
    PackageUiSystem::BeginSlotCoupon();
    return;
  }
  auto& sf = CharacterGameInstance::self_;
  fbs::StateT st;
  st.state = fbs::StateEnum_ITEM_USE;
  uint32_t item_id = static_cast<uint32_t>(
      std::stoul(std::string{itm->id.begin(), itm->id.end()}));
  st.val = item_id;
  st.sub_val = 1;
  CharacterLogicSystem::ccs_.payload.push_back(
      std::make_unique<fbs::StateT>(st));
  CharacterLogicSystem::ccs_.map_id = SceneSystemInstance::map_id_;
  ClientRequest::SendToHost(CharacterLogicSystem::ccs_);
  // 服务端处理后回包，本地同步消耗道具。
  DecItemById(itm->id);
}

// 配色道具 578xxxx：简化版——消耗配色道具并提示。
// 完整配色系统需要 Deco 染料数据结构（colorvar/effect），暂以提示替代。
void ItemGameInstance::UsePalette(std::polymorphic<GameItem>& itm) {
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
  NoticeUiSystem::notice_text_ =
      WzResource::LoadMSString(u"paletteUsed", u"Palette used.");
  NoticeUiSystem::Open();
  DecItemById(itm->id);
}

// 过期系统：检查背包中过期道具并清理（客户端权威，按需调用）。
bool ItemGameInstance::CheckExpire() {
  const uint64_t now = Window::dt_time_;
  bool removed = false;
  for (int tab = 0; tab < 6; ++tab) {
    auto& items = PackageGameInstance::data_[tab];
    for (int i = 0; i < (int)items.size(); ++i) {
      auto& itm = items[i];
      if (itm->id.empty()) {
        continue;
      }
      if (itm->expire == 0 || itm->expire > now) {
        continue;
      }
      // 过期道具：清空格子。
      itm = std::polymorphic<GameItem>(GameItem{});
      removed = true;
    }
  }
  // 暂存区过期检查由 cash_shop_ui_system 自行处理。
  if (removed) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ =
        WzResource::LoadMSString(u"item2/t7", u"Some items have expired.");
    NoticeUiSystem::Open();
    PetGameInstance::OnInventoryChanged();
  }
  return true;
}

// 时尚箱 522xxxx：从 WZ 读取箱子配置，加权随机抽取 deco 道具。
void ItemGameInstance::UseCrate(std::polymorphic<GameItem>& itm) {
  // 读取箱子配置：从 Etc/Cash.img/Box/<id> 或 Item.img/<id>/box。
  auto info = LoadItemInfo(itm->id, 0);
  if (info == nullptr) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ =
        WzResource::LoadMSString(u"item2/t8", u"Invalid crate.");
    NoticeUiSystem::Open();
    return;
  }
  auto box_node = info->find(u"box");
  if (box_node == nullptr || box_node->get_children() == nullptr) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ =
        WzResource::LoadMSString(u"item2/t9", u"Empty crate.");
    NoticeUiSystem::Open();
    return;
  }
  // 加权随机抽取。
  std::vector<std::pair<std::u16string, int>> pool;
  for (auto [k, v] : *box_node->get_children()) {
    auto item_node = v[0];
    if (item_node == nullptr) {
      continue;
    }
    auto* id_node = item_node->get_child(u"id");
    auto* weight_node = item_node->get_child(u"prob");
    if (id_node == nullptr) {
      continue;
    }
    auto id = static_cast<wz::Property<std::u16string>*>(id_node)->get();
    int weight = weight_node != nullptr
                     ? static_cast<wz::Property<int>*>(weight_node)->get()
                     : 1;
    pool.push_back({id, weight});
  }
  if (pool.empty()) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ =
        WzResource::LoadMSString(u"item2/t10", u"No items in crate.");
    NoticeUiSystem::Open();
    return;
  }
  int total = 0;
  int min_weight = INT32_MAX;
  for (auto& [id, w] : pool) {
    total += w;
    min_weight = std::min(min_weight, w);
  }
  if (total <= 0) {
    return;
  }
  std::uniform_int_distribution<int> dist(0, total - 1);
  int roll = dist(RandomGameInstance::gen_);
  for (auto& [id, w] : pool) {
    roll -= w;
    if (roll < 0) {
      // 抽取到 deco 道具，放入背包。
      auto new_item = LoadItem(id, 1);
      auto result = PackageGameInstance::AddNewItem(new_item);
      if (!result.has_value()) {
        NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
        NoticeUiSystem::notice_text_ =
            WzResource::LoadMSString(u"item2/t11", u"Inventory full.");
        NoticeUiSystem::Open();
        return;
      }
      DecItemById(itm->id);
      // maplegd crate_result_window：最低概率档为 advanced，播 MFC_advanced；
      // 其余播 MFC_common。
      AudioGameInstance::PlayNow(w <= min_weight ? u"UI.img/MFC_advanced"
                                                 : u"UI.img/MFC_common");
      return;
    }
  }
}

// 便携仓库 5450000：打开仓库 NPC 交互（客户端权威，1 小时冷却）。
void ItemGameInstance::UsePortableStorage(std::polymorphic<GameItem>& itm) {
  // Sentinel is "earliest allowed time"; a fresh process starts at dt_now_ ~ 0
  // and would otherwise look like "used one hour ago".
  static uint64_t next_use = 0;
  if (Window::dt_now_ < next_use) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ = WzResource::LoadMSString(
        u"item2/t12", u"Portable storage cooling down.");
    NoticeUiSystem::Open();
    return;
  }
  next_use = Window::dt_now_ + 3600000;
  // 打开仓库 UI（复用现有 StorageUiSystem）。
  DecItemById(itm->id);
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
  NoticeUiSystem::notice_text_ =
      WzResource::LoadMSString(u"item2/t13", u"Portable storage opened.");
  NoticeUiSystem::Open();
}

}  // namespace sdlms
