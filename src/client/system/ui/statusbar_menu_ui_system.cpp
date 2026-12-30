#include "src/client/system/ui/statusbar_menu_ui_system.h"

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/input/keyboard_input_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/character_stat_ui_system.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/client/system/ui/craft_ui_system.h"
#include "src/client/system/ui/equip_ui_system.h"
#include "src/client/system/ui/option_ui_system.h"
#include "src/client/system/ui/package_ui_system.h"
#include "src/client/system/ui/user_list_ui_system.h"
#include "src/client/system/ui/quest_ui_system.h"
#include "src/client/system/ui/skill_ui_system.h"
#include "src/client/system/ui/statusbar_ui_system.h"
#include "src/client/system_instance/login_system_instance.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>

#include <algorithm>

namespace sdlms {

SDL_FRect StatusbarMenuUiSystem::LoadR() {
  int w;
  int h;
  int x = 0;
  int y = 0;
  switch (menu_type_.value()) {
    case MenuEnums::kMenu: {
      x = 642;
      y = -80;
      w = 93;
      h = 116;
      break;
    }
    case MenuEnums::kShortcut: {
      x = 716;
      y = -184;
      w = 93;
      h = 220;
      break;
    }
  }
  auto screen_w = CameraGameInstance::camera_.w;
  auto screen_h = CameraGameInstance::camera_.h;
  auto base_x = x + (screen_w - 808) / 2;
  auto base_y = y + (screen_h - 73);
  return {base_x, base_y, static_cast<float>(w), static_cast<float>(h)};
}

void StatusbarMenuUiSystem::RenderBackgrnd() {
  auto [x, y, w, h] = LoadR();
  // render backgrnd
  static auto t2 = WzResource::LoadTexture(
      WzResource::ui_->find(u"StatusBar.img/submenu/backgrnd/0"));
  SDL_FRect pos_rect{
      x,
      y,
      static_cast<float>(t2->w),
      static_cast<float>(t2->h),
  };
  SDL_SetTextureAlphaMod(t2, alpha_);
  Window::Render(t2, nullptr, &pos_rect);
  static auto c = WzResource::LoadTexture(
      WzResource::ui_->find(u"StatusBar.img/submenu/backgrnd/1"));
  static auto s = WzResource::LoadTexture(
      WzResource::ui_->find(u"StatusBar.img/submenu/backgrnd/2"));
  pos_rect = {
      x,
      y + t2->h,
      static_cast<float>(c->w),
      static_cast<float>(h - t2->h - s->h),
  };
  SDL_SetTextureAlphaMod(c, alpha_);
  Window::RenderTiled(c, nullptr, 1, &pos_rect);

  pos_rect = {
      x,
      y + h - s->h,
      static_cast<float>(s->w),
      static_cast<float>(s->h),
  };
  SDL_SetTextureAlphaMod(s, alpha_);
  Window::Render(s, nullptr, &pos_rect);
}

UIComponents& StatusbarMenuUiSystem::GetComponent() {
  components_.clear();
  auto [x, y, w, h] = LoadR();

  std::vector<wz::Node*> buttons_nodes;
  std::vector<SDL_FRect> buttons_rect;
  std::vector<bool> disable;

  switch (menu_type_.value()) {
    case MenuEnums::kMenu: {
      buttons_nodes = {
          WzResource::ui_->find(u"StatusBar.img/submenu/menu/button:Channel"),
          WzResource::ui_->find(u"StatusBar.img/submenu/menu/button:GameOpt"),
          WzResource::ui_->find(u"StatusBar.img/submenu/menu/button:Quit"),
      };
      buttons_rect = {
          SDL_FRect{6, 24, 81, 25},  //
          SDL_FRect{6, 50, 81, 25},  //
          SDL_FRect{6, 76, 81, 25},  //
      };
      disable = {true, false, false};
      break;
    }
    case MenuEnums::kShortcut: {
      buttons_nodes = {
          WzResource::ui_->find(u"StatusBar.img/submenu/shortcut/button:Item"),
          WzResource::ui_->find(u"StatusBar.img/submenu/shortcut/button:Equip"),
          WzResource::ui_->find(u"StatusBar.img/submenu/shortcut/button:Stat"),
          WzResource::ui_->find(u"StatusBar.img/submenu/shortcut/button:Skill"),
          WzResource::ui_->find(u"StatusBar.img/submenu/shortcut/button:Party"),
          WzResource::ui_->find(u"StatusBar.img/submenu/shortcut/button:Quest"),
          WzResource::ui_->find(
              u"StatusBar.img/submenu/shortcut/button:Crafting"),
      };
      buttons_rect = {
          SDL_FRect{6, 24, 81, 25},   //
          SDL_FRect{6, 50, 81, 25},   //
          SDL_FRect{6, 76, 81, 25},   //
          SDL_FRect{6, 102, 81, 25},  //
          SDL_FRect{6, 128, 81, 25},  //
          SDL_FRect{6, 154, 81, 25},  //
          SDL_FRect{6, 180, 81, 25},  //
      };
      disable = {false, false, false, false, false, false, false};
      break;
    }
  }

  for (size_t i = 0; i < buttons_nodes.size(); ++i) {
    SDL_FRect rect = buttons_rect[i];
    rect.x += x;
    rect.y += y;
    rect.x = (int)rect.x;
    rect.y = (int)rect.y;
    Button button{.node = buttons_nodes[i],
                  .rect = rect,
                  .enable = !disable[i],
                  // 菜单本身是模态的：打开期间由它自己处理 hover/点击。
                  .focused = true,
                  .alpha = static_cast<uint8_t>(alpha_),
                  .selected = static_cast<int>(i) == selected_};
    components_.push_back(button);
  }


  switch (menu_type_.value()) {
    case MenuEnums::kMenu: {
      std::get<Button>(components_[0]).callback = EventButtonCc;
      std::get<Button>(components_[1]).callback = EventButtonOption;
      std::get<Button>(components_[2]).callback = EventButtonQuit;
      break;
    }
    case MenuEnums::kShortcut: {
      std::get<Button>(components_[0]).callback = EventButtonItem;
      std::get<Button>(components_[1]).callback = EventButtonEquip;
      std::get<Button>(components_[2]).callback = EventButtonStat;
      std::get<Button>(components_[3]).callback = EventButtonSkill;
      std::get<Button>(components_[4]).callback = EventButtonParty;
      std::get<Button>(components_[5]).callback = EventButtonQuest;
      std::get<Button>(components_[6]).callback = EventButtonCraft;
      break;
    }
  }


  return components_;
}



void StatusbarMenuUiSystem::RenderTitle() {
  auto [x, y, w, h] = LoadR();
  SDL_Texture* t;
  switch (menu_type_.value()) {
    case MenuEnums::kMenu: {
      t = WzResource::LoadTexture(
          WzResource::ui_->find(u"StatusBar.img/submenu/canvas:menu"));
      break;
    }
    case MenuEnums::kShortcut: {
      t = WzResource::LoadTexture(
          WzResource::ui_->find(u"StatusBar.img/submenu/canvas:shortcut"));
      break;
    }
  }
  SDL_SetTextureAlphaMod(t, alpha_);
  // 中文标题素材是 4x 超采样的 216x56 画布（Microsoft YaHei Regular 12，
  // 不加粗），仍按 54x14 的逻辑尺寸显示。y+5 与白色标题带 y=5..18 完全
  // 同高，字形 alpha 包围盒在其中按上下等距居中（高分辨率下各留约半像素）。
  SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
  SDL_FRect pos{x + 6, y + 5, 54.0F, 14.0F};
  Window::Render(t, nullptr, &pos);
}

bool StatusbarMenuUiSystem::Render() {
  // maplegd StatusSubmenu.FADE_MS = 250。
  alpha_ += (Window::delta_time_ * 255 + 125) / 250;
  alpha_ = std::min(alpha_, 255);
  RenderBackgrnd();
  RenderUI();
  RenderTitle();
  return true;
}

void StatusbarMenuUiSystem::Open() {
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    alpha_ = 0;
    selected_ = 0;
    hovered_entry_ = -1;

    if (!menu_type_.has_value()) {
      menu_type_ = MenuEnums::kMenu;
    }

    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
    // 与 ShopUiSystem 相同：打开时清空当前人物输入。
    KeyboardInputSystem::Reset();
  }
}

