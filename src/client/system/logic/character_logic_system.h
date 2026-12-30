#pragma once

#include "src/client/game/game_character.h"
#include "src/client/game/game_input.h"
#include "src/client/game/game_mob.h"
#include "src/client/game/game_reactor.h"
#include "src/common/flatbuffers/client.h"

#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <flat_map>
#include <flat_set>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

struct CheckMobs {
  struct Mobs {
    GameMob mob;
    float x;
    float y;
    std::vector<int64_t> hits;
    uint64_t delay = 0;
    // true 表示 hits 是最终伤害（例如金钱炸弹），不再乘技能百分比。
    bool raw_damage = false;
    // >0 表示技能已经算好的"基础伤害"：CreateAttackPayload 会把它交给
    // CharacterStatGameInstance::RollPrecomputedMagicDamage（魔防 → 等级差 →
    // 暴击），不用 hits 里的百分比。2301001 Heal 对不死怪的伤害走这条
    //（maplegd DamageFormulas.roll_heal）。
    double base_damage = 0.0;
    // >=0 表示使用法师技能 mastery 计算伤害浮动。
    int magic_mastery = -1;
    // MeowDB 特殊动作覆盖（Lucky Seven 强制 W=3.0、m=0.5）；<0 用默认。
    float weapon_mult = -1.0f;
    float mastery_override = -1.0f;
    // maplegd roll_attack 的 target_index：Iron Arrow 的 0.8^i 衰减乘在
    // 暴击之后、最终取整之前。
    float damage_mult = 1.0f;
    // maplegd ALWAYS_CRITICAL_SKILLS：这一击必定暴击（3001003 Power Knockback）。
    bool force_critical = false;
    // 选中的第几个目标（包含未命中的目标，Iron Arrow 用来决定箭矢落点）。
    int target_order = -1;
  };
  std::vector<Mobs> data;
  std::vector<Mobs> miss;
  // band-line 射击里最后一只被地形挡住的候选的命中点（maplegd miss_end）。
  std::optional<SDL_FPoint> block_end;
  // 本次攻击的元素：u'F' 火 / u'I' 冰 / u'L' 雷 / u'S' 毒 / u'P' 圣；
  // 0 表示无属性（由蓄力增益或具体技能设置）。element2 用于双属性技能
  //（2111003 火+毒、2211003 冰+雷），两者取平均倍率（maplegd 双元素规则）。
  char16_t element = 0;
  char16_t element2 = 0;
};

struct CheckReactors {
  struct Reactors {
    GameReactor r;
    float x;
    float y;
  };
  std::vector<Reactors> data;
};

class CharacterLogicSystem {
 private:
  static CheckReactors RunReactorCheck(GameCharacter& g, SDL_FRect g_r);

  static void RunClimbAction(GameCharacter& g_character);
  // 绳/梯上的施法姿势：ladder2 / rope2（maplegd player_combat._try_buff）。
  static void RunClimbCastAction(GameCharacter& g_character);
  static bool IsClimbCastAction(const std::u16string& action);
  // 技能被拒绝时的聊天栏提示（对齐 maplegd player_combat._show_notice 的共用
  // 节流 ShowStringPoolNoticeThrottled_q）：同一句话 1 秒内只提示一次，换一句
  // 立刻显示。绳/梯（ROPE_MESSAGE）与武器表（SP 2947 / 2946）都走这里。
  static void ShowSkillNotice(const std::u16string& text);
  // 绳/梯上按了不能用的技能（对齐 maplegd player_combat.ROPE_MESSAGE）。
  static void ShowRopeSkillNotice();
  // maplegd player_combat._fits_skill_weapon（skills.md 5.5）：技能根节点的
  // weapon 表为空 = 任何武器都能用（空手也放行）；否则当前武器类型必须在表
  // 里。不匹配时给提示并返回 false（空手 / 拿错武器两种文案）。
  static bool WeaponFitsSkill(const GameCharacter& g_character,
                              const std::u16string& id);
  static bool RunFlip(GameCharacter& g_character);
  static void RunPick(GameCharacter& g_character);
  static bool RunWalk(GameCharacter& g_character);
  // hard_landing 非空时回报本次落地是否实际触发了坠落伤害并接管了动作。
  static bool RunFall(GameCharacter& g_character, bool* hard_landing = nullptr);
  static bool RunJump(GameCharacter& g_character);
  static bool RunProne(GameCharacter& g_character);
  static bool RunClimb(GameCharacter& g_character);
  static bool RunClimbing(GameCharacter& g_character);
  static bool RunSitting(GameCharacter& g_character);

