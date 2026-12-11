#include "src/client/game_instance/drop_game_instance.h"

#include "src/client/game/game_drop.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/window/window.h"

#include <SDL3/SDL_rect.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>

namespace sdlms {

void DropGameInstance::SpawnFadeItem(const std::polymorphic<GameItem>& item) {
  const auto& self = CharacterGameInstance::self_;
  GameDrop drop;
  // Server drop ids are random 64-bit values; count down from the top so a
  // local effect can never collide with one.
  static uint64_t next_local_id = UINT64_MAX;
  drop.random_id = next_local_id--;
  drop.local_fade = true;
  drop.local_fade_from = Window::dt_now_;
  drop.page = self.page;
  drop.data = item;
  // Same toss as a real drop (HandleServerDt): -400 px/s up, 800 px/s^2 down.
  drop.vspeed = -400;
  drop.pos = SDL_FPoint{self.pos.x, self.pos.y - 40.0f};
  drop.goal = SDL_FPoint{self.pos.x, self.pos.y};
  constexpr float kGravity = 800.0f;
  constexpr float kRiseTime = 400.0f / kGravity;
  constexpr float kMaxRise = 400.0f * 400.0f / (2.0f * kGravity);
  const float max_height = drop.pos.y - kMaxRise;
  const float fall_distance = std::max(0.0f, drop.goal.y - max_height);
  const float fall_time = std::sqrt(2.0f * fall_distance / kGravity);
  const float flight_time = kRiseTime + fall_time;
  drop.hspeed =
      (drop.goal.x - drop.pos.x) / std::max(flight_time, 0.001f);
  data_.emplace(drop.random_id, std::move(drop));
}

void DropGameInstance::Reset() {
  data_ = {};
}

}  // namespace sdlms
