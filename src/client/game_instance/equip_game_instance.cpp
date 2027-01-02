#include "src/client/game_instance/equip_game_instance.h"

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/pet_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/game_instance/text_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/logic/cursor_logic_system.h"
#include "src/client/system/ui/equip_ui_system.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_character_instance.h"

#include <wz/Property.h>

#include <cstdint>
#include <flat_map>
#include <flat_set>
#include <optional>
#include <ranges>
#include <string>
#include <vector>

namespace sdlms {

namespace {

// 装备 info 里可能缺 reqJob/reqSTR 之类的字段（宠物装备就只有 reqLevel/tuc），
// 缺失时按 0 处理，避免解引用空节点。
int ReadEquipInt(wz::Node* info, const char16_t* key) {
  if (info == nullptr) {
    return 0;
  }
  auto* node = info->get_child(key);
  if (node == nullptr || node->type != wz::Type::Int) {
    return 0;
  }
  return static_cast<wz::Property<int>*>(node)->get();
}

// maplegd CharacterStats.fits_gender：装备 id 的千位数字 0/5 男、1/6 女，
// 其余男女通用；角色 gender 0 男、1 女。
bool FitsGenderImpl(const std::u16string& id, uint8_t gender) {
  int value = 0;
  try {
    value = std::stoi(std::string{id.begin(), id.end()});
  } catch (...) {
    return true;
  }
  if (value <= 0) {
    return true;
  }
  const int digit = (value / 1000) % 10;
  if ((digit == 0 || digit == 5) && gender != 0) {
    return false;
  }
  if ((digit == 1 || digit == 6) && gender != 1) {
    return false;
  }
  return true;
}

bool IsPetEquipItem(int item_id) {
  return item_id / 100000 == 18;
}

bool IsBlackUpgradeItem(int item_id) {
  return item_id / 100 == 20491;
}

bool IsAccUpgradeItem(int item_id) {
  return item_id / 100 == 20492;
}

bool IsHyperUpgradeItem(int item_id) {
  return item_id / 100 == 20493;
}

bool IsItemOptionUpgradeItem(int item_id) {
  return item_id / 100 == 20494;
}

bool IsNewUpgradeItem(int item_id) {
  return item_id / 1000 == 2046;
}

bool IsDurabilityUpgradeItem(int item_id) {
  return item_id / 1000 == 2047;
}

// 095 is_correct_upgrade_equip: scroll id -> applicable equip category.

bool IsCorrectUpgradeEquip(int scroll_id, int equip_id) {
  const int scroll_type = scroll_id / 10000;
  if (scroll_type == 249 || scroll_type == 247) {
    return true;
  }
  if (scroll_type != 204 || equip_id / 1000000 != 1) {
    return false;
  }
  if (((scroll_id / 100 == 20490 || IsBlackUpgradeItem(scroll_id)) &&
       !IsPetEquipItem(equip_id)) ||
      IsHyperUpgradeItem(scroll_id) ||
      IsItemOptionUpgradeItem(scroll_id)) {
    return true;
  }
  const int scroll_category = (scroll_id - 2040000) / 100;
  const int equip_category = equip_id / 10000 % 100;
  if (IsAccUpgradeItem(scroll_id)) {
    return equip_category >= 11 && equip_category <= 13;
  }
  if (IsNewUpgradeItem(scroll_id) || IsDurabilityUpgradeItem(scroll_id)) {
    switch (scroll_category % 10) {
      case 0:
        return equip_category >= 30 && equip_category <= 39;
      case 1:
        return equip_category >= 40 && equip_category <= 49;
      case 2:
        return equip_category == 0 ||
               (equip_category > 3 && equip_category <= 10);
      case 3:
        switch (equip_category) {
          case 1:
          case 2:
          case 3:
          case 11:
          case 12:
          case 13:
          case 14:
            return true;
          default:
            return false;
        }
      default:
        return true;
    }
  }
  return scroll_category == equip_category;
}

}  // namespace

bool EquipGameInstance::CheckEquip(const std::u16string& id) {
  auto r = id.substr(0, 2);
  if (r == u"01") {
    return true;
  }
  return false;
}

std::polymorphic<GameItem> EquipGameInstance::LoadItem(
    const std::u16string& id) {
  // 点装是装饰栏道具（GameDecoItem），不是普通装备；否则拾取/任务奖励会
  // 落进装备栏（maplegd ItemData.get_tab 的 Deco 规则）。
  if (IsCashEquip(id)) {
    GameDecoItem deco;
    deco.id = id;
    return std::polymorphic<GameItem>(deco);
  }
  GameEquipItem eqp;
  eqp.type = ItemEnum::kEquip;
  eqp.id = id;
  auto r = std::polymorphic<GameItem>(eqp);
  return r;
}

std::u16string EquipGameInstance::LoadEquipType(const std::u16string& id) {
  auto result = id.substr(1, 3);
  static const std::flat_map<std::u16string, std::u16string> equip_type = {
      // Accessory
      {u"101", u"Accessory"},
      {u"102", u"Accessory"},
      {u"103", u"Accessory"},
      {u"112", u"Accessory"},
      {u"113", u"Accessory"},
      {u"114", u"Accessory"},
      {u"115", u"Accessory"},
      // Cap
      {u"100", u"Cap"},
      // Cape
      {u"110", u"Cape"},
      // Coat
      {u"104", u"Coat"},
      // Glove
      {u"108", u"Glove"},
      // Longcoat
      {u"105", u"Longcoat"},
      // Pants
      {u"106", u"Pants"},
      // PetEquip
      {u"180", u"PetEquip"},
      {u"181", u"PetEquip"},
      // Ring
      {u"111", u"Ring"},
      // Shield
      {u"109", u"Shield"},
      // Shoes
      {u"107", u"Shoes"},
      // TamingMob
      {u"190", u"TamingMob"},
      {u"191", u"TamingMob"},
      {u"193", u"TamingMob"},
      // Weapon
      {u"130", u"Weapon"},
      {u"131", u"Weapon"},
      {u"132", u"Weapon"},
      {u"133", u"Weapon"},
      {u"137", u"Weapon"},
      {u"138", u"Weapon"},
      // 空手伪武器 01392000（maplegd Avatar.BAREHANDS，islot Wp、攻击类型 39）：
      // 会用到它的只有渲染时"空槽补默认"，不在任何装备栏里。
      {u"139", u"Weapon"},
      {u"140", u"Weapon"},
      {u"141", u"Weapon"},
      {u"142", u"Weapon"},
      {u"143", u"Weapon"},
      {u"144", u"Weapon"},
      {u"145", u"Weapon"},
      {u"146", u"Weapon"},
      {u"147", u"Weapon"},
      {u"148", u"Weapon"},
      {u"149", u"Weapon"},
      {u"160", u"Weapon"},
      {u"170", u"Weapon"},
      {u"000", u"Body"},
      {u"001", u"Head"},
      {u"002", u"Face"},
      {u"003", u"Hair"},
  };
  if (equip_type.contains(result)) {
    return equip_type.at(result);
  }
  return u"";
}

// 饰品的细分槽位：v95 的装备窗现金页有 faceacc / eyeacc / earacc 三个槽，
// 分别对应 Character.wz/Accessory/<id>.img/info/islot 的 Af / Ay / Ae。
EquipGameInstance::AccessoryPart EquipGameInstance::LoadAccessoryPart(
    const std::u16string& id) {
  auto* info = LoadEquipInfo(id);
  if (info == nullptr) {
    return AccessoryPart::kOther;
  }
  auto* islot = info->get_child(u"islot");
  if (islot == nullptr || islot->type != wz::Type::String) {
    return AccessoryPart::kOther;
  }
  const auto slot = static_cast<wz::Property<std::u16string>*>(islot)->get();
  if (slot == u"Af") {
    return AccessoryPart::kFace;
  }
  if (slot == u"Ay") {
    return AccessoryPart::kEye;
  }
  if (slot == u"Ae") {
    return AccessoryPart::kEar;
  }
  return AccessoryPart::kOther;
}

std::u16string EquipGameInstance::LoadEquipTypeName(const std::u16string& id) {
  auto type = LoadEquipType(id);
  // 武器再细分一次：weapon/type 的键是 4 位前缀（0130 → 单手剑）。
  // 0148/0149/0160 这类本地数据里没有的武器前缀会取不到，交给下面的
  // equipTypeWeapon 兜底成「武器」，不再空指针解引用。
  if (type == u"Weapon") {
    auto sub_id = id.substr(0, 4);
    auto weapon_type = WzResource::LoadMSString(u"weapon/type/" + sub_id);
    if (!weapon_type.empty()) {
      return weapon_type;
    }
  }
  // 其余类别走双语资源里的 equipType<Type>（帽子 / 上衣 / 套服 …）。
  if (!type.empty()) {
    auto type_name = WzResource::LoadMSString(u"equipType" + type);
    if (!type_name.empty()) {
      return type_name;
    }
  }
  return type;
}

wz::Node* EquipGameInstance::LoadEquipInfo(const std::u16string& id) {
  static std::flat_map<std::u16string, wz::Node*> cache;
  if (!cache.contains(id)) {
    auto equip_type = LoadEquipType(id);
    if (equip_type.empty() || WzResource::character_ == nullptr) {
      cache[id] = nullptr;
    } else {
      cache[id] =
          WzResource::character_->find(equip_type + u"/" + id + u".img/info");
    }
  }
  return cache[id];
}

wz::Node* EquipGameInstance::LoadEquipIconNode(const std::u16string& id) {
  auto* info = LoadEquipInfo(id);
  if (info == nullptr) {
    return nullptr;
  }
  for (const char16_t* key : {u"icon", u"iconRaw"}) {
    auto* node = info->get_child(key);
    if (node != nullptr && WzResource::HasCanvasArt(node)) {
      return node;
    }
  }
  return nullptr;
}

bool EquipGameInstance::IsCashEquip(const std::u16string& id) {
  // cache 放在 LoadEquipInfo 里，这里只多做一次 info/cash 读取；背包每帧
  // 都会问一遍，量很小。
  auto* info = LoadEquipInfo(id);
  if (info == nullptr) {
    return false;
  }
  auto* cash = info->get_child(u"cash");
  return cash != nullptr && cash->type == wz::Type::Int &&
         static_cast<wz::Property<int>*>(cash)->get() != 0;
}

bool EquipGameInstance::FitsGender(const std::u16string& id, uint8_t gender) {
  return FitsGenderImpl(id, gender);
}

// 095 CUser::SetAbilityEquip：戒指槽 info 的 nameTag/chatBalloon。
// 点装戒指是 Item.wz/Cash 下的道具（本数据包 050107xx 等），没有
// Character.wz 资源——必须从 Item.wz 读，否则点装名片/气泡永远取不到。
// 返回 std::nullopt = info 里没有这个字段（和"字段存在但值为 0"区分开）。
namespace {

std::optional<int32_t> ReadRingField(const std::u16string& id,
                                     const char16_t* field) {
  auto read = [&field](wz::Node* info) -> std::optional<int32_t> {
    if (info == nullptr) {
      return std::nullopt;
    }
    auto* v = info->get_child(field);
    if (v == nullptr || v->type != wz::Type::Int) {
      return std::nullopt;
    }
    return static_cast<wz::Property<int32_t>*>(v)->get();
  };
  // 1) 点装：Item.wz/Cash/<段>.img/<id>/info。
  if (id.size() >= 8) {
    auto seg = id.substr(0, 4) + u".img";
    if (auto* image = WzResource::item_->find(u"Cash/" + seg);
        image != nullptr) {
      if (auto* item = image->get_child(id); item != nullptr) {
        if (auto v = read(item->get_child(u"info")); v.has_value()) {
          return v;
        }
      }
    }
  }
  // 2) 普通戒指（带同名字段的普通装备）：Character.wz/Ring。
  return read(EquipGameInstance::LoadEquipInfo(id));
}

const std::optional<int32_t>& CachedRingField(const std::u16string& id,
                                              const char16_t* field) {
  static std::flat_map<std::u16string, std::optional<int32_t>> cache;
  auto key = id + u"/" + field;
  if (!cache.contains(key)) {
    cache[key] = ReadRingField(id, field);
  }
  return cache.at(key);
}

}  // namespace

int32_t EquipGameInstance::LoadRingStyle(const std::u16string& id,
                                         const char16_t* field) {
  return CachedRingField(id, field).value_or(0);
}

bool EquipGameInstance::HasRingStyle(const std::u16string& id,
                                     const char16_t* field) {
  return CachedRingField(id, field).has_value();
}

int EquipGameInstance::RingFunctionKind(const std::u16string& id) {
  if (HasRingStyle(id, u"chatBalloon")) {
    return 0;
  }
  if (HasRingStyle(id, u"nameTag")) {
    return 1;
  }
  return 2;
}

int32_t EquipGameInstance::LoadRingStyle(const GameCharacter& g,
                                         const char16_t* field, int32_t def) {
  // 095 SetAbilityEquip：按 g_anRingBodyPart 的顺序（4 个戒指槽）逐槽读
  // info 里的 chatBalloon / nameTag，只有非零值才覆盖（`if (int32)
  // m_nChatBalloonType = int32`）→ 下标靠后的槽最终说了算。
  // 每个槽先看点装（ringN_deco），没有再回退普通装备（ringN）——和渲染
  // 用的"点装盖住同名普通装备"一致。
  const std::optional<GameDecoItem>* decos[4] = {
      &g.ring0_deco, &g.ring1_deco, &g.ring2_deco, &g.ring3_deco};
  const std::optional<GameEquipItem>* equips[4] = {
      &g.ring0, &g.ring1, &g.ring2, &g.ring3};
  int32_t result = def;
  for (int i = 0; i < 4; ++i) {
    std::u16string id;
    if (decos[i]->has_value()) {
      id = decos[i]->value().id;
    } else if (equips[i]->has_value()) {
      id = equips[i]->value().id;
    } else {
      continue;
    }
    const int32_t style = LoadRingStyle(id, field);
    if (style != 0) {
      result = style;
    }
  }
  return result;
}

EquipGameInstance::WeaponType EquipGameInstance::LoadWeaponType(
    const GameCharacter& g_character) {
  if (!g_character.weapon.has_value()) {
    return WeaponType::kNone;
  }
  auto g_weapon = g_character.weapon->id;
  auto g_weapon_info = EquipGameInstance::LoadEquipInfo(g_weapon);
  if (g_weapon_info == nullptr) {
    return WeaponType::kNone;
  }
  auto attack_type =
      static_cast<wz::Property<int16_t>*>(g_weapon_info->get_child(u"attack"))
          ->get();
  return (WeaponType)attack_type;
}

EquipGameInstance::WeaponEnum EquipGameInstance::LoadWeaponEnum(
    const std::u16string& id) {
  if (id.empty()) {
    return WeaponEnum::kNone;
  }
  // 装备 id 形如 "013xxxxx"：大类码 = id / 10000，低两位即武器类别（130 �?30�?
  std::string s{id.begin(), id.end()};
  return static_cast<WeaponEnum>((std::stoi(s) / 10000) % 100);
}

// 095 IsAbleToEquip：双手武器和盾互斥（装备窗的空盾槽据此盖 wearDisabled）。
bool EquipGameInstance::IsTwoHandedWeapon(const std::u16string& id) {
  const auto weapon = LoadWeaponEnum(id);
  return weapon == WeaponEnum::kSword2H || weapon == WeaponEnum::kAxe2H ||
         weapon == WeaponEnum::kMace2H || weapon == WeaponEnum::kSpear ||
         weapon == WeaponEnum::kPolearm || weapon == WeaponEnum::kBow ||
         weapon == WeaponEnum::kCrossbow || weapon == WeaponEnum::kClaw ||
         weapon == WeaponEnum::kKnuckle || weapon == WeaponEnum::kGun;
}

std::u16string EquipGameInstance::LoadEquipName(const std::u16string& id) {
  static auto str_node = WzResource::LoadStringNode(u"Eqp.img/ClassicWorld");
  auto type = LoadEquipType(id);
  if (str_node == nullptr || type.empty()) {
    return u"";
  }
  auto view = id | std::views::drop_while([](char16_t c) { return c == u'0'; });
  std::u16string result(view.begin(), view.end());
  auto* type_node = str_node->get_child(type);
  if (type_node == nullptr) {
    return u"";
  }
  auto* entry = type_node->get_child(result);
  if (entry == nullptr) {
    return u"";
  }
  auto* str = entry->get_child(u"name");
  if (str == nullptr || str->type != wz::Type::String) {
    return u"";
  }
  return static_cast<wz::Property<std::u16string>*>(str)->get();
}

bool EquipGameInstance::IsCursedScroll(const std::u16string& id) {
  // 缓存：tooltip / 格子配色每帧都会问。值用 uint8_t 而不是 bool ——
  // flat_map 的映射容器是 vector<T>，vector<bool> 是位压缩特化，取引用编译不过。
  static std::flat_map<std::u16string, uint8_t> cache;
  if (auto it = cache.find(id); it != cache.end()) {
    return it->second != 0;
  }
  bool cursed = false;
  if (auto* info = ItemGameInstance::LoadItemInfo(id, 0); info != nullptr) {
    auto* node = info->get_child(u"cursed");
    cursed = node != nullptr && node->type == wz::Type::Int &&
             static_cast<wz::Property<int>*>(node)->get() > 0;
  }
  cache[id] = cursed ? uint8_t{1} : uint8_t{0};
  return cursed;
}

// 095 GW_ItemSlotEquip::GetItemGrade（option & 3）：
//   0=未强化 1=卷轴成功（蓝名 #5CA1FF）2=诅咒卷成功（紫名 #C261FF）
// 3=特级（橙 #FFCC00，DrawGradeFrame 同款）。由装备的强化记录推导。
int EquipGameInstance::LoadEquipGrade(const GameEquipItem& equip) {
  int grade = 0;
  for (const auto& scroll : equip.scroll) {
    if (!scroll.success) {
      continue;
    }
    // GameScroll::cursed 只有在"当场砸卷"那一刻才被赋值，其它重建路径都拿不到
    //（存档 LoadItemUnion、交易 FromUnion、角色快照 LoadGCharacter 都只还原
    // scroll_id + success）→ 诅咒卷成功后一重登/一交易，紫名就掉回蓝名。
    // 这里按卷轴 id 现查 WZ 的 info/cursed 兜底。
    const bool is_cursed = scroll.cursed || IsCursedScroll(scroll.id);
    grade = std::max(grade, is_cursed ? 2 : 1);
  }
  return grade;
}

std::u16string EquipGameInstance::LoadEquipDesc(const std::u16string& id) {
  static auto str_node = WzResource::LoadStringNode(u"Eqp.img/ClassicWorld");
  auto type = LoadEquipType(id);
  if (str_node == nullptr || type.empty()) {
    return u"";
  }
  auto view = id | std::views::drop_while([](char16_t c) { return c == u'0'; });
  std::u16string result(view.begin(), view.end());
  auto* type_node = str_node->get_child(type);
  if (type_node == nullptr) {
    return u"";
  }
  auto* entry = type_node->get_child(result);
  if (entry == nullptr) {
    return u"";
  }
  auto str = entry->get_child(u"desc");
  if (str == nullptr) {
    return u"";
  }
  return TextGameInstance::LoadRstr(str);
}

std::flat_set<JobType> EquipGameInstance::LoadEquipJob(
    const std::u16string& id) {
  std::flat_set<JobType> r;
  auto equip_info = EquipGameInstance::LoadEquipInfo(id);
  auto req_job = ReadEquipInt(equip_info, u"reqJob");
  // 095 IsAbleToEquip：reqJob=-1 表示"仅初心者"可穿（职业位掩码取反后
  // 落到 0 位——初心者专属装备）；0 = 全职业；1/2/4/8 = 战/法/弓/飞。
  if (req_job == 0) {
    r = {
        JobType::kBeginner, JobType::kWarrior, JobType::kMagician,
        JobType::kBowman,   JobType::kThief,
    };
  } else if (req_job == -1) {
    r.insert(JobType::kBeginner);
  } else {
    if (req_job & 1) {
      r.insert(JobType::kWarrior);
    }
    if (req_job & 2) {
      r.insert(JobType::kMagician);
    }
    if (req_job & 4) {
      r.insert(JobType::kBowman);
    }
    if (req_job & 8) {
      r.insert(JobType::kThief);
    }
  }
  return r;
}

std::flat_map<EquipGameInstance::IncType, int> EquipGameInstance::LoadEquipInc(
    const std::u16string& id) {
  std::flat_map<EquipGameInstance::IncType, int> r;
  auto equip_info = LoadEquipInfo(id);
  // 095 RegisterEquipItemInfo 的全套 inc 字段（本地 WZ 实测：武器用
  // incWAT/incMAD/incCRD，防具用 incPDD，其余字段按 095 标准名补全，
  // 数据缺失时自然为 0）。注意魔攻字段是 incMAD（incMMP 是 MP 上限）。
  static const std::flat_map<std::u16string, IncType> incs = {
      {u"attackSpeed", EquipGameInstance::IncType::kWeaponSpeed},
      {u"incWAT", EquipGameInstance::IncType::kWeaponPad},
      {u"incMAD", EquipGameInstance::IncType::kWeaponMad},
      {u"incPDD", EquipGameInstance::IncType::kPdd},
      {u"incMDD", EquipGameInstance::IncType::kMdd},
      {u"incACC", EquipGameInstance::IncType::kAcc},
      {u"incEVA", EquipGameInstance::IncType::kEva},
      {u"incSTR", EquipGameInstance::IncType::kStr},
      {u"incDEX", EquipGameInstance::IncType::kDex},
      {u"incINT", EquipGameInstance::IncType::kInt},
      {u"incLUK", EquipGameInstance::IncType::kLuk},
      {u"incMHP", EquipGameInstance::IncType::kMhp},
      {u"incMMP", EquipGameInstance::IncType::kMmp},
      {u"incSpeed", EquipGameInstance::IncType::kSpeed},
      {u"incJump", EquipGameInstance::IncType::kJump},
      {u"incCRT", EquipGameInstance::IncType::kCrtr},
      {u"incCRD", EquipGameInstance::IncType::kCrtd},
  };
  if (equip_info == nullptr) {
    return r;
  }
  for (auto [k, v] : incs) {
    if (equip_info->get_children()->contains(k)) {
      auto node = equip_info->get_child(k);
      r[v] = static_cast<wz::Property<int>*>(node)->get();
    }
  }
  return r;
}

std::flat_map<EquipGameInstance::IncType, int> EquipGameInstance::LoadScrollInc(
    const std::u16string& id) {
  std::flat_map<EquipGameInstance::IncType, int> r;
  auto scroll_info = ItemGameInstance::LoadItemInfo(id, 0);
  // 存档里可能存在已删除/未知卷轴 id，缺失时按无加成处理，避免统计属性崩溃。
  if (scroll_info == nullptr) {
    return r;
  }
  static const std::flat_map<std::u16string, IncType> incs = {
      {u"incWAT", EquipGameInstance::IncType::kWeaponPad},
      {u"incMAD", EquipGameInstance::IncType::kWeaponMad},
      {u"incPDD", EquipGameInstance::IncType::kPdd},
      {u"incMDD", EquipGameInstance::IncType::kMdd},
      {u"incACC", EquipGameInstance::IncType::kAcc},
      {u"incEVA", EquipGameInstance::IncType::kEva},
      {u"incSTR", EquipGameInstance::IncType::kStr},
      {u"incDEX", EquipGameInstance::IncType::kDex},
      {u"incINT", EquipGameInstance::IncType::kInt},
      {u"incLUK", EquipGameInstance::IncType::kLuk},
      {u"incMHP", EquipGameInstance::IncType::kMhp},
      {u"incMMP", EquipGameInstance::IncType::kMmp},
      {u"incSpeed", EquipGameInstance::IncType::kSpeed},
      {u"incJump", EquipGameInstance::IncType::kJump},
      {u"incCRT", EquipGameInstance::IncType::kCrtr},
      {u"incCRD", EquipGameInstance::IncType::kCrtd},
  };
  for (auto [k, v] : incs) {
    if (scroll_info->get_children()->contains(k)) {
      auto node = scroll_info->get_child(k);
      r[v] = static_cast<wz::Property<int>*>(node)->get();
    }
  }
  return r;
}

uint8_t EquipGameInstance::LoadEquipTuc(const std::u16string& id) {
  auto equip_info = LoadEquipInfo(id);
  // 点装/商城里的装备可能没有 info 或 tuc 字段（不可砸卷），缺失时按 0 处理，
  // 避免 tooltip 等调用方直接解引用空节点。
  if (equip_info == nullptr) {
    return 0;
  }
  auto* tuc = equip_info->get_child(u"tuc");
  if (tuc == nullptr || tuc->type != wz::Type::Int) {
    return 0;
  }
  return static_cast<uint8_t>(static_cast<wz::Property<int>*>(tuc)->get());
}

void EquipGameInstance::AddEquip(GameEquipItem& equip, GameCharacter& character,
                                 int slot) {
  auto type = LoadEquipType(equip.id);
  if (type == u"Accessory") {
    CharacterGameInstance::AddAccessory(character, equip.id);
    *CharacterGameInstance::AccessoryField(character, equip.id) = equip;
  } else if (type == u"Cap") {
    CharacterGameInstance::AddCap(character, equip.id);
    character.cap = equip;
  } else if (type == u"Cape") {
    CharacterGameInstance::AddCape(character, equip.id);
    character.cape = equip;
  } else if (type == u"Coat") {
    // 上衣和套服互斥；裤子保留。
    character.longcoat.reset();
    CharacterGameInstance::AddCoat(character, equip.id);
    character.coat = equip;
  } else if (type == u"Glove") {
    CharacterGameInstance::AddGlove(character, equip.id);
    character.glove = equip;
  } else if (type == u"Longcoat") {
    // 套服占用上衣 + 裤子两个槽位。
    character.coat.reset();
    character.pant.reset();
    CharacterGameInstance::AddLongcoat(character, equip.id);
    character.longcoat = equip;
  } else if (type == u"Pants") {
    // 裤子和套服互斥；上衣保留。
    character.longcoat.reset();
    CharacterGameInstance::AddPants(character, equip.id);
    character.pant = equip;
  } else if (type == u"Ring") {
    // 095：4 个戒指槽（kRing0~3）。slot -1 = 背包双击按空槽顺位，
    // 0~3 = 装备栏指定槽位（由 UI 点击时传入）。
    if (slot == -1) {
      if (!character.ring0.has_value()) {
        character.ring0 = equip;
      } else if (!character.ring1.has_value()) {
        character.ring1 = equip;
      } else if (!character.ring2.has_value()) {
        character.ring2 = equip;
      } else if (!character.ring3.has_value()) {
        character.ring3 = equip;
      }
    } else if (slot >= 0 && slot <= 3) {
      switch (slot) {
        case 0:
          character.ring0 = equip;
          break;
        case 1:
          character.ring1 = equip;
          break;
        case 2:
          character.ring2 = equip;
          break;
        case 3:
          character.ring3 = equip;
          break;
        default:
          break;
      }
    }
  } else if (type == u"Shield") {
    CharacterGameInstance::AddShield(character, equip.id);
    // 095 IsAbleToEquip：穿盾时若当前武器是双手武器，卸武器。
    // **这里不能往背包里放东西**：被顶掉的武器已经由 LoadEquipSlot() 报给
    // UseEquip()，由它按 blank_slot 统一回流。原来这里又调一次 AddItem，而
    // UseEquip 随后还会把 ev 写回 blank_slot[0] —— 当槽位下标 i 小于第一个
    // 真空格时两处落点不同，被顶掉的武器会被复制成两件；而 AddItem 的返回值
    // 又是丢弃的，背包放不下时会静默丢件。
    if (character.weapon.has_value()) {
      auto wenum = LoadWeaponEnum(character.weapon->id);
      if (wenum == WeaponEnum::kSword2H || wenum == WeaponEnum::kAxe2H ||
          wenum == WeaponEnum::kMace2H || wenum == WeaponEnum::kSpear ||
          wenum == WeaponEnum::kPolearm || wenum == WeaponEnum::kBow ||
          wenum == WeaponEnum::kCrossbow || wenum == WeaponEnum::kClaw ||
          wenum == WeaponEnum::kKnuckle || wenum == WeaponEnum::kGun) {
        character.weapon = std::nullopt;
      }
    }
    character.shield = equip;
  } else if (type == u"Shoes") {
    CharacterGameInstance::AddShoes(character, equip.id);
    character.shoes = equip;
  } else if (type == u"Weapon") {
    // 095 IsAbleToEquip：穿双手武器时卸盾。与上面 Shield 分支同理，被顶掉的
    // 盾由 LoadEquipSlot() -> UseEquip() 回流，这里只负责清除身上的字段，
    // 不能自己 AddItem（否则重复入包 / 返回值丢弃导致丢件）。
    {
      auto wenum = LoadWeaponEnum(equip.id);
      if (wenum == WeaponEnum::kSword2H || wenum == WeaponEnum::kAxe2H ||
          wenum == WeaponEnum::kMace2H || wenum == WeaponEnum::kSpear ||
          wenum == WeaponEnum::kPolearm || wenum == WeaponEnum::kBow ||
          wenum == WeaponEnum::kCrossbow || wenum == WeaponEnum::kClaw ||
          wenum == WeaponEnum::kKnuckle || wenum == WeaponEnum::kGun) {
        if (character.shield.has_value()) {
          character.shield = std::nullopt;
        }
      }
    }
    CharacterGameInstance::AddWeapon(character, equip.id);
    character.weapon = equip;
  } else if (type == u"PetEquip") {
    // 宠物装备：095 里挂在角色的宠物装备槽上，画在宠物身上。
    character.pet_equip = equip;
  }
}

bool EquipGameInstance::AddEquipLimit(GameEquipItem& equip,
                                      GameCharacter& character, int slot) {
  auto show = [](const std::u16string& text) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ = text;
    NoticeUiSystem::Open();
  };
  auto num = [](int v) {
    auto s = std::to_string(v);
    return std::u16string{s.begin(), s.end()};
  };
  auto equip_info = LoadEquipInfo(equip.id);
  // 宠物装备走 maplegd ServerEquipment.fits_pet 那一套校验（见下）。
  const bool is_pet_equip = LoadEquipType(equip.id) == u"PetEquip";
  if (!is_pet_equip && !FitsGenderImpl(equip.id, character.gender)) {
    show(WzResource::LoadMSString(
        u"equip2/t0",
        u"You cannot equip this item because your gender does not match."));
    return false;
  }
  auto require_job = ReadEquipInt(equip_info, u"reqJob");
  auto require_lv = ReadEquipInt(equip_info, u"reqLevel");
  auto require_str = ReadEquipInt(equip_info, u"reqSTR");
  auto require_dex = ReadEquipInt(equip_info, u"reqDEX");
  auto require_int = ReadEquipInt(equip_info, u"reqINT");
  auto require_luk = ReadEquipInt(equip_info, u"reqLUK");
  auto jobs = EquipGameInstance::LoadEquipJob(equip.id);
  auto job = JobSkillGameInstance::LoadSkiTree(character.job);
  bool job_r = false;
  for (auto j : job) {
    if (jobs.contains(j)) {
      job_r = true;
      break;
    }
  }
  if (!job_r) {
    show(WzResource::LoadMSString(u"equipJobLimit"));
    return false;
  }
  auto lv = character.level;
  // 宠物装备的 reqLevel 判的是**宠物等级**（maplegd ServerEquipment.fits_pet），
  // 不是角色等级，所以跳过角色等级那一道。
  if (!is_pet_equip && lv < require_lv) {
    show(WzResource::LoadMSString(u"itemLevelTooLowPrefix") + num(require_lv) +
         WzResource::LoadMSString(u"itemLevelTooLowSuffix"));
    return false;
  }
  // 095：能力值要求比较的是总属性（含装备/增益），不是 AP 加点。
  auto str_ap = CharacterStatGameInstance::GetStrPoint();
  if (static_cast<int>(str_ap) < require_str) {
    show(WzResource::LoadMSString(u"notEnoughStrPrefix") + num(require_str) +
         WzResource::LoadMSString(u"notEnoughSuffix"));
    return false;
  }
  auto dex_ap = CharacterStatGameInstance::GetDexPoint();
  if (static_cast<int>(dex_ap) < require_dex) {
    show(WzResource::LoadMSString(u"notEnoughDexPrefix") + num(require_dex) +
         WzResource::LoadMSString(u"notEnoughSuffix"));
    return false;
  }
  auto int_ap = CharacterStatGameInstance::GetIntPoint();
  if (static_cast<int>(int_ap) < require_int) {
    show(WzResource::LoadMSString(u"notEnoughIntPrefix") + num(require_int) +
         WzResource::LoadMSString(u"notEnoughSuffix"));
    return false;
  }
  auto luk_ap = CharacterStatGameInstance::GetLukPoint();
  if (static_cast<int>(luk_ap) < require_luk) {
    show(WzResource::LoadMSString(u"notEnoughLukPrefix") + num(require_luk) +
         WzResource::LoadMSString(u"notEnoughSuffix"));
    return false;
  }
  // maplegd ServerEquipment.fits_pet：宠物装备要 ① 有一只宠物在场、
  // ② 装备图里有这只宠物（Character/PetEquip/<id>.img/<宠物 id>）、
  // ③ 宠物等级 ≥ info/reqLevel。
  if (is_pet_equip) {
    if (PetGameInstance::data_.empty()) {
      show(WzResource::LoadMSString(u"equip2/t1",
                                    u"You need to summon a pet first."));
      return false;
    }
    const auto& pet = PetGameInstance::data_.front();
    if (require_lv > 0 && static_cast<int>(pet.level) < require_lv) {
      show(WzResource::LoadMSString(u"itemLevelTooLowPrefix") + num(require_lv) +
           WzResource::LoadMSString(u"itemLevelTooLowSuffix"));
      return false;
    }
    auto pet_key = PetGameInstance::LoadPetImageKey(pet.id);
    auto* image =
        WzResource::character_->find(u"PetEquip/" + equip.id + u".img");
    if (image == nullptr || pet_key.empty() ||
        image->get_child(pet_key) == nullptr) {
      show(WzResource::LoadMSString(u"equipPetLimit"));
      return false;
    }
  }
  // 095：4 个戒指槽全满时不能再穿（slot -1 顺位填充的前提）。
  if (LoadEquipType(equip.id) == u"Ring" && slot == -1 &&
      character.ring0.has_value() && character.ring1.has_value() &&
      character.ring2.has_value() && character.ring3.has_value()) {
    show(WzResource::LoadMSString(u"equipRingLimit"));
    return false;
  }
  AddEquip(equip, character, slot);
  return true;
}

