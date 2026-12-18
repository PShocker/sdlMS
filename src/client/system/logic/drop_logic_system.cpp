#include "src/client/system/logic/drop_logic_system.h"

#include "src/client/game/game_drop.h"
#include "src/client/game_instance/afterimage_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/drop_game_instance.h"
#include "src/client/game_instance/pet_game_instance.h"
#include "src/client/window/window.h"
#include "src/server/server_main.h"

#include <SDL3/SDL_rect.h>

#include <algorithm>
#include <cmath>
#include <ranges>

namespace sdlms {

void DropLogicSystem::RunStateMachine(GameDrop& drop) {
  switch (drop.type) {
    case GameDrop::DropEnum::kFly: {
      auto delta_time = Window::delta_time_ / 1000.0;
      drop.vspeed = drop.vspeed + delta_time * 800;
      drop.vspeed = std::min(drop.vspeed, 400.0f);
      auto dy = drop.vspeed * delta_time;
      drop.pos.y += dy;
      drop.pos.x += drop.hspeed * delta_time;
      if (drop.local_fade) {
        // A thrown-away deco item never lands: it fades linearly while it
        // rises and is gone at the top of the arc, 500 ms in (-400 px/s up,
        // 800 px/s^2 down, so vspeed reaches 0 there and the rise is 100 px).
        // RunDestroy() erases it as soon as alpha hits 0.
        constexpr uint64_t kApexMs = 500;
        auto elapsed = Window::dt_now_ - drop.local_fade_from;
        drop.alpha =
            elapsed >= kApexMs
                ? 0
                : static_cast<uint8_t>(
                      255.0f * (1.0f - static_cast<float>(elapsed) /
                                           static_cast<float>(kApexMs)));
      }
      if (drop.pos.y >= drop.goal.y && drop.vspeed > 0) {
        drop.pos.x = drop.goal.x;
        drop.pos.y = drop.goal.y;
        drop.type = GameDrop::DropEnum::kLand;
        drop.vspeed = 0;
        drop.hspeed = 0;
        drop.rotate = 0;
        break;
      }
      if (drop.data->id != u"00000000") {
        drop.rotate += (float)Window::delta_time_;
      }
      break;
    }
    case GameDrop::DropEnum::kLand: {
      drop.hspeed += Window::delta_time_;
      double t = fmod((double)drop.hspeed / 3500, 1.0);
      auto dy = (1.0 - fabs(2.0 * t - 1.0)) * 8.0 - 4.0;
      drop.pos.y = drop.goal.y + dy;
      break;
    }
    case GameDrop::DropEnum::kPick: {
      constexpr auto PICK_UP_DURATION = 700;
      constexpr auto ALPHA_FADE_START = 420;
      constexpr auto ALPHA_FADE_DURATION =
          PICK_UP_DURATION - ALPHA_FADE_START;  // 280
      constexpr auto PARABOLA_PEAK_DELTA = 40;  // 最高点偏移
      constexpr auto PARABOLA_PEAK_TIME = 350;
      constexpr auto PARABOLA_SCALE = 160;

      int elapsed = Window::dt_now_ - drop.pick_time;
      bool is_animating = elapsed <= PICK_UP_DURATION;

      if (!is_animating) {
        drop.alpha = 0;
        break;
      }

      // 计算透明度
      if (elapsed < ALPHA_FADE_START) {
        drop.alpha = 255;
      } else {
        float fade_progress = static_cast<float>(elapsed - ALPHA_FADE_START) /
                              ALPHA_FADE_DURATION;
        drop.alpha = static_cast<uint8_t>(255 * (1.0f - fade_progress * 0.75f));
      }

      // 获取拾取者位置
      const auto& pk = drop.picker;
      std::optional<SDL_FPoint> pos;

      if (pk->pet_index.has_value()) {
        // 095：宠物捡到的东西飞向宠物，而不是飞向主人。
        // 自己的宠物在 data_ 里按栏位查；其他玩家的宠物没有本地栏位，按
        // 拾取者（主人）的 client_id 在 others_ 里查——maplegd 也是用
        // 主人 id 找到宠物画面再让掉落物飞过去。
        if (pk->client_id == ServerMain::local_addr_) {
          if (auto* pet = PetGameInstance::FindPet(
                  static_cast<int32_t>(pk->pet_index.value()));
              pet != nullptr) {
            pos = pet->pos;
          }
        } else if (auto it = PetGameInstance::others_.find(pk->client_id);
                   it != PetGameInstance::others_.end()) {
          pos = it->second.pos;
        }
      } else {
        auto client_id = pk->client_id;
        if (client_id == ServerMain::local_addr_) {
          pos = CharacterGameInstance::self_.pos;
        } else if (CharacterGameInstance::others_.contains(client_id)) {
          pos = CharacterGameInstance::others_[client_id].g_character.pos;
        }
      }

      if (!pos.has_value()) {
        drop.alpha = 0;
        break;
      }

      // 095：被拾取物从“地面 - 图标半高”开始，飞向人物身体中心，
      // 不是飞向脚底。
      auto body_center_y = [](GameCharacter& c) {
        if (auto rect = AfterimageGameInstance::LoadRect(c); rect.has_value()) {
          return rect->y + rect->h / 2;
        }
        return c.pos.y - 40.0f;
      };
      SDL_FPoint target{pos->x, pos->y};
      // 宠物捡取时目标就是宠物本体，不能再按角色的身体中心覆盖 Y。
      if (!pk->pet_index.has_value()) {
        if (pk->client_id == ServerMain::local_addr_) {
          target.y = body_center_y(CharacterGameInstance::self_);
        } else if (CharacterGameInstance::others_.contains(pk->client_id)) {
          target.y = body_center_y(
              CharacterGameInstance::others_[pk->client_id].g_character);
        }
      }
      const SDL_FPoint start{drop.goal.x, drop.goal.y - drop.icon_h / 2};

      // 计算位置插值（带抛物线弧线效果）
      float progress = static_cast<float>(elapsed) / PICK_UP_DURATION;
      float inverse_progress = 1.0f - progress;

      // 线性插值位置
      float x = target.x * progress + start.x * inverse_progress;

      // Y轴带抛物线弧线：基础线性插值 + 抛物线偏移
      float parabola_offset =
          PARABOLA_SCALE * SDL_powf((elapsed - PARABOLA_PEAK_TIME) /
                                        static_cast<float>(PICK_UP_DURATION),
                                    2) -
          PARABOLA_PEAK_DELTA;
      float y =
          (target.y * progress + start.y * inverse_progress) + parabola_offset;
      drop.pos = {x, y};
      break;
    }
    case GameDrop::DropEnum::kFade: {
      constexpr uint64_t FADE_DURATION = 500;
      auto elapsed = Window::dt_now_ - drop.fade_time;
      if (drop.fade_time == 0 || elapsed >= FADE_DURATION) {
        drop.alpha = 0;
      } else {
        drop.alpha = static_cast<uint8_t>(
            255 * (1.0f - static_cast<float>(elapsed) / FADE_DURATION));
      }
      break;
    }
  }
  return;
}

void DropLogicSystem::RunDestroy() {
  std::erase_if(DropGameInstance::data_, [](const auto& pair) {
    const auto& [id, drop] = pair;
    return drop.alpha == 0;
  });
}

bool DropLogicSystem::Run() {
  // A local effect drop fades out during the rise (see the kFly case), so
  // RunStateMachine() already drives it to alpha 0 and RunDestroy() erases it
  // at the top of the arc.
  for (auto& drop : DropGameInstance::data_ | std::views::values) {
    RunStateMachine(drop);
  }
  RunDestroy();
  return true;
}

}  // namespace sdlms
