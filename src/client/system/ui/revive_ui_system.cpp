#include "src/client/system/ui/revive_ui_system.h"

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/map_info_game_instance.h"
#include "src/client/game_instance/quest_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/system/input/keyboard_input_system.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/wz/wz_resource.h"

#include <algorithm>
#include <optional>

namespace sdlms {

void ReviveUiSystem::RenderBackgrnd() {
  static auto texture =
      WzResource::LoadTexture(WzResource::ui_->find(u"Revive.img/backgrnd"));
  SDL_FRect pos_rect{pos_.x, pos_.y, static_cast<float>(texture->w),
                     static_cast<float>(texture->h)};
  SDL_RenderTexture(Window::renderer_, texture, nullptr, &pos_rect);
}


UIComponents& ReviveUiSystem::GetComponent() {
  components_.clear();
  const SDL_FRect rect{pos_.x + 108, pos_.y + 84, 47, 18};
  components_.push_back(Button{
      .node = WzResource::ui_->find(u"Basic.img/BtOK2"),
      .rect = rect,
      .callback = EventButtonOk,
      .enable = true,
      .focused = CursorGameInstance::cursor_ui_ == Render,
  });
  return components_;
}

void ReviveUiSystem::RenderText() {
  const std::u16string str = WzResource::LoadMSString(
      u"reviveAsk", u"You have died.\nRevive at the nearest town?");
  const float text_x = pos_.x + 88;

  Freetype::LoadSize(12);
  Freetype::LoadColor(255, 255, 255, 255);
  Freetype::LoadAligned(true);
  Freetype::DrawStr(str, text_x, pos_.y + 25, 262, 1.3);
  Freetype::LoadAligned(false);
}


bool ReviveUiSystem::Render() {
  RenderBackgrnd();
  RenderText();
  RenderUI();
  return true;
}

SDL_FPoint ReviveUiSystem::LoadWh() {
  static auto texture =
      WzResource::LoadTexture(WzResource::ui_->find(u"Revive.img/backgrnd"));
  return {static_cast<float>(texture->w), static_cast<float>(texture->h)};
}

void ReviveUiSystem::Open() {
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    auto wh = LoadWh();
    auto& camera = CameraGameInstance::camera_;
    pos_.x = (camera.w - wh.x) / 2;
    pos_.y = (camera.h - wh.y) / 2;

    // 复活窗是模态框（Event 返回 false 会把后面所有事件系统都短路掉），
    // 死亡瞬间仍按着的方向键在窗口打开期间收不到 key-up。这里先清空按键，
    // 否则复活后角色会一直朝那个方向移动。与仓库/商店窗口的处理一致。
    KeyboardInputSystem::Reset();

    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
  }
}

void ReviveUiSystem::Close() {
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  // 关闭时同样清空按键，避免模态期间残留的方向键让角色继续移动。
  KeyboardInputSystem::Reset();
}

void ReviveUiSystem::Toggle() {
  auto fn = &Render;
  if (std::ranges::contains(System::render_systems_, fn)) {
    Close();
  } else {
    Open();
  }
}

bool ReviveUiSystem::CursorIn() {
  auto [w, h] = LoadWh();
  auto& mouse = Window::mouse_pos_;
  SDL_FRect pos_rect{pos_.x, pos_.y, w, h};
  return SDL_PointInRectFloat(&mouse, &pos_rect);
}

void ReviveUiSystem::EventMotionBtAudio(SDL_Event* event) {
  static int8_t bt_audio = -1;
  int8_t bt_in = static_cast<int8_t>(ButtonHoverIndex(GetComponent()));
  if (bt_in != -1 && bt_audio != bt_in) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseOver");
  }
  bt_audio = bt_in;
}

bool ReviveUiSystem::Event(SDL_Event* event) {
  // 095：CUIRevive 是模态对话框（CWvsContext::OnDie 创建的 modal 窗口），
  // 打开期间吞掉所有输入：下层界面不响应鼠标（点击不穿透）、键盘
  //（移动/快捷键/聊天）全部屏蔽，只有本窗口的 OK 按钮可以点击。
  switch (event->type) {
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (event->button.button == SDL_BUTTON_LEFT &&
          CursorGameInstance::cursor_ui_ == Render) {
        EventUI(event);
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      EventMotionBtAudio(event);
      break;
    }
    default: {
      break;
    }
  }
  return false;
}

void ReviveUiSystem::EventButtonOk() {
  auto map_id = SceneSystemInstance::map_id_;
  auto r_map = MapInfoGameInstance::LoadReturnMap(map_id);

  // 二转试炼场里死亡算作考验失败：在传送之前运行任务的 failscript。
  QuestGameInstance::RunJobTestFailScript();

  SceneSystemInstance::EnterPrepare(r_map, u"sp", 0);

  CharacterLogicSystem::self_portal_cooldown_ = Window::dt_now_ + 1500;

  auto& v = SkillGameInstance::ski_;
  std::vector<std::function<void()>> ends;
  for (const auto& sk : v) {
    ends.push_back(sk.end);
  }
  for (auto fn : ends) {
    fn();
  }
  auto hp_max = CharacterStatGameInstance::GetHpMax();
  auto mp_max = CharacterStatGameInstance::GetMpMax();
  CharacterStatGameInstance::SetHp(hp_max);
  CharacterStatGameInstance::SetMp(mp_max);
  Close();
  return;
}

bool ReviveUiSystem::EventUI(SDL_Event* event) {
  return DispatchButtonClick(GetComponent(), true);
}


}  // namespace sdlms
