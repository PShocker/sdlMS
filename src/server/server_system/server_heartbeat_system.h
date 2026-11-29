#pragma once

#include <cstdint>

namespace sdlms {

class ServerHeartbeatSystem {
 public:
  static bool RunClientHeartbeat();
  static bool RunServerHeartbeat();  // server only

  // 只要刷新“这个连接还活着”，不回心跳包。
  static void TouchClient(uint64_t client_id);
  // 收到真正的心跳包：刷新 + 回一个 ServerHeartbeat。
  static void ReceiveClientHeartbeat(uint64_t client_id);
  static void ReceiveServerHeartbeat();
};

}  // namespace sdlms
