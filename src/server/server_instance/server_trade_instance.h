#pragma once

#include "src/common/flatbuffers/client.h"
#include "src/common/flatbuffers/server.h"

namespace sdlms {

class ServerTradeInstance {
 public:
  static void HandleClient(uint64_t client_id, fbs::ClientCharacterTradeT& r);
  static void HandleServer(uint64_t client_id, fbs::ServerCharacterTradeT& r);
  // 095 MiniRoom OnLeave：成员掉线即关房并通知对方，清理全局交易状态。
  static void HandleClientExit(uint64_t client_id);
  // 每帧：清理超时邀请 / 超时房间（UDP 丢包时不让 pair 永久占位）。
  static bool Run();
};

}  // namespace sdlms
