#pragma once

#include "src/client/game/game_chat.h"

#include <cstddef>
#include <vector>

namespace sdlms {

class ChatGameInstance {
 public:
  static inline std::vector<GameChat> chats_;
  // 聊天记录不随地图/角色无限增长；超过上限时丢弃最旧的记录。
  static constexpr size_t kMaxChats = 1000;
  static void Clear() { chats_.clear(); }
  static void Trim() {
    if (chats_.size() > kMaxChats) {
      const size_t excess = chats_.size() - kMaxChats;
      chats_.erase(
          chats_.begin(),
          chats_.begin() + static_cast<std::ptrdiff_t>(excess));
    }
  }
};

}  // namespace sdlms
