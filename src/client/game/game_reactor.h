#pragma once

#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <string>

namespace sdlms {

struct GameReactor {
  std::u16string id;
  uint8_t index;

  SDL_FPoint pos;

  // Entering fades in from 0 to 255 over kEnterFadeMs, with no fade on leaving
  // (maplegd ReactorView: ENTER_FADE_MS 800, the leave plays the hit and goes).
  uint8_t alpha = 0;
  uint64_t enter_time = 0;
  bool f = false;

  uint8_t state = 0;
  uint32_t ani_index = 0;
  uint32_t ani_time = 0;
  bool hit = false;
};

}  // namespace sdlms
