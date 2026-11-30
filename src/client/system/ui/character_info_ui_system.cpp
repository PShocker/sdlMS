#include "src/client/system/ui/character_info_ui_system.h"



#include "src/client/game/game_item.h"

#include "src/client/game_instance/audio_game_instance.h"

#include "src/client/game_instance/camera_game_instance.h"

#include "src/client/game_instance/cursor_game_instance.h"

#include "src/client/system/ui/trade_ui_system.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/game_instance/character_game_instance.h"

#include "src/client/game_instance/equip_game_instance.h"

#include "src/client/game_instance/pet_game_instance.h"

#include "src/client/system/logic/character_logic_system.h"

#include "src/client/system/render/character_render_system.h"

#include "src/client/system/render/cursor_render_system.h"

#include "src/client/system/system.h"

#include "src/client/system/ui/component/ui_component.h"

#include "src/client/system/ui/component/scroll.h"

#include "src/client/system/ui/tooltip_ui_system.h"

#include "src/client/window/window.h"

#include "src/common/freetype/freetype.h"

#include "src/common/request/client_request.h"

#include "src/common/wz/wz_resource.h"



#include <SDL3/SDL_rect.h>

#include <wz/Node.h>

#include <wz/Property.h>



#include <algorithm>

#include <cstdint>

#include <ranges>

#include <string>

#include <vector>