void StatusbarMenuUiSystem::Close() {
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  // 关闭后重新开始接收人物输入。
  KeyboardInputSystem::Reset();
}

void StatusbarMenuUiSystem::Toggle() {
  auto fn = &Render;
  if (std::ranges::contains(System::render_systems_, fn)) {
    Close();
  } else {
    Open();
  }
}

void StatusbarMenuUiSystem::EventButtonCc() {
  return;
}

void StatusbarMenuUiSystem::EventButtonOption() {
  OptionUiSystem::Toggle();
  return;
}

void StatusbarMenuUiSystem::EventButtonQuit() {
  SceneSystemInstance::QuitPrepare();
  return;
}

void StatusbarMenuUiSystem::EventButtonItem() {
  PackageUiSystem::Toggle();
  return;
}

void StatusbarMenuUiSystem::EventButtonEquip() {
  EquipUiSystem::Toggle();
  return;
}

void StatusbarMenuUiSystem::EventButtonStat() {
  CharacterStatUiSystem::Toggle();
  return;
}

void StatusbarMenuUiSystem::EventButtonSkill() {
  SkillUiSystem::Toggle();
  return;
}

void StatusbarMenuUiSystem::EventButtonParty() {
  // 095：菜单 Party = 打开/关闭组队信息窗口（CUIPartyHP 开关）。
  UserListUiSystem::Toggle();
  return;
}

