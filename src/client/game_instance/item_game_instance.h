#pragma once

#include "src/client/game/game_character.h"
#include "src/client/game/game_item.h"
#include "src/client/game/game_item_buff.h"

#include <wz/Node.h>

#include <cstdint>
#include <memory>
#include <string>

namespace sdlms {

class ItemGameInstance {
 public:
  // 095 CField::BlowWeather 读取的天气道具参数（info 下的字段）。
  struct ItemWeatherInfo {
    int type = 0;        // 1/2=普通天气 3=爆竹 4=新年
    int float_type = 0;  // FloatNotice 底板序号（缺省 0）
    int direction = 0;
    int speed = 0;
    int is_bgm = 0;   // isBgmOrEffect：1=BGM 0=音效
    int repeat = 0;   // 音效是否循环
    std::u16string path;  // Map/MapHelper.img/weather/...
    std::u16string bgm;   // 天气 BGM/音效路径
  };

  static inline std::vector<GameItemBuff> buff_;

  static bool CheckItem(const std::u16string& id);

  // 需求变更：去掉 TradeBlock 限制，所有道具按普通物品处理（可交易/卖店/存仓/宠物拾取）。
  static bool IsTradeBlockItem(const std::u16string& id);

  static std::u16string LoadItemText(const std::u16string& id,
                                     const std::u16string& val);
  static std::u16string LoadItemType(const std::u16string& id);
  static wz::Node* LoadItemInfo(const std::u16string& id, uint32_t num);
  // 本地数据里是否存在这条道具（掉落表过滤用）：金币恒为 true，
  // 装备看 Character.wz 的 <id>.img/info，道具看 Item.wz 的 info。
  static bool HasItemData(const std::u16string& id);
  // 天气道具（095 现金道具 slot 512 -> type 16）：info/floatType 选 FloatNotice
  // 底板，没有该字段返回 0。
  static int LoadItemFloatType(const std::u16string& id);
  // 读取完整天气参数；不是天气道具返回 false。
  static bool LoadItemWeather(const std::u16string& id, ItemWeatherInfo& out);
  static int LoadSlotMax(const std::u16string& id);
  // maplegd ItemData.is_rechargeable：飞镖 207xxxx / 子弹 233xxxx 不参与普通
  // 堆叠合并，丢弃时按整组处理。
  static bool IsRechargeable(const std::u16string& id);
  static std::polymorphic<GameItem> LoadItem(const std::u16string& id,
                                             uint32_t num);
  static int LoadItemNum(std::polymorphic<GameItem>& itm);
  static void AddItemNum(std::polymorphic<GameItem>& item, int num);
  static void DecItemNum(std::polymorphic<GameItem>& item, int num);
  // 按 id 扣除一件现金道具（天气道具使用后消耗）。
  static void DecItemById(const std::u16string& id);
  static void SetItemNum(std::polymorphic<GameItem>& itm, int num);

  static void UseMorphItem(const std::u16string& id, GameCharacter& g);
  static void UnuseMorphItem(const std::u16string& id, GameCharacter& g);
  static bool UseMobItem(std::polymorphic<GameItem>& itm);
  static bool UseBuffItem(std::polymorphic<GameItem>& itm);
  static void UnuseBuffItem(const std::u16string& id);
  static bool UseConsumeItem(const std::u16string& id);
  static bool UseConsumeItem(std::polymorphic<GameItem>& itm);
  // 所有使用物品的入口共用 1 秒冷却。
  static inline uint64_t item_use_cooldown_ = 0;
  // 清空跨角色保留的物品/效果道具冷却（选角进入游戏时调用）。
  static void ResetRuntime();
  // 物品自身/共享组的冷却（maplegd server ITEM_COOLDOWN）：
  // info/useCooldown 秒；info/useCooldownSharedItemID 用于同组共享。
  static void StartItemCooldown(const std::u16string& id);
  static bool IsItemCoolingDown(const std::u16string& id);
  // Item.img/cooltime 的 0..14 帧索引；-1 表示没有正在跑的冷却。
  static int GetItemCooldownFrame(const std::u16string& id);
  // 正在跑的使用冷却还剩多久（毫秒）与总时长；没有冷却时返回 false。
  // 快快捷栏画冷却遮罩/剩余秒数用（maplegd KeySlot.item_cooldowns）。
  static bool LoadItemCooldown(const std::u16string& id, int64_t* left_ms,
                               int64_t* total_ms);
  static void UseItem(std::polymorphic<GameItem>& itm);

  // 过期系统：定时检查背包中过期道具并清理。
  static bool CheckExpire();
  // 当前激活的效果道具 id（0 = 无），存档恢复用。
  static uint32_t GetActiveEffectItem();
  static void SetActiveEffectItem(uint32_t id);
  // 该道具 id 是否就是当前正在显示的效果道具（使用中不能丢出背包）。
  static bool IsActiveEffectItem(const std::u16string& id);

  // Cash 道具子系统（分发器在 UseItem 内按前缀路由）。
  static void UseEffectItem(std::polymorphic<GameItem>& itm);
  static void UseStatReset(std::polymorphic<GameItem>& itm);
  static void UseScriptItem(std::polymorphic<GameItem>& itm);
  static void UsePalette(std::polymorphic<GameItem>& itm);
  // 时尚箱 522xxxx：加权随机抽取 deco 道具。
  static void UseCrate(std::polymorphic<GameItem>& itm);
  // 便携仓库 5450000：打开仓库 NPC 交互。
  static void UsePortableStorage(std::polymorphic<GameItem>& itm);

  // 骑宠道具 id（095：Hog/猪猪 01902000），开发便利：背包保底一张。
  static void EnsureMountItem();
};

}  // namespace sdlms
