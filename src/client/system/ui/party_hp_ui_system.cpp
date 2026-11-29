#include "src/client/system/ui/party_hp_ui_system.h"

#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/party_game_instance.h"
#include "src/client/window/window.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_heartbeat_instance.h"
#include "src/server/server_main.h"

#include <SDL3/SDL_render.h>

#include <algorithm>

namespace sdlms {

// 095 CUser::DrawPartyHP：队员和自己在同一地图时，在头顶画一条
// UI/PartyHP.img/GaugeBar2 的小血条（graduation 52x10 外框 + gauge 1x4 填充）。
bool PartyHpUiSystem::Render() {
  // 回到登录页 / 角色选择页时不要画队伍血条（退出登录时 client_started 会置 false，
  // 但队伍数据还在，画面已经切到登录页了）。
  if (!ServerHeartbeatInstance::client_started) {
    return true;
  }
  auto& party = PartyGameInstance::data_;
  if (!party.has_value()) {
    return true;
  }

  static auto grad = WzResource::LoadTexture(
      WzResource::ui_->find(u"PartyHP.img/GaugeBar2/graduation"));
  static auto gauge = WzResource::LoadTexture(
      WzResource::ui_->find(u"PartyHP.img/GaugeBar2/gauge"));
  if (grad == nullptr) {
    return true;
  }

  const auto& camera = CameraGameInstance::camera_;
  const auto& others = CharacterGameInstance::others_;

  for (const auto& member : party->members) {
    // 自己不画（095 只在队友头顶显示）
    if (member.player.client_id == ServerMain::local_addr_) {
      continue;
    }
    if (!member.online) {
      continue;
    }
    // 不在当前地图的队员不会在 others_ 里
    const auto it = others.find(member.player.client_id);
    if (it == others.end()) {
      continue;
    }
    const auto& g = it->second.g_character;

    // 头顶：pos.y 是脚底，头顶在 pos.y - 70（和聊天气泡同一锚点），
    // 血条再往上一点，水平居中。
    constexpr float kHeadOffset = 70.0f;
    const float x = g.pos.x - camera.x - static_cast<float>(grad->w) / 2.0f;
    const float y = g.pos.y - camera.y - kHeadOffset -
                    static_cast<float>(grad->h) - 2.0f;

    SDL_FRect frame{x, y, static_cast<float>(grad->w),
                    static_cast<float>(grad->h)};
    // 视野外不画
    SDL_FRect view{camera.x, camera.y, camera.w, camera.h};
    SDL_FRect screen{x + camera.x, y + camera.y, frame.w, frame.h};
    if (!SDL_HasRectIntersectionFloat(&screen, &view)) {
      continue;
    }

    SDL_RenderTexture(Window::renderer_, grad, nullptr, &frame);

    if (gauge != nullptr && member.max_hp > 0) {
      const float ratio =
          std::clamp(static_cast<float>(member.hp) /
                         static_cast<float>(member.max_hp),
                     0.0f, 1.0f);
      const float inner_w = static_cast<float>(grad->w) - 4.0f;
      SDL_FRect fill{x + 2.0f, y + 3.0f, inner_w * ratio,
                     static_cast<float>(gauge->h)};
      if (fill.w > 0.0f) {
        SDL_RenderTexture(Window::renderer_, gauge, nullptr, &fill);
      }
    }
  }
  return true;
}

}  // namespace sdlms