void StatusbarMenuUiSystem::EventButtonQuest() {
  QuestUiSystem::Toggle();
  return;
}

void StatusbarMenuUiSystem::EventButtonCraft() {
  CraftUiSystem::Toggle();
  return;
}

bool StatusbarMenuUiSystem::EventUI(SDL_Event* event) {
  return DispatchButtonClick(GetComponent(), true);
}


bool StatusbarMenuUiSystem::Event(SDL_Event* event) {
  switch (event->type) {
    case SDL_EVENT_KEY_DOWN: {
      auto scan_code = event->key.scancode;
      switch (scan_code) {
        case SDL_SCANCODE_ESCAPE: {
          Close();
          return false;
        }
        case SDL_SCANCODE_UP:
        case SDL_SCANCODE_DOWN: {
          auto& buttons = GetComponent();
          const int count = static_cast<int>(buttons.size());
          if (count > 0) {
            const int step = scan_code == SDL_SCANCODE_UP ? -1 : 1;
            const int target = (selected_ + step + count) % count;
            auto* button =
                std::get_if<Button>(&buttons[static_cast<size_t>(target)]);
            // maplegd：上下循环，但下一项禁用时停在原位。
            if (button != nullptr && button->enable) {
              selected_ = target;
            }
          }
          return false;
        }
        case SDL_SCANCODE_LEFT:
        case SDL_SCANCODE_RIGHT: {
          // maplegd：左/右在两个子菜单间切换，并回到第一项。
          menu_type_ = menu_type_.value() == MenuEnums::kMenu
                           ? MenuEnums::kShortcut
                           : MenuEnums::kMenu;
          selected_ = 0;
          hovered_entry_ = -1;
          alpha_ = 0;
          return false;
        }
        case SDL_SCANCODE_RETURN:
        case SDL_SCANCODE_KP_ENTER: {
          if (event->key.repeat) {
            return false;
          }
          auto& buttons = GetComponent();
          if (selected_ >= 0 &&
              selected_ < static_cast<int>(buttons.size())) {
            auto* button = std::get_if<Button>(
                &buttons[static_cast<size_t>(selected_)]);
            if (button != nullptr && button->enable && button->callback) {
              button->callback();
              Close();
            }
          }
          return false;
        }
        default: {
          break;
        }
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      // 子菜单是独立的模态事件层，但 maplegd 的 UiSounds 仍绑在状态栏的
      // TextureButton 上：鼠标移到 Menu / Shortcut 等打开按钮上也要
      // BtMouseOver，不能因为子菜单吞了 motion 就失去悬停音。
      StatusbarUiSystem::EventMotionBtAudio(event);
      const int hover = ButtonHoverIndex(GetComponent());
      if (hover != hovered_entry_) {
        if (hover != -1) {
          AudioGameInstance::PlayNow(u"UI.img/BtMouseOver");
        }
        hovered_entry_ = hover;
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (!CursorIn()) {
        // maplegd 的 StatusSubmenu 把 Menu/Shortcut 打开按钮算在子菜单区域
        // 内；再点一次由按钮的 pressed 负责 toggle，所以关闭这一次也有
        // BtMouseClick。其他位置仍按“点外面关闭”并吞掉。
        SDL_FPoint mouse{event->button.x, event->button.y};
        if (StatusbarUiSystem::IsMenuOpenerAt(mouse)) {
          AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
        }
        Close();
        break;
      }
      if (event->button.button == SDL_BUTTON_LEFT) {
        if (DispatchButtonClick(GetComponent(), true)) {
          Close();
        }
      }
      break;
    }
    default: {
      break;
    }
  }

  // 与 ShopUiSystem 一致：菜单打开期间消费事件，KeyboardInputSystem 不会执行。
  return false;
}

bool StatusbarMenuUiSystem::CursorIn() {
  auto r = LoadR();
  auto& mouse = Window::mouse_pos_;
  return SDL_PointInRectFloat(&mouse, &r);
}

}  // namespace sdlms
