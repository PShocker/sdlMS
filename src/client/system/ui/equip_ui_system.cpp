#include "src/client/system/ui/equip_ui_system.h"

#include "src/client/game/game_item.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/pet_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/client/system/ui/component/tab.h"
#include "src/client/system/ui/tooltip_ui_system.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>

namespace sdlms {

const static SDL_FPoint cap_slot{68, 23};
const static SDL_FPoint earacc_slot{101, 56};
const static SDL_FPoint clothes_slot{35, 89};
const static SDL_FPoint pants_slot{35, 122};
const static SDL_FPoint shoes_slot{35, 155};
const static SDL_FPoint gloves_slot{2, 122};
const static SDL_FPoint cape_slot{2, 89};
const static SDL_FPoint shield_slot{134, 89};
const static SDL_FPoint weapon_slot{101, 89};
// 宠物装备槽：坐标取数据里的 Equipment.img/cash/slots/petwear = (101,188)。
// 095 把这件现金装备放在现金页，sdlMS 把它存在 Equip 页、画在装备页上，
// 所以这里用数据里那个（装备页空着的）位置，避免压到别的槽位。
const static SDL_FPoint pet_equip_slot{101, 188};
// 宠物药剂槽：Equipment.img/cash/slots/pethp = (134,188)、petmp = (134,155)。
const static SDL_FPoint pet_hp_potion_slot{134, 188};
const static SDL_FPoint pet_mp_potion_slot{134, 155};

SDL_FPoint EquipUiSystem::LoadWh() {
  return {175, 289};
}

void EquipUiSystem::RenderBackgrnd() {
  static auto backgrnd =
      WzResource::LoadTexture(WzResource::ui_->find(u"Equipment.img/backgrnd"));

  SDL_FRect pos_rect{pos_.x, pos_.y, static_cast<float>(backgrnd->w),
                     static_cast<float>(backgrnd->h)};
  Window::Render(backgrnd, nullptr, &pos_rect);
}

void EquipUiSystem::RenderEquipTexture(std::optional<GameEquipItem>& equip,
                                       SDL_FPoint slot, EquipMouseIndex i) {
  const SDL_FPoint lt{4, 45};
  SDL_FRect pos_rect;
  pos_rect.x = (int)pos_.x + slot.x + lt.x;
  pos_rect.y = (int)pos_.y + slot.y + lt.y;
  pos_rect.w = 32;
  pos_rect.h = 32;
  const auto& mouse_pos = Window::mouse_pos_;
  if (SDL_PointInRectFloat(&mouse_pos, &pos_rect)) {
    mouse_index_ = i;
  }
  if (!equip.has_value()) {
    return;
  }
  auto info = EquipGameInstance::LoadEquipInfo(equip->id);
  auto icon = WzResource::LoadTexture(info->get_child(u"icon"));
  auto x = (int)pos_.x + slot.x + lt.x + (32 - icon->w) / 2;
  auto y = (int)pos_.y + slot.y + lt.y + (32 - icon->h) / 2;
  pos_rect = {
      x,
      y,
      static_cast<float>(icon->w),
      static_cast<float>(icon->h),
  };
  Window::Render(icon, nullptr, &pos_rect);
}

void EquipUiSystem::RenderEquip() {
  mouse_index_ = std::nullopt;
  auto& self = CharacterGameInstance::self_;
  RenderEquipTexture(self.cap, cap_slot, EquipMouseIndex::kCap);
  RenderEquipTexture(self.accessory, earacc_slot, EquipMouseIndex::kEarcc);
  RenderEquipTexture(self.coat, clothes_slot, EquipMouseIndex::kClothes);
  RenderEquipTexture(self.pant, pants_slot, EquipMouseIndex::kPants);
  RenderEquipTexture(self.shoes, shoes_slot, EquipMouseIndex::kShoes);
  RenderEquipTexture(self.glove, gloves_slot, EquipMouseIndex::kGloves);
  RenderEquipTexture(self.cape, cape_slot, EquipMouseIndex::kCape);
  RenderEquipTexture(self.shield, shield_slot, EquipMouseIndex::kShield);
  RenderEquipTexture(self.weapon, weapon_slot, EquipMouseIndex::kWeapon);
  RenderEquipTexture(self.pet_equip, pet_equip_slot, EquipMouseIndex::kPetEquip);
  // maplegd CharacterStats.pet_out：宠物装备的加成只在宠物在场时生效，
  // 不在场时装备窗口盖红罩（unusable_ids）。
  if (self.pet_equip.has_value() && PetGameInstance::data_.empty()) {
    RenderWearDisabledTexture(pet_equip_slot);
  }
}

void EquipUiSystem::RenderDisableTexture(SDL_FPoint slot) {
  const SDL_FPoint lt{4, 45};
  static auto icon = WzResource::LoadTexture(
      WzResource::ui_->find(u"Equipment.img/equip/canvas:disabled0"));
  auto x = (int)pos_.x + slot.x + lt.x;
  auto y = (int)pos_.y + slot.y + lt.y;
  SDL_FRect pos_rect{
      x,
      y,
      static_cast<float>(icon->w),
      static_cast<float>(icon->h),
  };
  Window::Render(icon, nullptr, &pos_rect);
}

void EquipUiSystem::RenderWearDisabledTexture(SDL_FPoint slot,
                                              const char16_t* page) {
  const SDL_FPoint lt{4, 45};
  auto path = u"Equipment.img/" + std::u16string{page} + u"/canvas:wearDisabled";
  auto* node = WzResource::ui_->find(path);
  if (node == nullptr) {
    return;
  }
  auto icon = WzResource::LoadTexture(node);
  SDL_FRect pos_rect{
      (int)pos_.x + slot.x + lt.x,
      (int)pos_.y + slot.y + lt.y,
      static_cast<float>(icon->w),
      static_cast<float>(icon->h),
  };
  Window::Render(icon, nullptr, &pos_rect);
}

// 宠物药剂槽（maplegd EquipmentWindow._show_pet_potion）：图标 + 消耗栏里这种
// 药的总数；宠物不在场或没有 Auto HP/MP Potion 技能位时盖红罩。
void EquipUiSystem::RenderPetPotionSlot(int kind, SDL_FPoint slot,
                                        EquipMouseIndex i) {
  const SDL_FPoint lt{4, 45};
  SDL_FRect rect{
      static_cast<float>((int)pos_.x + (int)slot.x + (int)lt.x),
      static_cast<float>((int)pos_.y + (int)slot.y + (int)lt.y),
      32,
      32,
  };
  if (SDL_PointInRectFloat(&Window::mouse_pos_, &rect)) {
    mouse_index_ = i;
  }
  const auto& id = PetGameInstance::pet_potion_[kind];
  if (!id.empty()) {
    auto* info = ItemGameInstance::LoadItemInfo(id, 0);
    auto* icon_node = info == nullptr ? nullptr : info->get_child(u"icon");
    if (icon_node != nullptr) {
      auto icon = WzResource::LoadTexture(icon_node);
      SDL_FRect dst{
          rect.x + (rect.w - icon->w) / 2,
          rect.y + (rect.h - icon->h) / 2,
          static_cast<float>(icon->w),
          static_cast<float>(icon->h),
      };
      Window::Render(icon, nullptr, &dst);
    }
    const int num = PetGameInstance::CountConsumeItem(id);
    if (num > 1) {
      auto text = std::to_string(num);
      std::u16string text16{text.begin(), text.end()};
      Freetype::LoadSize(11);
      auto w = Freetype::LoadW(text16);
      Freetype::LoadColor(0, 0, 0, 255);
      Freetype::DrawLine(text16, rect.x + 30 - w, rect.y + 20);
      Freetype::LoadColor(255, 255, 255, 255);
      Freetype::DrawLine(text16, rect.x + 29 - w, rect.y + 19);
    }
  }
  const uint32_t flag = kind == 0 ? PetGameInstance::kSkillConsumeHP
                                  : PetGameInstance::kSkillConsumeMP;
  if (PetGameInstance::data_.empty() ||
      (PetGameInstance::ActivePetSkill() & flag) == 0) {
    RenderWearDisabledTexture(slot, u"cash");
  }
}

void EquipUiSystem::RenderDecoTexture(std::optional<GameDecoItem>& deco,
                                      SDL_FPoint slot, EquipMouseIndex i) {
  const SDL_FPoint lt{4, 45};
  SDL_FRect pos_rect;
  pos_rect.x = (int)pos_.x + slot.x + lt.x;
  pos_rect.y = (int)pos_.y + slot.y + lt.y;
  pos_rect.w = 32;
  pos_rect.h = 32;
  const auto& mouse_pos = Window::mouse_pos_;
  if (SDL_PointInRectFloat(&mouse_pos, &pos_rect)) {
    mouse_index_ = i;
  }
  if (!deco.has_value()) {
    return;
  }
  auto info = EquipGameInstance::LoadEquipInfo(deco->id);
  auto icon = WzResource::LoadTexture(info->get_child(u"icon"));
  auto x = (int)pos_.x + slot.x + lt.x + (32 - icon->w) / 2;
  auto y = (int)pos_.y + slot.y + lt.y + (32 - icon->h) / 2;
  pos_rect = {
      x,
      y,
      static_cast<float>(icon->w),
      static_cast<float>(icon->h),
  };
  Window::Render(icon, nullptr, &pos_rect);
  // 现金道具标记用 Item.img/Cash（13x13，和 maplegd item_slot.gd 一致）。
  auto* cash_mark =
      WzResource::LoadTexture(WzResource::ui_->find(u"Item.img/Cash"));
  if (cash_mark != nullptr) {
    pos_rect.x = (int)pos_.x + slot.x + lt.x + 19;
    pos_rect.y = (int)pos_.y + slot.y + lt.y + 19;
    pos_rect.w = cash_mark->w;
    pos_rect.h = cash_mark->h;
    Window::Render(cash_mark, nullptr, &pos_rect);
  }
}

void EquipUiSystem::RenderDeco() {
  mouse_index_ = std::nullopt;
  auto& self = CharacterGameInstance::self_;
  RenderDecoTexture(self.cap_deco, cap_slot, EquipMouseIndex::kCap);
  RenderDecoTexture(self.accessory_deco, earacc_slot, EquipMouseIndex::kEarcc);
  RenderDecoTexture(self.coat_deco, clothes_slot, EquipMouseIndex::kClothes);
  RenderDecoTexture(self.pant_deco, pants_slot, EquipMouseIndex::kPants);
  RenderDecoTexture(self.shoes_deco, shoes_slot, EquipMouseIndex::kShoes);
  RenderDecoTexture(self.glove_deco, gloves_slot, EquipMouseIndex::kGloves);
  RenderDecoTexture(self.cape_deco, cape_slot, EquipMouseIndex::kCape);
  RenderDecoTexture(self.shield_deco, shield_slot, EquipMouseIndex::kShield);
  RenderDecoTexture(self.weapon_deco, weapon_slot, EquipMouseIndex::kWeapon);
  bool weapon_deco = false;
  if (self.weapon_deco.has_value()) {
    if (self.weapon_deco.has_value()) {
      if (self.weapon.has_value()) {
        std::u16string sub = self.weapon->id.substr(2, 2);
        std::u16string deco_val = self.weapon_deco->id + u"/" + sub;
        if (CharacterGameInstance::avatar_data_.contains(deco_val)) {
          weapon_deco = true;
        }
      }
    }
    if (!weapon_deco) {
      RenderDisableTexture(weapon_slot);
    }
  }
  // 宠物药剂槽：数据里在现金页（pethp 134,188 / petmp 134,155）。
  RenderPetPotionSlot(0, pet_hp_potion_slot, EquipMouseIndex::kPetHpPotion);
  RenderPetPotionSlot(1, pet_mp_potion_slot, EquipMouseIndex::kPetMpPotion);
}

bool EquipUiSystem::RenderInfo() {
  auto index = mouse_index_;
  // 宠物药剂槽没有道具 tooltip（maplegd 也不给这两个槽挂 tooltip）。
  if (index == EquipMouseIndex::kPetHpPotion ||
      index == EquipMouseIndex::kPetMpPotion) {
    return true;
  }
  // RenderInfo 是插在 Cursor 之前的独立渲染项（EventMotion 每次都把它顶到最上层），
  // 所以不能只看 modal_overlay_：被其它窗口挡住时，光标命中的 UI 已经不是装备窗，
  // 这时再画 tooltip 会盖在上层窗口上面。只有装备窗是最上层时才显示。
  if (index.has_value() && !CursorGameInstance::modal_overlay_ &&
      CursorGameInstance::cursor_ui_ == EquipUiSystem::Render) {
    auto& mouse_pos = Window::mouse_pos_;
    SDL_FPoint show_pos = {mouse_pos.x + 15, mouse_pos.y + 15};
    if (active_tab_ == 0) {
      auto equip = EquipGameInstance::LoadEquip((int)index.value());
      if (equip->has_value()) {
        TooltipUiSystem::RenderEquip(equip->value(), show_pos.x, show_pos.y);
      }
    } else {
      auto deco = EquipGameInstance::LoadDeco((int)index.value());
      if (deco->has_value()) {
        TooltipUiSystem::RenderDeco(deco->value(), show_pos.x, show_pos.y);
      }
    }
  }
  return true;
}

void EquipUiSystem::RenderBackgrnd2() {
  const SDL_FPoint lt{4, 45};
  if (active_tab_ == 0) {
    static auto texture = WzResource::LoadTexture(
        WzResource::ui_->find(u"Equipment.img/equip/backgrnd"));
    SDL_FRect pos_rect = {
        int(pos_.x) + lt.x,
        int(pos_.y) + lt.y,
        static_cast<float>(texture->w),
        static_cast<float>(texture->h),
    };
    Window::Render(texture, nullptr, &pos_rect);
  } else {
    static auto texture = WzResource::LoadTexture(
        WzResource::ui_->find(u"Equipment.img/cash/backgrnd"));
    SDL_FRect pos_rect = {
        int(pos_.x) + lt.x,
        int(pos_.y) + lt.y,
        static_cast<float>(texture->w),
        static_cast<float>(texture->h),
    };
    Window::Render(texture, nullptr, &pos_rect);
  }
}


UIComponents& EquipUiSystem::GetComponent() {
  const static std::array<Button::Callback, 1> kCallbacks = {
      EventClose,
  };

  components_.clear();
  const static std::array buttons_nodes = {
      WzResource::ui_->find(u"Basic.img/BtClose"),
  };
  auto wh = LoadWh();
  std::array buttons_rect = {
      SDL_FRect{wh.x - 20, 7, 12, 12},  //
  };

  for (size_t i = 0; i < buttons_nodes.size(); ++i) {
    SDL_FRect rect = buttons_rect[i];
    rect.x += pos_.x;
    rect.y += pos_.y;
    rect.x = (int)rect.x;
    rect.y = (int)rect.y;
    Button button{.node = buttons_nodes[i],
                  .rect = rect,
                  .enable = true,
                  .focused = CursorGameInstance::cursor_ui_ == Render &&
                             !CursorGameInstance::modal_overlay_};
    components_.push_back(button);
    if (i < kCallbacks.size()) {
      std::get<Button>(components_.back()).callback = kCallbacks[i];
    }
  }

  static auto tab_node = WzResource::ui_->find(u"Equipment.img/tab:mainTab");
  std::vector<SDL_FRect> tab_rects;
  for (uint8_t i = 0; i < 2; i++) {
    tab_rects.push_back(
        SDL_FRect{static_cast<float>(int(pos_.x) + 5 + 33 * i),
                  static_cast<float>(int(pos_.y) + 26), 33, 19});
  }
  components_.push_back(
      Tab{tab_node, u"selected", u"normal", tab_rects, active_tab_});
  return components_;
}


bool EquipUiSystem::Render() {
  RenderBackgrnd();
  RenderBackgrnd2();
  RenderUI();

  if (active_tab_ == 0) {
    RenderEquip();
  } else {
    RenderDeco();
  }

  return true;
}

bool EquipUiSystem::EventClickEquip(SDL_Event* event) {
  if (CursorGameInstance::cursor_hand_net_.has_value()) {
    return false;
  }
  if (!mouse_index_.has_value()) {
    return false;
  }
  auto index = (int)mouse_index_.value();
  auto& self = CharacterGameInstance::self_;
  auto& cursor_hand = CursorGameInstance::cursor_hand_;
  // 宠物药剂槽（maplegd EquipmentWindow._on_pet_potion_press）：手上拿着消耗品
  // 就把它设成这只药；空手点一个已设的槽就清掉。
  if (mouse_index_ == EquipMouseIndex::kPetHpPotion ||
      mouse_index_ == EquipMouseIndex::kPetMpPotion) {
    const int kind = mouse_index_ == EquipMouseIndex::kPetHpPotion ? 0 : 1;
    if (cursor_hand.has_value() &&
        cursor_hand->type == CursorGameInstance::CursorHandType::kPackage &&
        static_cast<ItemEnum>(cursor_hand->val) == ItemEnum::kConsume) {
      auto& itm = PackageGameInstance::data_[(int)ItemEnum::kConsume]
                                            [cursor_hand->sub_val];
      if (!PetGameInstance::SetPetPotion(kind, itm->id)) {
        // maplegd PetClient 的 SP 2019 / 2020。
        NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
        NoticeUiSystem::notice_text_ =
            kind == 0 ? u"Only items that restore HP can be used."
                      : u"Only items that restore MP can be used.";
        NoticeUiSystem::Open();
      }
      cursor_hand = std::nullopt;
      return true;
    }
    if (!cursor_hand.has_value()) {
      PetGameInstance::SetPetPotion(kind, u"");
    }
    return true;
  }
  if (cursor_hand.has_value()) {
    AudioGameInstance::PlayNow(u"UI.img/DragEnd");
    switch (cursor_hand->type) {
      case CursorGameInstance::CursorHandType::kEquipment: {
        if (index == cursor_hand->sub_val && active_tab_ == 0) {
          if (EquipGameInstance::UnuseEquip(index) == 0) {
            return true;
          }
        }
        CursorGameInstance::cursor_hand_ = std::nullopt;
        break;
      }
      case CursorGameInstance::CursorHandType::kPackage: {
        switch ((ItemEnum)cursor_hand->val) {
          case ItemEnum::kEquip: {
            if (EquipGameInstance::UseEquip(cursor_hand->sub_val) == 0) {
              return true;
            }
            break;
          }
          case ItemEnum::kDeco: {
            if (EquipGameInstance::UseDeco(cursor_hand->sub_val) == 0) {
              return true;
            }
            CharacterLogicSystem::cct_.map_id = SceneSystemInstance::map_id_;
            break;
          }
          case ItemEnum::kConsume: {
            auto& itm = PackageGameInstance::data_[(int)ItemEnum::kConsume]
                                                  [cursor_hand->sub_val];
            if (itm->id.starts_with(u"0204")) {
              if (active_tab_ == 0) {
                auto eqp = EquipGameInstance::LoadEquip(index);
                if (eqp->has_value()) {
                  auto& equip = eqp->value();
                  auto& it = static_cast<GameConsumeItem&>(*itm);
                  EquipGameInstance::UseEquipScroll(equip, it);
                  CursorGameInstance::cursor_hand_ = std::nullopt;
                  return true;
                }
              }
            }
            break;
          }
          default: {
          }
        }
        cursor_hand = std::nullopt;
        break;
      }
      case CursorGameInstance::CursorHandType::kDeco: {
        if (index == cursor_hand->sub_val && active_tab_ == 1) {
          if (EquipGameInstance::UnuseDeco(index) == 0) {
            return true;
          }
        }
        CursorGameInstance::cursor_hand_ = std::nullopt;

        break;
      }
      default: {
        break;
      }
    }
  } else {
    if (event->button.button == SDL_BUTTON_LEFT) {
      bool click = false;
      if (active_tab_ == 0) {
        click = EquipGameInstance::LoadEquip(index)->has_value();
      } else {
        click = EquipGameInstance::LoadDeco(index)->has_value();
      }
      if (click) {
        AudioGameInstance::PlayNow(u"UI.img/DragStart");
        if (active_tab_ == 0) {
          CursorGameInstance::cursor_hand_ = {
              .type = CursorGameInstance::CursorHandType::kEquipment,
              .val = active_tab_,
              .sub_val = static_cast<uint32_t>(index),
          };
        } else {
          CursorGameInstance::cursor_hand_ = {
              .type = CursorGameInstance::CursorHandType::kDeco,
              .val = active_tab_,
              .sub_val = static_cast<uint32_t>(index),
          };
        }
      }
    }
  }
  return false;
}

void EquipUiSystem::Open() {
  const bool was_open = std::ranges::contains(System::render_systems_, &Render);
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    auto wh = LoadWh();
    auto& camera = CameraGameInstance::camera_;
    pos_.x = (camera.w - wh.x) / 2;
    pos_.y = (camera.h - wh.y) / 2;

    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);