bool EquipGameInstance::AddEquipDeco(GameDecoItem& deco,
                                     GameCharacter& character, int slot) {
  if (AddEquipDecoLimit(deco, character, slot)) {
    auto type = LoadEquipType(deco.id);
    if (type == u"Accessory") {
      CharacterGameInstance::AddAccessoryDeco(character, deco.id);
      *CharacterGameInstance::AccessoryDecoField(character, deco.id) = deco;
    } else if (type == u"Cap") {
      CharacterGameInstance::AddCapDeco(character, deco.id);
    } else if (type == u"Cape") {
      CharacterGameInstance::AddCapeDeco(character, deco.id);
    } else if (type == u"Coat") {
      CharacterGameInstance::AddCoatDeco(character, deco.id);
    } else if (type == u"Glove") {
      CharacterGameInstance::AddGloveDeco(character, deco.id);
    } else if (type == u"Longcoat") {
      CharacterGameInstance::AddLongcoatDeco(character, deco.id);
    } else if (type == u"Pants") {
      CharacterGameInstance::AddPantsDeco(character, deco.id);
    } else if (type == u"Ring") {
      // 现金页有 ring1~4 四个戒指槽：指定槽就放指定槽，否则按空槽顺位。
      std::optional<GameDecoItem>* rings[4] = {
          &character.ring0_deco, &character.ring1_deco,
          &character.ring2_deco, &character.ring3_deco};
      auto add = [&rings, &deco](int i) {
        GameDecoItem item;
        item.id = deco.id;
        item.expire = deco.expire;
        *rings[i] = item;
      };
      if (slot >= 0 && slot < 4) {
        add(slot);
      } else if (slot == -1) {
        for (int i = 0; i < 4; ++i) {
          if (!rings[i]->has_value()) {
            add(i);
            break;
          }
        }
      }
    } else if (type == u"PetEquip") {
      // 点装宠物装备：挂到角色的宠物装备槽（渲染/加成读 GameEquipItem）。
      GameEquipItem equip;
      equip.id = deco.id;
      equip.expire = deco.expire;
      character.pet_equip = equip;
    } else if (type == u"Shield") {
      CharacterGameInstance::AddShieldDeco(character, deco.id);
    } else if (type == u"Shoes") {
      CharacterGameInstance::AddShoesDeco(character, deco.id);
    } else if (type == u"Weapon") {
      CharacterGameInstance::AddWeaponDeco(character, deco.id);
    }
    return true;
  }
  return false;
}

