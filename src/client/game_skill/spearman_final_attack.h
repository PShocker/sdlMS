#pragma once

#include <cstdint>

namespace sdlms {

class GameCharacter;

// Spearman 1301000/1301001：攻击后按 WZ prop 注册一次 1301006/1301007。
// [param fallback_skill_id]：触发攻击的动作没有 afterimage 框时（Rush 的
// rushO/rushT），到期判定改用该技能的 lt/rb 框；0 表示没有兜底。
void RegisterSpearmanFinalAttack(GameCharacter& g_character,
                                 uint64_t attack_delay,
                                 uint32_t fallback_skill_id = 0);

// 处理 Spearman 到期的 Final Attack。
void UpdateSpearmanFinalAttack();

}  // namespace sdlms
