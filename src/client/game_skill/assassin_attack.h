#pragma once

namespace sdlms {

struct GameCharacter;

// 4100002 Critical Recovery: critical hits can recover HP/MP with cooldown.
void ApplyCriticalRecovery();

// 4101000 Claw Booster：当前武器仍是爪时把 Booster 的 x 计入攻速；
// 切到非爪武器后 maplegd _get_booster_bonus 不再生效，返回原始攻速。
int ClawBoosterAttackSpeed(const GameCharacter& g_character);

}  // namespace sdlms