bool EquipGameInstance::AddEquipDecoLimit(GameDecoItem& deco,
                                          GameCharacter& character, int slot) {
  auto show = [](const std::u16string& text) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ = text;
    NoticeUiSystem::Open();
  };
  auto type = LoadEquipType(deco.id);
  if (type != u"PetEquip" && !FitsGenderImpl(deco.id, character.gender)) {
    show(WzResource::LoadMSString(
        u"equip2/t2",
        u"You cannot equip this item because your gender does not match."));
    return false;
  }
  if (type == u"Weapon") {
    if (!character.weapon.has_value()) {
      show(WzResource::LoadMSString(u"equipWeaponFirst"));
      return false;
    }
    if (CharacterGameInstance::LoadCashWeaponFitSub(deco.id,
                                                    character.weapon->id)
            .empty()) {
      show(WzResource::LoadMSString(u"equipCashWeaponMismatch"));
      return false;
    }
    return true;
  }
  if (type == u"Ring" && slot == -1 && character.ring0_deco.has_value() &&
      character.ring1_deco.has_value() && character.ring2_deco.has_value() &&
      character.ring3_deco.has_value()) {
    show(WzResource::LoadMSString(u"equipRingLimit"));
    return false;
  }
  // 点装宠物装备和普通宠物装备同一套校验（maplegd ServerEquipment.fits_pet）：
  // ① 宠物在场 ② 装备图里有这只宠物 ③ 宠物等级 ≥ reqLevel。
  if (type == u"PetEquip") {
    auto equip_info = LoadEquipInfo(deco.id);
    int require_lv = 0;
    if (equip_info != nullptr) {
      auto* lv = equip_info->get_child(u"reqLevel");
      if (lv != nullptr && lv->type == wz::Type::Int) {
        require_lv = static_cast<wz::Property<int>*>(lv)->get();
      }
    }
    if (PetGameInstance::data_.empty()) {
      show(WzResource::LoadMSString(u"equip2/t3",
                                    u"You need to summon a pet first."));
      return false;
    }
    const auto& pet = PetGameInstance::data_.front();
    if (require_lv > 0 && static_cast<int>(pet.level) < require_lv) {
      auto s = std::to_string(require_lv);
      show(WzResource::LoadMSString(u"itemLevelTooLowPrefix") +
           std::u16string{s.begin(), s.end()} +
           WzResource::LoadMSString(u"itemLevelTooLowSuffix"));
      return false;
    }
    auto pet_key = PetGameInstance::LoadPetImageKey(pet.id);
    auto* image =
        WzResource::character_->find(u"PetEquip/" + deco.id + u".img");
    if (image == nullptr || pet_key.empty() ||
        image->get_child(pet_key) == nullptr) {
      show(WzResource::LoadMSString(u"equipPetLimit"));
      return false;
    }
  }
  return true;
}