namespace sdlms {



// 宠物页（CharacterInfo.img/PetInfo）的全部坐标都从 WZ 读：整层偏移
// vector:wndOffset，面板 backgrnd_detail 的 origin，四行 vector:*，
// 以及 labelOffset；下面的结构体只在第一次用到时查一次。
struct PetInfoLayout {
  SDL_FPoint layer{0, 155};   // vector:wndOffset
  SDL_FPoint panel{8, 7};      // -origin(backgrnd_detail)
  SDL_FPoint panel_size{302, 113};
  SDL_FPoint type{208, 8};
  SDL_FPoint level{208, 27};
  SDL_FPoint closeness{208, 46};
  SDL_FPoint fullness{208, 65};
  SDL_FPoint pet{67, 90};
  SDL_FPoint name{67, 100};
  SDL_FPoint equip{129, 85};
  SDL_FPoint hide{245, 133};   // -origin(button:hide/normal/0)
  int label_offset = -45;      // PetInfo/labelOffset
};

const PetInfoLayout& LoadPetInfoLayout() {
  static const PetInfoLayout layout = [] {
    PetInfoLayout l;
    auto node = [](const char16_t* path) {
      return WzResource::ui_->find(path);
    };
    auto vec = [&](const char16_t* path, SDL_FPoint fallback) {
      auto* n = node(path);
      if (n != nullptr && n->type == wz::Type::Vector2D) {
        return WzResource::LoadFpoint(n);
      }
      return fallback;
    };
    l.layer = vec(u"CharacterInfo.img/PetInfo/vector:wndOffset", l.layer);
    l.type = vec(u"CharacterInfo.img/PetInfo/vector:type", l.type);
    l.level = vec(u"CharacterInfo.img/PetInfo/vector:level", l.level);
    l.closeness =
        vec(u"CharacterInfo.img/PetInfo/vector:closeness", l.closeness);
    l.fullness = vec(u"CharacterInfo.img/PetInfo/vector:fullness", l.fullness);
    l.pet = vec(u"CharacterInfo.img/PetInfo/vector:pet", l.pet);
    l.name = vec(u"CharacterInfo.img/PetInfo/vector:name", l.name);
    l.equip = vec(u"CharacterInfo.img/PetInfo/vector:equip", l.equip);

    if (auto* panel = WzResource::LoadTexture(
            node(u"CharacterInfo.img/PetInfo/backgrnd_detail"))) {
      l.panel_size = {static_cast<float>(panel->w),
                      static_cast<float>(panel->h)};
    }
    if (auto* p = node(u"CharacterInfo.img/PetInfo/backgrnd_detail")) {
      if (auto* o = p->get_child(u"origin")) {
        auto v = WzResource::LoadFpoint(o);
        l.panel = {-v.x, -v.y};
      }
    }
    if (auto* h = node(u"CharacterInfo.img/PetInfo/button:hide/normal/0")) {
      if (auto* o = h->get_child(u"origin")) {
        auto v = WzResource::LoadFpoint(o);
        l.hide = {-v.x, -v.y};
      }
    }
    if (auto* n = node(u"CharacterInfo.img/PetInfo/labelOffset")) {
      if (n->type == wz::Type::Int) {
        l.label_offset = static_cast<wz::Property<int>*>(n)->get();
      }
    }
    return l;
  }();
  return layout;
}

// 宠物页窗口高度：宠物层偏移 + max(面板底, hide 按钮底) + 窗口底栏 28。
float PetPageHeight() {
  static const float height = [] {
    const auto& l = LoadPetInfoLayout();
    const float panel_bottom = l.panel.y + l.panel_size.y;
    const float hide_bottom = l.hide.y + 16.0f;
    return l.layer.y + std::max(panel_bottom, hide_bottom) + 28.0f;
  }();
  return height;
}

SDL_FPoint CharacterInfoUiSystem::LoadWh() {

  // 打开宠物页时窗口整体加高（信息页 183 + 宠物层）。
  return SDL_FPoint{320, pet_ ? PetPageHeight() : 183};

}



const static SDL_FPoint item_lt{316, 0};




void CharacterInfoUiSystem::RenderBackgrnd() {

  static auto backgrnd = WzResource::LoadTexture(

      WzResource::ui_->find(u"CharacterInfo.img/RemoteInfo/backgrnd"));

  SDL_FRect pos_rect{

      static_cast<float>((int)pos_.x),

      static_cast<float>((int)pos_.y),

      static_cast<float>(backgrnd->w),

      static_cast<float>(backgrnd->h),

  };

  const float bg_x = std::floor(pos_.x);
  const float bg_y = std::floor(pos_.y);

  if (!pet_) {
    SDL_RenderTexture(Window::renderer_, backgrnd, nullptr, &pos_rect);
  } else {
    // 宠物页窗口加高：标题栏(0..49) + 中间拉伸的白色内容区 + 底栏(155..183)。
    // 内容区在竖直方向是纯色，用 50..150 这段平铺即可无缝。
    constexpr float kHeadH = 49.0f;
    constexpr float kFootH = 28.0f;
    const float wh = PetPageHeight();
    SDL_FRect src_head{0, 0, static_cast<float>(backgrnd->w), kHeadH};
    SDL_FRect dst_head{bg_x, bg_y, static_cast<float>(backgrnd->w), kHeadH};
    SDL_RenderTexture(Window::renderer_, backgrnd, &src_head, &dst_head);

    SDL_FRect src_body{0, 50, static_cast<float>(backgrnd->w), 100};
    SDL_FRect dst_body{bg_x, bg_y + kHeadH, static_cast<float>(backgrnd->w),
                       wh - kHeadH - kFootH};
    SDL_RenderTextureTiled(Window::renderer_, backgrnd, &src_body, 1, &dst_body);

    SDL_FRect src_foot{0, 155, static_cast<float>(backgrnd->w), kFootH};
    SDL_FRect dst_foot{bg_x, bg_y + wh - kFootH,
                       static_cast<float>(backgrnd->w), kFootH};
    SDL_RenderTexture(Window::renderer_, backgrnd, &src_foot, &dst_foot);
  }

  static auto backgrnd_detail = WzResource::LoadTexture(

      WzResource::ui_->find(u"CharacterInfo.img/RemoteInfo/backgrnd_detail"));

  pos_rect = {

      static_cast<float>((int)pos_.x + 8),

      static_cast<float>((int)pos_.y + 25),

      static_cast<float>(backgrnd_detail->w),

      static_cast<float>(backgrnd_detail->h),

  };

  SDL_RenderTexture(Window::renderer_, backgrnd_detail, nullptr, &pos_rect);



  if (item_) {

    static auto backgrnd_item = WzResource::LoadTexture(

        WzResource::ui_->find(u"CharacterInfo.img/ItemList/backgrnd"));

    pos_rect = {

        (int)pos_.x + item_lt.x,

        (int)pos_.y + item_lt.y,

        static_cast<float>(backgrnd_item->w),

        static_cast<float>(backgrnd_item->h),

    };

    SDL_RenderTexture(Window::renderer_, backgrnd_item, nullptr, &pos_rect);

  }

}



// 被查看的角色有没有宠物（自己看在场宠物，别人看同步过来的宠物）。
static bool HasViewedPet() {
  const auto& viewed = CharacterInfoUiSystem::character_;
  if (viewed.name.empty()) {
    return false;
  }
  if (viewed.name == CharacterGameInstance::self_.name) {
    return !PetGameInstance::data_.empty();
  }
  for (auto&& [client_id, other] : CharacterGameInstance::others_) {
    if (other.g_character.name != viewed.name) {
      continue;
    }
    return PetGameInstance::others_.contains(client_id);
  }
  return false;
}

UIComponents& CharacterInfoUiSystem::GetComponent() {

  components_.clear();

  auto wh = LoadWh();

  std::vector<wz::Node*> buttons_nodes = {

      WzResource::ui_->find(u"CharacterInfo.img/RemoteInfo/button:party"),

      WzResource::ui_->find(u"CharacterInfo.img/RemoteInfo/button:trade"),

      WzResource::ui_->find(

          u"CharacterInfo.img/RemoteInfo/button:toggleItemlist"),

      WzResource::ui_->find(

          u"CharacterInfo.img/RemoteInfo/button:showCitizenship"),

      WzResource::ui_->find(u"CharacterInfo.img/RemoteInfo/button:upPop"),

      WzResource::ui_->find(u"CharacterInfo.img/RemoteInfo/button:downPop"),

      WzResource::ui_->find(u"CharacterInfo.img/RemoteInfo/button:showPet"),

      WzResource::ui_->find(u"Basic.img/BtClose"),

  };

  std::vector<SDL_FRect> buttons_rect = {

      SDL_FRect{130, 133, 89, 16},      //

      SDL_FRect{223, 133, 89, 16},      //

      SDL_FRect{214, 26, 80, 16},       //

      SDL_FRect{130, 26, 80, 16},       //

      SDL_FRect{285, 94, 12, 12},       //

      SDL_FRect{298, 94, 12, 12},       //

      SDL_FRect{245, 160, 67, 16},      //

      SDL_FRect{wh.x - 20, 7, 12, 12},  //

  };

  std::vector<Button::Callback> callbacks = {

      EventButtonParty,       EventButtonTrade,  EventButtonToggleitem,

      EventButtonCitizenship, EventButtonUpFame, EventButtonDowmFame,

      EventButtonShowPet,     EventClose,

  };

  if (item_) {

    buttons_nodes.push_back(

        WzResource::ui_->find(u"CharacterInfo.img/ItemList/button:hide"));

    buttons_rect.push_back(SDL_FRect{227 + item_lt.x, 7 + item_lt.y, 12, 12});

    callbacks.push_back(EventButtonToggleitemHide);

  }

  if (pet_) {

    // 宠物页里 showPet 会被底下的宠物面板盖住，由 PetInfo/button:hide 取代。
    // 它固定在第 6 个（party/trade/toggleItemlist/citizenship/upPop/downPop 之后）。
    constexpr size_t kShowPetIndex = 6;
    if (buttons_nodes.size() > kShowPetIndex) {
      buttons_nodes.erase(buttons_nodes.begin() + kShowPetIndex);
      buttons_rect.erase(buttons_rect.begin() + kShowPetIndex);
      callbacks.erase(callbacks.begin() + kShowPetIndex);
    }

    // 宠物层里的 hide 按钮：位置取 button:hide/normal/0 的 origin。
    const auto& layout = LoadPetInfoLayout();
    buttons_nodes.push_back(
        WzResource::ui_->find(u"CharacterInfo.img/PetInfo/button:hide"));
    buttons_rect.push_back(SDL_FRect{layout.layer.x + layout.hide.x,
                                     layout.layer.y + layout.hide.y, 67, 16});
    callbacks.push_back(EventButtonHidePet);

  }



  // 没有宠物时 showPet 按钮置灰（画 disabled/0，且不响应点击）。
  const bool enable_show_pet = HasViewedPet();
  auto* show_pet_node =
      WzResource::ui_->find(u"CharacterInfo.img/RemoteInfo/button:showPet");

  for (size_t i = 0; i < buttons_nodes.size(); ++i) {

    SDL_FRect rect = buttons_rect[i];

    rect.x += pos_.x;

    rect.y += pos_.y;

    rect.x = (int)rect.x;

    rect.y = (int)rect.y;

    components_.push_back(

        Button{.node = buttons_nodes[i],

               .rect = rect,

               .callback = callbacks[i],

               .enable = buttons_nodes[i] != show_pet_node || enable_show_pet,

               .focused = CursorGameInstance::cursor_ui_ == Render &&

                          !CursorGameInstance::modal_overlay_});

  }



  if (item_) {

    const SDL_FPoint lt{225 + item_lt.x, 31 + item_lt.y};

    const uint32_t length = 115;

    auto v = EquipGameInstance::LoadEquips(character_).size();

    auto v2 = EquipGameInstance::LoadDecos(character_).size();

    auto size = v + v2;

    auto cursor_in = CursorGameInstance::cursor_ui_;

    bool top = cursor_in == Render && !CursorGameInstance::modal_overlay_;

    Scroll scroll(item_page_, static_cast<uint32_t>(size), length, 3);

    scroll.pos = {static_cast<float>((int)pos_.x + lt.x),

                  static_cast<float>((int)pos_.y + lt.y)};

    scroll.top = top;

    components_.push_back(scroll);

  }

  return components_;

}





void CharacterInfoUiSystem::RenderCharacter() {

  auto& camera = CameraGameInstance::camera_;

  character_.pos.x = int(camera.x + pos_.x + 68);

  character_.pos.y = int(camera.y + pos_.y + 119);

  CharacterRenderSystem::RenderCharacter(character_);

}



void CharacterInfoUiSystem::RenderText() {

  Freetype::LoadAligned(true);

  Freetype::LoadSize(12);

  const auto label_offset = -43;

  // name

  auto charname = character_.name;

  auto w = Freetype::LoadW(charname);

  Freetype::LoadColor(255, 255, 255, 255);

  auto x = int(pos_.x + 67 - w / 2);

  Freetype::DrawLine(charname, x, int(pos_.y + 127));



  Freetype::LoadColor(0, 0, 0, 255);

  // level

  auto level = character_.level;

  std::string level2 = std::to_string(level);

  std::u16string level3{level2.begin(), level2.end()};

  x = int(pos_.x + 208);

  Freetype::DrawLine(level3, x, int(pos_.y + 53));

  x += label_offset;

  std::u16string str =

      WzResource::LoadMSString(u"statLevelUpper", u"LEVEL");

  w = Freetype::LoadW(str);

  Freetype::LoadColor(255, 255, 255, 255);

  Freetype::DrawLine(str, x - w / 2, int(pos_.y + 53));



  Freetype::LoadColor(0, 0, 0, 255);

  // job

  auto job_node =

      WzResource::ms_->get_root()->find(u"String.img/" + character_.job);

  auto job_name = static_cast<wz::Property<std::u16string>*>(job_node)->get();

  Freetype::DrawLine(job_name, int(pos_.x + 208), int(pos_.y + 72));

  str = WzResource::LoadMSString(u"statJobUpper", u"JOB");

  w = Freetype::LoadW(str);

  Freetype::LoadColor(255, 255, 255, 255);

  Freetype::DrawLine(str, x - w / 2, int(pos_.y + 72));



  Freetype::LoadColor(0, 0, 0, 255);

  auto fame = character_.fame;

  std::string fame2 = std::to_string(fame);

  std::u16string fame3{fame2.begin(), fame2.end()};

  Freetype::DrawLine(fame3, int(pos_.x + 208), int(pos_.y + 91));

  str = WzResource::LoadMSString(u"statFameUpper", u"FAME");

  w = Freetype::LoadW(str);

  Freetype::LoadColor(255, 255, 255, 255);

  Freetype::DrawLine(str, x - w / 2, int(pos_.y + 91));

}



void CharacterInfoUiSystem::RenderItems() {

  if (!item_) {

    return;

  }

  const auto line_h = 38;

  auto w = 9;

  auto h = 31;

  auto v = EquipGameInstance::LoadEquips(character_);

  auto v2 = EquipGameInstance::LoadDecos(character_);

  for (uint8_t i = item_page_; i < item_page_ + 3; i++) {

    if (i >= v.size() + v2.size()) {

      break;

    }

    std::u16string itm_id;

    bool cash = false;

    if (i < v.size()) {

      itm_id = v[i].id;

    } else {

      itm_id = v2[i - v.size()].id;

      cash = true;

    }



    static auto entry_back = WzResource::LoadTexture(

        WzResource::ui_->find(u"CharacterInfo.img/ItemListEntry/backgrnd"));



    SDL_FRect pos_rect = {

        static_cast<float>(int(pos_.x + item_lt.x + w)),

        static_cast<float>(

            int(pos_.y + item_lt.y + h + line_h * (i - item_page_))),

        static_cast<float>(entry_back->w),

        static_cast<float>(entry_back->h),

    };

    SDL_RenderTexture(Window::renderer_, entry_back, nullptr, &pos_rect);



    auto info = EquipGameInstance::LoadEquipInfo(itm_id);

    auto texture = WzResource::LoadTexture(info->get_child(u"icon"));

    pos_rect = {

        static_cast<float>(int(pos_.x + item_lt.x + w + (35 - texture->w) / 2)),

        static_cast<float>(int(pos_.y + item_lt.y + h +

                               line_h * (i - item_page_) +

                               (line_h - texture->h) / 2)),

        static_cast<float>(texture->w),

        static_cast<float>(texture->h),

    };

    SDL_RenderTexture(Window::renderer_, texture, nullptr, &pos_rect);



    if (cash) {

      auto cash_icon = WzResource::LoadTexture(

          WzResource::ms_->get_root()->find(u"UI.img/CashItem"));

      SDL_FRect rect = {

          static_cast<float>(int(19 + pos_.x + item_lt.x + w)),

          static_cast<float>(

              int(19 + pos_.y + item_lt.y + h + line_h * (i - item_page_))),

          static_cast<float>(cash_icon->w),

          static_cast<float>(cash_icon->h),

      };

      SDL_RenderTexture(Window::renderer_, cash_icon, nullptr, &rect);

    }



    Freetype::LoadColor(0, 0, 0, 255);



    auto name = EquipGameInstance::LoadEquipName(itm_id);

    if (name.size() > 22) {

      name = name.substr(0, 22) + u"...";

    }

    Freetype::LoadAligned(true);

    Freetype::LoadSize(12);

    auto x = pos_.x + item_lt.x + w + 43;

    auto y = pos_.y + item_lt.y + h + line_h * (i - item_page_) - 1;

    Freetype::DrawLine(name, x, y);



    x = pos_.x + item_lt.x + w + 43;

    y = pos_.y + item_lt.y + h + line_h * (i - item_page_) + 17;

    Freetype::DrawLine(WzResource::LoadMSString(u"statLevel", u"Level"), x,

                       y);



    auto equip_info = EquipGameInstance::LoadEquipInfo(itm_id);

    auto req =

        static_cast<wz::Property<int>*>(equip_info->get_child(u"reqLevel"))

            ->get();

    std::string req2 = std::to_string(req);

    std::u16string req3{req2.begin(), req2.end()};

    x = pos_.x + item_lt.x + w + 79;

    y = pos_.y + item_lt.y + h + line_h * (i - item_page_) + 17;

    Freetype::DrawLine(req3, x, y);



    auto cursor_in = CursorGameInstance::cursor_ui_;

    if (cursor_in != Render) {

      continue;

    }

    auto& mouse_pos = Window::mouse_pos_;

    if (SDL_PointInRectFloat(&mouse_pos, &pos_rect)) {

      if (i < v.size()) {

        item_info_ = v[i];

      } else {

        item_info_ = v2[i - v.size()];

      }

    }

  }

}



bool CharacterInfoUiSystem::RenderItemsInfo() {

  if (item_info_.has_value()) {

    auto& mouse_pos = Window::mouse_pos_;

    SDL_FPoint show_pos = {mouse_pos.x + 15, mouse_pos.y + 15};

    if (std::holds_alternative<GameEquipItem>(item_info_.value())) {

      // 是装备类�?
      auto& equip = std::get<GameEquipItem>(item_info_.value());

      TooltipUiSystem::RenderEquip(equip, show_pos.x, show_pos.y);

    } else {

      auto& equip = std::get<GameDecoItem>(item_info_.value());

      TooltipUiSystem::RenderDeco(equip, show_pos.x, show_pos.y);

    }

  }

  item_info_ = std::nullopt;

  return true;

}



namespace {

// 当前角色信息窗口查看的是谁，就显示谁的宠物。
bool LoadViewedPet(GamePet& pet) {
  const auto& viewed = CharacterInfoUiSystem::character_;
  if (viewed.name.empty()) {
    return false;
  }
  const auto& self = CharacterGameInstance::self_;
  if (viewed.name == self.name) {
    if (PetGameInstance::data_.empty()) {
      return false;
    }
    pet = PetGameInstance::data_.front();
    return true;
  }
  for (auto&& [client_id, other] : CharacterGameInstance::others_) {
    if (other.g_character.name != viewed.name) {
      continue;
    }
    auto it = PetGameInstance::others_.find(client_id);
    if (it == PetGameInstance::others_.end()) {
      return false;
    }
    pet = it->second;
    return true;
  }
  return false;
}

}  // namespace

// CharacterInfo.img/PetInfo：面板 origin(-8,-7)，实际画在窗口 (8,7)；
// 其余位置全部取 vector:*（窗口坐标）：
//   type(208,8) level(208,27) closeness(208,46) fullness(208,65)
//   pet(67,90) name(67,100) equip(129,85)，labelOffset=-45（标签居中在 value.x-45）
void CharacterInfoUiSystem::RenderPetInfo() {
  const auto& layout = LoadPetInfoLayout();

  static auto panel = WzResource::LoadTexture(
      WzResource::ui_->find(u"CharacterInfo.img/PetInfo/backgrnd_detail"));

  const float layer_x = std::floor(pos_.x) + layout.layer.x;
  const float layer_y = std::floor(pos_.y) + layout.layer.y;

  SDL_FRect pos_rect{
      std::floor(layer_x + layout.panel.x),
      std::floor(layer_y + layout.panel.y),
      static_cast<float>(panel->w),
      static_cast<float>(panel->h),
  };
  SDL_RenderTexture(Window::renderer_, panel, nullptr, &pos_rect);

  GamePet pet;
  if (!LoadViewedPet(pet)) {
    return;
  }

  // 面板里固定展示默认动作（stand0 第一帧），不跟随地图上正在播的动作。
  if (auto* node = PetGameInstance::LoadPetNode(pet.id)) {
    auto* action_node = node->get_child(u"stand0");
    auto* frame_node =
        action_node == nullptr ? nullptr : action_node->get_child(u"0");
    if (frame_node != nullptr && frame_node->type == wz::Type::UOL) {
      frame_node = static_cast<wz::Property<wz::WzUOL>*>(frame_node)->get_uol();
    }
    if (frame_node != nullptr && frame_node->get_child(u"origin") != nullptr) {
      auto texture = WzResource::LoadTexture(frame_node);
      auto origin = WzResource::LoadFpoint(frame_node->get_child(u"origin"));
      SDL_FRect pet_rect{
          std::floor(layer_x + layout.pet.x - origin.x),
          std::floor(layer_y + layout.pet.y - origin.y),
          static_cast<float>(texture->w),
          static_cast<float>(texture->h),
      };
      SDL_RenderTextureRotated(Window::renderer_, texture, nullptr, &pet_rect,
                               0, nullptr,
                               pet.flip ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE);
    }
  }

  // 宠物装备（vector:equip 是 32x32 装备格左上角）。
  if (pet.equip_id != 0) {
    auto equip_text = std::format("{:08d}", pet.equip_id);
    auto* info = EquipGameInstance::LoadEquipInfo(
        std::u16string{equip_text.begin(), equip_text.end()});
    if (info != nullptr && info->get_child(u"icon") != nullptr) {
      auto icon = WzResource::LoadTexture(info->get_child(u"icon"));
      SDL_FRect icon_rect{
          std::floor(layer_x + layout.equip.x),
          std::floor(layer_y + layout.equip.y),
          static_cast<float>(icon->w),
          static_cast<float>(icon->h),
      };
      SDL_RenderTexture(Window::renderer_, icon, nullptr, &icon_rect);
    }
  }

  Freetype::LoadAligned(true);
  Freetype::LoadSize(12);

  auto to_u16 = [](uint32_t v) {
    auto str = std::to_string(v);
    return std::u16string{str.begin(), str.end()};
  };

  struct Row {
    std::u16string label;
    SDL_FPoint at;  // vector:<field>，标签用 at.x + labelOffset 居中
    std::u16string value;
  };
  const std::array<Row, 4> rows = {{
      {u"TYPE", layout.type, PetGameInstance::LoadPetName(pet.id)},
      {WzResource::LoadMSString(u"statLevelUpper", u"LEVEL"), layout.level,
       to_u16(pet.level)},
      {u"CLOSENESS", layout.closeness, to_u16(pet.closeness)},
      {u"FULLNESS", layout.fullness, to_u16(pet.fullness)},
  }};
  // 信息页惯例：DrawLine 的 y 取 vector.y - 2（行框顶到字形的偏移）。
  for (const auto& row : rows) {
    const float text_y = layer_y + row.at.y - 2.0f;
    Freetype::LoadColor(255, 255, 255, 255);
    const float label_w = Freetype::LoadW(row.label);
    Freetype::DrawLine(row.label,
                       layer_x + row.at.x + layout.label_offset - label_w / 2,
                       text_y);
    Freetype::LoadColor(0, 0, 0, 255);
    Freetype::DrawLine(row.value, layer_x + row.at.x, text_y);
  }

  // 名字：灰色铭牌上居中（vector:name）。
  Freetype::LoadColor(255, 255, 255, 255);
  const float name_w = Freetype::LoadW(pet.name);
  Freetype::DrawLine(pet.name, layer_x + layout.name.x - name_w / 2,
                     layer_y + layout.name.y - 2);
}

bool CharacterInfoUiSystem::Render() {

  RenderBackgrnd();

  RenderUI();

  RenderCharacter();

  RenderText();

  RenderItems();

  if (pet_) {
    // 宠物页接在信息页下面，信息页内容保持显示。
    RenderPetInfo();
  }

  return true;

}



void CharacterInfoUiSystem::Open() {

  auto it =

      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);

