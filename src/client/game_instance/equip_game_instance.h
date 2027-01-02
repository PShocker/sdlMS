#pragma once

#include "src/client/game/game_character.h"
#include "src/client/game/game_item.h"
#include "src/client/game_instance/job_skill_game_instance.h"

#include <wz/Node.h>

#include <cstdint>
#include <flat_map>
#include <flat_set>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

class EquipGameInstance {
 public:
  enum class WeaponType : uint8_t {
    kNone = 0,
    kS1A1M1D = 1,
    kSpear = 2,
    kBow = 3,
    kCrossbow = 4,
    kS2A2M2 = 5,
    kWand = 6,
    kClaw = 7,
    kGun = 9,
  };
  enum class WeaponEnum : int {
    kNone = 0,
    kSword1H = 30,
    kAxe1H = 31,
    kMace1H = 32,
    kDagger = 33,
    kWand = 37,
    kStaff = 38,
    kSword2H = 40,
    kAxe2H = 41,
    kMace2H = 42,
    kSpear = 43,
    kPolearm = 44,
    kBow = 45,
    kCrossbow = 46,
    kClaw = 47,
    kKnuckle = 48,
    kGun = 49,
  };
  enum class IncType : uint8_t {
    kWeaponSpeed,
    kWeaponPad,
    kWeaponMad,
    kStr,
    kDex,
    kInt,
    kLuk,
    kPdd,
    kMad,
    kMdd,
    kAcc,
    kEva,
    kCrtr,
    kCrtd,
    kSpeed,
    kJump,
    kMhp,
    kMmp,
  };
  static bool CheckEquip(const std::u16string& id);
  static std::polymorphic<GameItem> LoadItem(const std::u16string& id);

  static WeaponType LoadWeaponType(const GameCharacter& g_character);
  // 由武器道具 id（如 u"01300000"）解析武器大类：
  // 大类码 = id / 10000 后取低两位（130 → SWORD_1H），供伤害公式选倍率
  static WeaponEnum LoadWeaponEnum(const std::u16string& id);
  // 095 IsAbleToEquip：双手武器（拿盾 / 换武器时的互斥判断）。
  static bool IsTwoHandedWeapon(const std::u16string& id);
  static wz::Node* LoadEquipInfo(const std::u16string& id);
  // 装备图标节点：优先 info/icon，其次 info/iconRaw。部分点装（尤其现金
  // 武器）没有 icon，只有指向 _Canvas 包的 iconRaw；两处都要跟着链接取真图。
  static wz::Node* LoadEquipIconNode(const std::u16string& id);
  // 点装（现金装备）：Character.wz/<类别>/<id>.img/info 里 cash != 0。
  // 和普通装备共用 01 开头的 id 段，只能靠这个标记区分（maplegd
  // ItemData.get_tab：装备带 info/cash 时进 Deco 栏而不是 Equip 栏）。
  static bool IsCashEquip(const std::u16string& id);
  // maplegd CharacterStats.fits_gender：装备 id 千位 0/5 男、1/6 女。
  static bool FitsGender(const std::u16string& id, uint8_t gender);
  // 095 CUser::SetAbilityEquip：戒指槽装备 info 的 nameTag / chatBalloon
  // 字段（点装效果）。点装道具在 Item.wz/Cash/<段>.img/<id>/info，
  // 普通戒指在 Character.wz/Ring/<id>.img/info。返回 0 = 无效果。
  static int32_t LoadRingStyle(const std::u16string& id,
                               const char16_t* field);
  // 这枚戒指的 info 里有没有这个字段（值可以是 0）。商城试穿按它给戒指分类：
  // 有 chatBalloon 的是气泡戒指、有 nameTag 的是名牌戒指、都没有是外观戒指。
  static bool HasRingStyle(const std::u16string& id, const char16_t* field);
  // 点装戒指的功能分类（商城试穿和穿戴共用）：0 聊天气泡（chatBalloon）/
  // 1 名牌（nameTag）/ 2 其它外观。看字段是否存在，不看值。
  static int RingFunctionKind(const std::u16string& id);
  // 095 SetAbilityEquip 的遍历语义：按戒指槽 0..3 顺序读（每槽点装优先于
  // 普通装备），后扫到的非零值覆盖前面的；都没有时返回 def。
  static int32_t LoadRingStyle(const GameCharacter& g, const char16_t* field,
                               int32_t def);
  static std::u16string LoadEquipName(const std::u16string& id);
  static std::u16string LoadEquipDesc(const std::u16string& id);
  static std::flat_set<JobType> LoadEquipJob(const std::u16string& id);
  static std::u16string LoadEquipType(const std::u16string& id);
  // 装备类型的显示名：武器先按 weapon/type/<4 位前缀> 细分，
  // 其余类别按当前语言取 equipType<Type>，都缺失才回退英文标识符。
  static std::u16string LoadEquipTypeName(const std::u16string& id);
  static uint8_t LoadEquipTuc(const std::u16string& id);
  // 这张卷轴是不是诅咒卷（卷轴 info/cursed > 0）。存档 / 交易包 / 角色快照
  // 里的 EquipScrollT 只有 scroll_id + success，"cursed" 是纯运行时字段，
  // 所以判诅咒卷只能按 id 现查 WZ。
  static bool IsCursedScroll(const std::u16string& id);
  // 095 GW_ItemSlotEquip::GetItemGrade（option & 3）：
  //   0=未强化（白名）1=卷轴成功（蓝名）2=诅咒卷成功（紫名）。
  // 从装备的 scroll 记录推导（任一成功诅咒卷 → 2；否则任一成功 → 1）。
  static int LoadEquipGrade(const GameEquipItem& equip);

