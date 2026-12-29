#pragma once

#include "src/client/game/game_character.h"
#include "src/client/game/game_item.h"
#include "src/client/game/game_quest.h"
#include "src/client/game/game_storage.h"

#include <array>
#include <cstdint>
#include <flat_map>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

struct ApSave {
  uint32_t hp_ap;
  uint32_t mp_ap;
  uint32_t str_ap;
  uint32_t dex_ap;
  uint32_t int_ap;
  uint32_t luk_ap;
};

struct SpSave {
  std::flat_map<uint32_t, uint8_t> ski_sp;
};

struct PackageSaveData {
  uint32_t index;
  std::polymorphic<GameItem> val;
};

struct KeySave {
  uint16_t scan_code;
  std::string type;
  std::string val;
  std::string sub_val;
};

struct CraftSave {
  uint8_t type;
  uint8_t level;
  uint32_t exp;
};

struct QuestAlarmSave {
  std::string id;
};

// 宠物状态 PetSaveData 定义在 game_item.h：它挂在宠物道具自己身上
//（GameCashItem::pet），存档时跟着 PackageSave 的道具条目一起走。

struct CharacterSaveData {
  GameCharacter character;
  ApSave ap;
  uint32_t remain_ap;
  SpSave sp;
  std::vector<uint32_t> remain_sp;
  std::vector<PackageSaveData> package;
  // 在场宠物所在的现金栏格子号（-1 = 没有宠物在场）。照 maplegd
  // ServerCharacter.pet_slot：宠物状态在道具上，这里只记"哪一格的那只在外面"。
  int32_t pet_slot = -1;
  uint64_t meso;
  uint32_t map_id;
  uint32_t return_map_id;
  uint32_t portal_id;

  uint32_t hp;
  uint32_t mp;
  uint64_t exp;
  // 房屋归属：0 = 没有，1 = 弓箭手村。
  uint32_t house_town = 0;
  // 当前激活的效果道具 id（0 = 无），存档恢复用。
  uint32_t effect_item_id = 0;
  // Item Pouch 总开关（maplegd character.item_pouch）：关掉后宠物不捡掉落物。
  // 随角色存档，缺省开。
  bool item_pouch = true;
  // 宠物药剂槽（装备窗口 pethp / petmp，maplegd KeySettings.pet_potions）：
  // HP / MP 药的道具 id；0 = 没设置。
  uint32_t pet_potion_hp = 0;
  uint32_t pet_potion_mp = 0;

  std::vector<GameQuest> quests;
  std::vector<QuestExSaveData> quest_ex;
  std::vector<QuestAlarmSave> quest_alarms;
  // 任务提醒窗口状态：auto_off = AUTO 关闭；closed = 玩家点 X 关闭。
  // 旧档缺省 false，等价于 maplegd 的“AUTO 开、窗口显示”。
  bool quest_alarm_auto_off = false;
  bool quest_alarm_closed = false;
  std::vector<KeySave> keys;
  std::vector<CraftSave> craft;
  // 这个角色的背包每页可用格数（Equip / Use / Set-up / Etc / Deco / Cash
  // 六页，maplegd Inventory.slot_counts）：扩充券加的是这里，按角色各记一份。
  std::array<uint16_t, 6> slot_counts = {30, 30, 30, 30, 150, 150};
};

// Cash Shop 现金仓库（Cash Locker）的一条记录：账号级数据，所有角色共用。
// id 为 8 位道具 id；expire 是 Unix 毫秒（0 = 永久）；serial 是选中/搬运时
// 使用的稳定键；pet 是宠物道具的宠物状态（同 GameCashItem::pet）—— 暂存区是
// 账号共享的，状态随条目整份带走，换个角色取出来还是同一只宠物
//（maplegd 的 locker record 也是把 data 一起存）。
struct CashLockerItem {
  std::u16string id;
  uint64_t expire = 0;
  int count = 1;
  uint64_t serial = 0;
  std::optional<PetSaveData> pet;
};

struct GameSaveData {
  std::string username;
  std::vector<CharacterSaveData> characters;
  GameStorage storage;
  // 选项窗口的设置，key = "<tab>/<element>"
  std::flat_map<std::u16string, int32_t> options;
  // Cash Shop 的现金仓库（Cash Locker）：账号级数据，所有角色共用。
  std::vector<CashLockerItem> cash_locker;
};

}  // namespace sdlms