  if (it != System::render_systems_.end()) {

    item_ = false;

    pet_ = false;

    auto wh = LoadWh();

    auto& camera = CameraGameInstance::camera_;

    pos_.x = (camera.w - wh.x) / 2;

    pos_.y = (camera.h - wh.y) / 2;



    CharacterLogicSystem::RunStandAction(character_);

    CharacterLogicSystem::RunFaceAction(character_, u"default");

    character_.flip = 0;



    System::render_systems_.insert(it, Render);

    System::event_systems_.insert(System::event_systems_.begin(), Event);



    EventMotion(nullptr);

  }

}



void CharacterInfoUiSystem::Close() {

  std::erase(System::render_systems_, Render);

  std::erase(System::event_systems_, Event);

  std::erase(System::render_systems_, RenderItemsInfo);

}



void CharacterInfoUiSystem::EventTop() {

  std::erase(System::render_systems_, Render);

  std::erase(System::event_systems_, Event);

  auto it =

      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);

  if (it != System::render_systems_.end()) {

    System::render_systems_.insert(it, Render);

    System::event_systems_.insert(System::event_systems_.begin(), Event);



    EventMotion(nullptr);

  }

}



void CharacterInfoUiSystem::EventDragStart(SDL_Event* event) {

  auto wh = LoadWh();

  SDL_FRect pos_rect = {pos_.x, pos_.y, wh.x, 20};

  SDL_FPoint mouse_pos = {event->button.x, event->button.y};

  if (SDL_PointInRectFloat(&mouse_pos, &pos_rect)) {

    drag_ = {pos_.x - event->button.x, pos_.y - event->button.y};

  }

  return;

}



