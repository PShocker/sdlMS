#pragma once

#include "src/client/game/game_pet.h"
#include "src/client/game/game_save.h"

#include <wz/Node.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <flat_map>
#include <string>
#include <vector>

namespace sdlms {

// 宠物数据与运行时列表。
//
// 095 里 CPet 由 CPetTemplate + 角色身上的宠物状态创建：宠物道具放在现金栏，
// 使用后激活（双击道具）。照 maplegd：**宠物状态挂在宠物道具自己身上**
//（GameCashItem::pet，等价于 maplegd 库存条目的第三元 entry[2]），所以没有
// pets_ 这种外部映射表、也没有任何"身份键"；在场的那只记它所在的**现金栏
// 格子号**（ServerCharacter.pet_slot），进图/换图时按它重建。
class PetGameInstance {
 public:
  static inline std::vector<GamePet> data_;

  // 当前激活（在场）的宠物道具 id（8 位字符串），空 = 没有宠物在场。
  static inline std::u16string pet_id_;
  // 在场宠物所在的现金栏格子号（maplegd ServerCharacter.pet_slot）。
  // 现金页交换/移动动到这一格时，OnCashSlotsSwapped 会把它跟着换掉
  //（maplegd server_field.gd:696-697 同款）。
  static inline int32_t pet_slot_ = -1;
  static inline bool active_ = false;

  // 其他玩家的宠物（服务器同步）：key = client_id。
  static inline std::flat_map<uint64_t, GamePet> others_;

  // 把自己的宠物状态上报服务器（进图/切换/喂食后），供其他玩家看到。
  // map_id 非 0 时直接使用（换图时 map_id_ 尚未更新），否则用当前地图。
  static void SendToServer(uint32_t map_id = 0);
  // 095 CPet::DoAction 的 bSend 包：命令/喂食时把动作和气泡台词广播给同地图其他人。
  static void SendActionToServer(const std::u16string& action,
                                 const std::u16string& chat);
  // 宠物移动路径包：与人物共用 MovePath 批量协议（seq/snapshot + Movement）。
  static void SendMovePathToServer(std::vector<PetMoveSegment> elements,
                                   uint64_t seq, bool snapshot);

  // 095 CItemInfo::dwPetAbilityFlag：宠物装备 info 里的能力位。
  enum PetAbilityFlag : uint32_t {
    kAbilityPickupMeso = 1u << 0,    // info/pickupMeso
    kAbilityPickupItem = 1u << 1,    // info/pickupItem
    kAbilityPickupOthers = 1u << 2,  // info/pickupOthers
    kAbilityLongRange = 1u << 3,     // info/longRange
    kAbilitySweepForDrop = 1u << 4,  // info/sweepForDrop
    kAbilityConsumeHP = 1u << 5,     // info/consumeHP
    kAbilityConsumeMP = 1u << 6,     // info/consumeMP
    kAbilityIgnoreItems = 1u << 7,   // info/ignoreItems
  };

  // 宠物技能位（maplegd pets.gd 的 Pets.SKILL_*，位值与参考实现一致）。
  // 来源：宠物模板 info 的同名键给默认位（LoadTemplateSkill），
  //       Item.wz/Cash/0519.img 宠物技能道具的 info 叠加（LoadSkillItemFlag）。
  enum PetSkillFlag : uint32_t {
    kSkillPickupItem = 0x1,   // Item Pouch
    kSkillLongRange = 0x2,    // Expanded Auto Move
    kSkillDropSweep = 0x4,    // Auto Move
    kSkillIgnoreItem = 0x8,   // Ignore Item
    kSkillPickupAll = 0x10,   // Compulsory Meso Magnet & Item Pouch
    kSkillConsumeHP = 0x20,   // Auto HP Potion Pouch
    kSkillConsumeMP = 0x40,   // Auto MP Potion Pouch
    kSkillAutoBuff = 0x80,    // Auto Buff
    kSkillSmart = 0x100,      // Auto Feed and Movement Skill
    kSkillGiant = 0x200,      // Fatten Up
    kSkillShop = 0x400,       // Pet Shop Skill
  };