    EventMotion(nullptr);
    if (!was_open) {
      AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
    }
  }
}

void EquipUiSystem::Close() {
  const bool was_open = std::ranges::contains(System::render_systems_, &Render);
  std::erase(System::render_systems_, Render);
  std::erase(System::render_systems_, RenderInfo);
  std::erase(System::event_systems_, Event);

  EventDragEnd();
  if (was_open) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
  }
}

void EquipUiSystem::Toggle() {
  auto fn = &Render;
  if (std::ranges::contains(System::render_systems_, fn)) {
    Close();
  } else {
    Open();
  }
}

bool EquipUiSystem::CursorIn() {
  auto [w, h] = LoadWh();
  auto& mouse = Window::mouse_pos_;
  SDL_FRect pos_rect{pos_.x, pos_.y, w, h};
  return SDL_PointInRectFloat(&mouse, &pos_rect);
}

void EquipUiSystem::EventTop() {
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

void EquipUiSystem::EventDragStart(SDL_Event* event) {
  auto wh = LoadWh();
  SDL_FRect pos_rect = {pos_.x, pos_.y, wh.x, 20};
  SDL_FPoint mouse_pos = {event->button.x, event->button.y};
  if (SDL_PointInRectFloat(&mouse_pos, &pos_rect)) {
    drag_ = {pos_.x - event->button.x, pos_.y - event->button.y};
  }
  return;
}

void EquipUiSystem::EventDragEnd() {
  drag_ = std::nullopt;
  return;
}

void EquipUiSystem::EventDragMove(SDL_Event* event) {
  if (drag_.has_value()) {
    pos_ = {event->motion.x + drag_->x, event->motion.y + drag_->y};
    auto& camera = CameraGameInstance::camera_;
    auto [w, h] = LoadWh();
    pos_.x = std::clamp(pos_.x, (float)0, camera.w - w);
    pos_.y = std::clamp(pos_.y, (float)0, camera.h - h);
  }
  return;
}

void EquipUiSystem::EventClose() {
  Close();
}

bool EquipUiSystem::EventUI(SDL_Event* event) {
  auto& components = GetComponent();
  for (auto& component : components) {
    if (auto* tab = std::get_if<Tab>(&component)) {
      if (auto i = tab->Click()) {
        active_tab_ = *i;
      }
    }
  }
  return DispatchButtonClick(components, true);
}

void EquipUiSystem::EventMotion(SDL_Event* event) {
  auto& sys = System::render_systems_;
  std::erase(sys, RenderInfo);
  auto it = std::ranges::find(sys, &CursorRenderSystem::Render);
  if (it != sys.end()) {
    sys.insert(it, RenderInfo);
  }
}

void EquipUiSystem::EventMotionBtAudio(SDL_Event* event) {
  static int8_t bt_audio = -1;
  int8_t bt_in = static_cast<int8_t>(ButtonHoverIndex(GetComponent()));
  if (bt_in != -1 && bt_audio != bt_in) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseOver");
  }
  bt_audio = bt_in;
}

bool EquipUiSystem::Event(SDL_Event* event) {
  bool r = true;
  switch (event->type) {
    case SDL_EVENT_KEY_DOWN: {
      auto scan_code = event->key.scancode;
      switch (scan_code) {
        case SDL_SCANCODE_ESCAPE: {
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
          r = false;
        }
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        if (CursorGameInstance::cursor_ui_ == Render) {
          EventClickEquip(event);
          r = !EventUI(event);
        }
        EventDragEnd();
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      EventMotionBtAudio(event);
      EventMotion(event);
      EventDragMove(event);
      break;
    }
    default: {
      break;
    }
  }

  return r;
}

}  // namespace sdlms
