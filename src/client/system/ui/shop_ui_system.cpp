#include "src/client/system/ui/shop_ui_system.h"

#include "src/client/game/game_item.h"
#include "src/client/game/game_npc.h"
#include "src/client/game/game_shop.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/shop_game_instance.h"
#include "src/client/game_instance/text_game_instance.h"
#include "src/client/system/input/keyboard_input_system.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/render/character_render_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/render/npc_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/component/scroll.h"
#include "src/client/system/ui/component/tab.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system/ui/package_ui_system.h"
#include "src/client/system/ui/tooltip_ui_system.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <wz/Property.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>


namespace sdlms {

static std::optional<GameShopItem> hovered_shop_item_;

SDL_FPoint ShopUiSystem::LoadWh() {
  static const auto backgrnd = WzResource::LoadTexture(
      WzResource::ui_->find(u"UIShop.img/Shop/backgrnd"));
  return SDL_FPoint{static_cast<float>(backgrnd->w),
                    static_cast<float>(backgrnd->h)};
}

void ShopUiSystem::RenderBackgrnd() {
  static auto texture = WzResource::LoadTexture(
      WzResource::ui_->find(u"UIShop.img/Shop/backgrnd"));
  SDL_FRect pos_rect{
      pos_.x,
      pos_.y,
      static_cast<float>(texture->w),
      static_cast<float>(texture->h),
  };
  Window::Render(texture, nullptr, &pos_rect);

  static auto meso_box = WzResource::LoadTexture(
      WzResource::ui_->find(u"UIShop.img/Shop/mesoBox"));
  pos_rect = {
      static_cast<float>((int)pos_.x + 344),
      static_cast<float>((int)pos_.y + 65),
      static_cast<float>(meso_box->w),
      static_cast<float>(meso_box->h),
  };
  Window::Render(meso_box, nullptr, &pos_rect);
}

void ShopUiSystem::RenderItem(std::vector<GameShopItem>& items, int page,
                              SDL_FPoint p) {
  const auto page_size = 6;
  for (int i = page; i < page + page_size; i++) {
    auto x = (int)pos_.x + p.x;
    auto y = (int)pos_.y + p.y + (i - page) * 40;
    if (i >= items.size()) {
      continue;
    }
    auto& item = items[i];
    if (item.item->id.empty()) {
      continue;
    }
    SDL_Texture* texture;
    std::u16string item_name;
    if (ItemGameInstance::CheckItem(item.item->id)) {
      auto info = ItemGameInstance::LoadItemInfo(item.item->id, 0);
      texture = WzResource::LoadTexture(info->get_child(u"icon"));
      item_name = ItemGameInstance::LoadItemText(item.item->id, u"name");
    } else {
      // equip
      auto info = EquipGameInstance::LoadEquipInfo(item.item->id);
      texture = WzResource::LoadTexture(info->get_child(u"icon"));
      item_name = EquipGameInstance::LoadEquipName(item.item->id);
    }
    SDL_FRect pos_rect;

    pos_rect.x = x + (36 - texture->w) / 2;
    pos_rect.y = y + (36 - texture->h) / 2;
    pos_rect.w = texture->w;
    pos_rect.h = texture->h;
    Window::Render(texture, nullptr, &pos_rect);

    // render item info
    pos_rect.x = x;
    pos_rect.y = y;
    pos_rect.w = 36;
    pos_rect.h = 36;
    // render num
    auto item_num = ItemGameInstance::LoadItemNum(item.item);
    if (item_num > 0) {
      PackageUiSystem::RenderNumber(item_num, x, y + 24);
    }

    pos_rect.w = 202;
    pos_rect.h = 35;
    const auto& mouse_pos = Window::mouse_pos_;
    if (SDL_PointInRectFloat(&mouse_pos, &pos_rect)) {
      hovered_shop_item_ = item;
    }
    // render name
    Freetype::LoadSize(12);
    Freetype::LoadBold(false);
    Freetype::LoadColor(0, 0, 0, 255);
    constexpr float kMaxNameWidth = 160.0f;
    if (Freetype::LoadW(item_name) > kMaxNameWidth) {
      const std::u16string ellipsis = u"...";
      const float ellipsis_w = Freetype::LoadW(ellipsis);
      while (!item_name.empty() &&
             Freetype::LoadW(item_name) + ellipsis_w > kMaxNameWidth) {
        item_name.pop_back();
      }
      item_name += ellipsis;
    }
    x = x + 42;
    y = y - 2;
    Freetype::DrawLine(item_name, x, y);
    // render meso
    static auto meso =
        WzResource::LoadTexture(WzResource::ui_->find(u"UIShop.img/Shop/meso"));
    pos_rect.x = x;
    pos_rect.y = y + 23;
    pos_rect.w = meso->w;
    pos_rect.h = meso->h;
    Window::Render(meso, nullptr, &pos_rect);
    auto tmp = std::to_string(item.price);
    std::u16string tmp2{tmp.begin(), tmp.end()};
    auto n = WzResource::LoadMSNode(u"mesos");
    tmp2 = tmp2 + u" " + static_cast<wz::Property<std::u16string>*>(n)->get();
    Freetype::DrawLine(tmp2, pos_rect.x + 15, pos_rect.y - 4);
  }
}

void ShopUiSystem::RenderPkgItems() {
  std::vector<GameShopItem> items;
  auto its = ShopGameInstance::LoadPkgItems(active_tab_[1]);
  for (auto& itm : its) {
    auto item = ShopGameInstance::LoadShopItem((*itm)->id);
    item.item = *itm;
    items.push_back(std::move(item));
  }
  RenderItem(items, pages_[1], {238, 129});
}

void ShopUiSystem::RenderItems() {
  if (active_tab_[0] == 0) {
    auto items = shop_->items;
    RenderItem(items, pages_[0], {8, 129});
  } else {
    auto items = ShopGameInstance::must_;
    RenderItem(items, pages_[0], {8, 129});
  }
}

UIComponents& ShopUiSystem::GetComponent() {
  components_.clear();
  const static std::array buttons_node = {
      WzResource::ui_->find(u"UIShop.img/Shop/BtBuy"),
      WzResource::ui_->find(u"UIShop.img/Shop/BtSell"),
      WzResource::ui_->find(u"UIShop.img/Shop/BtExit"),
  };
  const std::array buttons_rect = {
      SDL_FRect{154, 34, 68, 16},  //
      SDL_FRect{384, 34, 68, 16},  //
      SDL_FRect{154, 14, 68, 16},  //
  };
  for (size_t i = 0; i < buttons_node.size(); ++i) {
    SDL_FRect rect = buttons_rect[i];
    rect.x += (int)pos_.x;
    rect.y += (int)pos_.y;
    components_.push_back(
        Button{.node = buttons_node[i],
               .rect = rect,
               .enable = true,
               .focused = CursorGameInstance::cursor_ui_ == Render &&
                          (CursorGameInstance::modal_overlay_ == nullptr ||
                           CursorGameInstance::modal_overlay_ == Render)});
  }
  std::get<Button>(components_[0]).callback = EventButtonBuy;
  std::get<Button>(components_[1]).callback = EventButtonSell;
  std::get<Button>(components_[2]).callback = EventClose;

  // 每个飞镖行右侧都显示 Rech.，不依赖当前选中行。
  auto pkg_items = ShopGameInstance::LoadPkgItems(active_tab_[1]);
  for (int row = 0; row < 6; row++) {
    auto index = pages_[1] + row;
    if (index < 0 || index >= static_cast<int>(pkg_items.size())) {
      break;
    }
    auto* item = pkg_items[index];
    if (item == nullptr || !(*item)->id.starts_with(u"0207")) {
      continue;
    }
    components_.push_back(
        Button{.node = WzResource::ui_->find(u"UIShop.img/Shop/BtRecharge"),
               .rect = SDL_FRect{pos_.x + 408, pos_.y + 149 + row * 40, 30, 16},
               .callback = [index] { EventButtonRecharge(index); },
               .enable = true,
               .focused = CursorGameInstance::cursor_ui_ == Render &&
                          (CursorGameInstance::modal_overlay_ == nullptr ||
                           CursorGameInstance::modal_overlay_ == Render)});
  }

  const static auto tab_node0 =
      WzResource::ui_->find(u"UIShop.img/Shop/TabBuy");
  std::vector<SDL_FRect> rects0;
  for (uint8_t i = 0; i < 2; i++) {
    rects0.push_back(SDL_FRect{static_cast<float>(int(pos_.x + 7 + i * 57)),
                               static_cast<float>(int(pos_.y + 96)), 57, 21});
  }
  components_.push_back(Tab{tab_node0, u"enabled", u"disabled", rects0,
                            static_cast<uint8_t>(active_tab_[0])});

  const static auto tab_node1 =
      WzResource::ui_->find(u"UIShop.img/Shop/TabSell");
  std::vector<SDL_FRect> rects1;
  for (uint8_t i = 0; i < 4; i++) {
    rects1.push_back(SDL_FRect{static_cast<float>(int(pos_.x + 237 + i * 44)),
                               static_cast<float>(int(pos_.y + 96)), 44, 21});
  }
  components_.push_back(Tab{tab_node1, u"enabled", u"disabled", rects1,
                            static_cast<uint8_t>(active_tab_[1])});

  const uint32_t vscr_length = 235;
  auto vscr_x = (int)pos_.x + 212;
  auto vscr_y = (int)pos_.y + 129;
  auto cursor_in = CursorGameInstance::cursor_ui_;
  auto items_size = 0;
  if (active_tab_[0] == 0) {
    auto& items = shop_->items;
    items_size = items.size();
  } else {
    auto& items = ShopGameInstance::must_;
    items_size = items.size();
  }
  bool top =
      cursor_in == Render && CursorGameInstance::modal_overlay_ == Render;
  Scroll scroll(pages_[0], items_size, vscr_length, 6);
  scroll.pos = {static_cast<float>(vscr_x), static_cast<float>(vscr_y)};
  scroll.top = top;
  components_.push_back(scroll);
  vscr_x += 230;
  auto pkg_size = ShopGameInstance::LoadPkgItems(active_tab_[1]).size();
  Scroll scroll1(pages_[1], pkg_size, vscr_length, 6);
  scroll1.pos = {static_cast<float>(vscr_x), static_cast<float>(vscr_y)};
  scroll1.top = top;
  components_.push_back(scroll1);
  return components_;
}


void ShopUiSystem::RenderActiveItem() {
  static auto texture =
      WzResource::LoadTexture(WzResource::ui_->find(u"UIShop.img/Shop/select"));
  if (active_item_[0].has_value()) {
    auto x = (int)pos_.x + 45;
    auto index = (active_item_[0].value() - pages_[0]);
    if (index >= 0 && index < 6) {
      auto y = (int)pos_.y + 129 + index * 40;
      SDL_FRect pos_rect;
      pos_rect.x = x;
      pos_rect.y = y;
      pos_rect.w = texture->w;
      pos_rect.h = texture->h;
      Window::Render(texture, nullptr, &pos_rect);
    }
  }
  if (active_item_[1].has_value()) {
    auto x = (int)pos_.x + 275;
    auto index = (active_item_[1].value() - pages_[1]);
    if (index >= 0 && index < 6) {
      auto y = (int)pos_.y + 129 + index * 40;
      SDL_FRect pos_rect;
      pos_rect.x = x;
      pos_rect.y = y;
      pos_rect.w = texture->w;
      pos_rect.h = texture->h;
      Window::Render(texture, nullptr, &pos_rect);
    }
  }
}

void ShopUiSystem::RenderNpc() {
  if (!npc_.has_value()) {
    return;
  }
  auto n = npc_.value();
  n.action = u"stand";
  const auto& camera = CameraGameInstance::camera_;
  n.pos.x = camera.x + pos_.x + 55;
  n.pos.y = camera.y + pos_.y + 76;
  n.ani_index = 0;
  NpcRenderSystem::RenderNpc(n);
}

void ShopUiSystem::RenderAvatar() {
  auto self = CharacterGameInstance::self_;
  CharacterLogicSystem::RunStandAction(self);
  self.action_index = 0;
  self.flip = 0;
  self.face.action = u"default";
  self.face.index = 0;
  const auto& camera = CameraGameInstance::camera_;
  self.pos.x = camera.x + (int)pos_.x + 290;
  self.pos.y = camera.y + (int)pos_.y + 76;
  CharacterRenderSystem::RenderCharacter(self);
}

void ShopUiSystem::RenderItemInfo(std::polymorphic<GameItem>& item) {
  auto& mouse_pos = Window::mouse_pos_;
  SDL_FPoint show_pos = {mouse_pos.x + 15, mouse_pos.y + 15};
  switch (item->type) {
    case ItemEnum::kEquip: {
      auto eqp = static_cast<GameEquipItem&>(*item);
      TooltipUiSystem::RenderEquip(eqp, show_pos.x, show_pos.y);
      auto self = CharacterGameInstance::self_;
      auto eqps = EquipGameInstance::LoadEquipSlot(eqp.id, self);
      if (!eqps.empty()) {
        TooltipUiSystem::RenderEquip(eqps[0], show_pos.x + 238, show_pos.y);
      }
      break;
    }
    default: {
      auto itm = static_cast<GameItem&>(*item);
      TooltipUiSystem::RenderItem(itm, show_pos.x, show_pos.y);
      break;
    }
  }
}

void ShopUiSystem::RenderMeso() {
  Freetype::LoadSize(12);
  Freetype::LoadColor(0, 0, 0, 255);
  auto meso = TextGameInstance::FormatWithCommas(PackageGameInstance::meso_);
  std::u16string meso2 = {meso.begin(), meso.end()};
  auto w = Freetype::LoadW(meso2);
  Freetype::DrawLine(meso2, pos_.x + 448 - w, pos_.y + 64);
  return;
}

bool ShopUiSystem::Render() {
  hovered_shop_item_.reset();
  RenderBackgrnd();
  RenderActiveItem();
  RenderNpc();
  RenderAvatar();
  RenderMeso();
  RenderPkgItems();
  RenderItems();
  // UI 最后绘制，保证 Rech. 等按钮不会被物品行/选中高亮盖住。
  RenderUI();
  // tooltip 再最后绘制；Notice 打开时商店不是 modal_overlay，不再显示悬停提示。
  if (hovered_shop_item_.has_value() &&
      CursorGameInstance::modal_overlay_ == Render) {
    RenderItemInfo(hovered_shop_item_->item);
  }
  return true;
}

void ShopUiSystem::Open() {
  const bool was_open = std::ranges::contains(System::render_systems_, &Render);
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    auto wh = LoadWh();
    auto& camera = CameraGameInstance::camera_;
    pos_.x = (camera.w - wh.x) / 2;
    pos_.y = (camera.h - wh.y) / 2;

    pages_ = {};
    active_item_ = {};
    active_tab_ = {};
    KeyboardInputSystem::Reset();

    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
    if (!was_open) {
      AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
    }
  }
}