  // 解析宠物装备的 info 节点（095 RegisterEquipItemInfo 的读法）。
  static uint32_t ParsePetAbility(wz::Node* info);
  // 当前宠物实际生效的能力：宠物技能位优先（maplegd），没有时退回
  // 095 的宠物装备 info 能力位，再退回模板 info/pickupItem 的默认。
  static uint32_t LoadPetAbility(const GamePet& pet);
  // 新建宠物记录时的默认技能位（maplegd ServerPets.make_pet）：
  // 只有 pickupItem → Item Pouch(0x1)、sweepForDrop → Auto Move(0x4)。
  // 其他模板 info 键（consumeHP 等）不写进 record，必须用技能道具加。
  static uint32_t LoadTemplateSkill(const std::u16string& pet_id);
  // 把记录里的技能位规范成「模板默认位 | 已吃进去的技能道具位」。读到技能位
  // 为 0 的记录（这个字段是后加的，老存档里只有 0、坏档也可能少位）时补一次：
  // 少 0x1 会让 CanTakeSkill 的「Auto Move 要求已有 Item Pouch」判不过，
  // 宠物技能道具直接吃不上。重复调用没有副作用。
  static void EnsurePetSkill(PetSaveData& state, const std::u16string& pet_id);
  // 模板 info 里 *显示用* 的默认技能位（maplegd Pets.get_template_skills）：
  // pickupItem/longRange/sweepForDrop(/dropSweep)/ignorePickup/pickupAll/
  // consumeHP/consumeMP/autoBuff/smartPet/giantPet/shop。只给 tooltip 的
  // "Skill:" 行用，不和宠物记录里的 skill 混在一起。
  static uint32_t LoadTemplateDefaultSkills(const std::u16string& pet_id);
  // 现金栏里 [itm] 这一格（按地址认格子）的格子号；不在现金栏里返回 -1。
  // 照 maplegd：双击哪一格就用 slot 激活哪一格的宠物。
  static int32_t PetSlotOfItem(const std::polymorphic<GameItem>& itm);
  // 现金栏第 [slot] 格那一件宠物道具（没有/不是宠物返回 nullptr）。
  static GameCashItem* PetItemAtSlot(size_t slot);
  // 现金栏第 [slot] 格宠物道具的宠物状态（没有/不是宠物/还没建档返回 nullptr）。
  static const PetSaveData* LoadPetSlotRecord(size_t slot);
  // 现金栏里宠物流水号 [param serial] 那一只的状态（maplegd _add_skill 的
  // 找法：扫现金页比 state["serial"]）。找不到返回 nullptr。
  static PetSaveData* LoadPetRecordBySerial(uint32_t serial);
  // 在场宠物那一件道具还在不在现金栏里（格子还在、还是那件宠物道具）。
  static bool ActivePetItemPresent();
  // 现金页交换/移动之后调（maplegd server_field.gd:696-697）：在场宠物的道具
  // 被挪走时，pet_slot_ 跟着换到新格子。
  static void OnCashSlotsSwapped(size_t a, size_t b);
  // 给宠物道具建档（maplegd ServerPets.make_pet）：名字/等级/饱食度/默认技能位
  // /寿命 expire/流水号。已经建过档就原样返回。
  static PetSaveData& EnsurePetState(size_t slot, const std::u16string& item_id);
  // 单独造一份宠物状态（买进背包时用，maplegd make_record → make_pet）。
  static PetSaveData MakePetState(const std::u16string& item_id);
  // 技能位名字（maplegd Pets.SKILL_NAMES）；未知位返回空串。
  static std::u16string LoadPetSkillName(uint32_t flag);
  // 宠物 tooltip 的 "Lv. n+: word, word" 命令行（maplegd
  // ItemToolTip.get_pet_command_lines）：每个词只出现在它最低的 l0 档，
  // 同档词按字节序排序；没有可用命令时返回空。
  static std::vector<std::u16string> LoadPetCommandLines(
      const std::u16string& pet_id);
  // 宠物技能道具给的位（maplegd Pets.get_skill_flag）：读
  // Item.wz/Cash/<前4位>.img/<id>/info 的 pickupItem/longRange/dropSweep/
  // consumeHP/consumeMP；不是技能道具返回 0。
  static uint32_t LoadSkillItemFlag(const std::u16string& item_id);
  // 宠物能不能吃这个技能（maplegd Pets.can_take_skill(pet_item_id, pet, flag)）：
  // 已有该位、flag 为 0、娃娃状态、模板 info/noScroll 都会拒绝；Auto Move 依赖
  // Item Pouch，Expanded Auto Move 依赖 Auto Move。直接吃宠物状态。
  static bool CanTakeSkill(const std::u16string& pet_id,
                           const PetSaveData& state, uint32_t flag);
  // 当前激活宠物的技能位（没有宠物时 0）。
  static uint32_t ActivePetSkill();
  // Item Pouch 总开关（maplegd PetClient.item_pouch / character.item_pouch）：
  // 关掉后宠物什么都不捡（道具、金币都不捡，也不会为捡东西走位）。随角色存档，
  // 缺省开。门控只在客户端做，服务端不校验这个开关。
  static bool ItemPouch() { return item_pouch_; }
  // 切换总开关：写存档标记，并在聊天栏打一行系统提示（maplegd POUCH_ON /
  // POUCH_OFF）。从存档恢复走 Load(cs)，不打提示。
  static void SetItemPouch(bool on);
  // 095 consumeHP/consumeMP：主人 HP/MP 低时用宠物药剂槽里的药。
  static bool UseAutoPotion(bool need_hp, bool need_mp);

