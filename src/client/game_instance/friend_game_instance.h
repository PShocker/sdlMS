#pragma once

#include <cstdint>
#include <flat_set>
#include <string>
#include <vector>

namespace sdlms {

// 好友列表：用人物唯一 id（高32位=创建时间戳，低32位=随机数）作为好友标识，
// 仅用于 Buddy 列表展示，不再有添加/在线状态逻辑。
class FriendGameInstance {
 public:
  struct Friend {
    uint64_t id = 0;
    std::u16string name;
    std::u16string job;   // 职业名（显示用）
    int level = 0;        // 等级
  };

  static inline std::vector<Friend> friends_;

  // 判断是否已经是好友。
  static bool IsFriend(uint64_t id);

  static void Clear();
};

}  // namespace sdlms