std::vector<GameEquipItem> EquipGameInstance::LoadEquipSlot(
    const std::u16string& id, GameCharacter& character, int slot) {
  std::vector<GameEquipItem> r;
  // A two-handed weapon and a shield share a slot (095 IsAbleToEquip):
  // equipping one also unequips the other, so both have to be reported to
  // the caller or its free-slot check under-counts by one.
  const auto is_2h = [](const std::u16string& weapon_id) {
    const auto w = LoadWeaponEnum(weapon_id);
    return w == WeaponEnum::kSword2H || w == WeaponEnum::kAxe2H ||
           w == WeaponEnum::kMace2H || w == WeaponEnum::kSpear ||
           w == WeaponEnum::kPolearm || w == WeaponEnum::kBow ||
           w == WeaponEnum::kCrossbow || w == WeaponEnum::kClaw ||
           w == WeaponEnum::kKnuckle || w == WeaponEnum::kGun;
  };
  auto type = LoadEquipType(id);
  if (type == u"Accessory") {
    // 只顶掉同类饰品（脸饰 / 眼饰 / 耳饰各占一个槽）。
    auto* field = CharacterGameInstance::AccessoryField(character, id);
    if (field->has_value()) {
      r.push_back(field->value());
    }
  } else if (type == u"Cap") {
    if (character.cap.has_value()) {
      r.push_back(character.cap.value());
    }
  } else if (type == u"Cape") {
    if (character.cape.has_value()) {
      r.push_back(character.cape.value());
    }
  } else if (type == u"Coat") {
    // 上衣与套服共用 Clothes 槽：穿上衣时套服也要一起脱下。
    if (character.coat.has_value()) {
      r.push_back(character.coat.value());
    }
    if (character.longcoat.has_value()) {
      r.push_back(character.longcoat.value());
    }
  } else if (type == u"Glove") {
    if (character.glove.has_value()) {
      r.push_back(character.glove.value());
    }
  } else if (type == u"Longcoat") {
    // 套服占用上衣 + 裤子两个槽位。
    if (character.coat.has_value()) {
      r.push_back(character.coat.value());
    }
    if (character.pant.has_value()) {
      r.push_back(character.pant.value());
    }
  } else if (type == u"Pants") {
    if (character.pant.has_value()) {
      r.push_back(character.pant.value());
    }
    if (character.longcoat.has_value()) {
      r.push_back(character.longcoat.value());
    }
  } else if (type == u"Ring") {
    // 4 个戒指槽：只有指定槽（0~3）那一枚会被顶掉，其余三枚继续戴着。
    // slot == -1 是按空槽顺位放进去（AddEquip），谁都不顶；4 槽全满时
    // AddEquipLimit 已经先一步拒绝了。原来这里把 4 枚全当"被顶掉"返回，
    // 背包双击时会把戴着的其余戒指复制一份出来（身上还在、背包又多一件）。
    std::optional<GameEquipItem>* rings[4] = {
        &character.ring0, &character.ring1, &character.ring2,
        &character.ring3};
    if (slot >= 0 && slot < 4 && rings[slot]->has_value()) {
      r.push_back(rings[slot]->value());
    }
    return r;
  } else if (type == u"Shield") {
    if (character.shield.has_value()) {
      r.push_back(character.shield.value());
    }
    if (character.weapon.has_value() && is_2h(character.weapon->id)) {
      r.push_back(character.weapon.value());
    }
  } else if (type == u"Shoes") {
    if (character.shoes.has_value()) {
      r.push_back(character.shoes.value());
    }
  } else if (type == u"Weapon") {
    if (character.weapon.has_value()) {
      r.push_back(character.weapon.value());
    }
    if (is_2h(id) && character.shield.has_value()) {
      r.push_back(character.shield.value());
    }
  } else if (type == u"PetEquip") {
    if (character.pet_equip.has_value()) {
      r.push_back(character.pet_equip.value());
    }
  }
  return r;
}

