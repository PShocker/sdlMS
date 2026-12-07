#pragma once

#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <string>

namespace sdlms {

struct GameReactor {
  std::u16string id;
  uint8_t index;

  SDL_FPoint pos;

  uint8_t alpha = 255;
  bool f = false;

  uint8_t state = 0;
  uint32_t ani_index = 0;
  uint32_t ani_time = 0;
  bool hit = false;
};

}  // namespace sdlms