bool ShopUiSystem::EventUI(SDL_Event* event) {
  auto& components = GetComponent();
  if (DispatchButtonClick(components, true)) {
    return true;
  }
  int tab_group = 0;
  for (auto& component : components) {
    auto* tab = std::get_if<Tab>(&component);
    if (tab == nullptr) {
      continue;
    }
    auto i = tab->Click();
    if (i.has_value()) {
      if (tab_group == 0) {
        active_tab_[0] = *i;
        active_item_[0] = std::nullopt;
        pages_[0] = 0;
      } else {
        active_tab_[1] = *i;
        active_item_[1] = std::nullopt;
        pages_[1] = 0;
      }
      return true;
    }
    tab_group++;
  }
  if (EventItem(event)) {
    return true;
  }
  int scroll_group = 0;
  for (auto& component : components) {
    if (auto* scroll = std::get_if<Scroll>(&component)) {
      uint32_t val = scroll->Click();
      if (scroll_group == 0) {
        pages_[0] = val;
      } else {
        pages_[1] = val;
      }
      scroll_group++;
    }
  }
  return false;
}

void ShopUiSystem::Close() {
  const bool was_open = std::ranges::contains(System::render_systems_, &Render);
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  if (was_open) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
  }
}

bool ShopUiSystem::CursorIn() {
  auto [w, h] = LoadWh();
  auto& mouse = Window::mouse_pos_;
  SDL_FRect pos_rect{pos_.x, pos_.y, w, h};
  return SDL_PointInRectFloat(&mouse, &pos_rect);
}

