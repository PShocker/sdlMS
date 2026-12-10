#pragma once

#include "src/client/game/game_drop.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/flatbuffers/server.h"

#include <cstdint>
#include <flat_map>
#include <vector>

namespace sdlms {

class DropGameInstance {
 public:
  static void Reset();

  // Tosses `item` from the character, lets it fall, then fades it out and
  // removes it. Purely local: no ground drop is created on the server.
  static void SpawnFadeItem(const std::polymorphic<GameItem>& item);

  static inline std::flat_map<uint64_t, GameDrop> data_;
};

}  // namespace sdlms