std::vector<GameDecoItem> EquipGameInstance::LoadDecoSlot(
    const std::u16string& id, GameCharacter& character, int slot) {
  std::vector<GameDecoItem> r;
  auto type = LoadEquipType(id);
  if (type == u"Accessory") {
    auto* field = CharacterGameInstance::AccessoryDecoField(character, id);
    if (field->has_value()) {
      r.push_back(field->value());
    }
  } else if (type == u"Cap") {
    if (character.cap_deco.has_value()) {
      r.push_back(character.cap_deco.value());
    }
  } else if (type == u"Cape") {
    if (character.cape_deco.has_value()) {
      r.push_back(character.cape_deco.value());
    }
  } else if (type == u"Coat") {
    // 上衣和套服共用衣服槽：穿上衣时把点装长袍也退回背包。
    if (character.coat_deco.has_value()) {
      r.push_back(character.coat_deco.value());
    }
    if (character.longcoat_deco.has_value()) {
      r.push_back(character.longcoat_deco.value());
    }
  } else if (type == u"Glove") {
    if (character.glove_deco.has_value()) {
      r.push_back(character.glove_deco.value());
    }
  } else if (type == u"Longcoat") {
    // 套服占上衣 + 裤子，并顶掉原来的点装长袍。
    if (character.coat_deco.has_value()) {
      r.push_back(character.coat_deco.value());
    }
    if (character.pant_deco.has_value()) {
      r.push_back(character.pant_deco.value());
    }
    if (character.longcoat_deco.has_value()) {
      r.push_back(character.longcoat_deco.value());
    }
  } else if (type == u"Pants") {
    if (character.pant_deco.has_value()) {
      r.push_back(character.pant_deco.value());
    }
  } else if (type == u"Ring") {
    std::optional<GameDecoItem>* rings[4] = {
        &character.ring0_deco, &character.ring1_deco,
        &character.ring2_deco, &character.ring3_deco};
    if (slot >= 0 && slot < 4) {
      if (rings[slot]->has_value()) {
        r.push_back(rings[slot]->value());
      }
    }
  } else if (type == u"PetEquip") {
    // 点装宠物装备穿在身上时是 GameEquipItem，卸下时回到点装栏。
    if (character.pet_equip.has_value()) {
      GameDecoItem deco;
      deco.id = character.pet_equip->id;
      deco.expire = character.pet_equip->expire;
      r.push_back(deco);
    }
  } else if (type == u"Shield") {
    if (character.shield_deco.has_value()) {
      r.push_back(character.shield_deco.value());
    }
  } else if (type == u"Shoes") {
    if (character.shoes_deco.has_value()) {
      r.push_back(character.shoes_deco.value());
    }
  } else if (type == u"Weapon") {
    if (character.weapon_deco.has_value()) {
      r.push_back(character.weapon_deco.value());
    }
  }
  return r;
}

