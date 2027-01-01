#pragma once

#include "src/client/game/game_foothold.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/flatbuffers/server.h"
#include "src/server/server/server_mob.h"

#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <flat_map>
#include <string>
#include <vector>

namespace sdlms {

class ServerMobSystem {
 private:
  static inline uint32_t map_id_ = 0;
  static inline uint32_t delta_time_ = 0;
  // 当前场景的 MBR（Run() 切换场景时设一次，省得每帧每怪再查 LoadMrBorder）。
  static inline SDL_FRect map_border_{};
  // 指向当前场景的 foothold 表（Run() 里换成 sc.fhs）：不再每 tick 复制整张图。
  static inline const std::flat_map<int32_t, GameFoothold>* g_fhs_ = nullptr;
  // 飞行怪巡游用的 foothold 组表（每张图建一次）：maplegd PhysicalSpace 的
  // group_order（WZ 存储序）、组 x 范围和组内 foothold 的缓存，避免每次
  // 重新选组都全表扫描 g_fhs_ 并分配。
  struct FlyGroupInfo {
    int32_t group = 0;
    int32_t min_x = 0;
    int32_t max_x = 0;
    std::vector<int32_t> foothold_ids;
  };
  static inline std::flat_map<uint32_t, std::vector<FlyGroupInfo>> g_fly_groups_;
  static void EnsureFlyGroups(uint32_t map_id,
                              const std::vector<int32_t>& group_order);
  static inline fbs::ServerMobEventT events_;
  // 当前正在处理的场景怪物表（迷惑怪互殴 / 技能召唤需要访问其他怪）
  static inline std::flat_map<uint32_t, ServerMob>* mobs_ = nullptr;

  // 技能召唤：不能在遍历 scene.mobs 时插入，延迟到本帧末尾处理
  struct PendingSummon {
    uint32_t map_id = 0;
    float x = 0;
    float y = 0;
    uint8_t page = 0;
    int32_t fh = 0;
    std::vector<int32_t> mob_ids;
    // 出场方式（技能 level 的 summonEffect）：>= 0 → 客户端播
    // Effect/Summon.img/<值> 并延迟现身。-1 = 普通出场。
    int32_t appear_type = -1;
  };
  static inline std::vector<PendingSummon> pending_summons_;

  static void RunPendingSummons();

  static inline uint64_t next_life_version_ = 0;

  // 死亡/复活状态经 ServerReliableSystem 可靠下发（按收件人重传直到回 ACK）。
  static void QueueMobLifeState(fbs::ServerMobLifeStateT state);

  // 周期权威位姿快照：丢包时靠它把怪物拉回服务端的位置/动作/朝向。
  // 按地图记下一次该发的时刻（一张图发过不该把别的地图一起跳过）。
  static inline std::flat_map<uint32_t, uint64_t> next_keyframe_ms_;
  static void RunSendSnapshot(ServerMob& mob);

  // ---- 动作 ----
  static std::u16string LoadDefaultAction(const ServerMob& mob);
  static void RunSetAction(ServerMob& mob, const std::u16string& action);
  static void RunMoveAction(ServerMob& mob);

  // ---- 决策 ----
  static bool CanAttack(const ServerMob& mob);
  static void RunTarget(ServerMob& mob);
  static void RunInput(ServerMob& mob);
  static bool RunTryAttack(ServerMob& mob);
  static SDL_FRect LoadTargetRect(uint64_t client_id);
  static bool RunAttackRange(const ServerMob& mob, const MobAttack& attack,
                             const SDL_FRect& target);
  static void RunAttackHit(ServerMob& mob);