void ShopUiSystem::EventClose() {
  Close();
}

void ShopUiSystem::BuyItem(int index) {
  if (shop_ == nullptr) {
    return;
  }
  const auto* items =
      (active_tab_[0] == 0) ? &shop_->items : &ShopGameInstance::must_;
  if (index < 0 || index >= static_cast<int>(items->size())) {
    return;
  }
  const auto& itm = items->at(index);
  if (itm.item->id.empty()) {
    return;
  }
  auto itm2 = items->at(index);
  bool space = PackageGameInstance::LoadEmptyIndex(itm2.item).empty();
  if (PackageGameInstance::meso_ < itm.price) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopbuyNoMeso;
  } else if (space) {
    NoticeUiSystem::OpenNoSpace(itm2.item->type);
    return;
  } else {
    NoticeUiSystem::type_ = (itm.item->type == ItemEnum::kEquip ||
                             itm.item->id.starts_with(u"0207"))
                                ? NoticeUiSystem::NoticeEnum::kShopbuy
                                : NoticeUiSystem::NoticeEnum::kShopbuyMul;
    NoticeUiSystem::data_ = &itm;
  }
  NoticeUiSystem::Open();
}

void ShopUiSystem::SellItem(int index) {
  auto items = ShopGameInstance::LoadPkgItems(active_tab_[1]);
  if (index < 0 || index >= static_cast<int>(items.size())) {
    return;
  }
  auto itm = items[index];
  if (itm == nullptr || (*itm)->id.empty()) {
    return;
  }
  // 095 SendSellRequest 的保护判定：封印/任务道具无法贩卖。
  if (ItemGameInstance::IsTradeBlockItem((*itm)->id)) {
    NoticeUiSystem::Close();
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ =
        WzResource::LoadMSString(u"shopSealedCannotSell");
    NoticeUiSystem::Open();
    return;
  }
  if ((*itm)->type == ItemEnum::kEquip) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopbuySell;
  } else {
    auto num = ItemGameInstance::LoadItemNum(*itm);
    auto itm_info = ItemGameInstance::LoadItemInfo((*itm)->id, 0);
    bool unit_price = itm_info->get_child(u"unitPrice");
    NoticeUiSystem::type_ = (num == 1 || unit_price)
                                ? NoticeUiSystem::NoticeEnum::kShopbuySell
                                : NoticeUiSystem::NoticeEnum::kShopbuySellMul;
  }
  NoticeUiSystem::data_ = itm;
  NoticeUiSystem::Open();
}

