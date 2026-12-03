#include "src/client/game_instance/friend_game_instance.h"

#include "src/client/game_instance/character_game_instance.h"

#include <algorithm>
#include <ranges>

namespace sdlms {

bool FriendGameInstance::Add(uint64_t id, const std::u16string& name) {
  if (id == 0 || id == CharacterGameInstance::self_.id) {
    return false;
  }
  if (IsFriend(id)) {
    return false;
  }
  friends_.push_back({id, name});
  return true;
}

bool FriendGameInstance::IsFriend(uint64_t id) {
  return std::ranges::any_of(friends_,
                             [id](const Friend& f) { return f.id == id; });
}

bool FriendGameInstance::Remove(uint64_t id) {
  online_.erase(id);
  return std::erase_if(friends_, [id](const Friend& f) { return f.id == id; }) >
         0;
}

bool FriendGameInstance::IsOnline(uint64_t id) {
  if (online_.contains(id)) {
    return true;
  }
  // 好友就在当前地图上（others_ 里能查到）也算在线：
  // 好友是客户端内存列表，服务端的下线广播不一定能覆盖到。
  if (CharacterGameInstance::others_.contains(id)) {
    return true;
  }
  return std::ranges::any_of(
      CharacterGameInstance::others_, [id](const auto& kv) {
        return kv.second.g_character.id == id;
      });
}

bool FriendGameInstance::SetOnlineState(uint64_t id, const std::u16string& name,
                                        bool online) {
  if (id == 0) {
    return false;
  }
  if (!online) {
    online_.erase(id);
    return false;
  }
  const bool was_online = online_.contains(id);
  online_.insert(id);

  // 好友改名：用服务端广播的最新名字刷新本地显示。
  if (!name.empty()) {
    for (auto& f : friends_) {
      if (f.id == id && f.name != name) {
        f.name = name;
      }
    }
  }
  return !was_online && IsFriend(id);
}

void FriendGameInstance::Clear() {
  friends_.clear();
  online_.clear();
}

}  // namespace sdlms