  static bool RunAttack(GameCharacter& g_character);

  static bool RunSkill(GameCharacter& g_character);
  static bool RunPortal(GameCharacter& g_character);
  static bool RunSwim(GameCharacter& g_character);
  static bool RunFly(GameCharacter& g_character);
  static bool RunSeat(GameCharacter& g_character);
  static bool RunFace(GameCharacter& g_character);
  static void RunTomb(GameCharacter& g_character);
  // maplegd FaceExpression.HIT：受击表情持续到本次无敌窗口结束（不是表情动画
  // 四秒的默认播放时长）。同表情再次受击也必须从第一帧重播并重算截止时间。
  static void ShowHitFace(GameCharacter& g_character, uint64_t duration_ms);

  static void RunItem(GameCharacter& g_character);
  static void RunRecovery(GameCharacter& g_character);
  // 怪物/技能施加的持续伤害（中毒每 1s、灼烧每 2s）。
  static void RunDebuffDamage();
  static inline uint64_t self_poison_next_ = 0;
  static inline uint64_t self_burn_next_ = 0;

  static void RunStateMachine();
  static void RunColor();
  enum class PosType {
    kLand,
    kSwim,
    kFly,
  };
  static PosType LoadPosType(GameCharacter& g_character);

  static void RunOthersStateMachine();
  static void RunOthersMv();
  static void RunOthers();
  static void RunNetworkSync();
  // 每帧调用：累计未发送位移的耗时，按约 33ms 节流；内部处理换图、换角色
  // 和死亡时的发送基线重置。
  static void RunNetworkSyncPos();
  static void RunNetworkSyncFace();
  static void RunNetworkSyncSelf();
  static void RunNetworkSyncHp();
  static void RunNetworkSyncMaxHp();
  static void RunNetworkSyncState();

  static void RunAnimateChair(GameCharacter& g_character);

 public:
  // 墓碑（Effect/Tomb.img；maplegd Tombstone.drop）：按 find_landing 的三级搜索
  // 定落点；`landed` = 进来就已经躺好（远程玩家进场时已经是死的）。
  // 落点在地图外（搜不到地面）时返回 nullopt —— 不显示墓碑。
  static std::optional<GameTomb> MakeTomb(float x, float y, bool landed);

  // 进入新场景后调用：重建移动起点，并重新同步脸部状态。
  // 同一张地图、同一个角色重新登录也必须走这里，所以不能只比较 map_id/id。
  static void ResetNetworkSyncState();
  // 收到服务端对 ClientCharacter 的回执（ServerCharacterAck）后停止补发。
  // request_id 不匹配的迟到回执直接忽略。
  static void HandleCharacterSyncAck(uint32_t map_id, uint64_t request_id);
  // 收到服务端对 ClientCharacterDie 的回执（ServerCharacterDieAck）后停止补发。
  static void HandleCharacterDieAck(uint32_t map_id, uint64_t request_id);
  // 切角色/回登录页：丢弃还没确认的 ClientCharacter 请求和补发状态。
  static void ClearCharacterSync();

  // 脸部 idle/blink 动画（095 立绘也会眨眼）。
  static void RunFaceAnimate(GameCharacter& g_character);
  // 让外部（如商城的试穿小人）也能推进脸部表情动画。
  static void FaceAnimate(GameCharacter& g_character) {
    RunFaceAnimate(g_character);
  }

