#pragma once

#include <cstdint>

namespace sdlms {

class GameCharacter;

// Page 1201000/1201001：攻击后按 WZ prop 注册一次 1201006/1201007。
// [param fallback_skill_id]：触发攻击的动作没有 afterimage 框时（Rush 的
// rushO/rushT），到期判定改用该技能的 lt/rb 框；0 表示没有兜底。
void RegisterPageFinalAttack(GameCharacter& g_character, uint64_t attack_delay,
                             uint32_t fallback_skill_id = 0);

// 处理 Page 到期的 Final Attack。
void UpdatePageFinalAttack();

}  // namespace sdlms
