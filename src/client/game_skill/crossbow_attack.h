#pragma once

#include <cstdint>

namespace sdlms {

struct CheckMobs;
struct GameCharacter;
struct GameMob;

// 3200001 Amazon's Judgement: critical hits slow the target.
void ApplyCrossbowAmazonJudgement(GameMob& mob, uint64_t delay);

// 3201000 Final Attack: Crossbow. Only called after projectile attacks.
void TriggerCrossbowFinalAttack(CheckMobs& cm, uint64_t delay);

// 3201001 Crossbow Booster：当前武器仍是弩时把 Booster 的 x 计入攻速；
// 切到非弩武器后 maplegd _get_booster_bonus 不再生效，返回原始攻速。
int CrossbowBoosterAttackSpeed(const GameCharacter& g_character);

}  // namespace sdlms