void ShopUiSystem::EventButtonBuy() {
  if (active_item_[0].has_value()) {
    BuyItem(*active_item_[0]);
  }
}

void ShopUiSystem::EventButtonSell() {
  if (active_item_[1].has_value()) {
    SellItem(*active_item_[1]);
  }
}

void ShopUiSystem::EventButtonRecharge(int index) {
  auto items = ShopGameInstance::LoadPkgItems(active_tab_[1]);
  if (index < 0 || index >= static_cast<int>(items.size())) {
    return;
  }
  auto* item = items[index];
  if (item == nullptr || !(*item)->id.starts_with(u"0207")) {
    return;
  }
  auto id = (*item)->id;
  auto num = ItemGameInstance::LoadItemNum(*item);
  auto slot_max = ItemGameInstance::LoadSlotMax(id);
  if (num >= slot_max) {
    return;
  }
  auto info = ItemGameInstance::LoadItemInfo(id, 0);
  auto unit_price = info->get_child(u"unitPrice");
  if (unit_price == nullptr) {
    return;
  }
  auto price = static_cast<wz::Property<double>*>(unit_price)->get();
  auto cost =
      static_cast<uint64_t>(std::llround(price * (slot_max - num)));
  NoticeUiSystem::data_ = cost;

  NoticeUiSystem::on_confirm_ = [item]() {
    auto id = (*item)->id;
    auto num = ItemGameInstance::LoadItemNum(*item);
    auto slot_max = ItemGameInstance::LoadSlotMax(id);
    if (num >= slot_max) {
      return;
    }
    auto info = ItemGameInstance::LoadItemInfo(id, 0);
    auto unit_price = info->get_child(u"unitPrice");
    if (unit_price == nullptr) {
      return;
    }
    auto price = static_cast<wz::Property<double>*>(unit_price)->get();
    auto cost = static_cast<uint64_t>(std::llround(price * (slot_max - num)));
    if (PackageGameInstance::meso_ < cost) {
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopbuyNoMeso;
      NoticeUiSystem::Open();
      return;
    }
    PackageGameInstance::meso_ -= cost;
    ItemGameInstance::AddItemNum(*item, slot_max - num);
  };
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopRecharge;
  NoticeUiSystem::Open();
}