std::vector<GameEquipItem> EquipGameInstance::LoadEquips(
    const GameCharacter& c) {
  std::vector<GameEquipItem> v;
  if (c.cap.has_value()) {
    v.push_back(c.cap.value());
  }
  if (c.cape.has_value()) {
    v.push_back(c.cape.value());
  }
  if (c.coat.has_value()) {
    v.push_back(c.coat.value());
  }
  if (c.longcoat.has_value()) {
    v.push_back(c.longcoat.value());
  }
  if (c.weapon.has_value()) {
    v.push_back(c.weapon.value());
  }
  if (c.pant.has_value()) {
    v.push_back(c.pant.value());
  }
  if (c.shield.has_value()) {
    v.push_back(c.shield.value());
  }
  if (c.shoes.has_value()) {
    v.push_back(c.shoes.value());
  }
  if (c.ring0.has_value()) {
    v.push_back(c.ring0.value());
  }
  if (c.ring1.has_value()) {
    v.push_back(c.ring1.value());
  }
  if (c.ring2.has_value()) {
    v.push_back(c.ring2.value());
  }
  if (c.ring3.has_value()) {
    v.push_back(c.ring3.value());
  }
  if (c.pet_equip.has_value()) {
    v.push_back(c.pet_equip.value());
  }
  // 饰品：脸饰 / 眼饰 / 耳饰各占一个槽（原来这里漏了 accessory，读档会丢）。
  if (c.face_accessory.has_value()) {
    v.push_back(c.face_accessory.value());
  }
  if (c.eye_accessory.has_value()) {
    v.push_back(c.eye_accessory.value());
  }
  if (c.accessory.has_value()) {
    v.push_back(c.accessory.value());
  }
  return v;
}

std::vector<GameDecoItem> EquipGameInstance::LoadDecos(const GameCharacter& c) {
  std::vector<GameDecoItem> v;
  if (c.coat_deco.has_value()) {
    v.push_back(c.coat_deco.value());
  }
  if (c.cap_deco.has_value()) {
    v.push_back(c.cap_deco.value());
  }
  if (c.pant_deco.has_value()) {
    v.push_back(c.pant_deco.value());
  }
  if (c.shoes_deco.has_value()) {
    v.push_back(c.shoes_deco.value());
  }
  if (c.shield_deco.has_value()) {
    v.push_back(c.shield_deco.value());
  }
  if (c.cape_deco.has_value()) {
    v.push_back(c.cape_deco.value());
  }
  if (c.accessory_deco.has_value()) {
    v.push_back(c.accessory_deco.value());
  }
  if (c.eye_accessory_deco.has_value()) {
    v.push_back(c.eye_accessory_deco.value());
  }
  if (c.face_accessory_deco.has_value()) {
    v.push_back(c.face_accessory_deco.value());
  }
  if (c.glove_deco.has_value()) {
    v.push_back(c.glove_deco.value());
  }
  if (c.longcoat_deco.has_value()) {
    v.push_back(c.longcoat_deco.value());
  }
  if (c.weapon_deco.has_value()) {
    v.push_back(c.weapon_deco.value());
  }
  if (c.ring0_deco.has_value()) {
    v.push_back(c.ring0_deco.value());
  }
  if (c.ring1_deco.has_value()) {
    v.push_back(c.ring1_deco.value());
  }
  if (c.ring2_deco.has_value()) {
    v.push_back(c.ring2_deco.value());
  }
  if (c.ring3_deco.has_value()) {
    v.push_back(c.ring3_deco.value());
  }
  return v;
}

