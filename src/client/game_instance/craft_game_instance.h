#pragma once

#include "src/client/game/game_save.h"

#include <SDL3/SDL_rect.h>
#include <wz/Node.h>

#include <array>
#include <cstdint>
#include <vector>


namespace sdlms {

class CraftGameInstance {
 public:
  enum class CraftType : uint8_t {
    kSmithing,
    kWeaponcrafting,
    kTailoring,
    kWoodcrafting,
    kLeatherworking,
    kArcforge,
    kLength,
  };
  struct CraftData {
    CraftType type;
    uint8_t level;
    uint32_t exp;
  };
  static void Load(const CharacterSaveData& cs);
  static inline std::array<CraftData, (uint8_t)CraftType::kLength> datas_;

  struct CraftSkillCheck {
    uint32_t skillID;
    uint8_t reqLevel;
  };

  struct CraftInredient {
    uint32_t item;
    uint8_t count;
  };

  struct CraftResult {
    uint32_t item;
    uint32_t count;
    uint32_t exp;
  };

  struct CraftRecipe {
    CraftType type;
    uint8_t level;
    uint32_t coolTimeSec;
    uint32_t processTimeMS;
    uint32_t meso;
    CraftSkillCheck conditions;
    std::vector<CraftInredient> ingredients;
    CraftResult result;
    // Additive/催化剂：maplegd 配方可选附加材料，勾选后扣催化剂并随机化装备属性。
    uint32_t additive = 0;
    uint32_t additiveCount = 0;
  };
  static inline std::vector<CraftRecipe> recipes_;

  // maplegd: MAX_LEVEL=9，EXP_TABLE 按等级递增，人物等级需 ≥ 5×新等级。
  static constexpr uint8_t kMaxCraftLevel = 9;
  static constexpr std::array<uint32_t, 8> kExpTable = {
      50, 166, 319, 521, 787, 1138, 1602, 2214};
  static uint32_t GetExpNeeded(uint8_t level);
  static bool CanLevelUp(uint8_t current_level, uint32_t exp,
                         int32_t char_level);

  static void InitRecipe();
  static std::vector<CraftRecipe> LoadSkillRecipes(uint32_t skillID);

};

}  // namespace sdlms
