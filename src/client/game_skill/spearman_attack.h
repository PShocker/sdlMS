#pragma once

namespace sdlms {

struct GameCharacter;

// 1301002 Spear Booster / 1301003 Polearm Booster：maplegd player_combat
// _get_booster_bonus 每次攻击都按 booster.fits_weapon(weapon_type) 判一次 ——
// 换到不匹配的武器后加成不再生效，换回来又恢复。这里复刻同一口径：
// 当前武器已不匹配时返回施法前的攻速，匹配时返回 `attack_speed`。
int SpearmanBoosterAttackSpeed(const GameCharacter& g_character);

}  // namespace sdlms
