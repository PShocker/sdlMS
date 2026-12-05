#include "src/client/game_instance/friend_game_instance.h"

#include "src/client/game_instance/character_game_instance.h"

#include <algorithm>
#include <ranges>

namespace sdlms {

bool FriendGameInstance::IsFriend(uint64_t id) {
  return std::ranges::any_of(friends_,
                             [id](const Friend& f) { return f.id == id; });
}

void FriendGameInstance::Clear() {
  friends_.clear();
}

}  // namespace sdlms