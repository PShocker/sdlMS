#pragma once

#include "src/client/game/game_character.h"
#include "src/client/game/game_item.h"
#include "src/client/game/game_quest.h"
#include "src/client/game/game_storage.h"

#include <array>
#include <cstdint>
#include <flat_map>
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

// 宠物存档（095 CPet）：item_id 是宠物道具 id（8 位，如 5000000），
// name 是宠物名字，fullness 是饱食度 0~100。
// 角色可以拥有多只宠物，用 pets 列表保存，active 只有一只是 true。
struct PetSaveData {
  uint32_t item_id = 0;
  // 同一个宠物道具 id 的第几只（0 = 第一只）。现金栏里可以同时持有两件同 id
  // 的宠物道具，每件其实是独立的 095 CPet，只用 item_id 做键会互相覆盖。
  uint8_t ordinal = 0;
  std::u16string name;
  uint8_t level = 1;
  uint8_t fullness = 100;
  // 亲密度（095 CPet m_nCloseness）：上限 30000，等级随亲密度成长。
  int32_t closeness = 0;
  bool active = false;
  // 宠物装备道具 id（如 05010000）；0 = 没有穿戴。穿戴时随宠物消息
  // 同步给其他玩家（远端据此画宠物装备层并计算能力位）。
  uint32_t equip_id = 0;
  // 宠物技能位（maplegd Pets.SKILL_*）：模板 info 给默认位，宠物技能道具
  // （Item.wz/Cash/0519.img）叠加。0x1 Item Pouch / 0x2 Expanded Auto Move /
  // 0x4 Auto Move / 0x8 Ignore Item / 0x10 Compulsory Meso Magnet & Item Pouch /
  // 0x20 Auto HP Potion / 0x40 Auto MP Potion / 0x80 Auto Buff /
  // 0x100 Auto Feed / 0x200 Fatten Up / 0x400 Pet Shop Skill。
  uint32_t skill = 0;
  // 宠物寿命到期时刻（Unix 毫秒；0 = 永久）。第一次召唤时按模板 info/life
  // （天）算出来；到期变回娃娃，召唤被拒，靠生命之水（05180000）复活。
  uint64_t expire = 0;
};

struct CharacterSaveData {
  GameCharacter character;
  ApSave ap;
  uint32_t remain_ap;
  SpSave sp;
  std::vector<uint32_t> remain_sp;
  std::vector<PackageSaveData> package;
  std::vector<PetSaveData> pets;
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
// 使用的稳定键。
struct CashLockerItem {
  std::u16string id;
  uint64_t expire = 0;
  int count = 1;
  uint64_t serial = 0;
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