void CharacterInfoUiSystem::EventDragEnd() {

  drag_ = std::nullopt;

  return;

}



void CharacterInfoUiSystem::EventDragMove(SDL_Event* event) {

  if (drag_.has_value()) {

    pos_ = {event->motion.x + drag_->x, event->motion.y + drag_->y};

    auto& camera = CameraGameInstance::camera_;

    auto [w, h] = LoadWh();

    pos_.x = std::clamp(pos_.x, (float)0, camera.w - w);

    pos_.y = std::clamp(pos_.y, (float)0, camera.h - h);

  }

  return;

}



void CharacterInfoUiSystem::Toggle() {

  auto fn = &Render;

  if (std::ranges::contains(System::render_systems_, fn)) {

    Close();

  } else {

    Open();

  }

}



bool CharacterInfoUiSystem::CursorIn() {

  bool r = false;

  auto& mouse = Window::mouse_pos_;

  auto [w, h] = LoadWh();

  SDL_FRect pos_rect{pos_.x, pos_.y, w, h};

  r = SDL_PointInRectFloat(&mouse, &pos_rect);

  if (r) {

    return r;

  }

  if (item_) {

    pos_rect = {pos_.x + item_lt.x, pos_.y + item_lt.y, 246, 160};

    r = SDL_PointInRectFloat(&mouse, &pos_rect);

    if (r) {

      return r;

    }

  }

  if (pet_) {

  }

  return r;

}



