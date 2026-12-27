#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/keyboard_game_instance.h"
#include "src/client/system/debug/debug_log_window.h"
#include "src/client/system/system.h"
#include "src/client/system_instance/game_save_system_instance.h"
#include "src/client/system_instance/login_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/freetype/freetype.h"
#include "src/common/request/client_request.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_main.h"
#include "src/server/server_system/server_system.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>


#define SDL_MAIN_USE_CALLBACKS
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#ifdef _WIN32
#include <windows.h>
#endif

namespace sdlms {

namespace {
// Logical resolution.
constexpr int32_t kLogicW = 1366;
constexpr int32_t kLogicH = 768;

// Window resolution.
constexpr int32_t kWindowW = 1366;
constexpr int32_t kWindowH = 768;

}  // namespace

SDL_AppResult AppIterate(void* appstate) {
  Window::Tick();
  Window::Clear();
  for (const auto& fn : System::logic_systems_) {
    if (!fn()) {
      break;
    }
  }

  for (const auto& fn : System::render_systems_) {
    if (!fn()) {
      break;
    }
  }

  Window::Update();
  DebugLogWindow::Render();
  for (const auto& fn : ServerSystem::server_systems_) {
    if (fn() == false) {
      break;
    }
  }
  return SDL_APP_CONTINUE;
}

SDL_AppResult AppInit(void** appstate, int argc, char* argv[]) {
  Window::Create("sdlMS", kLogicW, kLogicH, kWindowW, kWindowH);
#ifdef _WIN32
  // SDL 初始化时会附着到启动它的终端控制台；此时才能安全脱离。GUI 子系统
  // 本身不需要控制台：脱离后关闭终端不会再给游戏发 CTRL_CLOSE_EVENT，
  // 双击启动（没有终端控制台）时调用失败也无副作用。
  FreeConsole();
#endif
  DebugLogWindow::Init();
  WzResource::Init();
  Freetype::Init();

  if (argc == 3) {
    ServerMain::ServerInit(argv[1], SDL_atoi(argv[2]));
  } else {
    ServerMain::ServerInit();
  }

  CameraGameInstance::Load(0, 0, kLogicW, kLogicH);
  KeyboardGameInstance::Load();
  AudioGameInstance::Init();

  CharacterGameInstance::InitCharacterBone();
  CharacterGameInstance::InitDefaultClothes();
  SDL_HideCursor();

  LoginSystemInstance::Enter();

  return SDL_APP_CONTINUE;
}

SDL_AppResult AppEvent(void* appstate, SDL_Event* event) {
  if (DebugLogWindow::HandleEvent(*event)) {
    return SDL_APP_CONTINUE;
  }
  // 日志窗口存在时，关闭主窗口不一定是“最后一个窗口关闭”，不能只等
  // SDL_EVENT_QUIT；主窗口的关闭请求也直接走 AppQuit 的存盘流程。
  if (event->type == SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
      Window::win_ != nullptr &&
      event->window.windowID == SDL_GetWindowID(Window::win_)) {
    return SDL_APP_SUCCESS;
  }
  auto result =
      (event->type == SDL_EVENT_QUIT) ? SDL_APP_SUCCESS : SDL_APP_CONTINUE;
  // 事件处理里可能会打开/关闭窗口（增删 event_systems_），直接遍历原 vector
  // 会让迭代器失效（双击小游戏桌打开开房弹窗时就会闪退），这里遍历快照。
  const auto systems = System::event_systems_;
  for (auto fn : systems) {
    if (fn(event) == false) {
      break;
    }
  }
  return result;
}

void AppQuit(void* appstate, SDL_AppResult result) {
  GameSaveSystemInstance::SaveGame(true);
  // 直接退出游戏（关窗口 / Alt+F4）要先告诉服务端：发 ClientQuit，服务端
  // 立刻移除本角色并向同图广播 ServerCharacterOut。否则进程一结束就只能等
  // 心跳超时（10s），这段时间别人画面里会留着一个不动的角色。
  // 主机模式（本进程就是服务端）不发：包只会绕回环发给自己，而服务端和本
  // 进程是一起结束的，没有任何东西需要被通知。
  if (!ServerMain::host_) {
    fbs::ClientQuitT quit;
    quit.reason = 1;
    ClientRequest::SendToHost(quit);
    ServerMain::Flush();
  }
  SDL_Quit();
}

}  // namespace sdlms

// SDL entry points. These have C linkage and must stay at global scope, so
// they only forward to the namespaced implementations above.

SDL_AppResult SDL_AppIterate(void* appstate) {
  return sdlms::AppIterate(appstate);
}

SDL_AppResult SDL_AppInit(void** appstate, int argc, char* argv[]) {
  return sdlms::AppInit(appstate, argc, argv);
}

SDL_AppResult SDL_AppEvent(void* appstate, SDL_Event* event) {
  return sdlms::AppEvent(appstate, event);
}

void SDL_AppQuit(void* appstate, SDL_AppResult result) {
  sdlms::AppQuit(appstate, result);
}
