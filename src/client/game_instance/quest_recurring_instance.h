#pragma once

#include "src/client/game/game_quest.h"

#include <cstdint>
#include <flat_map>
#include <flat_set>
#include <string>
#include <vector>

namespace sdlms {

// 095 循环任务池：Quest/RecurringQuestGroup.img/<n>/{info,type,list,selectCount,qrID,qrKey,doNotRepeat}
// 参照 Maple.GD：每个池在它的周期里只提供一个任务（server_recurring_quests.gd），
// 记录写进 quest-ex（qrID 下的 qrKey），只有被抽中的任务才能开始。
struct QuestRecurringGroup {
  uint32_t index = 0;
  std::u16string info;
  std::u16string type;    // "daily" | "weekly"
  uint32_t qr_id = 0;     // 095 QuestRecord 的 qrID
  std::u16string qr_key;  // 095 QuestRecord 的 qrKey（如 q1_d）
  uint32_t select_count = 1;
  std::vector<uint32_t> list;
  std::flat_set<uint32_t> do_not_repeat;
};

// 存档里 quest-ex 的记录类型在 game_quest.h（QuestExSaveData），循环池共用。

class QuestRecurringInstance {
 public:
  static const std::vector<QuestRecurringGroup>& LoadGroups();
  static const QuestRecurringGroup* LoadGroupOf(uint32_t quest_id);
  static bool IsPooled(uint32_t quest_id);
  static bool IsDoNotRepeat(uint32_t quest_id);

  // 周期标识：daily → "YYYYMMDD"；weekly → 自 1970-01-05（周一）起的周序号。
  static std::u16string LoadPeriod(const std::u16string& type);
  // 当前 Unix 秒（每日/每周重置用墙钟）。
  static uint64_t NowSeconds();

  static void Reset();
  static void Load(const std::vector<QuestExSaveData>& entries);
  static std::vector<QuestExSaveData> Save();

  // 参考 Maple.GD ServerRecurringQuests.refresh：进游戏/换图时刷新每个池的
  // 当前 pick —— 周期变了就重抽；没被接下的 pick 换成"现在能接的"；
  // 已被接下（已开始/已完成/现在能接）的保持不变。
  static void Refresh();
  // 该池当前的 pick，0 表示没有。
  static uint32_t LoadPick(const QuestRecurringGroup& group);
  // 任务是否允许开始：不在池里恒为 true，在池里必须是当前 pick。
  static bool IsOffered(uint32_t quest_id);

 private:
  static uint32_t Pick(const QuestRecurringGroup& group, bool startable_only);
  static bool IsTakenUp(uint32_t quest_id);
  static bool IsCompleted(uint32_t quest_id);

  // qrID → qrKey → 记录
  static inline std::flat_map<
      uint32_t, std::flat_map<std::u16string, QuestExSaveData>>
      ex_;
  static inline bool refreshing_ = false;
};

}  // namespace sdlms
