#pragma once

#include "src/common/flatbuffers/client.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/flatbuffers/server.h"
#include "src/server/server/server_mob.h"
#include "src/server/server/server_scene.h"

#include <wz/Node.h>

#include <cstdint>
#include <string>
#include <vector>

namespace sdlms {

class ServerMobInstance {
 public:
  struct MobDrop {
    std::u16string id;
    int min_quantity;
    int max_quantity;
    float rate;
  };
  static std::vector<MobDrop> LoadMobDrops(const std::u16string& mob_id);

  static std::vector<fbs::DropT> CreateMobDts(const std::u16string& mob_id,
                                              float x, float y, int page,
                                              uint64_t owner);
  // 4201002 Steal：maplegd ServerField._drop_stolen —— 从怪物掉落表里
  // 按 chance 加权挑一件（不带金币、数量 1），任务/only 过滤同普通掉落。
  static std::vector<fbs::DropT> CreateStolenDrop(const std::u16string& mob_id,
                                                  float x, float y, int page,
                                                  uint64_t owner);

  static void LoadDefaultMob(const std::u16string id, ServerMob& mob);
  static void LoadMob(ServerSceneState& scene);

  // ---- Mob.wz 数据查询（带缓存） ----
  // 怪物模板本身（不跟 info/link）：info 属性、info/skill、info/attack 用它。
  static wz::Node* LoadMobNode(const std::u16string& mob_id);
  // 动作/动画层（沿 info/link 链）：动作是否存在、时长、半宽、攻击帧用它。
  static wz::Node* LoadMobActionNode(const std::u16string& mob_id);
  static int32_t LoadMobInfoInt(const std::u16string& mob_id,
                                const char16_t* key, int32_t def);
  static bool HasMobAction(const std::u16string& mob_id,
                           const std::u16string& action);
  // 动作缺失时的回退：stand -> fly（与 v95 CMob::GetFineAction 一致）
  static std::u16string LoadFineAction(const std::u16string& mob_id,
                                       const std::u16string& action);
  // 动作总时长 = 各帧 delay 之和（zigzag 动作为往返序列的总和）
  static uint64_t LoadActionDelay(const std::u16string& mob_id,
                                  const std::u16string& action);
  // 渲染半宽（v95 CMob::GetHalfWidth：动作第二帧画布宽度的一半）
  static float LoadMobHalfWidth(const std::u16string& mob_id);
  static const std::vector<MobAttack>& LoadMobAttacks(
      const std::u16string& mob_id);
  // Mob.wz/<id>.img/info/skill/<n>（v95 LoadSkillInfo）
  static const std::vector<MobSkillRef>& LoadMobSkills(
      const std::u16string& mob_id);
  // Skill/MobSkill.img/<id>/level/<slv>（v95 LoadMobSkillLevelData）
  static MobSkillLevel LoadMobSkillLevel(int32_t skill_id, int32_t slv);
  // 该技能等级是否带 effect 特效帧（决定要不要下发 ServerMobEffect）
  static bool HasMobSkillEffect(int32_t skill_id, int32_t slv);

  static void HandleCreateMob(fbs::ClientCreateMobT& r);
  static void HandleSCreateMob(fbs::ServerCreateMobT& r);

  static void HanleServerMob(const std::unique_ptr<fbs::MobT>& m);

  static void HandleSAttack(uint64_t client_id, fbs::AttackT& at);

  static void HandleAttack(uint64_t client_id, fbs::ClientMobAttackT& r);
  static void HandleServerAttack(fbs::ServerMobAttackT& r);

  static void HandleServerMv(const fbs::ServerMobMvT& m);
  static void HandleServerFlip(const fbs::ServerMobFlipT& m);
  static void HandleServerAction(const fbs::ServerMobActionT& m);
  static void HandleServerState(const fbs::ServerMobStateT& m);
  static void HandleServerDie(const fbs::ServerMobDieT& m);
  static void HandleServerDrop(const fbs::ServerMobDropT& m);
  // 带版本号的可靠怪物生命周期通知（死亡/复活）。
  static void HandleServerMobLifeState(const fbs::ServerMobLifeStateT& m);
  static void HandleServerAttackPlayer(const fbs::ServerMobAttackPlayerT& m);
  // 怪打怪（迷惑互殴）：服务端已结算伤害，客户端只画数字
  static void HandleServerHitMob(const fbs::ServerMobHitMobT& m);
  // 怪物特效（sEffect / sHit / areaWarning / MobSkill effect）
  static void HandleServerEffect(const fbs::ServerMobEffectT& m);
  static void HandleServerEvent(const fbs::ServerMobEventT& m);

  static void HandleDebuff(uint64_t client_id, fbs::ClientMobDebuffT& r);
  static void HandleSDebuff(fbs::ServerMobDebuffT& r);
  // 处理攻击 delay 之后才生效的 debuff。
  static void RunPendingDebuffs();
  // 怪物死亡时丢弃尚未生效的 debuff。
  static void ClearPendingDebuffs(uint32_t map_id, uint32_t mob_index);
};

}  // namespace sdlms