std::optional<int> ShopUiSystem::EventItemClick(SDL_Event* event,
                                                SDL_FPoint p) {
  auto x = (int)pos_.x + p.x;
  auto y = (int)pos_.y + p.y;
  const auto& mouse_pos = Window::mouse_pos_;
  SDL_FRect pos_rect;
  pos_rect.x = x;
  pos_rect.y = y;
  pos_rect.w = 202;
  pos_rect.h = 238;
  if (SDL_PointInRectFloat(&mouse_pos, &pos_rect)) {
    return (mouse_pos.y - y) / 40;
  }
  return std::nullopt;
}

bool ShopUiSystem::EventItem(SDL_Event* event) {
  auto item0 = EventItemClick(event, {8, 129});
  if (item0.has_value()) {
    const std::vector<GameShopItem>* items =
        (active_tab_[0] == 0) ? &shop_->items : &ShopGameInstance::must_;
    auto index = pages_[0] + item0.value();
    if (index >= items->size()) {
      return true;
    }
    if (active_item_[0] != index) {
      active_item_[0] = index;
      active_item_[1] = std::nullopt;
      return true;
    }
    BuyItem(index);
    return true;
  }

  auto item1 = EventItemClick(event, {238, 129});
  if (item1.has_value()) {
    auto index = pages_[1] + item1.value();
    auto items = ShopGameInstance::LoadPkgItems(active_tab_[1]);
    if (index >= items.size()) {
      return true;
    }
    if (active_item_[1] != index) {
      active_item_[1] = index;
      active_item_[0] = std::nullopt;
      return true;
    }
    SellItem(index);
  }
  return false;
}

