#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/keyboard_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/game_instance/craft_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/pet_game_instance.h"
#include "src/client/game_instance/quest_game_instance.h"
#include "src/client/game_instance/shader_game_instance.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/minigame_card_ui_system.h"
#include "src/client/system/ui/minigame_omok_ui_system.h"
#include "src/client/system_instance/game_save_system_instance.h"
#include "src/client/system_instance/login_system_instance.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/flatbuffers/client.h"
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

namespace sdlms {

namespace {
// Logical resolution.
constexpr int32_t kLogicWidth = 1366;
constexpr int32_t kLogicHeight = 768;

// Window resolution.
constexpr int32_t kWindowWidth = 1366;
constexpr int32_t kWindowHeight = 768;

}  // namespace

SDL_AppResult AppIterate(void* appstate) {
  Window::Tick();
  Window::Clear();
  for (const auto& fn : System::logic_systems_) {
    if (!fn()) {
      break;
    }
  }

  // ShaderGameInstance::Start(ShaderEnum::kGrayscale);
  for (const auto& fn : System::render_systems_) {
    if (!fn()) {
      break;
    }
  }
  // ShaderGameInstance::End();

  Window::Update();
  for (const auto& fn : ServerSystem::server_systems_) {
    if (fn() == false) {
      break;
    }
  }
  return SDL_APP_CONTINUE;
}

SDL_AppResult AppInit(void** appstate, int argc, char* argv[]) {
  WzResource::Init();
  Freetype::Init();

  if (argc == 3) {
    ServerMain::ServerInit(argv[1], SDL_atoi(argv[2]));
  } else {
    ServerMain::ServerInit();
  }
  Window::Create("sdlMS", kLogicWidth, kLogicHeight, kWindowWidth,
                 kWindowHeight);
  CameraGameInstance::Load(0, 0, kLogicWidth, kLogicHeight);
  KeyboardGameInstance::Load();
  AudioGameInstance::Init();
  // ShaderGameInstance::Init();

  CharacterGameInstance::InitCharacterBone();
  CharacterGameInstance::InitDefaultClothes();
  SDL_HideCursor();

  // CharacterGameInstance::LoadSelfCharacter();
  // CharacterGameInstance::self_.job = u"000";
  // CharacterGameInstance::self_.level = 120;
  // CharacterGameInstance::self_.name = u"进击的蓝蘑菇";
  // CharacterGameInstance::self_.morph = u"0001";
  // CharacterSaveData cs;
  // PackageGameInstance::Load(cs);
  // PetGameInstance::Load(cs);
  // CraftGameInstance::Load(cs);
  // CharacterStatGameInstance::Load(cs);
  // 开发便利：确保背包里有小游戏桌（五子棋 + 配对卡）与坐骑，用于进入房间/骑乘。
  // MinigameOmokUiSystem::EnsureTableItem();
  // MinigameCardUiSystem::EnsureItem();
  // ItemGameInstance::EnsureMountItem();
  // QuestGameInstance::Load(cs);

  // uint32_t start_map = 1;
  // SceneSystemInstance::EnterPrepare(start_map, u"sp", 0);
  // SceneSystemInstance::prepare_pos = {600, -470};
  // CharacterCreateSystemInstance::Enter();
  LoginSystemInstance::Enter();

  return SDL_APP_CONTINUE;
}

SDL_AppResult AppEvent(void* appstate, SDL_Event* event) {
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
  GameSaveSystemInstance::SaveGame();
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
