#pragma once

#include "src/client/game/game_scroll.h"

#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

enum class ItemEnum { kEquip, kConsume, kInstall, kEtc, kCash, kDeco };

struct GameItem {
  ItemEnum type = ItemEnum::kEtc;
  std::u16string id;
  uint64_t expire = 0;
};

struct GameEquipItem : public GameItem {
 public:
  GameEquipItem() {
    type = ItemEnum::kEquip;
  }
  std::vector<GameScroll> scroll;
};

struct GameConsumeItem : public GameItem {
 public:
  GameConsumeItem() {
    type = ItemEnum::kConsume;
  }
  uint32_t num = 0;
};

struct GameEtcItem : public GameItem {
 public:
  GameEtcItem() {
    type = ItemEnum::kEtc;
  }
  uint32_t num = 0;
};

class GameInstallItem : public GameItem {
 public:
  GameInstallItem() {
    type = ItemEnum::kInstall;
  }
};

// 一只宠物的状态（095 CPet）——照 maplegd 存在**库存条目**里
//（`tabs[CASH][slot] = [item_id, count, state]`，state 就是这份数据）。
// sdlMS 把它挂在宠物道具自己身上（GameCashItem::pet）：道具换格子、交换、
// 进出仓库/暂存区时状态整份跟着走，所以**不需要任何身份键**（早先试过的
// 「同 id 第几件」「格子号」「道具实例号」都是为了让外部映射找回这件道具，
// 现在不需要那个映射了）。
struct PetSaveData {
  // 宠物名字（改过名就是改后的名字，没改过是模板名）。
  std::u16string name;
  uint8_t level = 1;
  uint8_t fullness = 100;
  // 亲密度（095 CPet m_nCloseness）：上限 30000，等级随亲密度成长。
  int32_t closeness = 0;
  // 宠物装备道具 id（如 05010000）；0 = 没有穿戴。穿戴时随宠物消息同步给
  // 其他玩家（远端据此画宠物装备层并计算能力位）。
  uint32_t equip_id = 0;
  // 宠物技能位（maplegd Pets.SKILL_*）：模板 info 给默认位，宠物技能道具
  // （Item.wz/Cash/0519.img）叠加。
  //   0x1 Item Pouch        0x2 Expanded Auto Move   0x4 Auto Move
  //   0x8 Ignore Item       0x10 Compulsory Meso Magnet & Item Pouch
  //   0x20 Auto HP Potion   0x40 Auto MP Potion      0x80 Auto Buff
  //   0x100 Auto Feed       0x200 Fatten Up          0x400 Pet Shop Skill
  uint32_t skill = 0;
  // 宠物寿命到期时刻（Unix 毫秒；0 = 永久）。建档时按模板 info/life（天）
  // 算出来；到期变回娃娃（095 iconD/descD），召唤被拒，靠生命之水复活。
  uint64_t expire = 0;
  // 宠物自己的流水号（maplegd ServerPets.make_pet 的 state["serial"]）：选宠框
  // 靠它认"哪一只"（两件同 id 的宠物只有这个号不一样）。**不是**存储键。
  uint32_t serial = 0;
};

class GameCashItem : public GameItem {
 public:
  GameCashItem() {
    type = ItemEnum::kCash;
  }
  // 堆叠数量（现金道具在商城里可以一次买多件；商城暂存区/背包格子上要显示）。
  uint32_t num = 1;
  // 宠物状态：只有宠物道具会有；空 = 还没建档（同 maplegd 的
  // entry.size() <= 2），买进背包/第一次召唤时建档（ServerPets.make_pet）。
  std::optional<PetSaveData> pet;
};

class GameDecoItem : public GameItem {
 public:
  GameDecoItem() {
    type = ItemEnum::kDeco;
  }
};

}  // namespace sdlms
