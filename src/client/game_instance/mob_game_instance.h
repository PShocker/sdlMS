#pragma once

#include "src/client/game/game_mob.h"
#include "src/client/game/game_mob_effect.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/flatbuffers/server.h"

#include <SDL3/SDL_rect.h>
#include <wz/Node.h>

#include <cstdint>
#include <flat_map>
#include <flat_set>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

struct MobServerData {
  GameMob mob;
  std::vector<fbs::MovementT> mvs;
  // 当前队首移动段已经播出的毫秒数。必须跨帧保留：以前每帧都用
  // delta_time_/mv.time + 当前位置投影重新算进度，段播完时多出来的时间
  // 会被丢掉，客户端播放速度比服务端慢，mvs 队列越积越长；受击清队列
  // 时就会表现为怪物瞬移。
  uint32_t mv_elapsed_ms = 0;
  // 受击清空旧移动段后，下一段服务端位移要从当前画面位置起步（保持
  // 画面连续），而不是瞬间跳到服务端算出的 x1。
  bool rebase_mv = false;
  // 服务端已经切到 stand，但客户端还有移动段没播完：先挂起 stand，
  // 等 mvs 清空后再切回，避免 stand 姿态下还继续滑步。
  bool stand_pending = false;
};

class MobGameInstance {
 public:
  static std::u16string LoadMobName(const std::u16string& id);
  static wz::Node* LoadMobInfo(const std::u16string& id);
  static wz::Node* LoadLinkMobNode(const std::u16string& id);

  static void Load(uint32_t map_id);

  // ---- 怪物特效（v95 sEffect / sHit / sBall / areaWarning / MobSkill effect）----
  // 服务端下发 ServerMobEffect 后 AddEffect，每帧 RunEffect 推进，MobRenderSystem 按怪物绘制。
  static inline std::vector<GameMobEffect> effect_;
  static void AddEffect(uint32_t mob_index, uint8_t kind,
                        const std::u16string& path, float x, float y, float x2,
                        float y2, uint64_t move_ms, bool flip, uint64_t delay);
  static void RunEffect();
  static wz::Node* LoadEffectFrameNode(const GameMobEffect& effect,
                                       uint32_t index);
  static uint32_t LoadEffectFrameDelay(wz::Node* frame);

  static inline std::flat_map<int32_t, MobServerData> data_;
};

}  // namespace sdlms
