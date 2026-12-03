#pragma once

#include <cstdint>

#include "src/common/flatbuffers/client.h"

namespace sdlms {

// 好友请求转发：客户端只维护内存好友列表，服务端只做请求/结果的中转。
class ServerFriendInstance {
 public:
  // step 0 = 请求加好友，1 = 同意，2 = 拒绝
  static void HandleFriend(uint64_t client_id, fbs::ClientFriendT& r);
};

}  // namespace sdlms
