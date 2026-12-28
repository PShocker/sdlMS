#pragma once

#include "src/client/game/game_character.h"

#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace fbs {
struct ServerSceneChunkT;
struct ServerSceneT;
}  // namespace fbs

namespace sdlms {

class SceneSystemInstance {
 public:
  static inline uint32_t map_id_;
  static inline uint32_t prepare_map_id_;
  static inline std::optional<SDL_FPoint> prepare_pos_;
  // 选角登录后第一次进图要做的登录专属检查（宠物寿命）：
  // CharacterChooseUiSystem::EventButtonSelect 置位，Enter() 消费一次。
  static inline bool login_pet_expire_check_ = false;
  static void Enter(uint32_t map_id);
  static void EnterFade();
  static void EnterPrepare(uint32_t map_id, const std::u16string& pn, int i);
  static void EnterQuit();
  static void QuitPrepare();
  static void EnterCashShop();
  static void CashShopPrepare();
  // 从现金商店返回地图：发 ClientScene{fade=false} 触发正常地图重进握手，
  // 把客户端重新登记进服务端场景（怪物/其它玩家恢复），并回到指定位置。
  static void EnterCashShopReturn(uint32_t map_id, SDL_FPoint pos);
  // 服务端回包/可靠快照都从这里进入客户端状态机（含请求去重）。
  static void HandleServerScene(const fbs::ServerSceneT& r);
  // 收到服务端切出的 ServerScene 数据报：重组、校验、应用并回 ACK。
  static void HandleSceneChunk(const fbs::ServerSceneChunkT& c);
  // 每个客户端帧都跑（不随 FadeSystem 替换逻辑/渲染系统而停）：重发握手、
  // 超时退出黑色加载页。返回 false 仅用于沿用 server_systems_ 的短路约定。
  static bool RunNetwork();
  // 退回登录页/离开游戏时清掉等待中的场景请求和未完成的重组。
  static void ResetSceneEntry();

  // 场景准备完成（地图数据加载完、角色已就位）时执行一次，然后自动清空。
  static inline std::function<void()> on_prepare_cb_;

 private:
  enum class EntryPhase : uint8_t {
    kIdle,
    kAwaitingFadeReply,
    kFading,
    kWaitingSnapshot,
  };

  static SDL_FPoint LoadPreparePos(const std::u16string& pn, uint8_t index);
  static void EnterPrepare();
  static bool RenderGame();
  static uint64_t NextSceneRequestId();
  static void BeginSceneEntryRequest();
  static void SendFadeFalse();
  static void SendFadeTrue();
  static void SendSceneAck(uint64_t transfer_id, uint64_t request_id,
                           const std::vector<uint8_t>& received);
  static void ClearSnapshotAssembly();
  static void ConfirmSnapshotApplied(uint32_t map_id, uint64_t request_id);
  static void AbortSceneEntry();

  static inline EntryPhase entry_phase_ = EntryPhase::kIdle;
  static inline uint64_t enter_request_id_ = 0;
  static inline uint64_t next_enter_request_id_ = 0;
  // 最近一次收到有效回包/新块的时间；看门狗据此判断是否还有进展。
  static inline uint64_t entry_progress_ms_ = 0;
  static inline uint64_t entry_last_send_ms_ = 0;
  // 当前正在重组的可靠快照。transfer_id 由服务端分配，request_id 对应本次
  // ClientScene 握手，迟到/旧请求的块按这两个字段丢弃。
  static inline uint64_t applying_transfer_id_ = 0;
  static inline uint64_t active_transfer_id_ = 0;
  static inline uint64_t active_transfer_request_id_ = 0;
  static inline uint32_t active_transfer_map_id_ = 0;
  static inline uint32_t active_transfer_chunk_count_ = 0;
  static inline uint32_t active_transfer_total_size_ = 0;
  static inline uint32_t active_transfer_received_count_ = 0;
  static inline std::vector<uint8_t> active_transfer_data_;
  static inline std::vector<uint8_t> active_transfer_received_;
  // 已成功应用的传输保留到下一次换图，用来给服务器重传的迟到块回 ACK。
  static inline uint64_t last_completed_transfer_id_ = 0;
  static inline uint64_t last_completed_request_id_ = 0;
  static inline uint32_t last_completed_chunk_count_ = 0;
};

}  // namespace sdlms