  // 095 CAvatar::SetAlertMode：攻击/技能/受击后 5 秒的 alert 状态
  //（maplegd 对应 player_combat._play_swing 里的 controller.start_alert()）。
  static bool IsAlert();
  // Teleport 的 500ms 间隔（所有 Teleport 共用；maplegd PlayerMobility
  // 原为 120ms lockout，这里按需求改为 500ms）。
  static bool IsTeleportLocked();
  static void StartTeleportLockout();
  // ---- maplegd player_combat 的施法门禁 ----
  // 移动技能（Teleport / Rush）：maplegd SkillData.is_movement_skill
  //（MOVE_SKILL_IDS + processtype 8/9/12），只用于地图限制判断。
  static bool IsMovementSkill(const std::u16string& id);
  // buff 类技能：level 节点有 time（持续秒数）且没有任何攻击类 processtype
  //（maplegd TemporaryStats.is_buff_skill）。这类技能不走 200ms 请求间隔和
  // "一次性动作播放中"两条门禁，改用 500ms 的 buff 请求间隔。
  static bool IsBuffSkill(const std::u16string& id);
  // 地图技能限制（maplegd passes_field_gate）：fieldLimit bit1 挡移动技能、
  // bit28 只许移动技能、地图 info/noSkill 黑名单。不通过时在聊天栏给一行提示。
  static bool PassesFieldSkillGate(const std::u16string& id);
  // 一次性动作（攻击 / 技能 / 施法姿势）还在播（maplegd avatar.is_playing_once）。
  static bool IsOneTimeActionPlaying(GameCharacter& g_character);
  // 三条提示（maplegd FIELD_SKILL_MESSAGE / ONLY_MOVE_SKILL_MESSAGE / NO_MP_MESSAGE）
  static void ShowMapSkillNotice();
  static void ShowOnlyMoveSkillNotice();
  static void ShowMpShortNotice();
  // 上一次"请求过"的时刻：普通攻击与非 buff 技能都写（maplegd _play_swing
  // 的 _last_request_ms），施法前比对 200ms（CanSendExclRequest）。
  static inline uint64_t self_skill_request_ = 0;
  // 上一次 buff 请求的时刻（maplegd _buff_request_until_ms，间隔 500ms）。
  static inline uint64_t self_buff_request_ = 0;
  static inline fbs::ClientCharacterStateT ccs_;
  static inline fbs::ClientCharacterPickT ccp_;
  static inline uint64_t ccp_time_ = 0;
  // 拾取请求的重发计数：回执没来就重发同一个请求号（服务端按 random_id +
  // request_id 去重，只补回执），超过 kPickRetryMax 次才放弃，避免按一次 Z
  // 就被一条丢包永久卡住。
  static inline int ccp_retry_ = 0;
  static inline fbs::ClientCharacterT cct_;
  // ClientCharacter 发出后 request_id != 0，cct_.payload 保留同一份待确认数据；
  // 每 kCharacterSyncRetryMs 重发，直到 ServerCharacterAck 或 30s 死线。
  static inline uint32_t cct_pending_map_id_ = 0;
  static inline uint64_t cct_retry_at_ = 0;
  static inline uint64_t cct_deadline_ = 0;
  // ClientCharacterDie 发出后 request_id != 0 表示正在等 ServerCharacterDieAck；
  // 每 200ms 原样重发同一份坐标和请求号，直到 ACK 或 30s 死线。
  static inline fbs::ClientCharacterDieT death_request_;
  static inline uint64_t death_retry_at_ = 0;
  static inline uint64_t death_deadline_ = 0;

  static bool RunHarvest(GameCharacter& g_character);  // or npc talk

  // Optional attacker_mob_index lets a mob hit trigger the equipped weapon's
  // reflect buff after the hit lands.
  static void RunBeingHit(float x, uint64_t num,
                          std::optional<uint32_t> attacker_mob_index =
                              std::nullopt);
  // maplegd player_hits.on_landed_hard / CVecCtrlUser 0x140A55500：
  // 落地时若已连续高速下落超过 44 个 update，按 update 数算伤并走统一的
  // 受击表现（受击表情、紫色伤害数字、闪灰、5 秒 alert、朝面向方向击退）。
  // 返回 true 表示实际受伤并接管了动作/速度，RunFall 的调用方应结束本次落地。
  static bool RunFallDamage(uint32_t fast_falling_updates);
  // max(1, 36 - 336 / (updates - 18))；仅对 updates > 44 调用。
  static uint32_t CalcFallDamage(uint32_t fast_falling_updates);
  // 本地角色回复 HP 的蓝色数字（对齐 maplegd user_effect_heal /
  // ServerPassives 的 Drain 与 Critical Recovery 反馈）。
  static void ShowHealNumber(int32_t amount);

  static void RunSitChair(GameCharacter& g_character, const std::u16string& id);
  static void RunUnsitChair(GameCharacter& g_character);