  // ---- 攻击结算（v95 DoAttack / ProcessAttack） ----
  // 把"怪物攻击玩家"的事件打包下发（伤害数值由客户端结算）
  static void RunSendMobDamage(ServerMob& mob, uint64_t client_id,
                               const MobAttack& attack);
  // 区域攻击：逐格 foothold 检测 + 2500ms 冷却 + 不重复随机抽 attackCount 格
  static bool RunAreaCandidate(const ServerMob& mob, const MobAttack& attack,
                               const SDL_FRect& target, uint32_t* mask);
  static bool LoadFootholdY(float x, float top, float bottom, float* y);
  // 区域攻击：按位掩码生成每块区域的攻击条目（各自带随机延迟）
  static void RunAreaEntries(ServerMob& mob, const MobAttack& attack,
                             int32_t attack_index, uint32_t mask);
  // 每帧处理到期的区域攻击条目
  static void RunAttackTimers(ServerMob& mob);
  // 子弹攻击（v95 MobBullet）：生成子弹 + 逐帧点判定
  static void RunBulletEntries(ServerMob& mob, const MobAttack& attack,
                               int32_t attack_index, const SDL_FRect& target);
  static void RunUpdateBullets(ServerMob& mob);

  // ---- 怪物技能（v95 TryDoingSkill + MobSkill.img）----
  static bool RunTrySkill(ServerMob& mob);
  static void RunSkillHit(ServerMob& mob);
  // 114 治疗：范围内怪物按 x + rand(0..y) 回血（上限 maxHP），蓝色数字。
  static void RunSkillHeal(ServerMob& mob, const MobSkillLevel& level);
  // 140 武器免疫（PImmune）：期间物理伤害固定为 1，并广播给客户端。
  static void RunSkillPImmune(ServerMob& mob, const MobSkillLevel& level,
                              uint8_t skill_lv);
  // 广播怪物自身增益（ServerMobState BUFF_SKILL）：time 是剩余持续时间（毫秒），
  // src_skill/src_lv 供客户端读取 MobSkill/<id>.img/level/<lv>/mob 头顶图标。
  static void RunSendMobBuff(ServerMob& mob, uint32_t skill_id,
                             uint8_t skill_lv, uint64_t duration_ms);


  // ---- 迷惑（v95 Dazzle）：怪打怪 ----
  // 怪物身体矩形（近似：半宽来自 wz 画布，高 = 2×半宽）
  static SDL_FRect LoadMobRect(const ServerMob& mob);
  // 服务端权威的怪打怪伤害（v95 CalcDamage::PDamage(MobStat*, MobStat*)）
  static int64_t MobVsMobDamage(const ServerMob& attacker,
                                const ServerMob& victim, bool magic);
  // 被迷惑的怪每 2000ms 与"未被迷惑的怪"做一次身体撞击
  static void RunDazzleBodyAttack(ServerMob& mob);
  // 迷惑怪的追击目标改为最近的怪（v95 TryFirstAttack 的迷惑分支）
  static void RunDazzleTarget(ServerMob& mob);
  // 取 target_mob（迷惑目标 / 被迷惑怪撞到后的反击目标）的当前位置。
  static bool LoadMobTargetPos(const ServerMob& mob, SDL_FPoint* out);
  static void RunSendHitMob(ServerMob& mob, const ServerMob& victim,
                            int64_t damage, uint8_t color = 0);

  // 下发怪物特效（v95 sEffect / sHit / areaWarning / MobSkill effect）
  // kind 0 = Mob.wz，1 = Skill.wz；x/y 是世界坐标
  static void RunSendEffect(ServerMob& mob, uint8_t kind,
                            const std::u16string& path, float x, float y,
                            bool flip, uint64_t delay);
  // 自爆：模板 info/selfDestruction 非 0 时，攻击框与玩家相交即爆炸
  static void RunTrySelfDestruction(ServerMob& mob);
  // bSpecialAttack 的蓄力就绪（v95 CP_MobChargeCount → m_bAttackReady）
  static void RunSetAttackReady(ServerMob& mob, bool ready);
  // 给玩家挂状态（v95 怪物技能的元素效果）：广播 ServerCharacterState(DEBUFF)。
  // src_skill/src_lv 是来源怪物技能（120~126），客户端据此播头顶 affected 特效。
  static void RunSendPlayerDebuff(uint64_t client_id,
                                  GameDebuff::DebuffType type, int64_t val,
                                  uint64_t duration_ms, uint32_t src_skill = 0,
                                  uint8_t src_lv = 0);