void CharacterInfoUiSystem::EventButtonParty() {}



void CharacterInfoUiSystem::EventButtonTrade() {
  // CharacterInfo 里的 TRADE 按钮：先弹 NoticeUi 确认，再发交易请求
  if (client_id_ == 0 || client_id_ == ServerMain::local_addr_) {
    return;
  }
  NoticeUiSystem::Close();
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
  NoticeUiSystem::notice_text_ = u"\u786e\u5b9a\u8981\u5411\u8be5\u73a9\u5bb6\u53d1\u8d77\u4ea4\u6613\u5417\uff1f";
  NoticeUiSystem::on_confirm_ = [cid = client_id_] {
    fbs::ClientCharacterTradeT ct;
    ct.to_id = cid;
    ClientRequest::SendToHost(ct);
    auto it = CharacterGameInstance::others_.find(cid);
    if (it == CharacterGameInstance::others_.end()) {
      return;
    }
    TradeUiSystem::other_ = it->second.g_character;
    TradeUiSystem::other_id_ = cid;
    TradeUiSystem::Open();
    TradeUiSystem::waiting_ = true;
  };
  NoticeUiSystem::Open();
}



void CharacterInfoUiSystem::EventButtonToggleitem() {

  item_ = true;

}



void CharacterInfoUiSystem::EventButtonToggleitemHide() {

  item_ = false;

}