  // 宠物药剂槽（maplegd EquipmentWindow.pet_potions / KeySettings.pet_potions）：
  // [0] = HP 药、[1] = MP 药的道具 id（空 = 没设置）。存档随角色走。
  static inline std::array<std::u16string, 2> pet_potion_{};
  // Item Pouch 总开关的当前值（见 ItemPouch() / SetItemPouch()）。
  static inline bool item_pouch_ = true;
  // 设置/清空药剂槽（kind：0 = HP、1 = MP；空 id = 清空）。
  // 返回 false 表示这种道具不能当该槽的药。
  static bool SetPetPotion(int kind, const std::u16string& item_id);
  // 这种道具能不能当宠物药剂（maplegd ItemData.fits_pet_potion）：消耗栏、
  // 回复该种数值（flat 或百分比 > 0 且没有负值）、不是变身药。
  static bool IsPetPotionItem(const std::u16string& item_id, bool mp);
  // 消耗栏里该道具的总数量（药剂槽显示用）。
  static int CountConsumeItem(const std::u16string& item_id);
  // 收到 ServerCharacterPet（或其他玩家离场）。
  static void HandleRemote(uint64_t client_id, uint32_t item_id,
                           const PetSaveData& state);
  static void RemoveRemote(uint64_t client_id);

  // 从存档恢复：宠物状态本身在道具上（Load 前由存档系统放进背包），这里只
  // 恢复"哪一格的那只在外面"（cs.pet_slot）并重建宠物实体。
  static void Load(const CharacterSaveData& cs);
  // 把"在场宠物在哪一格"写回存档结构（宠物状态已经在道具上，由道具存档带）。
  static void Save(CharacterSaveData& cs);

  // 使用宠物道具：照 maplegd ServerPets._toggle(slot) 切换那一格的宠物
  //（095：宠物道具激活后才会跟着主人）。
  static void Toggle(const std::u16string& item_id, uint32_t slot);

  // maplegd pets.gd：
  // 5170000 命名牌 → 弹出输入框（PetNameDlgUiSystem）改名当前激活宠物。
  static void UseNameTag(std::polymorphic<GameItem>& itm);
  // 名字能不能用（maplegd Pets.is_valid_name）：非空、≤12 字、最多 1 个空格。
  static bool IsValidPetName(const std::u16string& name);
  // 改当前激活宠物的名字（存档 + 广播）；名字不合法或没有宠物时返回 false。
  static bool RenameActive(const std::u16string& name);
  // 5180000 生命之水 → 复活变娃娃的宠物（maplegd water_of_life_script.gd：按
  // 格子号挑一只，改它的宠物状态的 expire）。
  static void UseLifeWater(std::polymorphic<GameItem>& itm);
  // 519xxxx 宠物技能道具 → 先弹选宠框（maplegd PetPickDialog），选中的宠物加能力标志。
  static void UsePetSkillItem(std::polymorphic<GameItem>& itm);
  // 选宠框的一条候选（maplegd Pets.get_skill_candidates 的一个 Cash 格子）。
  // 同一道具 id 有两件时是两只独立的宠物，用宠物自己的流水号（state["serial"]）
  // 区分 —— 照 maplegd _add_skill 的做法。
  struct PetSkillCandidate {
    std::u16string item_id;   // 8 位宠物道具 id
    uint32_t serial = 0;      // 宠物自己的流水号（PetSaveData::serial）
    std::u16string kind_id;   // 7 位宠物种类 id（选宠框取 stand0 帧用）
    std::u16string name;      // 自定义名字，没改过则模板名
    uint8_t level = 1;
    int32_t closeness = 0;
  };
  // 能接受宠物技能道具 [param flag] 的宠物（maplegd Pets.get_skill_candidates：
  // 有宠物状态、不是娃娃、模板没有 noScroll、can_take_skill 通过），按**现金页
  // 格子顺序**。**只读**：不给还没建档的宠物建档。
  static std::vector<PetSkillCandidate> LoadPetSkillCandidates(uint32_t flag);
  // 把技能道具 [param skill_item_id] 用在流水号 [param pet_serial] 的那只宠物上
  //（选宠框确认后调用，maplegd _add_skill）：成功则加能力位、扣道具、提示并同步
  // 服务器；失败返回 false 并提示，且不改动宠物状态。
  static bool ApplyPetSkillItem(const std::u16string& pet_item_id,
                                uint32_t pet_serial,
                                const std::u16string& skill_item_id);

