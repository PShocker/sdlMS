#include "src/client/system/ui/miniroom_balloon_ui_system.h"

#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/request/client_request.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_main.h"

#include <SDL3/SDL_render.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace sdlms {

void MiniRoomBalloonUiSystem::ApplyPacket(const std::vector<uint16_t>& chat) {
  balloons_.clear();
  size_t i = 0;
  while (i + 5 <= chat.size()) {
    uint64_t id = static_cast<uint64_t>(chat[i]) |
                  (static_cast<uint64_t>(chat[i + 1]) << 16) |
                  (static_cast<uint64_t>(chat[i + 2]) << 32) |
                  (static_cast<uint64_t>(chat[i + 3]) << 48);
    const uint16_t meta = chat[i + 4];
    i += 5;
    if (i >= chat.size()) {
      break;
    }
    // 房间名：长度 + 内容
    const size_t title_len = std::min<size_t>(chat[i], chat.size() - i - 1);
    ++i;
    std::u16string title(chat.begin() + static_cast<long>(i),
                         chat.begin() + static_cast<long>(i + title_len));
    i += title_len;
    if (id == 0) {
      continue;
    }
    Balloon b;
    b.type = meta & 0x0F;
    b.cur = (meta >> 4) & 0x0F;
    b.max = (meta >> 8) & 0x0F;
    b.priv = ((meta >> 12) & 0x01) != 0;
    b.title = std::move(title);
    balloons_[id] = b;
  }
}

SDL_FRect MiniRoomBalloonUiSystem::BalloonRect(const Balloon& info,
                                                const SDL_FPoint& screen_pos) {
  (void)info;
  static auto backgrnd = WzResource::LoadTexture(
      WzResource::ui_->find(u"MiniRoomBalloon.img/backgrnd"));
  const float w = backgrnd != nullptr ? static_cast<float>(backgrnd->w) : 112.0f;
  const float h = backgrnd != nullptr ? static_cast<float>(backgrnd->h) : 63.0f;
  return SDL_FRect{std::floor(screen_pos.x - w / 2.0f),
                   std::floor(screen_pos.y - 112.0f), w, h};
}

bool MiniRoomBalloonUiSystem::Event(SDL_Event* event) {
  if (event->type != SDL_EVENT_MOUSE_BUTTON_UP ||
      event->button.button != SDL_BUTTON_LEFT) {
    return true;
  }
  const auto& camera = CameraGameInstance::camera_;
  const SDL_FPoint mouse = Window::mouse_pos_;
  for (const auto& [client_id, info] : balloons_) {
    // 自己的房间不用点（窗口本来就开着）。
    if (client_id == ServerMain::local_addr_) {
      continue;
    }
    const GameCharacter* g = nullptr;
    if (CharacterGameInstance::others_.contains(client_id)) {
      g = &CharacterGameInstance::others_[client_id].g_character;
    }
    if (g == nullptr) {
      continue;
    }
    const SDL_FPoint pos{std::floor(g->pos.x - camera.x),
                         std::floor(g->pos.y - camera.y)};
    const SDL_FRect rect = BalloonRect(info, pos);
    SDL_FPoint m = mouse;
    if (!SDL_PointInRectFloat(&m, &rect)) {
      continue;
    }
    // 请求进房：step 0 带游戏类型，服务端找到同图同类型房间就安排成客方。
    fbs::ClientCharacterMinigameT req;
    req.step = 0;
    req.x = static_cast<uint8_t>(info.type);
    ClientRequest::SendToHost(req);
    return false;  // 事件已消费
  }
  return true;
}