int EquipGameInstance::UseEquipScroll(GameEquipItem& eqp, GameConsumeItem& s) {
  int scroll_id = 0;
  int equip_id = 0;
  try {
    scroll_id = std::stoi(std::string{s.id.begin(), s.id.end()});
    equip_id = std::stoi(std::string{eqp.id.begin(), eqp.id.end()});
  } catch (...) {
    CursorGameInstance::cursor_hand_ = std::nullopt;
    return false;
  }
  // maplegd ItemWindow.try_scroll：死亡状态不能砸卷。
  if (CharacterStatGameInstance::GetHp() <= 0) {
    CursorGameInstance::cursor_hand_ = std::nullopt;
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ = WzResource::LoadMSString(
        u"equip2/t4", u"You can't do it once you're dead.");
    NoticeUiSystem::Open();
    return false;
  }
  if (!IsCorrectUpgradeEquip(scroll_id, equip_id)) {
    // 卷轴和装备类型不匹配：清空鼠标手上的卷轴。
    CursorGameInstance::cursor_hand_ = std::nullopt;
    return false;
  }
  // 卷轴要求的装备等级区间（maplegd reqEquipLevelMin/Max）。缺失时跳过。
  if (auto* scroll_info = ItemGameInstance::LoadItemInfo(s.id, 0);
      scroll_info != nullptr) {
    auto read_int = [scroll_info](const char16_t* key) {
      auto* node = scroll_info->get_child(key);
      return node != nullptr && node->type == wz::Type::Int
                 ? static_cast<wz::Property<int>*>(node)->get()
                 : 0;
    };
    const int low = read_int(u"reqEquipLevelMin");
    const int high = read_int(u"reqEquipLevelMax");
    const int equip_level = ReadEquipInt(LoadEquipInfo(eqp.id), u"reqLevel");
    if ((low > 0 && equip_level < low) || (high > 0 && equip_level > high)) {
      CursorGameInstance::cursor_hand_ = std::nullopt;
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
      NoticeUiSystem::notice_text_ = WzResource::LoadMSString(
          u"equip2/t5", u"Equipment level does not meet scroll requirements.");
      NoticeUiSystem::Open();
      return false;
    }
  }
  auto tuc = EquipGameInstance::LoadEquipTuc(eqp.id);
  // maplegd server_scrolls.gd：**每一次尝试都占 1 次升级次数**（成功、失败都算；
  // 只有"装备被诅咒破坏"和"用不了"不占 —— 那时物品已经没了/没动）。
  // 原来这里只统计成功的次数（success_count >= tuc），失败不计数 →
  // 10% 卷轴可以无限重试直到成功；而且和 tooltip 的「剩余强化次数 =
  // tuc - scroll.size()」直接矛盾：显示 0 次剩余却还能继续砸。
  if (tuc == 0 ||
      static_cast<int>(eqp.scroll.size()) >= static_cast<int>(tuc)) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ =
        WzResource::LoadMSString(u"equipUpgradeMax");
    NoticeUiSystem::Open();
    return false;
  }
  auto item_info = ItemGameInstance::LoadItemInfo(s.id, 0);
  if (item_info == nullptr) {
    CursorGameInstance::cursor_hand_ = std::nullopt;
    return false;
  }
  // success / cursed 都挂在在卷轴的 info 下。本数据集实测：success ∈
  // {10, 60, 100}，诅咒卷额外带 cursed=50。缺少节点（或类型不对）时按
  // "100% 成功、不破坏"处理。
  auto read_info_int = [item_info](const char16_t* key, int fallback) {
    auto* node = item_info->get_child(key);
    return node != nullptr && node->type == wz::Type::Int
               ? static_cast<wz::Property<int>*>(node)->get()
               : fallback;
  };
  const int success = read_info_int(u"success", 100);
  const int cursed = read_info_int(u"cursed", 0);
  std::uniform_int_distribution<int> dist(0, 99);
  const bool scroll_success = dist(RandomGameInstance::gen_) < success;
  // 095：cursed 是失败时的破坏概率（百分数），不是布尔值。
  bool destroyed = false;
  if (!scroll_success && cursed > 0) {
    std::uniform_int_distribution<int> cursed_dist(1, 100);
    destroyed = cursed_dist(RandomGameInstance::gen_) <= cursed;
  }
  // 诅咒卷只有成功时才把装备标记为诅咒（名字变色）。
  eqp.scroll.push_back({s.id, scroll_success, cursed > 0 && scroll_success});
  // 卷轴记录属于角色装备数据：同步给服务端，
  // 否则 ClientCharacterInfo 查询和新进图玩家拿到的是砸卷前的属性。
  CharacterLogicSystem::cct_.map_id = SceneSystemInstance::map_id_;
  auto& sf = CharacterGameInstance::self_;
  if (destroyed) {
    // 卷轴失败且触发诅咒：装备被破坏（穿戴中则直接卸下）。
    bool was_equipped = false;
    for (auto* opt : {&sf.weapon, &sf.cap, &sf.cape, &sf.coat, &sf.glove,
                      &sf.longcoat, &sf.pant, &sf.shoes, &sf.shield, &sf.ring0,
                      &sf.ring1, &sf.ring2, &sf.ring3, &sf.accessory,
                      &sf.eye_accessory, &sf.face_accessory}) {
      if (opt->has_value() && &opt->value() == &eqp) {
        opt->reset();
        was_equipped = true;
        break;
      }
    }
    if (!was_equipped) {
      // 背包里的装备（装备栏那一格）：清空该格与卷轴记录。expire 一并清零，
      // 和别处的 ClearItem 保持一致，避免残留字段。
      eqp.id = u"";
      eqp.expire = 0;
      eqp.scroll.clear();
    }
    AudioGameInstance::PlayNow(u"Game.img/EnchantFailure");
    CharacterLogicSystem::cct_.map_id = SceneSystemInstance::map_id_;
  } else {
    ServerCharacterInstance::HandleScrollUse(sf, scroll_success);
    AudioGameInstance::PlayNow(scroll_success ? u"Game.img/EnchantSuccess"
                                              : u"Game.img/EnchantFailure");
  }
  fbs::StateT st;
  st.state = fbs::StateEnum_ITEM_USE;
  st.val = scroll_id;
  // sub_val 是这次砸卷的**结果**：服务端 ServerCharacterInstance::HandleState
  // 只把状态广播给"除自己以外"的玩家，那边 HandleItemUse 用 sub_val == 1 判
  // 成功，播 BasicEff.img/Enchant/Success 还是 /Failure。原来这里恒为 1 →
  // 别人看到的永远是"成功"（失败、甚至装备被诅咒破坏都播成功特效）。
  st.sub_val = (scroll_success && !destroyed) ? 1 : 0;
  CharacterLogicSystem::ccs_.payload.push_back(
      std::make_unique<fbs::StateT>(st));
  s.num -= 1;
  if (s.num == 0) {
    s.id = u"";
  }
  CharacterStatGameInstance::Update();
  return 1;
}

int EquipGameInstance::UseEquip(int i, int slot) {
  if (CharacterLogicSystem::IsAlert()) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kCannotChangeEquip;
    NoticeUiSystem::Open();
    return 0;
  }
  auto& equips = PackageGameInstance::data_[(int)ItemEnum::kEquip];
  auto& itm = equips[i];
  auto& sf = CharacterGameInstance::self_;
  auto& eq = static_cast<GameEquipItem&>(*itm);
  auto ev = EquipGameInstance::LoadEquipSlot(eq.id, sf, slot);
  auto blank_slot = PackageGameInstance::LoadEmptyIndex((int)ItemEnum::kEquip);
  blank_slot.push_back(i);
  std::ranges::sort(blank_slot);
  if (blank_slot.size() < ev.size()) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kEquipNoSpace;
    NoticeUiSystem::Open();
    return 0;
  }
  if (!EquipGameInstance::AddEquipLimit(eq, sf, slot)) {
    return 0;
  }
  // 先清空当前装备槽，再把被替换下来的装备放回背包。
  // 如果 blank_slot 里正好包含当前槽 i，原来的顺序会先写入旧装备，
  // 随后 itm->id = "" 又把旧装备清掉。
  itm->id = u"";
  for (int32_t i = 0; i < ev.size(); i++) {
    equips[blank_slot[i]] = std::polymorphic<GameItem>(ev[i]);
  }
  CharacterLogicSystem::cct_.map_id = SceneSystemInstance::map_id_;
  CharacterStatGameInstance::Update();
  return 1;
}

int EquipGameInstance::UseDeco(int i, int slot) {
  if (CharacterLogicSystem::IsAlert()) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kCannotChangeEquip;
    NoticeUiSystem::Open();
    return 0;
  }
  auto& equips = PackageGameInstance::data_[(int)ItemEnum::kDeco];
  auto& itm = equips[i];
  auto& sf = CharacterGameInstance::self_;
  auto& de = static_cast<GameDecoItem&>(*itm);
  const auto type = LoadEquipType(de.id);
  int replace_slot = slot;
  std::vector<int> extra_ring_slots;
  if (type == u"Ring") {
    // 点装戒指每个功能只能戴一枚：同功能的旧戒指会被新戒指顶掉、退回背包。
    // 拖到旧戒指那一格本来就是替换；双击时顶掉已戴的同功能戒指所在格。
    std::optional<GameDecoItem>* rings[4] = {
        &sf.ring0_deco, &sf.ring1_deco, &sf.ring2_deco, &sf.ring3_deco};
    const int function = RingFunctionKind(de.id);
    for (int s = 0; s < 4; ++s) {
      if (!rings[s]->has_value() ||
          RingFunctionKind(rings[s]->value().id) != function ||
          s == replace_slot) {
        continue;
      }
      if (replace_slot < 0 && extra_ring_slots.empty()) {
        replace_slot = s;  // 双击：顶掉已戴的同功能戒指。
      } else {
        extra_ring_slots.push_back(s);  // 旧状态/换格时多出来的同类一并退。
      }
    }
  }
  auto ev = EquipGameInstance::LoadDecoSlot(de.id, sf, replace_slot);
  for (const int s : extra_ring_slots) {
    std::optional<GameDecoItem>* rings[4] = {
        &sf.ring0_deco, &sf.ring1_deco, &sf.ring2_deco, &sf.ring3_deco};
    if (rings[s]->has_value()) {
      ev.push_back(rings[s]->value());
    }
  }
  auto blank_slot = PackageGameInstance::LoadEmptyIndex((int)ItemEnum::kDeco);
  blank_slot.push_back(i);
  std::ranges::sort(blank_slot);
  if (blank_slot.size() < ev.size()) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kEquipNoSpace;
    NoticeUiSystem::Open();
    return 0;
  }
  if (!EquipGameInstance::AddEquipDeco(de, sf, replace_slot)) {
    return 0;
  }
  for (const int s : extra_ring_slots) {
    std::optional<GameDecoItem>* rings[4] = {
        &sf.ring0_deco, &sf.ring1_deco, &sf.ring2_deco, &sf.ring3_deco};
    rings[s]->reset();
  }
  // 上衣/套服共用衣服槽：被顶掉的一侧已经随 ev 退回背包，这里把身上的字段清掉，
  // 否则会变成「背包里一件、身上还挂着一件」（点装长袍叠点装上衣/裤子时）。
  if (type == u"Coat") {
    sf.longcoat_deco.reset();
  } else if (type == u"Longcoat") {
    sf.coat_deco.reset();
    sf.pant_deco.reset();
  }
  // 先清空当前装饰槽，再放回被替换的装饰装备。
  itm->id = u"";
  for (int32_t i = 0; i < ev.size(); i++) {
    equips[blank_slot[i]] = std::polymorphic<GameItem>(ev[i]);
  }
  CharacterLogicSystem::cct_.map_id = SceneSystemInstance::map_id_;
  return 1;
}