  static void AddEquip(GameEquipItem& equip, GameCharacter& character,
                       int slot);
  static bool AddEquipLimit(GameEquipItem& equip, GameCharacter& character,
                            int slot);

  static bool AddEquipDeco(GameDecoItem& deco, GameCharacter& character,
                           int slot);
  static bool AddEquipDecoLimit(GameDecoItem& deco, GameCharacter& character,
                                int slot);

  // 穿戴时要卸下来的那几件：戒指按 slot 取那一槽的（slot -1 = 顺位放空槽，
  // 谁都不顶），其余类型与 slot 无关（上衣/套服、双手武器/盾等互斥）。
  static std::vector<GameEquipItem> LoadEquipSlot(const std::u16string& id,
                                                  GameCharacter& character,
                                                  int slot = -1);

  // 点装替换时要把被顶掉的槽位取回来（返回被卸下的那几件）。
  // slot：戒指槽 0~3；-1 = 按空槽顺位（其它类型忽略）。
  static std::vector<GameDecoItem> LoadDecoSlot(const std::u16string& id,
                                                GameCharacter& character,
                                                int slot = -1);

  // 饰品按 Character.wz 的 info/islot 分槽：Af 脸饰 / Ay 眼饰 / Ae 耳饰，
  // 其余（吊坠/腰带/勋章…）没有独立槽位。
  enum class AccessoryPart : uint8_t { kFace, kEye, kEar, kOther };
  static AccessoryPart LoadAccessoryPart(const std::u16string& id);

  static std::flat_map<IncType, int> LoadEquipInc(const std::u16string& id);
  static std::flat_map<IncType, int> LoadScrollInc(const std::u16string& id);

  static std::vector<GameEquipItem> LoadEquips(const GameCharacter& c);
  static std::vector<GameDecoItem> LoadDecos(const GameCharacter& c);

  // slot：戒指槽 0~3（装备栏拖到哪个槽就传哪个）；-1 = 按空槽顺位，也就是
  // 背包双击的语义（maplegd EquipSlots.pick_position：取第一个空戒指槽，
  // 4 个都占满时 AddEquipLimit / AddEquipDecoLimit 会直接拒绝）。其它类型忽略。
  static int UseEquip(int i, int slot = -1);
  static int UseDeco(int i, int slot = -1);
  static int UseEquipScroll(GameEquipItem& eqp, GameConsumeItem& s);

  static int UnuseEquip(int i);
  static int UnuseDeco(int i);

  static std::optional<GameEquipItem>* LoadEquip(int index);
  static std::optional<GameDecoItem>* LoadDeco(int index);
};

}  // namespace sdlms