  // ---- 护送（moveAbility 6）----
  // 没有路线时返回 false（v95：没有路径不巡游，原地不动）
  static bool RunEscort(ServerMob& mob);

  // ---- 爬梯 / 绳（v95 rope 动作）----
  static bool RunTryRope(ServerMob& mob);
  static void RunRope(ServerMob& mob);

  // ---- 物理 ----
  static void RunWalk(ServerMob& mob);
  static bool RunFall(ServerMob& mob);
  static void RunFly(ServerMob& mob);
  static void RunFlyerThink(ServerMob& mob);
  static void RunTryJump(ServerMob& mob);
  static void RunPhysics(ServerMob& mob);
  // 物理更新本体；RunPhysics 在它之后统一把位置夹进地图 border。
  static void RunPhysicsInternal(ServerMob& mob);
  static void ClampMobToMapBorder(ServerMob& mob);

  // ---- 被打断位移：v95 CVecCtrlMob::UpdateActiveInterrupted ----
  static void RunInterruptStart(ServerMob& mob, int32_t type, float end_x,
                                float end_y, uint32_t t_elapse);
  static void RunInterruptStep(ServerMob& mob, uint32_t t_elapse);
  static void RunInterruptGround(ServerMob& mob, uint32_t t_elapse);
  static void RunInterruptFlight(ServerMob& mob, uint32_t t_elapse);
  // 飞行怪的 MBR 夹取（maplegd _keep_flyer_inside 的 right-1 / bottom-1）。
  static void ClampFlyerToMapBorder(ServerMob& mob, const SDL_FRect& border);

  // ---- 受击 / 死亡 ----
  static bool RunHitting(ServerMob& mob);
  static bool RunHitCheck(ServerMob& mob);
  // 随机播 hit1..hit3；模板一个受击动作都没有时返回 false。
  static bool RunHitAction(ServerMob& mob);
  static void RunDot(ServerMob& mob);
  static void RunDie(ServerMob& mob, uint64_t client_id);
  // 095 distributeExperience：把经验分成填进 ServerMobDie（随事件广播）。
  static void DistributeMobExp(ServerMob& mob, fbs::ServerMobDieT& smd);

  // ---- 同步 ----
  // RunStateMachine 开头记下的上一帧字段（只用于比较发事件）。以前直接
  // `ServerMob o_mob = mob;` 整份拷贝（1096 字节 + 容器），这里只留用到的 5 个。
  struct MobNetSnapshot {
    SDL_FPoint pos{};
    bool flip = false;
    std::u16string action;
    int64_t hp = 0;
    uint64_t life_version = 0;
  };
  static void RunNetworkSyncPos(ServerMob& mob, const MobNetSnapshot& o_mob);
  static void RunNetworkSyncFlip(ServerMob& mob, const MobNetSnapshot& o_mob,
                                 bool force = false);
  static void RunNetworkSyncAction(ServerMob& mob,
                                  const MobNetSnapshot& o_mob);
  static void RunNetworkSyncHp(ServerMob& mob, const MobNetSnapshot& o_mob);
  static void RunNetworkSync(ServerMob& mob, const MobNetSnapshot& o_mob);
  static void RunSend();

  static void RunStateMachine(ServerMob& mob);

 public:
  // 给护送怪设置一条往返路线（本工程由服务端生成，v95 由服务器 0x130 下发）
  static void RunSetEscortPath(ServerMob& mob, float x1, float x2, float y,
                               uint64_t stop_ms = 0);
  // 只下发一次伤害事件（技能/怪打怪共用）
  static void RunSendDamageValue(ServerMob& mob, uint64_t client_id,
                                 int64_t damage, float x, float y);

  // 按 v95 的 nMoveType 档位把怪物推向 (end_x, end_y)，技能推/拉可复用。
  // type 取值与初速/阻力/停止档位的对应关系见 RunInterruptStart。
  static void RunInterrupt(ServerMob& mob, int32_t type, float end_x,
                           float end_y);
  static void RunInterruptDistance(ServerMob& mob, float distance, bool left,
                                   float speed_scale = 1.0f);

  static bool Run();
};

}  // namespace sdlms
