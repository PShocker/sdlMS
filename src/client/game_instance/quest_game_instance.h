#pragma once

#include "src/client/game/game_quest.h"
#include "src/client/game/game_save.h"

#include <wz/Node.h>

#include <cstdint>
#include <flat_map>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

class QuestGameInstance {
 private:
  static std::vector<GameQuest> LoadNpc(const std::u16string& id);

  // 旧存档修复：制作入门任务（80008/80011/80014/80017/80020/80023）奖励的
  // 副职业技能在 Skill.wz 里没有 level 表，旧代码会把奖励等级夹成 0，
  // 交完任务副职业没解锁。读档时给已完成任务但缺技能的存档补 1 级。
  static void RepairCraftProfessionSkills();

  // 二转试炼：凑齐试炼道具后自动把玩家送回教官所在的城镇。
  static void CheckJobTestReturn();

 public:
  // 二转试炼场信息：200X2(Test of Qualification) 对应的试炼场地图，
  // 以及发任务的教官所在的地图。
  struct JobTestArea {
    uint32_t arena_map;
    uint32_t instructor_map;
  };
  static std::optional<JobTestArea> LoadJobTestArea(
      const std::u16string& quest_id);

  // 二转试炼失败（在试炼场里死亡）：运行该任务的 Check/1/failscript。
  // 当前地图不是试炼场、或没有进行中的试炼时返回 false。
  static bool RunJobTestFailScript();

  // 二转试炼进行中且还没达标时，把玩家送回试炼场（重新进场）。
  // 返回 true 表示已处理（调用方不要再显示"任务未完成"对白）。
  static bool EnterJobTestArena(const std::u16string& quest_id);

  static void UpdateCheckMob(const std::u16string& mob_id, int num);
  static void UpdateCheckItem();
  // notice=false：只重建 quest.item 的记录，不弹屏幕进度提示
  // （接任务、读档时用）。
  static void UpdateCheckItem(const std::u16string& quest_id,
                              bool notice = true);
  static void UpdateAcceptQuestTip(const std::u16string& quest_id);
  // maplegd ServerQuests.wants_item：是否有进行中的任务当前阶段还需要
  // item_id，且背包持有数还不够（quest info 标记的任务道具只在这种情况下
  // 才应该掉落/可拾取）。
  static bool WantsItem(const std::u16string& item_id);

  // grant_accept_items：接任务时是否补发 Act/0 的起始道具。读档恢复进行中
  // 任务时必须传 false，否则每次登录都会把起始道具再发一次（如任务 1007 的
  // 4031001，每登录 +1）。
  // 返回 false 表示起始道具放不下（已回滚 + 已弹「格子空间不足」提示），
  // 这次接取被撤销 —— 调用方不要继续做发任务的后续流程。
  static bool AcceptQuest(GameQuest& q, bool grant_accept_items = true);
  static void CompleteQuest(GameQuest& q);
  static void DeclineQuest(GameQuest& q);
  // maplegd: 放弃任务（forfeit）——从 progress_quests_ 移到 decline_quests_，
  // 回收 Act/0 的起始道具（resignRemove）。
  static void ForfeitQuest(GameQuest& q);

  static bool AcceptQuest(const std::u16string& quest_id);
  static void CompleteQuest(const std::u16string& quest_id);
  static void DeclineQuest(const std::u16string& quest_id);

  static inline std::flat_map<std::u16string, GameQuest> progress_quests_;
  static inline std::flat_map<std::u16string, GameQuest> complete_quests_;
  static inline std::flat_map<std::u16string, GameQuest> decline_quests_;

  static std::vector<GameQuest> LoadNpcQuest(const std::u16string& id);
  static std::optional<GameQuest> LoadAvaliableQuest(const std::u16string& id);
  static std::vector<GameQuest> LoadAvaliableQuest();
  static std::flat_map<int8_t, std::vector<GameQuest>> LoadUiAvaliableQuest();

  static std::vector<GameQuest> LoadProgressQuest();
  static std::flat_map<int8_t, std::vector<GameQuest>> LoadUiProgressQuest();

  static std::vector<GameQuest> LoadCompleteQuest();
  static std::flat_map<int8_t, std::vector<GameQuest>> LoadUiCompleteQuest();

  static std::u16string LoadAreaName(int area);

  static int LoadQuestIndex(const std::u16string& id);

  static int LoadQuestProgress(const std::u16string& id);

  static int LoadQuestArea(const std::u16string& id);

  static wz::Node* LoadQuestNode(const std::u16string& id);

  static std::flat_map<std::u16string, int> LoadQuestActItem(
      const std::u16string& id);
  // Act/0 中与 Check/1 需求对应的起始任务道具（如 1001 的镜子）
  static std::flat_map<std::u16string, int> LoadQuestStartItem(
      const std::u16string& id);
  static std::flat_map<std::u16string, int> LoadQuestActRandomItem(
      const std::u16string& id);
  static uint32_t LoadQuestActExp(const std::u16string& id);
  static int32_t LoadQuestActMeso(const std::u16string& id);
  // Act/<idx>/pop：人气值奖励。
  static int32_t LoadQuestActPop(const std::u16string& id);
  // Act/<idx>/skill：授予技能（key = 技能 id，value = 等级）。
  static std::flat_map<uint32_t, uint8_t> LoadQuestActSkill(
      const std::u16string& id);

  // 交任务需求校验，对应 095 CQuestMan::CheckCompleteDemand 的失败原因。
  // 返回 "level" / "item" / "mob"，空串表示全部满足。
  // 依据：Check/1/lvmin(89) / item(215) / mob(63)。
  static std::u16string CheckCompleteDemand(const std::u16string& id);

  static void Load(CharacterSaveData& cs);
};

}  // namespace sdlms
