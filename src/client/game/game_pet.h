#pragma once

#include "src/client/game/game_chatballoon.h"
#include "src/client/game/game_effect.h"

#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

// 宠物移动轨迹的一段（与人物共用 MovePath 元素语义）：从 (x1,y1) 走到
// (x2,y2) 用时 time 毫秒，所在页 page；action/action_index/flip 是这一段
// 的角色状态（宠物的 ani_index 放在 action_index），vx/vy 是端点速度。
struct PetMoveSegment {
  float x1 = 0.0f;
  float y1 = 0.0f;
  float x2 = 0.0f;
  float y2 = 0.0f;
  uint32_t time = 0;
  uint8_t page = 0;
  bool flip = false;
  std::u16string action;
  uint32_t action_index = 0;
  float vx = 0.0f;
  float vy = 0.0f;
};

// 095 CPet：宠物跟在主人身边移动、播放动作动画，并捡取附近的掉落物。
struct GamePet {
  // 宠物道具 id（现金栏里的 8 位 id，如 u"05000000"）
  std::u16string id;
  std::u16string name;
  // 095 CPet::OnValidateStat：等级（上限 30）、饱食度（0~100，0 时不再
  // 捡取）、亲密度（上限 30000，等级按 HeavenMS ExpTable.pet 成长）
  uint8_t level = 1;
  uint8_t fullness = 100;
  int32_t closeness = 0;

  std::u16string action = u"stand0";
  uint32_t ani_index = 0;
  uint32_t ani_time = 0;
  // 一次性动作（jump 等）结束的时刻；0 表示循环动作
  uint64_t action_end = 0;

  SDL_FPoint pos = {0.0f, 0.0f};
  float hspeed = 0.0f;
  // 其他玩家的宠物：服务器转发的移动轨迹段队列（参考 CharacterOtherData 的
  // mvs）。远端不再在本地跑 RunFollow 的跟随物理，而是按主人客户端上报的
  // 轨迹段逐帧插值，保证各客户端看到同一条轨迹。
  std::vector<PetMoveSegment> mvs;
  // 本地宠物上次上报移动包的位姿（PetLogicSystem::RunNetworkSync 用）。
  SDL_FPoint sync_prev_pos = {0.0f, 0.0f};
  uint8_t sync_prev_page = 0;
  bool sync_prev_flip = false;
  std::u16string sync_prev_action;
  bool sync_prev_valid = false;
  // 本地宠物上报移动包的累计/批量状态（和 CharacterLogicSystem::
  // RunNetworkSyncPos 同一套策略）。
  int32_t sync_pending_ms = 0;
  uint64_t sync_last_seen_ms = 0;
  float sync_prev_vx = 0.0f;
  float sync_prev_vy = 0.0f;
  uint32_t sync_prev_action_index = 0;
  std::vector<PetMoveSegment> sync_outbox;
  uint64_t sync_outbox_first_ms = 0;
  uint64_t sync_path_seq = 0;
  uint64_t sync_last_keyframe_ms = 0;
  // 远端宠物回放时钟（与 CharacterOtherData 的移动回放一致）。
  double move_elapsed_ms = 0.0;
  double move_wait_ms = 0.0;
  bool move_started = false;
  float move_vx = 0.0f;
  float move_vy = 0.0f;
  uint64_t last_move_seq = 0;
  // 095 CVecCtrlPet：是否处于「追主人」状态。用滞回（80 起 / 40 停）避免
  // 在阈值附近来回切 move/stand 造成抽搐。
  bool following = false;
  // 追主人时起跳的冷却，避免主人在够不到的高台上时宠物一直原地弹跳。
  uint64_t next_jump = 0;
  float vspeed = 0.0f;
  float hforce = 0.0f;
  int32_t fh = 0;
  uint8_t page = 0;
  // true 表示朝右（与 NPC/Mob 的 flip 语义一致：贴图水平翻转）
  bool flip = true;
  bool fall = false;
  // 095 HangOnBack：主人爬绳子/梯子时宠物挂在背上，不走地面物理。
  bool hang_back = false;

  // 095 CPet::DoAction -> CChatBalloon::MakeBalloon：宠物说话/回应命令的气泡。
  std::optional<GameChatballoon> chatballoon;

  // 宠物装备道具 id（05010000~；0=无）。主人穿戴/脱下时随宠物消息同步，
  // 远端渲染装备层与能力位判定都从这里取（不走角色帧）。
  uint32_t equip_id = 0;

  // 宠物技能位（maplegd Pets.SKILL_*，见 PetGameInstance::PetSkillFlag）。
  // 模板 info 给默认位，宠物技能道具（Cash/0519.img）叠加；捡取范围、
  // 捡金币/道具、HP/MP 药剂袋都按它判定。
  uint32_t skill = 0;

  // 095 CPet::ShowEffect：地图特效（如跟丢拉回时旧位置的
  // Effect/PetEff.img/<id>/warp）。
  std::vector<GameEffect> effect;

  // Auto Move（技能位 0x4，maplegd PetClient._pick_drop_target）：宠物主动走过去
  // 捡的目标 x 坐标；NaN = 没有目标，按正常跟随处理。
  float drop_x = std::numeric_limits<float>::quiet_NaN();

  // 宠物栏位，捡取请求里回传给服务器
  int8_t index = 0;
  uint64_t next_pick = 0;
  uint64_t next_idle = 0;
  // 095 CPet::m_tStand / m_bRandomAction：主人静止累计时长（毫秒）与本轮
  // 5 秒窗口是否已经掷过随机动作。
  uint32_t t_stand = 0;
  bool random_action_done = false;
  // 饿了之后先站 1 秒再转 hungry：站立等待的截止时刻（0 = 还没计时）。
  uint64_t hungry_stand_until = 0;
  // 095 CPet::Update 用 GetPos/GetPosPrev 判断主人是否移动过。
  float owner_prev_x = 0.0f;
  float owner_prev_y = 0.0f;
  bool owner_prev_valid = false;
};

}  // namespace sdlms