  // 095 CPet::OnValidateStat：更新当前宠物的饱食度。
  static void SetFullness(uint8_t fullness);

  // 喂宠物食品（095：Item.wz/Consume/0212.img/0212xxxx/spec 里列出可喂的宠物 id
  // + incRepleteness/incTameness）。成功返回 true，调用方负责扣道具。
  // 反应按 095 RegisterPet m_aFoodReaction：Item.wz/Pet/<id>.img/food/<i> 的
  // [l0,l1] 等级区间匹配，吃下后播 success 分支（act + PetDialog.img 台词），
  // 饱食度已满时播 fail 分支（宠物抱怨吃不下，不消耗道具）。
  static bool Feed(const std::u16string& food_id);

  // 095 CPet::ParseCommand：聊天框里输入宠物命令（String.wz/PetCommand.img 的别名，
  // 如 sit/talk/iloveyou），按 Item.wz/Pet/<id>.img/interact 里的 l0/l1/prob/success/fail
  // 播放一次性动作并用 PetDialog 的台词冒泡。命中命令返回 true。
  static bool RunCommand(const std::u16string& text);

  // "/pet <台词>"——宠物把台词复述一遍（本地气泡 + 广播给同图其他玩家）。
  // 命中（含"有 /pet 前缀但没有宠物/台词为空"）返回 true，调用方吞掉这次聊天。
  // 注：095 CPet::ChatCommand 和 maplegd PetClient.run_command 都要求宠物等级
  // >= 15（SPEAK_LEVEL），**本工程按需求去掉了这个门槛**，任何等级都能用。
  static bool RunSpeakCommand(const std::u16string& text);

  // 095 CPet::AutoSpeakingByEvent（事件索引与 095 客户端一致）：
  //   0=golevelup(角色升级)   1=goprelevelup(EXP≥90%催升级)
  //   2=gorest(长时间未动)    3=noHPAlert(自动喝HP药)
  //   4=noNOHPpotion(没有HP药) 5=noNOMPpotion(没有MP药)
  // 台词在 String.wz/PetDialog.img/<宠物id>/<事件标签>，数据缺失时静默
  // （095 客户端同样静默）。气泡只做本地+广播，不带动作。
  static void AutoSpeakEvent(int event);

  // 饥饿提醒：饱食度 <= kHungrySpeakFullness 时由 PetLogicSystem 每 60 秒调一次，
  // 播 hungry 表情 + 冒一句提示喂食的台词，并把动作和台词一起广播给同图其他玩家。
  // 同时 PetLogicSystem::RunStateMachine 在饱食度 <= kHungrySpeakFullness 的
  // 静止状态会先站 1 秒，再循环播 hungry 动画。
  // 边界取 <= 与 maplegd 一致（PetView.HUNGRY_FULLNESS / pet_client.gd:440）。
  // 台词走 sdlMS.wz 的 pet2/t10（本数据集 PetDialog.img 没有饥饿键）。
  // 返回 true 表示这一轮真的说出来了（调用方据此重排下一次）。
  static constexpr uint8_t kHungrySpeakFullness = 30;
  static bool AutoSpeakHungry();

  // 095 CPet::AutoSpeakingByRandom：宠物在场每 30 分钟随机说一句，
  // 台词列表在 String.wz/PetDialog.img/<宠物id>/autoSpekaing/0..N
  // （键名 autoSpekaing 是 095 原始拼写）。数据缺失时静默。
  static void AutoSpeakRandom();

