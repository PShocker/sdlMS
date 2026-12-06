#pragma once

#include <wz/Node.h>

#include <cstdint>
#include <flat_map>
#include <string>
#include <vector>

namespace sdlms {

struct QuestMob {
  std::u16string id;
  uint32_t count;
};

struct QuestItem {
  std::u16string id;
  uint32_t count;
};

struct QuestNpc {
  std::u16string id;
};

// 循环任务池的提供记录（095 QuestRecord 的 qrID/qrKey）：
// 每个角色每周期记录"这一池里被抽中的任务"，只有它们能开始。
struct QuestExSaveData {
  uint32_t qr_id = 0;
  std::u16string key;
  std::u16string ids;     // '|' 分隔
  std::u16string period;  // 生成这批 ids 的周期（daily=YYYYMMDD，weekly=W<序号>）
};

enum class QuestEnum : uint8_t {
  kProgress,
  kComplete,
  kDecline,
};

struct GameQuest {
  std::u16string quest_id;
  uint8_t index = 0;

  QuestEnum type = QuestEnum::kProgress;

  // 完成时刻（Unix 秒）：interval / dayByDay / weeklyRepeat / 每日每周池
  // 用它判断"今天/本周是否已经做过"。进行中的任务为 0。
  uint64_t complete_time = 0;

  std::flat_map<std::u16string, QuestMob> mob;
  std::flat_map<std::u16string, QuestItem> item;

  std::flat_map<std::u16string, QuestMob> check_mob;
  std::flat_map<std::u16string, QuestItem> check_item;

  bool mob_bool = false;
  bool item_bool = false;
};

}  // namespace sdlms
