#include "src/client/system_instance/login_system_instance.h"

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/backgrnd_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/obj_game_instance.h"
#include "src/client/game_instance/party_game_instance.h"
#include "src/client/game_instance/tile_game_instance.h"
#include "src/client/system/logic/audio_logic_system.h"
#include "src/client/system/logic/backgrnd_logic_system.h"
#include "src/client/system/logic/cursor_logic_system.h"
#include "src/client/system/logic/obj_logic_system.h"
#include "src/client/system/render/backgrnd_render_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/render/obj_render_system.h"
#include "src/client/system/render/tile_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/login_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_heartbeat_instance.h"

#include <algorithm>
#include <ranges>

namespace sdlms {

bool LoginSystemInstance::RenderGame() {
  //   后景
  for (auto& b_backgrnd : BackgrndGameInstance::back_ | std::views::values) {
    BackgrndRenderSystem::Render(b_backgrnd);
  }
  for (uint8_t i = 0; i < 8; i++) {
    for (auto& obj : ObjGameInstance::data_[i] | std::views::values) {
      ObjRenderSystem::Render(obj);
    }
    for (auto& tile : TileGameInstance::data_[i] | std::views::values) {
      TileRenderSystem::Render(tile);
    }
  }
  // 前景
  for (auto& f_backgrnd : BackgrndGameInstance::front_ | std::views::values) {
    BackgrndRenderSystem::Render(f_backgrnd);
  }
  return true;
}

void LoginSystemInstance::EnterPrepare() {
  auto camera = CameraGameInstance::camera_;
  camera.x = -80 - camera.w / 2;
  camera.y = 1023 - camera.h / 2;
  LoginUiSystem::username_ = {
      .max_size = 12,
      .text = u"sdlMS",
      .composition = {},
      .disable = false,
      .active = false,
      .r =
          SDL_Rect{
              static_cast<int>(-30 - camera.x),
              static_cast<int>(960 - camera.y),
              230,
              30,
          },
      .font_color = {255, 255, 255, 255},
      .font_size = 13,
  };
  LoginUiSystem::username_.type.set(TextInput::kLetter);
  LoginUiSystem::username_.type.set(TextInput::kDigit);
  if (LoginUiSystem::g_pipe_.type == UV_NAMED_PIPE) {
    uv_close((uv_handle_t*)&LoginUiSystem::g_pipe_, nullptr);
    // uv_close() finishes on the next loop tick; zeroing the handle now would
    // make libuv assert (debug) or leak the pipe name (release).
  }
}

void LoginSystemInstance::Enter() {
  ServerHeartbeatInstance::client_started = false;
  // 登录页不再有等待中的进图握手：停掉看门狗，防止旧请求把玩家从登录页
  // 再拉进黑屏/错误地图。
  SceneSystemInstance::ResetSceneEntry();
  // 退回主菜单（登录页/选角页）时清掉手型光标：上一个场景抓在手里的道具、
  // 以及没收到回包的网络拖拽（kDrop）都不应该残留到登录页，
  // 否则登录页还会显示手型光标，且 cursor_hand_net_ 会一直挡住手型渲染。
  CursorGameInstance::cursor_hand_ = std::nullopt;
  CursorGameInstance::cursor_hand_net_ = std::nullopt;
  // 没等到回执的丢地请求也一起丢掉：登录页不会再重发它。
  CursorGameInstance::hand_drop_request_ = std::nullopt;
  // 退出登录时清掉队伍数据，避免登录页/角色选择页残留队伍状态。
  PartyGameInstance::data_.reset();
  PartyGameInstance::sync_seq_ = 0;
  AudioGameInstance::ClearListener();
  AudioGameInstance::LoadBackgrndAudio(u"BgmUI.img/TitleClassic");

  EnterPrepare();
  auto fn = &LoginSystemInstance::RenderGame;
  if (!std::ranges::contains(System::render_systems_, fn)) {
    static auto image = WzResource::ui_->find(u"MapLogin.img");
    BackgrndGameInstance::Load(image);
    ObjGameInstance::Load(image);
    TileGameInstance::Load(image);
  }

  System::logic_systems_ = {
      BackgrndLogicSystem::Run,
      ObjLogicSystem::Run,
      AudioLogicSystem::Run,
      CursorLogicSystem::Run,
  };
  System::render_systems_ = {
      RenderGame,
      LoginUiSystem::Render,
      CursorRenderSystem::Render,
  };
  System::event_systems_ = {
      LoginUiSystem::Event,
  };
  auto& camera = CameraGameInstance::camera_;
  camera.x = -80 - camera.w / 2;
  camera.y = 1023 - camera.h / 2;
}

}  // namespace sdlms