  // 095 CPetTemplate::nChatBalloon：模板 info/chatBalloon（ChatBalloon.img 的样式号）。
  static int32_t LoadPetChatBalloonIndex(const std::u16string& id);
  // 让宠物冒一句气泡（maplegd PetClient.say 的最小版）：不广播、不写聊天栏，
  // 5 秒后由调用方按 chatballoon.destroy 清掉。商城预览的 "Hello!" 用它。
  static void Say(GamePet& pet, const std::u16string& text, uint64_t life = 5000);


  // 按当前激活状态重建宠物列表；在场宠物保留位置/动作状态。
  static void Refresh();
  // 背包里的道具增删/数量变化后调用：取代原来的 1000ms 轮询 Refresh。
  static void OnInventoryChanged();
  static void Clear();

  // 8 位道具 id 是否是宠物道具（Item.wz/Pet/<7 位 id>.img）。
  static bool IsPetItem(const std::u16string& id);
  static wz::Node* LoadPetNode(const std::u16string& id);
  static std::u16string LoadPetName(const std::u16string& id);
  // 8 位道具 id -> Item.wz/Pet 里的 7 位图片键（05000000 -> 5000000）；非宠物返回空。
  static std::u16string LoadPetImageKey(const std::u16string& id);
  // 095 CPetTemplate::nNameTag：模板 info/nameTag，-1 表示没有（用普通黑底名签）。
  static int32_t LoadPetNameTagIndex(const std::u16string& id);
  // 095 CPetTemplate::bPickUpItem：模板 info/pickupItem，宠物会不会帮捡东西。
  static bool LoadPetCanPickItem(const std::u16string& id);

  // 095 CPetTemplate::Load 的 info/life（天；0 = 永久）。
  static int32_t LoadPetLifeDays(const std::u16string& id);
  // 095 CItemInfo::IsNoRevive：模板 info/noRevive（如 5000011 枫叶蜗牛）。
  // 这类宠物到期变娃娃后**不能用生命之水复活**（maplegd water_of_life_script.gd
  // 直接把它排除在候选之外；095 SendActivatePetRequest 也是单独一条拒绝提示）。
  static bool LoadPetNoRevive(const std::u16string& id);
  // 生命之水（5180000）**道具自己**的 info/life（天，本地数据实测 30）。
  // maplegd water_of_life_script.gd:43 用的是水的 life，不是宠物模板的 life。
  static int32_t LoadLifeWaterDays(const std::u16string& id);
  // 095 CPetTemplate::Load 的 info/hungry（每次饥饿检查掉多少饱食度，最少 1）。
  static int32_t LoadPetHunger(const std::u16string& id);
  // maplegd ServerPets.tick：掉一次饱食度；掉到回家阈值（5）以下时回满到
  // 15 并回家（收宠 + SP 431）。PetLogicSystem 每 60 秒调一次。
  // [param sync]：不在场上（商城预览等）时不向服务器广播状态。
  static void DecayHungerOnce(bool sync = true);
  // maplegd Pets.is_dead：到期（expire 已过）的宠物是娃娃，不能召唤。
  static bool IsPetDead(const PetSaveData& state);
  // 当前激活的宠物是不是娃娃。
  static bool ActivePetDead();
  // 在场宠物到期的检查（095 SP 432）：到期就收回并返回 true。
  // 只在人物登录进图的 SceneSystemInstance::Enter 里调一次（不轮询）。
  static bool ValidateExpire();

  static GamePet* FindPet(int32_t index);
  // 当前激活宠物的状态（= 现金栏 pet_slot_ 那一格的宠物道具上的状态）；
  // 没有激活宠物时返回 nullptr。
  static PetSaveData* ActivePet();

 private:
  // 把在场宠物的名字/等级/饱食度写回它那件道具上的宠物状态。
  static void SyncActiveState();
  // 095 CPet::DoAction 的冒泡部分：台词气泡 + 广播给同地图其他玩家。
  static void MakeChatBalloon(GamePet& pet, const std::u16string& dialog,
                              uint64_t life = 5000);
  // 095 RegisterPet 的 m_aFoodReaction：按宠物等级匹配 food/<i> 的 [l0,l1]，
  // 取 success/fail 分支的 act 与随机一句台词。命中返回 true。
  static bool LoadFoodReaction(const GamePet& pet, bool full,
                                std::u16string& act, std::u16string& dialog);
};

}  // namespace sdlms
