#pragma once

namespace sdlms {

class SkillLogicSystem {
 public:
  static bool Run();
  // 只跑到期条目（ski_ 里 destroy 已过的 buff/skill）的 end()，不跑 frame
  // 回调和终结技/武器 proc。给商城用：商城的 logic_systems_ 不能挂整个 Run
  // —— frame 回调与终结技队列会对着已经被冻住的地图开火（人离场了，怪和
  // MobGameInstance 还在内存里）；但 buff 到期结算必须照跑，否则 end() 里
  // 的还原（booster 攻速、Chakra 冷却、变身等）要一直等到出商城。
  static bool RunBuffExpiry();
};

}  // namespace sdlms
