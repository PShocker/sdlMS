#pragma once

#include <cstdint>
#include <flat_map>
#include <flat_set>
#include <string>
#include <vector>

namespace sdlms {

// 参考 Maple.GD server/kerning_party_quest.gd 的 Kerning City 组队任务
// "First Time Together"：4 人队、21 级以上、整轮 30 分钟（含奖励关），
// 6 张阶段图共用一个实例号（map = base + index）。
inline constexpr uint32_t kKpqStageMaps[6] = {80000000, 80000100, 80000200,
                                              80000300, 80000400, 80000500};
inline constexpr uint32_t kKpqBonusStage = 6;   // 第 6 张是奖励关
inline constexpr uint32_t kKpqExitMap = 80000600;  // 结束后全员送这里
inline constexpr uint32_t kKpqMembers = 4;      // 恰好 4 人
inline constexpr int32_t kKpqMinLevel = 21;
inline constexpr uint64_t kKpqRunMs = 30 * 60 * 1000;
inline constexpr uint32_t kKpqCoupon = 4001001;
inline constexpr uint32_t kKpqPass = 4001002;
inline constexpr uint32_t kKpqBossPasses = 10;
inline constexpr uint32_t kKpqLastPuzzleStage = 4;
inline constexpr uint32_t kKpqInstances = 8;  // 同时进行的实例上限
// 每次过关的经验（参考项目的 stand-in：100/200/400/800/1500）。
inline constexpr uint32_t kKpqClearExp[5] = {100, 200, 400, 800, 1500};
// 第 1 关的问题与答案（参考项目 KerningPartyQuest.QUESTIONS / ANSWERS）。
inline constexpr uint32_t kKpqQuestionCount = 7;
inline constexpr uint32_t kKpqQuestionAnswers[kKpqQuestionCount] = {10, 10, 35,
                                                                    20, 25, 25,
                                                                    15};

// 一次进行中的组队任务（按队伍 id 唯一）。
struct ServerPartyQuestRun {
  uint64_t party_id = 0;
  uint32_t index = 0;  // 实例号：阶段图 = 基础图 + index
  uint32_t stage = 0;  // 当前阶段 1..6
  uint64_t end_ms = 0;
  std::vector<uint64_t> members;
  std::flat_set<uint32_t> cleared;  // 已过关的阶段
  // 第 1 关：每名队员的问题索引，以及是否已经拿到通行证。
  std::flat_map<uint64_t, uint32_t> questions;
  std::flat_set<uint64_t> passed;
  // 第 2~4 关：正确答案（站位的 area 索引，升序）。
  std::flat_map<uint32_t, std::vector<uint32_t>> answers;
};

// 队伍能否开始的失败原因（与参考项目 PartyQuests.StartResult 对齐）。
enum class PartyQuestStart : uint8_t {
  kStarted,
  kNoParty,
  kNotLeader,
  kMemberCount,
  kLevel,
  kFull,
};

}  // namespace sdlms
