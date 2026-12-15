#pragma once

namespace sdlms {

struct GameCharacter;

// 4200001 Nimble Recovery: avoided hits can recover HP/MP with a cooldown.
void ApplyNimbleRecovery();

// 4201000 Dagger Booster：当前武器仍是短刀时把 Booster 的 x 计入攻速；
// 切到非短刀武器后 maplegd _get_booster_bonus 不再生效，返回原始攻速。
int DaggerBoosterAttackSpeed(const GameCharacter& g_character);

}  // namespace sdlms
