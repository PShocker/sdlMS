#include "src/client/system/ui/character_create_ui_system.h"

#include "src/client/game/game_character.h"
#include "src/client/game/game_save.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/keyboard_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/render/character_render_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/character_choose_ui_system.h"
#include "src/client/system/ui/component/text_input.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/client/system/ui/login_ui_system.h"
#include "src/client/system_instance/character_choose_system_instance.h"
#include "src/client/system_instance/character_create_system_instance.h"
#include "src/client/system_instance/game_save_system_instance.h"
#include "src/client/system_instance/login_notice_system_instance.h"
#include "src/client/system_instance/login_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <wz/Property.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>
#include <random>
#include <ranges>
#include <string>
#include <vector>

namespace sdlms {

UIComponents& CharacterCreateUiSystem::GetComponent() {
  components_.clear();
  auto pos = LoadPos();
  auto& camera = CameraGameInstance::camera_;
  const bool focused = !CursorGameInstance::modal_overlay_;

  // 属性加减按钮
  const static std::array stat_nodes = {
      WzResource::ui_->find(u"Login.img/NewChar/stat/button:str_prev"),
      WzResource::ui_->find(u"Login.img/NewChar/stat/button:str_next"),
      WzResource::ui_->find(u"Login.img/NewChar/stat/button:dex_prev"),
      WzResource::ui_->find(u"Login.img/NewChar/stat/button:dex_next"),
      WzResource::ui_->find(u"Login.img/NewChar/stat/button:int_prev"),
      WzResource::ui_->find(u"Login.img/NewChar/stat/button:int_next"),
      WzResource::ui_->find(u"Login.img/NewChar/stat/button:luk_prev"),
      WzResource::ui_->find(u"Login.img/NewChar/stat/button:luk_next"),
  };
  SDL_FPoint stat_point{
      70 - camera.x,
      -1322 - camera.y,
  };
  std::array stat_rect = {
      SDL_FRect{stat_point.x + 48, stat_point.y + 4, 16, 17},
      SDL_FRect{stat_point.x + 96, stat_point.y + 4, 16, 17},
      SDL_FRect{stat_point.x + 48, stat_point.y + 27, 16, 17},
      SDL_FRect{stat_point.x + 96, stat_point.y + 27, 16, 17},
      SDL_FRect{stat_point.x + 48, stat_point.y + 50, 16, 17},
      SDL_FRect{stat_point.x + 96, stat_point.y + 50, 16, 17},
      SDL_FRect{stat_point.x + 48, stat_point.y + 73, 16, 17},
      SDL_FRect{stat_point.x + 96, stat_point.y + 73, 16, 17},
  };
  std::vector<Button::Callback> stat_callback = {
      EventButtonStrDec, EventButtonStrInc, EventButtonDexDec,
      EventButtonDexInc, EventButtonIntDec, EventButtonIntInc,
      EventButtonLukDec, EventButtonLukInc,
  };
  std::vector<bool> disable = {
      str_point_ <= 4, str_point_ > 12 || remain_point_ == 0,
      dex_point_ <= 4, dex_point_ > 12 || remain_point_ == 0,
      int_point_ <= 4, int_point_ > 12 || remain_point_ == 0,
      luk_point_ <= 4, luk_point_ > 12 || remain_point_ == 0,
  };
  for (size_t i = 0; i < stat_nodes.size(); ++i) {
    SDL_FRect rect = stat_rect[i];
    rect.x = (int)rect.x;
    rect.y = (int)rect.y;
    components_.push_back(Button{.node = stat_nodes[i],
                                 .rect = rect,
                                 .callback = stat_callback[i],
                                 .enable = !disable[i],
                                 .focused = focused});
  }

  // 确定/取消
  const static std::array ui_nodes = {
      WzResource::ui_->find(u"Login.img/NewChar/button:ok"),
      WzResource::ui_->find(u"Login.img/NewChar/button:cancel"),
  };
  std::array ui_rect = {
      SDL_FRect{66 - camera.x, -1154 - camera.y, 104, 52},
      SDL_FRect{160 - camera.x, -1156 - camera.y, 104, 52},
  };
  std::vector<Button::Callback> ui_callback = {
      EventButtonOk,
      EventButtonCancel,
  };
  for (size_t i = 0; i < ui_nodes.size(); ++i) {
    SDL_FRect rect = ui_rect[i];
    rect.x = (int)rect.x;
    rect.y = (int)rect.y;
    components_.push_back(Button{.node = ui_nodes[i],
                                 .rect = rect,
                                 .callback = ui_callback[i],
                                 .enable = true,
                                 .focused = focused});
  }

  // 返回按钮画在背景图上，没有独立的 WZ 节点，仅提供点击区域
  components_.push_back(
      Button{.node = nullptr,
             .rect = SDL_FRect{163 + pos.x, 574 + pos.y, 161, 69},
             .callback = EventButtonBack,
             .enable = true,
             .focused = focused});

  // 外观调整的左右箭头，只出现在当前选中的行上
  static auto prev_node =
      WzResource::ui_->find(u"Login.img/NewChar/customize/button:gender_prev");
  static auto next_node =
      WzResource::ui_->find(u"Login.img/NewChar/customize/button:gender_next");
  std::array<Button::Callback, 9> prev_callback = {
      EventButtonGenderToggle,  EventButtonFacePrev,      EventButtonHairPrev,
      EventButtonHairColorPrev, EventButtonSkinColorPrev, EventButtonTopPrev,
      EventButtonBottomPrev,    EventButtonShoesPrev,     EventButtonWeaponPrev,
  };
  std::array<Button::Callback, 9> next_callback = {
      EventButtonGenderToggle,  EventButtonFaceNext,      EventButtonHairNext,
      EventButtonHairColorNext, EventButtonSkinColorNext, EventButtonTopNext,
      EventButtonBottomNext,    EventButtonShoesNext,     EventButtonWeaponNext,
  };
  auto cx = -440 - camera.x;
  auto cy = -1370 - camera.y;
  auto arrow_y = cy + 30 + choose_index_ * 18;
  components_.push_back(
      Button{.node = prev_node,
             .rect = SDL_FRect{static_cast<float>(cx + 35 + 95),
                               static_cast<float>(arrow_y), 16, 17},
             .callback = prev_callback[choose_index_],
             .enable = true,
             .focused = focused});
  components_.push_back(
      Button{.node = next_node,
             .rect = SDL_FRect{static_cast<float>(cx + 35 + 235),
                               static_cast<float>(arrow_y), 16, 17},
             .callback = next_callback[choose_index_],
             .enable = true,
             .focused = focused});
  return components_;
}


SDL_FPoint CharacterCreateUiSystem::LoadPos() {
  SDL_FPoint pos;
  const auto w = 1366;
  const auto h = 768;
  auto& camera = CameraGameInstance::camera_;
  pos.x = (camera.w - w) / 2;
  pos.y = (camera.h - h) / 2;
  return pos;
}

void CharacterCreateUiSystem::RenderBackgrnd() {
  static auto t = WzResource::LoadTexture(
      WzResource::ui_->find(u"Login.img/Common/classicFrame"));
  auto pos = LoadPos();
  SDL_FRect pos_rect{
      pos.x,
      pos.y,
      static_cast<float>(t->w),
      static_cast<float>(t->h),
  };
  Window::Render(t, nullptr, &pos_rect);
}

void CharacterCreateUiSystem::RenderStat() {
  static auto t = WzResource::LoadTexture(
      WzResource::ui_->find(u"Login.img/NewChar/stat/canvas:statback"));
  auto& camera = CameraGameInstance::camera_;
  SDL_FRect pos_rect{
      70 - camera.x,
      -1322 - camera.y,
      static_cast<float>(t->w),
      static_cast<float>(t->h),
  };
  Window::Render(t, nullptr, &pos_rect);

  // 属性数字锚定在属性按钮组件上（与 GetComponent 共用同一份布局）
  auto& components = GetComponent();
  const SDL_FRect str_rect = std::get<Button>(components[0]).rect;
  const SDL_FRect dex_rect = std::get<Button>(components[2]).rect;
  const SDL_FRect int_rect = std::get<Button>(components[4]).rect;
  const SDL_FRect luk_rect = std::get<Button>(components[6]).rect;

  Freetype::LoadSize(13);
  Freetype::LoadColor(0, 0, 0, 255);
  auto str1 = std::to_string(str_point_);
  auto str2 = std::u16string{str1.begin(), str1.end()};
  auto dx = Freetype::LoadW(str2);
  Freetype::DrawLine(str2, str_rect.x + 32 - dx / 2, str_rect.y - 2);

  auto dex1 = std::to_string(dex_point_);
  auto dex2 = std::u16string{dex1.begin(), dex1.end()};
  dx = Freetype::LoadW(dex2);
  Freetype::DrawLine(dex2, dex_rect.x + 32 - dx / 2, dex_rect.y - 2);

  auto int1 = std::to_string(int_point_);
  auto int2 = std::u16string{int1.begin(), int1.end()};
  dx = Freetype::LoadW(int2);
  Freetype::DrawLine(int2, int_rect.x + 32 - dx / 2, int_rect.y - 2);

  auto luk1 = std::to_string(luk_point_);
  auto luk2 = std::u16string{luk1.begin(), luk1.end()};
  dx = Freetype::LoadW(luk2);
  Freetype::DrawLine(luk2, luk_rect.x + 32 - dx / 2, luk_rect.y - 2);
  Freetype::LoadBold(true);
  Freetype::LoadSize(21);
  auto r1 = std::to_string(remain_point_);
  auto r2 = std::u16string{r1.begin(), r1.end()};
  Freetype::DrawLine(r2, luk_rect.x + 98, luk_rect.y - 28);
  Freetype::LoadBold(false);

}

void CharacterCreateUiSystem::RenderCharacter() {
  g_character_.pos.x = -84;
  g_character_.pos.y = -1211;
  CharacterLogicSystem::ResetUiPreview(g_character_);
  // animate
  CharacterRenderSystem::RenderCharacter(g_character_);
}

void CharacterCreateUiSystem::RenderBanner() {
  static auto t = WzResource::LoadTexture(
      WzResource::ui_->find(u"Login.img/LoginStart/StepBanner/NewChar"));
  auto pos = LoadPos();
  SDL_FRect pos_rect{
      pos.x + 160,
      pos.y + 85,
      static_cast<float>(t->w),
      static_cast<float>(t->h),
  };
  Window::Render(t, nullptr, &pos_rect);
}

namespace {

// Login.img/HairColorName 存的是英文颜色名，代码层翻译为中文。
std::u16string TranslateHairColor(const std::u16string& en) {
  static const std::flat_map<std::u16string, std::u16string> kMap = {
      {u"Black", WzResource::LoadMSString(u"hairColor/Black", u"黑色")},
      {u"Brown", WzResource::LoadMSString(u"hairColor/Brown", u"棕色")},
      {u"Blonde", WzResource::LoadMSString(u"hairColor/Blonde", u"金色")},
      {u"Red", WzResource::LoadMSString(u"hairColor/Red", u"红色")},
      {u"Orange", WzResource::LoadMSString(u"hairColor/Orange", u"橙色")},
      {u"Yellow", WzResource::LoadMSString(u"hairColor/Yellow", u"黄色")},
      {u"Green", WzResource::LoadMSString(u"hairColor/Green", u"绿色")},
      {u"Blue", WzResource::LoadMSString(u"hairColor/Blue", u"蓝色")},
      {u"Purple", WzResource::LoadMSString(u"hairColor/Purple", u"紫色")},
      {u"Pink", WzResource::LoadMSString(u"hairColor/Pink", u"粉色")},
      {u"White", WzResource::LoadMSString(u"hairColor/White", u"白色")},
      {u"Gray", WzResource::LoadMSString(u"hairColor/Gray", u"灰色")},
      {u"Dark Brown",
       WzResource::LoadMSString(u"hairColor/Dark Brown", u"深棕色")},
      {u"Light Brown",
       WzResource::LoadMSString(u"hairColor/Light Brown", u"浅棕色")},
      {u"Dark Blonde",
       WzResource::LoadMSString(u"hairColor/Dark Blonde", u"深金色")},
      {u"Light Blonde",
       WzResource::LoadMSString(u"hairColor/Light Blonde", u"浅金色")},
      {u"Dark Red", WzResource::LoadMSString(u"hairColor/Dark Red", u"深红色")},
      {u"Light Red",
       WzResource::LoadMSString(u"hairColor/Light Red", u"浅红色")},
      {u"Dark Orange",
       WzResource::LoadMSString(u"hairColor/Dark Orange", u"深橙色")},
      {u"Light Orange",
       WzResource::LoadMSString(u"hairColor/Light Orange", u"浅橙色")},
      {u"Dark Yellow",
       WzResource::LoadMSString(u"hairColor/Dark Yellow", u"深黄色")},
      {u"Light Yellow",
       WzResource::LoadMSString(u"hairColor/Light Yellow", u"浅黄色")},
      {u"Dark Green",
       WzResource::LoadMSString(u"hairColor/Dark Green", u"深绿色")},
      {u"Light Green",
       WzResource::LoadMSString(u"hairColor/Light Green", u"浅绿色")},
      {u"Dark Blue",
       WzResource::LoadMSString(u"hairColor/Dark Blue", u"深蓝色")},
      {u"Light Blue",
       WzResource::LoadMSString(u"hairColor/Light Blue", u"浅蓝色")},
      {u"Dark Purple",
       WzResource::LoadMSString(u"hairColor/Dark Purple", u"深紫色")},
      {u"Light Purple",
       WzResource::LoadMSString(u"hairColor/Light Purple", u"浅紫色")},
      {u"Dark Pink",
       WzResource::LoadMSString(u"hairColor/Dark Pink", u"深粉色")},
      {u"Light Pink",
       WzResource::LoadMSString(u"hairColor/Light Pink", u"浅粉色")},
  };
  if (auto it = kMap.find(en); it != kMap.end()) {
    return it->second;
  }
  return en;
}

}  // namespace

void CharacterCreateUiSystem::RenderCustomItem(float cx, float cy,
                                               ChooseType type) {
  std::u16string item_name;
  SDL_FPoint pos;
  SDL_Texture* t;
  switch (type) {
    case ChooseType::kGender: {
      if (!gender_) {
        auto str_node =
            WzResource::LoadMSNode(u"gender/0");
        item_name = static_cast<wz::Property<std::u16string>*>(str_node)->get();
      } else {
        auto str_node =
            WzResource::LoadMSNode(u"gender/1");
        item_name = static_cast<wz::Property<std::u16string>*>(str_node)->get();
      }
      if (choose_index_ == 0) {
        t = WzResource::LoadTexture(WzResource::ui_->find(
            "Login.img/NewChar/customize/canvas:gender_selected"));
      } else {
        t = WzResource::LoadTexture(
            WzResource::ui_->find("Login.img/NewChar/customize/canvas:gender"));
      }
      pos = {35, 30};
      break;
    }
    case ChooseType::kFace: {
      item_name = EquipGameInstance::LoadEquipName(g_character_.face.id);
      if (choose_index_ == 1) {
        t = WzResource::LoadTexture(WzResource::ui_->find(
            "Login.img/NewChar/customize/canvas:face_selected"));
      } else {
        t = WzResource::LoadTexture(
            WzResource::ui_->find("Login.img/NewChar/customize/canvas:face"));
      }
      pos = {35, 48};
      break;
    }
    case ChooseType::kHairstyle: {
      item_name = EquipGameInstance::LoadEquipName(g_character_.hair);
      if (choose_index_ == 2) {
        t = WzResource::LoadTexture(WzResource::ui_->find(
            "Login.img/NewChar/customize/canvas:hairstyle_selected"));
      } else {
        t = WzResource::LoadTexture(WzResource::ui_->find(
            "Login.img/NewChar/customize/canvas:hairstyle"));
      }
      pos = {35, 66};
      break;
    }
    case ChooseType::kHaircolor: {
      static auto haircolor_node =
          WzResource::ui_->find(u"Login.img/HairColorName");
      auto back = g_character_.hair.back();
      auto node = haircolor_node->get_child(std::u16string{back});
      item_name = TranslateHairColor(
          static_cast<wz::Property<std::u16string>*>(node)->get());
      if (choose_index_ == 3) {
        t = WzResource::LoadTexture(WzResource::ui_->find(
            "Login.img/NewChar/customize/canvas:haircolor_selected"));
      } else {
        t = WzResource::LoadTexture(WzResource::ui_->find(
            "Login.img/NewChar/customize/canvas:haircolor"));
      }
      pos = {35, 84};
      break;
    }
    case ChooseType::kSkin: {
      // 皮肤名在 Eqp.img/ClassicWorld/Skin 下；head id 仍用于角色贴图。
      auto view = g_character_.head |
                  std::views::drop_while([](char16_t c) { return c == u'0'; });
      std::u16string skin_id(view.begin(), view.end());
      static auto skin_node =
          WzResource::LoadStringNode(u"Eqp.img/ClassicWorld/Skin");
      auto name_node = skin_node->get_child(skin_id)->get_child(u"name");
      item_name = static_cast<wz::Property<std::u16string>*>(name_node)->get();
      if (choose_index_ == 4) {
        t = WzResource::LoadTexture(WzResource::ui_->find(
            "Login.img/NewChar/customize/canvas:skincolor_selected"));
      } else {
        t = WzResource::LoadTexture(WzResource::ui_->find(
            "Login.img/NewChar/customize/canvas:skincolor"));
      }
      pos = {35, 102};
      break;
    }
    case ChooseType::kTop: {
      item_name = EquipGameInstance::LoadEquipName(g_character_.coat->id);
      if (choose_index_ == 5) {
        t = WzResource::LoadTexture(WzResource::ui_->find(
            "Login.img/NewChar/customize/canvas:top_selected"));
      } else {
        t = WzResource::LoadTexture(
            WzResource::ui_->find("Login.img/NewChar/customize/canvas:top"));
      }
      pos = {35, 120};
      break;
    }
    case ChooseType::kBottom: {
      item_name = EquipGameInstance::LoadEquipName(g_character_.pant->id);
      if (choose_index_ == 6) {
        t = WzResource::LoadTexture(WzResource::ui_->find(
            "Login.img/NewChar/customize/canvas:bottom_selected"));
      } else {
        t = WzResource::LoadTexture(
            WzResource::ui_->find("Login.img/NewChar/customize/canvas:bottom"));
      }
      pos = {35, 138};
      break;
    }
    case ChooseType::kShoes: {
      item_name = EquipGameInstance::LoadEquipName(g_character_.shoes->id);
      if (choose_index_ == 7) {
        t = WzResource::LoadTexture(WzResource::ui_->find(
            "Login.img/NewChar/customize/canvas:shoes_selected"));
      } else {
        t = WzResource::LoadTexture(
            WzResource::ui_->find("Login.img/NewChar/customize/canvas:shoes"));
      }
      pos = {35, 156};
      break;
    }
    case ChooseType::kWeapon: {
      item_name = EquipGameInstance::LoadEquipName(g_character_.weapon->id);
      if (choose_index_ == 8) {
        t = WzResource::LoadTexture(WzResource::ui_->find(
            "Login.img/NewChar/customize/canvas:weapon_selected"));
      } else {
        t = WzResource::LoadTexture(
            WzResource::ui_->find("Login.img/NewChar/customize/canvas:weapon"));
      }
      pos = {35, 174};
      break;
    }
  }
  SDL_FRect pos_rect{
      cx + pos.x,
      cy + pos.y,
      static_cast<float>(t->w),
      static_cast<float>(t->h),
  };
  Window::Render(t, nullptr, &pos_rect);

  Freetype::LoadSize(13);
  Freetype::LoadColor(0, 0, 0, 255);
  auto dx = Freetype::LoadW(item_name);
  Freetype::DrawLine(item_name, pos_rect.x + 175 - dx / 2, pos_rect.y);
}

void CharacterCreateUiSystem::RenderCustom() {
  static auto backgrnd = WzResource::LoadTexture(
      WzResource::ui_->find(u"Login.img/NewChar/customize/animOpen/3"));
  auto pos = LoadPos();
  auto& camera = CameraGameInstance::camera_;
  auto cx = -440 - camera.x;
  auto cy = -1370 - camera.y;
  SDL_FRect pos_rect{
      cx,
      cy,
      static_cast<float>(backgrnd->w),
      static_cast<float>(backgrnd->h),
  };
  Window::Render(backgrnd, nullptr, &pos_rect);

  RenderCustomItem(cx, cy, ChooseType::kGender);
  RenderCustomItem(cx, cy, ChooseType::kFace);
  RenderCustomItem(cx, cy, ChooseType::kHairstyle);
  RenderCustomItem(cx, cy, ChooseType::kHaircolor);
  RenderCustomItem(cx, cy, ChooseType::kSkin);
  RenderCustomItem(cx, cy, ChooseType::kTop);
  RenderCustomItem(cx, cy, ChooseType::kBottom);
  RenderCustomItem(cx, cy, ChooseType::kShoes);
  RenderCustomItem(cx, cy, ChooseType::kWeapon);
}

void CharacterCreateUiSystem::RenderName() {
  name_.Render();
}

bool CharacterCreateUiSystem::Render() {
  RenderCustom();
  RenderStat();
  RenderUI();
  RenderCharacter();
  RenderBackgrnd();
  RenderBanner();
  RenderName();
  return true;
}

bool CharacterCreateUiSystem::BackAnimate() {
  name_.Close();
  if (LoginUiSystem::CameraAnimate(-80, -479)) {
    CharacterChooseSystemInstance::Enter();
    return false;
  }
  return true;
}

void CharacterCreateUiSystem::EventButtonBack() {
  AudioGameInstance::PlayNow(u"UI.img/ScrollUp");
  CharacterChooseUiSystem::choose_ = std::nullopt;

  CharacterCreateSystemInstance::Enter();
  System::logic_systems_.push_back(BackAnimate);
  System::render_systems_ = {
      LoginSystemInstance::RenderGame,
      CharacterChooseUiSystem::Render,
      CursorRenderSystem::Render,
  };
  System::event_systems_ = {};
}

std::vector<std::u16string> CharacterCreateUiSystem::LoadHaircolors() {
  std::vector<std::u16string> r;
  static auto haircolors = WzResource::ui_->find(u"Login.img/HairColorName");
  for (auto [k, v] : *haircolors->get_children()) {
    r.push_back(TranslateHairColor(
        static_cast<wz::Property<std::u16string>*>(v[0])->get()));
  }
  return r;
}

// 可选皮肤号：Etc/MakeCharInfo.img/0/info/skin/<n>/id 减 12000（maplegd
// login.py 的 CreationRules.skins = id − 12000，按子节点序号排）。本数据是
// 0,1,2,3,7,8 —— 7「白皙」和 8「土色」之前硬编码 0..3 时选不到。
// 皮肤号直接写在 head / body id 的末位（00012000 / 00002000），所以这里返回
// 的是一位数字。取不到数据时退回 0..3。
std::vector<char16_t> CharacterCreateUiSystem::LoadSkinColors() {
  std::vector<char16_t> skins;
  if (WzResource::etc_ != nullptr) {
    auto* root = WzResource::etc_->find(u"MakeCharInfo.img/0/info/skin");
    if (root != nullptr && root->get_children() != nullptr) {
      std::vector<std::pair<int, char16_t>> found;
      int fallback_index = 0;
      for (const auto& [key, nodes] : *root->get_children()) {
        if (nodes.empty() || nodes[0] == nullptr) {
          continue;
        }
        auto* id_node = nodes[0]->get_child(u"id");
        if (id_node == nullptr || id_node->type != wz::Type::Int) {
          continue;
        }
        const int id = static_cast<wz::Property<int32_t>*>(id_node)->get();
        const int skin = id - 12000;
        if (skin < 0 || skin > 9) {
          continue;
        }
        int index = fallback_index;
        try {
          index = std::stoi(std::string(key.begin(), key.end()));
        } catch (...) {
          // 子节点名不是数字时按出现顺序排。
        }
        found.emplace_back(index, static_cast<char16_t>(u'0' + skin));
        ++fallback_index;
      }
      std::ranges::sort(found, {}, &std::pair<int, char16_t>::first);
      for (const auto& entry : found) {
        skins.push_back(entry.second);
      }
    }
  }
  if (skins.empty()) {
    skins = {u'0', u'1', u'2', u'3'};
  }
  return skins;
}

void CharacterCreateUiSystem::ResetCharacter(bool g) {
  gender_ = g;

  auto& g_character = CharacterCreateUiSystem::g_character_;
  g_character.gender = g ? 1 : 0;
  g_character.job = u"000";
  g_character.level = 1;
  CharacterGameInstance::AddBody(g_character, u"00002000");
  CharacterGameInstance::AddHead(g_character, u"00012000");
  CharacterGameInstance::AddEar(g_character, u"humanEar");
  CharacterGameInstance::AddFace(g_character, LoadDefaultFace()[0]);
  CharacterGameInstance::AddHair(g_character, LoadDefaultHair()[0]);
  CharacterGameInstance::AddCoat(g_character, LoadDefaultTop()[0]);
  CharacterGameInstance::AddPants(g_character, LoadDefaultBottom()[0]);
  CharacterGameInstance::AddShoes(g_character, LoadDefaultShoes()[0]);

  CharacterGameInstance::AddWeapon(g_character, LoadDefaultWeapon()[0]);
  CharacterLogicSystem::RunStandAction(g_character);
  g_character.flip = 1;
  g_character.name = u"";
}

std::vector<std::u16string> CharacterCreateUiSystem::LoadDefaultFace() {
  std::vector<std::u16string> faces;
  if (!gender_) {
    faces = {u"00020000", u"00020001", u"00020002"};
  } else {
    faces = {u"00021000", u"00021001", u"00021002"};
  }
  return faces;
}

void CharacterCreateUiSystem::EventButtonFacePrev() {
  auto faces = LoadDefaultFace();
  auto face_id = g_character_.face.id;
  auto it = std::ranges::find(faces, face_id);
  if (it != faces.end()) {
    // 计算前一个迭代器（循环）
    auto prev_it = (it == faces.begin()) ? (faces.end() - 1) : (it - 1);
    CharacterGameInstance::AddFace(g_character_, *prev_it);
  }
}

void CharacterCreateUiSystem::EventButtonFaceNext() {
  auto faces = LoadDefaultFace();
  auto face_id = g_character_.face.id;
  auto it = std::ranges::find(faces, face_id);
  if (it != faces.end()) {
    auto next_it = (it + 1 == faces.end()) ? faces.begin() : (it + 1);
    CharacterGameInstance::AddFace(g_character_, *next_it);
  }
}

std::vector<std::u16string> CharacterCreateUiSystem::LoadDefaultHair() {
  std::vector<std::u16string> hairs;
  if (!gender_) {
    hairs = {u"00030000", u"00030020", u"00030030"};
  } else {
    hairs = {u"00031000", u"00031040", u"00031050"};
  }
  return hairs;
}

void CharacterCreateUiSystem::EventButtonHairPrev() {
  auto hairs = LoadDefaultHair();
  auto hair_id = g_character_.hair;
  hair_id.back() = u'0';
  auto it = std::ranges::find(hairs, hair_id);
  if (it != hairs.end()) {
    auto prev_it = (it == hairs.begin()) ? (hairs.end() - 1) : (it - 1);
    CharacterGameInstance::AddHair(g_character_, *prev_it);
  }
}

void CharacterCreateUiSystem::EventButtonHairNext() {
  auto hairs = LoadDefaultHair();
  auto hair_id = g_character_.hair;
  hair_id.back() = u'0';
  auto it = std::ranges::find(hairs, hair_id);
  if (it != hairs.end()) {
    auto next_it = (it + 1 == hairs.end()) ? hairs.begin() : (it + 1);
    CharacterGameInstance::AddHair(g_character_, *next_it);
  }
}

void CharacterCreateUiSystem::EventButtonHairColorPrev() {
  auto hair_id = g_character_.hair;
  auto back = hair_id.back();
  if (back > u'0') {
    back -= 1;
  } else {
    back = u'7';
  }
  hair_id.back() = back;
  CharacterGameInstance::AddHair(g_character_, hair_id);
}

void CharacterCreateUiSystem::EventButtonHairColorNext() {
  auto hair_id = g_character_.hair;
  auto back = hair_id.back();
  if (back < u'7') {
    back += 1;
  } else {
    back = u'0';
  }
  hair_id.back() = back;
  CharacterGameInstance::AddHair(g_character_, hair_id);
}

void CharacterCreateUiSystem::EventButtonSkinColorPrev() {
  auto skins = LoadSkinColors();
  auto head_id = g_character_.head;
  auto body_id = g_character_.body;
  auto it = std::ranges::find(skins, head_id.back());
  // 当前皮肤不在表里时落到表的最后一项；否则上一项（到头回绕）。
  if (it == skins.end()) {
    it = skins.end() - 1;
  } else if (it == skins.begin()) {
    it = skins.end() - 1;
  } else {
    --it;
  }
  head_id.back() = *it;
  body_id.back() = *it;
  CharacterGameInstance::AddBody(g_character_, body_id);
  CharacterGameInstance::AddHead(g_character_, head_id);
}

void CharacterCreateUiSystem::EventButtonSkinColorNext() {
  auto skins = LoadSkinColors();
  auto head_id = g_character_.head;
  auto body_id = g_character_.body;
  auto it = std::ranges::find(skins, head_id.back());
  // 当前皮肤不在表里时落到表的第一项；否则下一项（到尾回绕）。
  if (it == skins.end()) {
    it = skins.begin();
  } else {
    ++it;
    if (it == skins.end()) {
      it = skins.begin();
    }
  }
  head_id.back() = *it;
  body_id.back() = *it;
  CharacterGameInstance::AddBody(g_character_, body_id);
  CharacterGameInstance::AddHead(g_character_, head_id);
}

std::vector<std::u16string> CharacterCreateUiSystem::LoadDefaultTop() {
  std::vector<std::u16string> tops;
  if (!gender_) {
    tops = {u"01040001", u"01040002", u"01040003"};
  } else {
    tops = {u"01041001", u"01041002", u"01041003", u"01041004"};
  }
  return tops;
}

void CharacterCreateUiSystem::EventButtonTopPrev() {
  auto tops = LoadDefaultTop();
  auto top_id = g_character_.coat->id;
  auto it = std::ranges::find(tops, top_id);
  if (it != tops.end()) {
    auto prev_it = (it == tops.begin()) ? (tops.end() - 1) : (it - 1);
    CharacterGameInstance::AddCoat(g_character_, *prev_it);
  }
}

void CharacterCreateUiSystem::EventButtonTopNext() {
  auto tops = LoadDefaultTop();
  auto top_id = g_character_.coat->id;
  auto it = std::ranges::find(tops, top_id);
  if (it != tops.end()) {
    auto next_it = (it + 1 == tops.end()) ? tops.begin() : (it + 1);
    CharacterGameInstance::AddCoat(g_character_, *next_it);
  }
}

std::vector<std::u16string> CharacterCreateUiSystem::LoadDefaultBottom() {
  std::vector<std::u16string> bottom;
  if (!gender_) {
    bottom = {u"01060001", u"01060002"};
  } else {
    bottom = {u"01061001", u"01061002"};
  }
  return bottom;
}

void CharacterCreateUiSystem::EventButtonBottomPrev() {
  auto bottoms = LoadDefaultBottom();
  auto pant_id = g_character_.pant->id;
  auto it = std::ranges::find(bottoms, pant_id);
  if (it != bottoms.end()) {
    auto prev_it = (it == bottoms.begin()) ? (bottoms.end() - 1) : (it - 1);
    CharacterGameInstance::AddPants(g_character_, *prev_it);
  }
}

void CharacterCreateUiSystem::EventButtonBottomNext() {
  auto bottoms = LoadDefaultBottom();
  auto pant_id = g_character_.pant->id;
  auto it = std::ranges::find(bottoms, pant_id);
  if (it != bottoms.end()) {
    auto next_it = (it + 1 == bottoms.end()) ? bottoms.begin() : (it + 1);
    CharacterGameInstance::AddPants(g_character_, *next_it);
  }
}

std::vector<std::u16string> CharacterCreateUiSystem::LoadDefaultShoes() {
  std::vector<std::u16string> shoes;
  shoes = {u"01072000", u"01072001", u"01072002", u"01072003"};
  return shoes;
}

void CharacterCreateUiSystem::EventButtonShoesPrev() {
  auto shoes = LoadDefaultShoes();
  auto shoes_id = g_character_.shoes->id;
  auto it = std::ranges::find(shoes, shoes_id);
  if (it != shoes.end()) {
    auto prev_it = (it == shoes.begin()) ? (shoes.end() - 1) : (it - 1);
    CharacterGameInstance::AddShoes(g_character_, *prev_it);
  }
}

void CharacterCreateUiSystem::EventButtonShoesNext() {
  auto shoes = LoadDefaultShoes();
  auto shoes_id = g_character_.shoes->id;
  auto it = std::ranges::find(shoes, shoes_id);
  if (it != shoes.end()) {
    auto next_it = (it + 1 == shoes.end()) ? shoes.begin() : (it + 1);
    CharacterGameInstance::AddShoes(g_character_, *next_it);
  }
}

std::vector<std::u16string> CharacterCreateUiSystem::LoadDefaultWeapon() {
  std::vector<std::u16string> weapon;
  weapon = {u"01302000", u"01312000", u"01322000"};
  return weapon;
}

void CharacterCreateUiSystem::EventButtonWeaponPrev() {
  auto weapons = LoadDefaultWeapon();
  auto weapon_id = g_character_.weapon->id;
  auto it = std::ranges::find(weapons, weapon_id);
  if (it != weapons.end()) {
    auto prev_it = (it == weapons.begin()) ? (weapons.end() - 1) : (it - 1);
    CharacterGameInstance::AddWeapon(g_character_, *prev_it);
  }
}

void CharacterCreateUiSystem::EventButtonWeaponNext() {
  auto weapons = LoadDefaultWeapon();
  auto weapon_id = g_character_.weapon->id;
  auto it = std::ranges::find(weapons, weapon_id);
  if (it != weapons.end()) {
    auto next_it = (it + 1 == weapons.end()) ? weapons.begin() : (it + 1);
    CharacterGameInstance::AddWeapon(g_character_, *next_it);
  }
}

void CharacterCreateUiSystem::EventButtonStrInc() {
  if (remain_point_ > 0) {
    str_point_++;
    remain_point_--;
  }
}

void CharacterCreateUiSystem::EventButtonStrDec() {
  if (str_point_ > 4) {
    str_point_--;
    remain_point_++;
  }
}

void CharacterCreateUiSystem::EventButtonDexInc() {
  if (remain_point_ > 0) {
    dex_point_++;
    remain_point_--;
  }
}

void CharacterCreateUiSystem::EventButtonDexDec() {
  if (dex_point_ > 4) {
    dex_point_--;
    remain_point_++;
  }
}

void CharacterCreateUiSystem::EventButtonIntInc() {
  if (remain_point_ > 0) {
    int_point_++;
    remain_point_--;
  }
}

void CharacterCreateUiSystem::EventButtonIntDec() {
  if (int_point_ > 4) {
    int_point_--;
    remain_point_++;
  }
}

void CharacterCreateUiSystem::EventButtonLukInc() {
  if (remain_point_ > 0) {
    luk_point_++;
    remain_point_--;
  }
}

void CharacterCreateUiSystem::EventButtonLukDec() {
  if (luk_point_ > 4) {
    luk_point_--;
    remain_point_++;
  }
}

void CharacterCreateUiSystem::EventButtonGenderToggle() {
  ResetCharacter(!gender_);
}

bool CharacterCreateUiSystem::EventButtonCustom(SDL_Event* event) {
  auto& camera = CameraGameInstance::camera_;
  auto cx = -440 - camera.x;
  auto cy = -1370 - camera.y;
  cx += 35;
  cy += 30;
  for (uint8_t i = 0; i <= 8; i++) {
    SDL_FRect pos_rect{cx, cy + 18 * i, 256, 17};
    auto& mouse_pos = Window::mouse_pos_;
    if (SDL_PointInRectFloat(&mouse_pos, &pos_rect) && choose_index_ != i) {
      choose_index_ = i;
      return true;
    }
  }
  return false;
}

void CharacterCreateUiSystem::EventButtonOk() {
  // check size
  auto& characters = CharacterChooseUiSystem::characters_;
  if (characters.size() >= 3) {
    LoginNoticeSystemInstance::Enter(
        LoginNoticeSystemInstance::NoticeType::kCharacterFull, nullptr);
    AudioGameInstance::PlayNow(u"UI.img/DlgNotice");
    return;
  }
  // check name
  auto& name_text = name_.text;
  if (name_text.empty()) {
    LoginNoticeSystemInstance::Enter(
        LoginNoticeSystemInstance::NoticeType::kCharacternameError, nullptr);
    AudioGameInstance::PlayNow(u"UI.img/DlgNotice");
    return;
  }
  // check ap
  if (remain_point_ != 0) {
    LoginNoticeSystemInstance::Enter(
        LoginNoticeSystemInstance::NoticeType::kCharacterUseAp, nullptr);
    AudioGameInstance::PlayNow(u"UI.img/DlgNotice");
    return;
  }
  for (auto ch : name_text) {
    if (SDL_ispunct(static_cast<int>(ch)) ||
        SDL_isspace(static_cast<int>(ch))) {
      // 名字不能为空
      LoginNoticeSystemInstance::Enter(
          LoginNoticeSystemInstance::NoticeType::kCharacternameError, nullptr);
      AudioGameInstance::PlayNow(u"UI.img/DlgNotice");
      return;
    }
  }
  for (auto g : characters) {
    if (g.name == name_text) {
      // 名字重复
      LoginNoticeSystemInstance::Enter(
          LoginNoticeSystemInstance::NoticeType::kCharacternameUsed, nullptr);
      AudioGameInstance::PlayNow(u"UI.img/DlgNotice");
      return;
    }
  }
  AudioGameInstance::PlayNow(u"UI.img/ScrollUp");

  // 生成人物唯一标识：高32位=创建时间戳(秒)，低32位=随机数。
  {
    auto seconds = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count());
    std::random_device rd;
    uint64_t rnd = static_cast<uint32_t>(rd());
    g_character_.id = (seconds << 32) | rnd;
  }

