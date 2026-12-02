#pragma once

#include "src/client/game/game_save.h"

#include <cstdint>
#include <flat_map>
#include <string>
#include <vector>

namespace sdlms {

enum class JobType : uint8_t {
  kBeginner,     // 000
  kWarrior,      // 100
  kMagician,     // 200
  kBowman,       // 300
  kThief,        // 400
  kFighter,      // 110
  kPage,         // 120
  kSpearman,     // 130
  kFpWizard,     // 210
  kIlWizard,     // 220
  kCleric,       // 230
  kHunter,       // 310
  kCrossbowman,  // 320
  kAssassin,     // 410
  kBandit,       // 420
};

class JobSkillGameInstance {
 public:
  static void Load(const CharacterSaveData& cs);

  static uint8_t LoadSkiLevel(const std::u16string& id);
  // 本地 WZ 前置技能表（skill 节点 req/<前置id>=<等级>，095 reqSkill 同义）：
  // 前置技能等级全部达标（或无前置）返回 true。学习/使用两侧统一判定，
  // 不在各技能里按 095 硬编码模拟。
  static bool MeetsSkillReq(const std::u16string& id);
  static std::vector<JobType> LoadSkiTree(const std::u16string& id);
  static std::vector<JobType> LoadSkiTree(int i);
  static std::u16string LoadJobId(JobType type);
  static wz::WzMap LoadJobSkis(JobType type);
  // 按 MeowDB 的 9 + 3/级 SP 公式重新校验剩余 SP。
  static void RecalculateRemainSp();

  static std::u16string LoadTwoJump();

  static inline std::flat_map<uint32_t, uint8_t> skill_point_;
  static inline std::vector<uint32_t> remain_point_;
};

}  // namespace sdlms