void CharacterInfoUiSystem::EventButtonCitizenship() {}



void CharacterInfoUiSystem::EventButtonUpFame() {}



void CharacterInfoUiSystem::EventButtonDowmFame() {}



void CharacterInfoUiSystem::EventButtonShowPet() {

  // 095 CUIUserInfo::SetState(1)：同一个窗口切到宠物页（不是另开窗口）。
  pet_ = !pet_;
  if (pet_) {
    item_ = false;
  }

}

void CharacterInfoUiSystem::EventButtonHidePet() { pet_ = false; }



void CharacterInfoUiSystem::EventClose() {

  Close();

}



bool CharacterInfoUiSystem::EventUI(SDL_Event* event) {

  auto& components = GetComponent();

  bool consumed = DispatchButtonClick(components, true);

  for (auto& component : components) {

    if (auto* scroll = std::get_if<Scroll>(&component)) {

      item_page_ = scroll->Click();

    }

  }

  return consumed;

}



void CharacterInfoUiSystem::EventMotionBtAudio(SDL_Event* event) {

  static int8_t bt_audio = -1;

  int8_t bt_in = static_cast<int8_t>(ButtonHoverIndex(GetComponent()));

  if (bt_in != -1 && bt_audio != bt_in) {

    AudioGameInstance::PlayNow(u"UI.img/BtMouseOver");

  }

  bt_audio = bt_in;

}



