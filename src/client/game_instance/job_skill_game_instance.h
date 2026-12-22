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
  // 三转职业（等级 70 转职，技能书 <job>.img 在本地 Skill.wz 里齐全）。
  kCrusader,     // 111
  kWhiteKnight,  // 121
  kDragonKnight, // 131
  kFpMage,       // 211
  kIlMage,       // 221
  kPriest,       // 231
  kRanger,       // 311
  kSniper,       // 321
  kHermit,       // 411
  kChiefBandit,  // 421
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
  // 是否同一条职业线（如 410 刺客 / 411 隐士都是 "41" 线）。
  // 二转被动技能在三转后要继续生效，用这个代替 == "410" 的精确比较。
  static bool IsSameJobLine(const std::u16string& job,
                            const std::u16string& line);
  // 职业显示名：本地 sdlMS.wz 只做到二转，三转职业名用内置表兜底，
  // 避免状态栏/角色信息/Cash Shop 对空节点解引用崩溃。
  static std::u16string LoadJobName(const std::u16string& job);
  static wz::WzMap LoadJobSkis(JobType type);
  // 按 MeowDB 的 9 + 3/级 SP 公式重新校验剩余 SP。
  static void RecalculateRemainSp();
  // 重置职业技能点：清空已分配的职业技能等级（制作等专业技能不受影响），
  // 再按当前职业重算剩余 SP。用于 /job 调试转职。
  static void ResetSp();

  static std::u16string LoadTwoJump();

  static inline std::flat_map<uint32_t, uint8_t> skill_point_;
  static inline std::vector<uint32_t> remain_point_;
};

}  // namespace sdlms
