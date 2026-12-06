#pragma once

#include <cstdint>
#include <string>

namespace sdlms {

// 095 任务开始/完成检查。
// 参照 Maple.GD 的 quest/quest_checks.gd：检查顺序、失败码和重复规则都照它，
// QuestData/<id>/Check/0（开始）与 Check/1（完成）的字段名与本工程的 WZ 一致。
//
// 开始（对应 check_start）：
//   4 无数据 → 3 被屏蔽/排除(1200~1399) → 81 循环池未抽中 → 5 已开始 →
//   9 NPC 不符 → 已完成则查重复(19/22/25/26) → 27 等级过高 → 28 等级过低 →
//   30 人气不足 → 41 不在活动时间窗 → 46 职业不符 → 47 缺少任务道具 →
//   56 技能不符 → 62 前置任务不符 → 80 公民资格不符
// 完成（对应 check_complete）：
//   4 无数据/被排除 → 46 未开始 → 1 NPC 不符 → 2 缺少任务道具 →
//   3 前置任务不符 → 6 击杀数不足 → 17 等级不足
class QuestCheckInstance {
 public:
  enum StartCode : int32_t {
    kStartOk = 0,
    kStartBlocked = 3,
    kStartNoData = 4,
    kStartAlreadyStarted = 5,
    kStartNpc = 9,
    kStartDailyDone = 19,
    kStartWeeklyDone = 22,
    kStartNotRepeatable = 25,
    kStartInterval = 26,
    kStartLevelHigh = 27,
    kStartLevelLow = 28,
    kStartFame = 30,
    kStartTimeWindow = 41,
    kStartJob = 46,
    kStartItem = 47,
    kStartSkill = 56,
    kStartQuest = 62,
    kStartCitizenship = 80,
    kStartNotOffered = 81,
  };

  enum CompleteCode : int32_t {
    kCompleteOk = 0,
    kCompleteNpc = 1,
    kCompleteItem = 2,
    kCompleteQuest = 3,
    kCompleteNoData = 4,
    kCompleteMob = 6,
    kCompleteLevel = 17,
    kCompleteNotStarted = 46,
  };

  // 不校验 NPC（任务窗口自助开始、系统调用）。
  static constexpr int32_t kAnyNpc = -1;
  // 073 级之后的任务 1200~1399 一律不出现、不可接（quests.md "Complete check"）。
  static constexpr uint32_t kExcludedFrom = 1200;
  static constexpr uint32_t kExcludedTo = 1399;

  // ignore_pool：跳过"循环池是否抽中"（服务端自己挑池时用）。
  static int32_t CheckStart(const std::u16string& quest_id, int32_t npc_id,
                            bool ignore_pool = false);
  static int32_t CheckComplete(const std::u16string& quest_id, int32_t npc_id);
  // 完成后的重复限制（interval / dayByDay / weeklyRepeat / 每日每周池）。
  static int32_t CheckRepeat(const std::u16string& quest_id);

  static bool IsExcluded(uint32_t quest_id);

  // 失败原因 → 对白短词（对应 Say/<idx>/stop/<reason>）。
  static std::u16string StartReason(int32_t code);
  static std::u16string CompleteReason(int32_t code);
};

}  // namespace sdlms
