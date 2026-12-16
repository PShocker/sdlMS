#pragma once

#include <cstdint>

namespace sdlms {

struct CheckMobs;
struct GameCharacter;
struct GameMob;

// 3100001 Amazon's Judgement: critical hits slow the target.
void ApplyAmazonJudgement(GameMob& mob, uint64_t delay);

// 3101000 Final Attack: Bow. Checked after a bow attack payload is built.
void TriggerBowFinalAttack(CheckMobs& cm, uint64_t delay);

// 3101001 Bow Booster：当前武器仍是弓时把 Booster 的 x 计入攻速；
// 切到非弓武器后 maplegd _get_booster_bonus 不再生效，返回原始攻速。
int BowBoosterAttackSpeed(const GameCharacter& g_character);

}  // namespace sdlms