  g_character_.name = name_text;
  g_character_.gender = gender_ ? 1 : 0;
  characters.push_back(g_character_);

  CharacterSaveData cs{};
  cs.character = g_character_;
  cs.ap.hp_ap = 0;
  cs.ap.mp_ap = 0;
  cs.hp = 50;
  cs.mp = 5;
  cs.exp = 0;
  cs.keys = KeyboardGameInstance::DefaultKeys();

  cs.ap.str_ap = str_point_;
  cs.ap.dex_ap = dex_point_;
  cs.ap.int_ap = int_point_;
  cs.ap.luk_ap = luk_point_;

  cs.map_id = 1;
  cs.remain_sp = {1};

  GameSaveSystemInstance::save_.characters.push_back(std::move(cs));

  CharacterCreateSystemInstance::Enter();
  EventButtonBack();
}

void CharacterCreateUiSystem::EventButtonCancel() {
  EventButtonBack();
}

bool CharacterCreateUiSystem::EventUI(SDL_Event* event) {
  if (EventButtonCustom(event)) {
    return true;
  }
  return DispatchButtonClick(GetComponent(), true);
}

bool CharacterCreateUiSystem::Event(SDL_Event* event) {
  name_.Event(event);
  if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
      event->button.button == SDL_BUTTON_RIGHT &&
      TextInput::ContextMenuIsOpen()) {
    return false;
  }
  bool r = true;
  switch (event->type) {
    case SDL_EVENT_KEY_DOWN: {
      auto scan_code = event->key.scancode;
      switch (scan_code) {
        case SDL_SCANCODE_ESCAPE: {
          return false;
          break;
        }
        default: {
          break;
        }
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        r = false;
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        r = !EventUI(event);
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      break;
    }
    default: {
      break;
    }
  }

  return r;
}

bool CharacterCreateUiSystem::Run() {
  CharacterLogicSystem::RunAnimate(g_character_);
  return true;
}

}  // namespace sdlms
