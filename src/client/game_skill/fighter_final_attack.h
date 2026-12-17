#pragma once

#include <cstdint>

namespace sdlms {

class GameCharacter;

// 095 TryRegisterFinalAttack：攻击命中后按 WZ prop 注册一次 Final Attack。
// [param fallback_skill_id]：触发攻击的动作没有 afterimage 框时（Rush 的
// rushO/rushT），到期判定改用该技能的 lt/rb 框；0 表示没有兜底。
void RegisterFinalAttack(GameCharacter& g_character, uint64_t attack_delay,
                         uint32_t fallback_skill_id = 0);

// 处理到期的 Final Attack。
void UpdateFinalAttack();

}  // namespace sdlms
