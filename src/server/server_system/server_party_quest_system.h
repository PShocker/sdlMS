#pragma once

#include "src/server/server/server_party_quest.h"

#include <cstdint>
#include <flat_map>
#include <optional>
#include <vector>

namespace sdlms {

// Kerning City 组队任务：参照 Maple.GD 的 PartyQuests / PartyQuestRun /
// KerningPartyQuest 三段结构。
//
// 流程：
//   1. 队长在 NPC 处开团：恰好 4 人、全部在线且同图、21 级以上；
//      收走全队的入场券与通行证，全员进第 1 阶段（基础图 + 实例号）。
//   2. 第 1 阶段用入场券换通行证、第 2~4 阶段是站位解谜、第 5 阶段交 10 张
//      通行证、第 6 阶段是奖励关；每次过关由 NPC 脚本调用 ClearStage，
//      过关有经验，next00 传送门在过关后把人送到下一阶段。
//   3. 计时 30 分钟；剩不到 2 人（或第 4 阶段没过时只剩 2 人）就结束，
//      结束时全员送到 80000600。
class ServerPartyQuestSystem {
 public:
  static PartyQuestStart TryEnter(uint64_t client_id);
  // 当前地图属于某次进行中的任务时，标记该阶段过关（NPC 脚本用）。
  static bool ClearStage(uint64_t client_id);
  // next00 传送门：本阶段过关才放行到下一阶段。
  static bool NextStage(uint64_t client_id);
  // 主动离开 / 失败：全员送到返回图。
  static void Leave(uint64_t client_id, bool failed);
  // 每帧：超时、掉线成员、人数不足。
  static bool Run();
  static bool InRun(uint64_t client_id, uint32_t* stage, uint64_t* remain_ms);
  // 阶段图（1..6）。
  static uint32_t GetMap(uint32_t index, uint32_t stage);
  // 入门失败原因的对白文本。
  static std::u16string ReasonText(PartyQuestStart result);

  // ---- 客户端队长脚本用的查询/推进接口（服务端不权威，只存共享状态）----
  static const ServerPartyQuestRun* LoadRun(uint64_t client_id);
  // 第 1 关：该队员的问题、问题文本与所需券数。
  static uint32_t LoadQuestion(uint64_t client_id);
  static std::u16string LoadQuestionText(uint32_t question);
  static uint32_t LoadQuestionAnswer(uint32_t question);
  static bool IsPassed(uint64_t client_id);
  static void MarkPassed(uint64_t client_id);
  static uint32_t LoadPassedCount(uint64_t client_id);
  // 队长交齐全队通行证 → 第 1 关过关。
  static bool HandInPasses(uint64_t client_id);
  // 第 2~4 关：正确答案（area 索引）与队长提交的站位判定。
  static const std::vector<uint32_t>& LoadAnswer(uint64_t client_id,
                                                 uint32_t stage);
  static bool CheckSpots(uint64_t client_id,
                         const std::vector<uint32_t>& occupied);
  // 第 5 关：交够 10 张通行证 → 过关。
  static bool HandInBossPasses(uint64_t client_id, uint32_t count);

 private:
  static void End(ServerPartyQuestRun& run);
  static void WarpMembers(const ServerPartyQuestRun& run, uint32_t map_id);
  static uint32_t StageOfMap(uint32_t index, uint32_t map_id);
  static int32_t FindFreeInstance();
  static ServerPartyQuestRun* LoadRunMutable(uint64_t client_id);

  static inline std::flat_map<uint64_t, ServerPartyQuestRun> runs_;  // party_id
  static inline std::flat_map<uint64_t, uint64_t> client_run_;       // client -> party
};

}  // namespace sdlms