  // 骑宠（095 TamingMob / SetRidingVehicle）：
  // mount_id 是坐骑道具 id（0190xxxx），形态取 TamingMob_000.wz 的实际条目。
  static void RunMount(GameCharacter& g_character,
                       const std::u16string& mount_id);
  static void RunUnmount(GameCharacter& g_character);

  static bool RunSkill(GameCharacter& g_character, const std::u16string& id);

  static std::vector<uint64_t> RunBuffCheck(GameCharacter& g_character,
                                            SDL_FRect g_r);
  static CheckMobs RunAttackCheck(SDL_FPoint pos, SDL_FRect g_r, int num);
  static CheckMobs RunAttackCheck(GameCharacter& g_character, SDL_FRect g_r,
                                  int num);
  static CheckMobs RunAttackCheck(GameCharacter& g_character, SDL_FRect g_r);
  // maplegd DamageFormulas.roll_attack 的单行命中率（0~100）：含 eva、等级差、
  // AvoidDown 与 Darkness。逐条伤害线各 roll 一次（选怪阶段不再先判命中）。
  static uint32_t AttackHitChance(GameCharacter& g_character,
                                  const GameMob& mob);
  // maplegd shoot_skill 的 process 119 band-line 选怪：从 near_x 起按 20px
  // 分带，取最近的 count 个，返回命中/未命中目标。block_terrain 对应
  // shoot_skill 的地形遮挡；distance_delay 对应箭矢按距离 1.5ms/px 的延迟；
  // damage_falloff 对应 Iron Arrow 的 0.8^i 衰减（其它射击技能为 1.0）。
  static CheckMobs RunBandLineAttackCheck(GameCharacter& g_character,
                                          SDL_FPoint origin, int near_x,
                                          int far_x, int count,
                                          int32_t group,
                                          bool block_terrain = true,
                                          bool distance_delay = true,
                                          float damage_falloff = 1.0f);
  // maplegd CharacterAttack.shoot / cast 的 20px 分带选怪（find_in_bands
  // 0x141D81B00）：从 near_x 扫到 far_x，纵向半高 = 该带距角色的距离 /4
  // （SHOT_BAND_SLOPE），只取带序 + 生成序里的第一个怪（1 个目标）。
  static CheckMobs RunBandFirstAttackCheck(GameCharacter& g_character,
                                           SDL_FPoint origin, int near_x,
                                           int far_x);
  // maplegd shoot_skill 里没有 process 119 的技能（3201004 Iron Arrow）：
  // 20px 高的方框（near_x..far_x，origin.y ± SHOT_BOX_REACH）里离 origin
  // 最近的 count 个（_find_nearest 0x141D7F890）。后四个参数与 band-line
  // 同义；shot_ms_per_pixel 是飞行延迟的毫秒/像素（默认 1.5 = maplegd）。
  static CheckMobs RunShotBoxAttackCheck(GameCharacter& g_character,
                                         SDL_FPoint origin, int near_x,
                                         int far_x, int count,
                                         int32_t group = 0,
                                         bool block_terrain = false,
                                         bool distance_delay = false,
                                         float damage_falloff = 1.0f,
                                         float shot_ms_per_pixel = 1.5f);
  // maplegd WeaponAttack.get_shoot_range：弓 / 弩 300，爪 200，其它 0。
  static int LoadShootRange(const GameCharacter& g_character);
  static bool RunAnimate(GameCharacter& g_character);
  static void RunNetworkDieSync(GameCharacter& g_character);
  static void RunNetworkDieRetry();
  static bool RunAction(GameCharacter& g_character,
                        const std::u16string& action);
  static bool RunFaceAction(GameCharacter& g_character,
                            const std::u16string& action);
  // UI 立绘统一准备：默认 colormod（白）+ default 表情首帧，避免把地图上的
  // 无敌闪灰、受击表情和眨眼帧带进预览（maplegd 的 UI Avatar 是独立节点，
  // 天然不带这些状态）。
  static void ResetUiPreview(GameCharacter& g_character);
  static void RunDieAction(GameCharacter& g_character);
  static void RunStandAction(GameCharacter& g_character);
  static void RunWalkAction(GameCharacter& g_character);
  static bool RunAttackAction(GameCharacter& g_character, bool shoot,
                              bool force_stand = false);
  // 按 Skill.wz level/<lv>/action 播放技能动作（burster1/shoot1/...）；
  // 没有 action 字段时退回普通攻击动作。对齐 maplegd 的 skill.action。
  static bool RunSkillAction(GameCharacter& g_character,
                             const std::u16string& id, int lv, bool shoot);