bool ShopUiSystem::Event(SDL_Event* event) {
  static int vscroll_drag = -1;
  const bool modal = CursorGameInstance::modal_overlay_ == Render;
  switch (event->type) {
    case SDL_EVENT_KEY_DOWN: {
      auto scan_code = event->key.scancode;
      switch (scan_code) {
        case SDL_SCANCODE_ESCAPE: {
          EventClose();
          break;
        }
        default: {
          break;
        }
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (!modal) {
        break;
      }
      if (event->button.button == SDL_BUTTON_LEFT) {
        if (CursorGameInstance::cursor_ui_ == Render) {
          DispatchScrollDragStart(GetComponent(), vscroll_drag,
                                  {event->button.x, event->button.y});
        }
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (!modal) {
        vscroll_drag = -1;
        break;
      }
      if (event->button.button == SDL_BUTTON_LEFT) {
        if (CursorGameInstance::cursor_ui_ == Render) {
          EventUI(event);
        }
        vscroll_drag = -1;
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      if (!modal) {
        vscroll_drag = -1;
        break;
      }
      if (vscroll_drag >= 0 && vscroll_drag < 2) {
        uint32_t val = static_cast<uint32_t>(std::max(pages_[vscroll_drag], 0));
        if (DispatchScrollDragMove(GetComponent(), vscroll_drag,
                                   {event->motion.x, event->motion.y}, val)) {
          pages_[vscroll_drag] = static_cast<int>(val);
        }
      }
      break;
    }
    case SDL_EVENT_MOUSE_WHEEL: {
      if (!modal || CursorGameInstance::cursor_ui_ != Render) {
        break;
      }
      const auto& mouse = Window::mouse_pos_;
      SDL_FRect left{pos_.x + 8, pos_.y + 129, 224, 238};
      SDL_FRect right{pos_.x + 238, pos_.y + 129, 224, 238};
      int size = 0;
      int* page = nullptr;
      if (SDL_PointInRectFloat(&mouse, &left)) {
        size = (active_tab_[0] == 0)
                   ? static_cast<int>(shop_->items.size())
                   : static_cast<int>(ShopGameInstance::must_.size());
        page = &pages_[0];
      } else if (SDL_PointInRectFloat(&mouse, &right)) {
        size = static_cast<int>(
            ShopGameInstance::LoadPkgItems(active_tab_[1]).size());
        page = &pages_[1];
      } else {
        break;
      }
      const int max_page = std::max(0, size - 6);
      if (event->wheel.integer_y > 0) {
        *page = std::max(0, *page - 1);
      } else if (event->wheel.integer_y < 0) {
        *page = std::min(max_page, *page + 1);
      }
      break;
    }
    default: {
      break;
    }
  }

  return false;
}

}  // namespace sdlms