std::optional<GameEquipItem>* EquipGameInstance::LoadEquip(int index) {
  std::optional<GameEquipItem>* equip = nullptr;
  auto& self = CharacterGameInstance::self_;
  switch ((EquipMouseIndex)index) {
    case EquipMouseIndex::kCap: {
      equip = &self.cap;
      break;
    }
    case EquipMouseIndex::kEarcc: {
      equip = &self.accessory;
      break;
    }
    case EquipMouseIndex::kEyeAcc: {
      equip = &self.eye_accessory;
      break;
    }
    case EquipMouseIndex::kFaceAcc: {
      equip = &self.face_accessory;
      break;
    }
    case EquipMouseIndex::kClothes: {
      if (self.coat.has_value()) {
        equip = &self.coat;
      } else {
        equip = &self.longcoat;
      }
      break;
    }
    case EquipMouseIndex::kPants: {
      equip = &self.pant;
      break;
    }
    case EquipMouseIndex::kShoes: {
      equip = &self.shoes;
      break;
    }
    case EquipMouseIndex::kGloves: {
      equip = &self.glove;
      break;
    }
    case EquipMouseIndex::kCape: {
      equip = &self.cape;
      break;
    }
    case EquipMouseIndex::kShield: {
      equip = &self.shield;
      break;
    }
    case EquipMouseIndex::kWeapon: {
      equip = &self.weapon;
      break;
    }
    case EquipMouseIndex::kRing0: {
      equip = &self.ring0;
      break;
    }
    case EquipMouseIndex::kRing1: {
      equip = &self.ring1;
      break;
    }
    case EquipMouseIndex::kRing2: {
      equip = &self.ring2;
      break;
    }
    case EquipMouseIndex::kRing3: {
      equip = &self.ring3;
      break;
    }
    case EquipMouseIndex::kPetEquip: {
      equip = &self.pet_equip;
      break;
    }
    case EquipMouseIndex::kPetHpPotion:
    case EquipMouseIndex::kPetMpPotion: {
      // 宠物药剂槽不是装备槽，返回一个空的占位。
      static std::optional<GameEquipItem> empty_potion_equip;
      equip = &empty_potion_equip;
      break;
    }
  }
  return equip;
}

std::optional<GameDecoItem>* EquipGameInstance::LoadDeco(int index) {
  std::optional<GameDecoItem>* deco;
  auto& self = CharacterGameInstance::self_;
  switch ((EquipMouseIndex)index) {
    case EquipMouseIndex::kCap: {
      deco = &self.cap_deco;
      break;
    }
    case EquipMouseIndex::kEarcc: {
      deco = &self.accessory_deco;
      break;
    }
    case EquipMouseIndex::kEyeAcc: {
      deco = &self.eye_accessory_deco;
      break;
    }
    case EquipMouseIndex::kFaceAcc: {
      deco = &self.face_accessory_deco;
      break;
    }
    case EquipMouseIndex::kClothes: {
      // 点装长袍和点装上衣共用衣服槽；人物渲染优先长袍，这里保持一致。
      if (self.longcoat_deco.has_value()) {
        deco = &self.longcoat_deco;
      } else {
        deco = &self.coat_deco;
      }
      break;
    }
    case EquipMouseIndex::kPants: {
      deco = &self.pant_deco;
      break;
    }
    case EquipMouseIndex::kShoes: {
      deco = &self.shoes_deco;
      break;
    }
    case EquipMouseIndex::kGloves: {
      deco = &self.glove_deco;
      break;
    }
    case EquipMouseIndex::kCape: {
      deco = &self.cape_deco;
      break;
    }
    case EquipMouseIndex::kShield: {
      deco = &self.shield_deco;
      break;
    }
    case EquipMouseIndex::kWeapon: {
      deco = &self.weapon_deco;
      break;
    }
    case EquipMouseIndex::kRing0: {
      deco = &self.ring0_deco;
      break;
    }
    case EquipMouseIndex::kRing1: {
      deco = &self.ring1_deco;
      break;
    }
    case EquipMouseIndex::kRing2: {
      deco = &self.ring2_deco;
      break;
    }
    case EquipMouseIndex::kRing3: {
      deco = &self.ring3_deco;
      break;
    }
    case EquipMouseIndex::kPetEquip: {
      // 宠物装备没有对应的点装（deco）槽，返回一个空的占位。
      static std::optional<GameDecoItem> empty_deco;
      deco = &empty_deco;
      break;
    }
    case EquipMouseIndex::kPetHpPotion:
    case EquipMouseIndex::kPetMpPotion: {
      // 宠物药剂槽不是点装，返回一个空的占位（tooltip 由 RenderInfo 跳过）。
      static std::optional<GameDecoItem> empty_potion_deco;
      deco = &empty_potion_deco;
      break;
    }
  }
  return deco;
}

int EquipGameInstance::UnuseEquip(int i) {
  if (CharacterLogicSystem::IsAlert()) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kCannotChangeEquip;
    NoticeUiSystem::Open();
    return 0;
  }
  auto* equip_ptr = LoadEquip(i);
  if (equip_ptr == nullptr || !equip_ptr->has_value()) {
    return 0;
  }
  auto eqp = std::polymorphic<GameItem>(equip_ptr->value());
  // 点装宠物装备是从装饰页的 petwear 槽穿上的，卸下时回装饰栏；
  // 带卷轴记录的原样回装备栏（点装道具没有卷轴字段，避免丢卷）。
  if (static_cast<EquipMouseIndex>(i) == EquipMouseIndex::kPetEquip &&
      equip_ptr->value().scroll.empty()) {
    if (auto* info = LoadEquipInfo(equip_ptr->value().id);
        info != nullptr) {
      auto* cash = info->get_child(u"cash");
      if (cash != nullptr && cash->type == wz::Type::Int &&
          static_cast<wz::Property<int>*>(cash)->get() != 0) {
        GameDecoItem deco;
        deco.id = equip_ptr->value().id;
        eqp = std::polymorphic<GameItem>(deco);
      }
    }
  }
  if (!PackageGameInstance::AddItem(eqp)) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kEquipNoSpace;
    NoticeUiSystem::Open();
    return 0;
  }
  *equip_ptr = std::nullopt;
  CharacterLogicSystem::cct_.map_id = SceneSystemInstance::map_id_;
  CharacterStatGameInstance::Update();
  return 1;
}

int EquipGameInstance::UnuseDeco(int i) {
  if (CharacterLogicSystem::IsAlert()) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kCannotChangeEquip;
    NoticeUiSystem::Open();
    return 0;
  }
  auto* deco = LoadDeco(i);
  if (deco == nullptr || !deco->has_value()) {
    return 0;
  }
  auto eqp = std::polymorphic<GameItem>(deco->value());
  if (!PackageGameInstance::AddItem(eqp)) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kEquipNoSpace;
    NoticeUiSystem::Open();
    return 0;
  }
  (*LoadDeco(i)) = std::nullopt;
  CharacterLogicSystem::cct_.map_id = SceneSystemInstance::map_id_;
  return 1;
}

}  // namespace sdlms