  static void LoadSfx(GameCharacter& g_character);
  static float LoadAttackSpeed(GameCharacter& g_character);

  static std::u16string LoadMorphType(GameCharacter& g_character);
  static SDL_FRect LoadRect(GameCharacter& g_character);
  enum class ActionEnum {
    kStand,
    kAlert,
    kWalk,
    kProne,
    kJump,
    kClimb,
    kSit,
    kAttack,
    kSkill,
    kDead,
  };
  static ActionEnum LoadActionType(GameCharacter& g_character);
  static bool Run();
  // 进图/重连/切角色后的首次进入：把当前 HP/MAX_HP 以及椅子/坐骑等常驻状态
  // 重新上报服务端，补上新建 client 记录时缺失的 states。
  static void QueueFullStateSync();
  static inline std::flat_set<std::string> character_action_input_;
  static inline std::flat_set<std::string> character_skill_input_;
  static inline std::flat_set<std::string> character_face_input_;
  static inline std::flat_set<GameInput> character_item_input_;

  static inline int32_t self_fh_;  // foothold
  static inline bool self_swim_ = false;  // 095：当前是否在水中
  static inline std::optional<SDL_FPoint> self_seat_;  // 095：当前坐的地图座位
  static inline bool self_fly_ = false;  // 095：飞行状态（坐骑/飞行技能）
  static inline SDL_FPoint self_recovery_pos_ = {-1.0f, -1.0f};
  static inline int32_t self_lr_;  // ladderrope

  static inline float self_hforce_ = 0.0;
  static inline float self_vforce_ = 0.0;

  static inline float self_hspeed_ = 0.0;
  static inline float self_vspeed_ = 0.0;

  static inline uint64_t self_alert_cooldown_;
  static inline uint64_t self_ladderrope_cooldown_;
  static inline uint64_t self_foothold_cooldown_;
  static inline uint64_t self_sit_cooldown_;
  static inline uint64_t self_face_cooldown_;
  static inline uint64_t self_portal_cooldown_;
  static inline uint64_t self_flip_cooldown_;
  static inline uint64_t self_attack_cooldown_;
  static inline uint64_t self_recovery_time_;
  static inline uint64_t self_mp_recovery_time_;
  static inline uint64_t self_invincible_cooldown_;
  // 真正的受击命中无敌绝对时间（maplegd body_attack.timer_ms > 0）。
  // self_invincible_cooldown_ 同时被 Dark Sight / Rush / 换图淡入淡出复用，
  // 不能用来判断是否在受击无敌中（否则隐身或 Rush 下坠落永远不掉血）。
  // 回避无敌仍单独记在 self_miss_invincible_cooldown_（对应 timer_ms < 0）。
  static inline uint64_t self_hit_invincible_cooldown_ = 0;
  // 回避后的无敌窗口（maplegd BodyAttack：命中写正计时 +1500ms、回避写负计时
  // −1500ms；两者都不受"触碰伤害"检测，但只有命中会挡"怪物主动攻击"）。
  // 这里用绝对时间表示：只在 mob_logic_system 的触碰判定里被检查。
  static inline uint64_t self_miss_invincible_cooldown_;
  static inline uint64_t self_two_jump_cooldown_;
  // 跳跃键上一帧是否按住：二段跳必须"重新按一次"（095 的按键边沿语义）。
  static inline bool self_jump_input_down_ = false;

  static inline uint64_t self_climb_animate_cooldown_;  // 绳子放技能,动作时间

  static inline float self_fall_min_;
  static inline int32_t self_fall_fh_;
  // maplegd PlayerMovementController.fall_updates：只累计“更新开始时
  // vy >= 500”的下落时段。sdlMS 是可变的帧间隔，因此按 30ms 一个逻辑
  // update 累积（最后一个高速下落并落地的 update 也计入）。
  static inline uint64_t self_fall_fast_ms_ = 0;
  // 最近一次上报给服务端的 HP/MAX_HP（用于增量同步；进图时会被强制重置）。
  static inline int32_t self_hp_synced_ = 0;
  static inline int32_t self_max_hp_synced_ = 0;
};

}  // namespace sdlms