bool MiniRoomBalloonUiSystem::Render() {
  if (balloons_.empty()) {
    return true;
  }
  // 095 MiniRoomBalloon：气泡以“角色锚点(中心 x, 底边 y)”为基准，
  // 各元素 origin 都是相对这个锚点的偏移。
  static auto backgrnd = WzResource::LoadTexture(
      WzResource::ui_->find(u"MiniRoomBalloon.img/backgrnd"));
  static auto icon_omok = WzResource::LoadTexture(
      WzResource::ui_->find(u"MiniRoomBalloon.img/icon_omok"));
  static auto icon_card = WzResource::LoadTexture(
      WzResource::ui_->find(u"MiniRoomBalloon.img/icon_card0"));
  static auto icon_private = WzResource::LoadTexture(
      WzResource::ui_->find(u"MiniRoomBalloon.img/icon_private"));
  static auto icon_public = WzResource::LoadTexture(
      WzResource::ui_->find(u"MiniRoomBalloon.img/icon_public"));
  static auto can_enter = WzResource::LoadTexture(
      WzResource::ui_->find(u"MiniRoomBalloon.img/canEnter"));
  static auto cannot_enter = WzResource::LoadTexture(
      WzResource::ui_->find(u"MiniRoomBalloon.img/cannotEnter"));
  static auto status1 = WzResource::LoadTexture(
      WzResource::ui_->find(u"MiniRoomBalloon.img/status1"));
  static auto num_cur = WzResource::LoadTexture(
      WzResource::ui_->find(u"MiniRoomBalloon.img/number/cur/1"));
  static auto num_max = WzResource::LoadTexture(
      WzResource::ui_->find(u"MiniRoomBalloon.img/number/max/2"));
  static auto num_cur2 = WzResource::LoadTexture(
      WzResource::ui_->find(u"MiniRoomBalloon.img/number/cur/2"));
  static auto num_max1 = WzResource::LoadTexture(
      WzResource::ui_->find(u"MiniRoomBalloon.img/number/max/1"));
  if (backgrnd == nullptr) {
    return true;
  }

  // 气泡底边相对角色脚底的偏移（头顶上方），与原实现高度一致。
  constexpr float kBalloonBottomOffset = 49.0f;

  const auto& camera = CameraGameInstance::camera_;
  Freetype::LoadSize(12);
  Freetype::LoadAligned(true);

  for (const auto& [client_id, info] : balloons_) {
    const GameCharacter* g = nullptr;
    if (client_id == ServerMain::local_addr_) {
      g = &CharacterGameInstance::self_;
    } else if (CharacterGameInstance::others_.contains(client_id)) {
      g = &CharacterGameInstance::others_[client_id].g_character;
    }
    if (g == nullptr) {
      continue;
    }
    // 锚点：水平居中于角色、底边在头顶上方。
    const float ax = std::floor(g->pos.x - camera.x);
    const float ay = std::floor(g->pos.y - camera.y - kBalloonBottomOffset);

    // 背景：112x63，origin(0,0) 表示锚点是气泡底边中点。
    SDL_FRect bg{std::floor(ax - backgrnd->w / 2.0f),
                 std::floor(ay - backgrnd->h), static_cast<float>(backgrnd->w),
                 static_cast<float>(backgrnd->h)};
    SDL_RenderTexture(Window::renderer_, backgrnd, nullptr, &bg);

    // 房间名（095 气泡顶部就是建房时输入的房间名），字号 12。
    if (!info.title.empty()) {
      Freetype::LoadSize(12);
      Freetype::LoadColor(0, 0, 0, 255);
      Freetype::DrawLine(info.title, std::floor(bg.x + 6.0f),
                         std::floor(bg.y + 3.0f));
      Freetype::LoadSize(12);
      Freetype::LoadAligned(true);
    }

    // 095 气泡 112x63：状态牌占左上，锁/类型图标/人数三者排在右下方那一格。
    // 095 MiniRoomBalloon 图标行（节点 origin 取反得到偏移）：
    //   [房间图标 (6,39)] [锁 (26,39)] …… [status1 (60,39) + cur/max 数字]
    const float row_y = bg.y + 39.0f;
    // 房间图标：omok 16x16 / cards 17x16
    auto* icon = info.type == 1 ? icon_card : icon_omok;
    if (icon != nullptr) {
      SDL_FRect r{std::floor(bg.x + 6.0f), std::floor(row_y),
                  static_cast<float>(icon->w), static_cast<float>(icon->h)};
      SDL_RenderTexture(Window::renderer_, icon, nullptr, &r);
    }
    // 私人房 / 公开房
    auto* lock = info.priv ? icon_private : icon_public;
    if (lock != nullptr) {
      SDL_FRect r{std::floor(bg.x + 26.0f), std::floor(row_y),
                  static_cast<float>(lock->w), static_cast<float>(lock->h)};
      SDL_RenderTexture(Window::renderer_, lock, nullptr, &r);
    }
    // 人数框（白底 + 中间蓝色分隔线），左格当前人数、右格上限
    if (status1 != nullptr) {
      SDL_FRect r{std::floor(bg.x + 60.0f), std::floor(row_y),
                  static_cast<float>(status1->w),
                  static_cast<float>(status1->h)};
      SDL_RenderTexture(Window::renderer_, status1, nullptr, &r);
    }
    auto* cur_tex = info.cur == 2 ? num_cur2 : num_cur;
    if (cur_tex != nullptr) {
      SDL_FRect r{std::floor(bg.x + 65.0f), std::floor(row_y + 2.0f),
                  static_cast<float>(cur_tex->w),
                  static_cast<float>(cur_tex->h)};
      SDL_RenderTexture(Window::renderer_, cur_tex, nullptr, &r);
    }
    auto* max_tex = info.max == 1 ? num_max1 : num_max;
    if (max_tex != nullptr) {
      SDL_FRect r{std::floor(bg.x + 90.0f), std::floor(row_y + 2.0f),
                  static_cast<float>(max_tex->w),
                  static_cast<float>(max_tex->h)};
      SDL_RenderTexture(Window::renderer_, max_tex, nullptr, &r);
    }
  }
  Freetype::LoadAligned(false);
  return true;
}

}  // namespace sdlms