void CharacterInfoUiSystem::EventWheel(SDL_Event* event) {

  if (CursorGameInstance::cursor_ui_ != Render) {

    return;

  }

  auto dy = event->wheel.integer_y;

  if (dy > 0) {

    // up

    if (item_page_ > 0) {

      item_page_--;

    }

  } else {

    auto v = EquipGameInstance::LoadEquips(character_).size();

    auto v2 = EquipGameInstance::LoadDecos(character_).size();

    int size = v + v2 - 3;

    size = std::max(0, size);

    if (item_page_ < size) {

      item_page_++;

    }

  }

}



bool CharacterInfoUiSystem::Event(SDL_Event* event) {

  static int vscroll_drag = -1;

  bool r = true;

  switch (event->type) {

    case SDL_EVENT_KEY_DOWN: {

      auto scan_code = event->key.scancode;

      switch (scan_code) {

        case SDL_SCANCODE_ESCAPE: {

          AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");

          EventClose();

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

        if (CursorGameInstance::cursor_ui_ == Render) {

          EventTop();

          EventDragStart(event);

          DispatchScrollDragStart(GetComponent(), vscroll_drag,

                                  {event->button.x, event->button.y});

          r = false;

        }

      }

      break;

    }

    case SDL_EVENT_MOUSE_BUTTON_UP: {

      if (event->button.button == SDL_BUTTON_LEFT) {

        if (CursorGameInstance::cursor_ui_ == Render) {

          r = !EventUI(event);

        }

        EventDragEnd();

        vscroll_drag = -1;

      }

      break;

    }

    case SDL_EVENT_MOUSE_MOTION: {

      if (vscroll_drag >= 0) {

        uint32_t val = item_page_;

        if (DispatchScrollDragMove(GetComponent(), vscroll_drag,

                                   {event->motion.x, event->motion.y}, val)) {

          item_page_ = static_cast<uint8_t>(val);

        }

      }

      EventMotion(event);

      EventMotionBtAudio(event);

      EventDragMove(event);

      break;

    }

    case SDL_EVENT_MOUSE_WHEEL: {

      EventWheel(event);

      break;

    }

    default: {

      break;

    }

  }



  return r;

}



void CharacterInfoUiSystem::EventMotion(SDL_Event* event) {

  auto& sys = System::render_systems_;

  std::erase(sys, RenderItemsInfo);

  auto it = std::ranges::find(sys, &CursorRenderSystem::Render);

  if (it != sys.end()) {

    sys.insert(it, RenderItemsInfo);

  }

}



}  // namespace sdlms

