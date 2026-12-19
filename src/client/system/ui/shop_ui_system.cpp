#include "src/client/system/ui/shop_ui_system.h"

#include "src/client/game/game_item.h"
#include "src/client/game/game_npc.h"
#include "src/client/game/game_shop.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/shop_game_instance.h"
#include "src/client/game_instance/text_game_instance.h"
#include "src/client/system/input/keyboard_input_system.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/logic/npc_logic_system.h"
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

// ── 布局常量：逐条取自 maplegd
// src/ui/shop_window.gd（UI/UIShop.img/Shop）───── 每一栏 6 行，第一行顶在
// y=128，行距 40、行高 35。
constexpr int kShopRows = 6;
constexpr float kRowTop = 128.0f;
constexpr float kRowPitch = 40.0f;
constexpr float kRowHeight = 35.0f;
// 两栏的横向命中范围（maplegd BUY_LEFT / BUY_RIGHT / SELL_LEFT / SELL_RIGHT）。
constexpr float kBuyLeft = 7.0f;
constexpr float kBuyRight = 205.0f;
constexpr float kSellLeft = 237.0f;
constexpr float kSellRight = 435.0f;
// 滚轮：光标在这条竖线左边滚左栏，右边滚右栏（maplegd WHEEL_SPLIT_X）。
constexpr float kWheelSplitX = 227.0f;
// select 横条与图标/文字的锚点（maplegd BUY_SELECT_X / SELL_SELECT_X / *_ICON_X
// /
// *_NAME_X / *_PRICE_X / SELL_COUNT_X）。
constexpr float kBuySelectX = 44.0f;
constexpr float kSellSelectX = 274.0f;
constexpr float kBuyIconX = 9.0f;
constexpr float kSellIconX = 239.0f;
constexpr float kBuyNameX = 50.0f;
constexpr float kSellNameX = 280.0f;
constexpr float kBuyPriceX = 65.0f;
constexpr float kSellPriceX = 295.0f;
constexpr float kSellCountX = 237.0f;
constexpr float kNameWidth = 155.0f;
// "Recharge: n" 的左右边界，以及给 BtRecharge（30px）+ 2px 间距让出的宽度。
constexpr float kRechargeRight = 433.0f;
constexpr float kRechargeReserve = 32.0f;
constexpr float kRechargeButtonX = 405.0f;
// 金币栏：「1,234」右对齐到 x=449。金币框（mesoBox, 109x16）画在 y=65，
// 内白区是 y=66..79；12px 宋体数字的墨迹在 DrawLine 行框顶下方 6..13px，
// 行框顶取 63 时数字墨迹正好落在内白区 y=69..76，上下各留 3px 居中。
constexpr float kMesoRight = 449.0f;
constexpr float kMesoTop = 63.0f;
// 两条滚动条与 VScr4 的长度（maplegd BUY_SCROLL_X / SELL_SCROLL_X /
// SCROLL_TOP）。
constexpr float kBuyScrollX = 212.0f;
constexpr float kSellScrollX = 443.0f;
constexpr float kScrollTop = 128.0f;
constexpr uint32_t kScrollLength = 235;
// 名字/价格 12px；金币栏与背包的金币栏一致：12px、黑色 #000000。
constexpr uint8_t kShopFontSize = 12;
constexpr uint8_t kMesoFontSize = 12;
constexpr uint8_t kMesoColor = 0x00;
// 行内两行文字的垂直中心：名字在上半区，价格与下面的金币图标（y+20、高 12）
// 同中心。DrawLine 的 y 是行盒顶部，字形墨迹中心约在 y + 0.65 * 行高
// （同 cash_shop_ui_system 的墨迹居中算法）。
constexpr float kNameCenterY = 9.0f;
constexpr float kPriceIconTop = 20.0f;
constexpr float kInkCenterRatio = 0.65f;
// 未选中的行文字 #333333，选中的行白字（maplegd NORMAL_COLOR /
// SELECTED_COLOR）。
constexpr uint8_t kNormalColor = 0x33;
constexpr uint8_t kSelectedColor = 0xFF;
// 图标锚点：item 的 info/icon 画布 origin 是左下角（例如 32x32 的
// origin=(0,32)）， maplegd 画在 `anchor - Vector2(icon.origin)`，anchor =
// (icon_x, row_y + 34)。
constexpr float kIconBottom = 34.0f;
// 卖店页签只有 Equip / Use / Set-up / Etc（maplegd SELL_TABS）。
constexpr int kSellTabCount = 4;
// 商店里 NPC / 人物的站位（maplegd NPC_AT / AVATAR_AT）。
constexpr float kNpcX = 55.0f;
constexpr float kNpcY = 76.0f;
constexpr float kAvatarX = 289.0f;
constexpr float kAvatarY = 76.0f;
// 614 号 NPC（24 小时移动商店）站柜台动作叫 "shop"，其它都用 "stand"。
constexpr int kShopActionNpc = 614;

static std::optional<GameShopItem> hovered_shop_item_;

// 商店里那尊 NPC 用的动作名：614 号（24 小时移动商店）站柜台是 "shop"，
// 其余都是 "stand"。
static std::u16string ShopNpcAction(const std::u16string& npc_id) {
  if (!std::ranges::all_of(npc_id,
                           [](char16_t c) { return c >= u'0' && c <= u'9'; })) {
    return u"stand";
  }
  // NPC id 是 7 位的 "0000614" 这种；剥掉前导 0 再比 614。
  const auto first = npc_id.find_first_not_of(u'0');
  if (first == std::u16string::npos) {
    return u"stand";
  }
  const auto digits = npc_id.substr(first);
  if (digits.size() > 9 ||
      std::stoi(std::string(digits.begin(), digits.end())) != kShopActionNpc) {
    return u"stand";
  }
  return u"shop";
}
static float ShopRowY(int row) {
  return kRowTop + kRowPitch * static_cast<float>(row);
}

// 道具图标：把画布 origin 当锚点落在 (anchor_x, row_y + 34)。
// 不能按「在 36x36 的格子里居中」画 —— item 的 icon 画布 origin 是左下角，
// 尺寸不同的道具按格子居中和按 origin 对齐会差 1~2px。
// 卷轴等图标的节点本身可能是 UOL（例如 02040004 的 icon 指向 02040000 的
// icon），要先跟到目标节点再读 origin；否则 UOL 节点没有 origin 子节点，
// 会按 (0,0) 绘制，整行图标往下错 29px，叠到下一行上。
static wz::Node* ResolveIconNode(wz::Node* node) {
  for (int depth = 0;
       node != nullptr && node->type == wz::Type::UOL && depth < 8; ++depth) {
    node = static_cast<wz::Property<wz::WzUOL>*>(node)->get_uol();
  }
  return node;
}

static void DrawItemIcon(wz::Node* canvas, float anchor_x, float row_y) {
  if (canvas == nullptr) {
    return;
  }
  auto* texture = WzResource::LoadTexture(canvas);
  if (texture == nullptr) {
    return;
  }
  auto* origin_node = ResolveIconNode(canvas);
  auto origin = WzResource::LoadFpoint(
      origin_node == nullptr ? nullptr : origin_node->get_child(u"origin"));
  SDL_FRect pos_rect{
      anchor_x - origin.x,
      row_y + kIconBottom - origin.y,
      static_cast<float>(texture->w),
      static_cast<float>(texture->h),
  };
  Window::Render(texture, nullptr, &pos_rect);
}

// 名字按 maplegd TextFormat.cut_to_width 砍到 width px：放不下就从尾部丢字符，
// 直到「剩下的 + ..」放得下（至少留一个字符）。
static std::u16string CutName(std::u16string name, float width) {
  if (Freetype::LoadW(name) <= width) {
    return name;
  }
  const std::u16string ellipsis = u"..";
  const float ellipsis_w = Freetype::LoadW(ellipsis);
  while (name.size() > 1 && Freetype::LoadW(name) + ellipsis_w > width) {
    name.pop_back();
  }
  return name + ellipsis;
}

// 1,234 这种千分位（maplegd TextFormat.group_digits）。
static std::u16string GroupDigits(int64_t value) {
  const bool negative = value < 0;
  uint64_t rest =
      negative ? static_cast<uint64_t>(-value) : static_cast<uint64_t>(value);
  std::u16string digits;
  do {
    digits.push_back(static_cast<char16_t>(u'0' + rest % 10));
    rest /= 10;
  } while (rest != 0);
  std::ranges::reverse(digits);
  std::u16string out;
  for (size_t i = 0; i < digits.size(); ++i) {
    if (i > 0 && (digits.size() - i) % 3 == 0) {
      out.push_back(u',');
    }
    out.push_back(digits[i]);
  }
  if (negative) {
    out.insert(out.begin(), u'-');
  }
  return out;
}

// 卖店行上的 "Recharge: n"：n 是把这一格补齐的价格（maplegd
// ShopWindow._get_recharge_cost）。只有本店卖这件道具、且它的 info/unitPrice >
// 0 时才返回非 0 —— 返回 0 就既不画按钮也不画文字。
static int RechargeCost(const GameShopItem& row, int num) {
  const auto& id = row.item->id;
  if (row.item->type == ItemEnum::kEquip ||
      !ItemGameInstance::IsRechargeable(id)) {
    return 0;
  }
  if (ShopUiSystem::shop_ == nullptr) {
    return 0;
  }
  const bool sold = std::ranges::any_of(
      ShopUiSystem::shop_->items,
      [&](const GameShopItem& good) { return good.item->id == id; });
  if (!sold) {
    return 0;
  }
  auto* info = ItemGameInstance::LoadItemInfo(id, 0);
  auto* unit_node = info == nullptr ? nullptr : info->get_child(u"unitPrice");
  if (unit_node == nullptr) {
    return 0;
  }
  const double unit_price =
      static_cast<wz::Property<double>*>(unit_node)->get();
  if (unit_price <= 0.0) {
    return 0;
  }
  const int missing = ItemGameInstance::LoadSlotMax(id) - num;
  if (missing <= 0) {
    return 0;
  }
  return static_cast<int>(std::ceil(static_cast<double>(missing) * unit_price));
}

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

// 画一栏的 6 行（maplegd ShopWindow._add_content 的买/卖两段）。
// is_sell 决定图标/名字/价格/数量的横向锚点，以及数量的显示规则。
void ShopUiSystem::RenderItem(std::vector<GameShopItem>& items, int page,
                              bool is_sell) {
  static auto meso =
      WzResource::LoadTexture(WzResource::ui_->find(u"UIShop.img/Shop/meso"));
  auto* meso_text = WzResource::LoadMSNode(u"mesos");
  const std::u16string meso_suffix =
      meso_text == nullptr
          ? u""
          : u" " + static_cast<wz::Property<std::u16string>*>(meso_text)->get();
  const auto& mouse_pos = Window::mouse_pos_;
  const int selected =
      is_sell ? active_item_[1].value_or(-1) : active_item_[0].value_or(-1);
  for (int row = 0; row < kShopRows; ++row) {
    const int index = page + row;
    if (index >= static_cast<int>(items.size())) {
      break;
    }
    auto& item = items[index];
    if (item.item->id.empty()) {
      continue;
    }
    // 行顶在窗口坐标系里的 y；图标/文字的锚点都相对它算。
    const float x = pos_.x;
    const float y = pos_.y + ShopRowY(row);
    // 道具名的取法：普通道具走 Item.wz，装备/点装走 Character.wz。
    wz::Node* icon_node = nullptr;
    std::u16string item_name;
    if (ItemGameInstance::CheckItem(item.item->id)) {
      auto* info = ItemGameInstance::LoadItemInfo(item.item->id, 0);
      if (info != nullptr) {
        icon_node = info->get_child(u"icon");
        if (icon_node == nullptr) {
          icon_node = info->get_child(u"iconRaw");
        }
      }
      item_name = ItemGameInstance::LoadItemText(item.item->id, u"name");
    } else {
      auto* info = EquipGameInstance::LoadEquipInfo(item.item->id);
      if (info != nullptr) {
        icon_node = info->get_child(u"icon");
        if (icon_node == nullptr) {
          icon_node = info->get_child(u"iconRaw");
        }
      }
      item_name = EquipGameInstance::LoadEquipName(item.item->id);
    }
    const auto item_num = ItemGameInstance::LoadItemNum(item.item);
    const bool selected_row = index == selected;
    // 选中行的 select 横条（162x35，maplegd 画在 (44/274, y)）。
    if (selected_row) {
      auto* bar = WzResource::LoadTexture(
          WzResource::ui_->find(u"UIShop.img/Shop/select"));
      SDL_FRect bar_rect{x + (is_sell ? kSellSelectX : kBuySelectX), y,
                         static_cast<float>(bar->w),
                         static_cast<float>(bar->h)};
      Window::Render(bar, nullptr, &bar_rect);
    }
    // 图标：锚点 (9|239, y + 34)，减画布 origin。
    DrawItemIcon(icon_node, x + (is_sell ? kSellIconX : kBuyIconX), y);
    // 数量：买栏只在 > 1 时画（(7, y+20)），卖栏除装备外每格都画（(237,
    // y+20)）。
    const bool show_count =
        is_sell ? item.item->type != ItemEnum::kEquip : item_num > 1;
    if (show_count && item_num > 0) {
      PackageUiSystem::RenderNumber(
          static_cast<uint32_t>(item_num),
          static_cast<int>(x + (is_sell ? kSellCountX : kBuyLeft)),
          static_cast<int>(y) + 20);
    }
    // 补货行要给 "Recharge: n" 让出 32px 宽度。
    const int recharge = is_sell ? RechargeCost(item, item_num) : 0;
    const float name_x = is_sell ? kSellNameX : kBuyNameX;
    const float name_width = kNameWidth - (recharge > 0 ? kRechargeReserve : 0);
    const float price_x = is_sell ? kSellPriceX : kBuyPriceX;
    Freetype::LoadSize(kShopFontSize);
    Freetype::LoadBold(false);
    const float line_height = Freetype::LoadLh();
    const float name_y =
        std::round(y + kNameCenterY - line_height * kInkCenterRatio);
    const float price_center_y =
        y + kPriceIconTop + static_cast<float>(meso->h) * 0.5f;
    const float price_y =
        std::round(price_center_y - line_height * kInkCenterRatio);
    if (selected_row) {
      Freetype::LoadColor(kSelectedColor, kSelectedColor, kSelectedColor, 255);
    } else {
      Freetype::LoadColor(kNormalColor, kNormalColor, kNormalColor, 255);
    }
    Freetype::DrawLine(CutName(item_name, name_width), x + name_x, name_y);
    // 金币图标 + "1,234 Mesos"。
    SDL_FRect pos_rect{x + name_x, y + kPriceIconTop,
                       static_cast<float>(meso->w),
                       static_cast<float>(meso->h)};
    Window::Render(meso, nullptr, &pos_rect);
    Freetype::DrawLine(GroupDigits(item.price) + meso_suffix, x + price_x,
                       price_y);
    // "Recharge: n" 右对齐到 x=433。
    if (recharge > 0) {
      const std::u16string text = u"Recharge: " + GroupDigits(recharge);
      Freetype::DrawLine(text, x + kRechargeRight - Freetype::LoadW(text),
                         price_y);
    }
    // 整行都能 hover（买 x 7..205，卖 x 237..435），tooltip 用道具本身。
    SDL_FRect row_rect{
        x + (is_sell ? kSellLeft : kBuyLeft),
        y,
        (is_sell ? kSellRight - kSellLeft : kBuyRight - kBuyLeft),
        kRowHeight,
    };
    if (SDL_PointInRectFloat(&mouse_pos, &row_rect)) {
      hovered_shop_item_ = item;
    }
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
  RenderItem(items, pages_[1], true);
}

void ShopUiSystem::RenderItems() {
  if (active_tab_[0] == 0) {
    auto items = shop_->items;
    RenderItem(items, pages_[0], false);
  } else {
    auto items = ShopGameInstance::must_;
    RenderItem(items, pages_[0], false);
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

  // 补货按钮：maplegd 是「每卖店行一个 BtRecharge，位置 (405, row_y + 1)，
  // 只有该行是补货道具、且本店卖它（unitPrice > 0）时才可见」。
  auto pkg_items = ShopGameInstance::LoadPkgItems(active_tab_[1]);
  for (int row = 0; row < kShopRows; row++) {
    auto index = pages_[1] + row;
    if (index < 0 || index >= static_cast<int>(pkg_items.size())) {
      break;
    }
    auto* item = pkg_items[index];
    if (item == nullptr) {
      continue;
    }
    GameShopItem row_item;
    row_item.item = *item;
    row_item.price = 0;
    if (RechargeCost(row_item, ItemGameInstance::LoadItemNum(*item)) <= 0) {
      continue;
    }
    components_.push_back(
        Button{.node = WzResource::ui_->find(u"UIShop.img/Shop/BtRecharge"),
               .rect = SDL_FRect{pos_.x + kRechargeButtonX,
                                 pos_.y + ShopRowY(row) + 1.0f, 30, 16},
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
    // All 在 (7, 96)、Buy Back 在 (64, 96)，57x21（maplegd BUY_TAB_SIZE）。
    rects0.push_back(SDL_FRect{static_cast<float>(int(pos_.x + 7 + i * 57)),
                               static_cast<float>(int(pos_.y + 96)), 57, 21});
  }
  components_.push_back(Tab{tab_node0, u"enabled", u"disabled", rects0,
                            static_cast<uint8_t>(active_tab_[0])});

  const static auto tab_node1 =
      WzResource::ui_->find(u"UIShop.img/Shop/TabSell");
  std::vector<SDL_FRect> rects1;
  for (uint8_t i = 0; i < kSellTabCount; i++) {
    rects1.push_back(SDL_FRect{static_cast<float>(int(pos_.x + 237 + i * 44)),
                               static_cast<float>(int(pos_.y + 96)), 44, 20});
  }
  components_.push_back(Tab{tab_node1, u"enabled", u"disabled", rects1,
                            static_cast<uint8_t>(active_tab_[1])});

  const uint32_t vscr_length = kScrollLength;
  auto vscr_x = (int)pos_.x + static_cast<int>(kBuyScrollX);
  auto vscr_y = (int)pos_.y + static_cast<int>(kScrollTop);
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
  Scroll scroll(pages_[0], items_size, vscr_length, kShopRows);
  scroll.pos = {static_cast<float>(vscr_x), static_cast<float>(vscr_y)};
  scroll.top = top;
  components_.push_back(scroll);
  vscr_x = (int)pos_.x + static_cast<int>(kSellScrollX);
  auto pkg_size = ShopGameInstance::LoadPkgItems(active_tab_[1]).size();
  Scroll scroll1(pages_[1], pkg_size, vscr_length, kShopRows);
  scroll1.pos = {static_cast<float>(vscr_x), static_cast<float>(vscr_y)};
  scroll1.top = top;
  components_.push_back(scroll1);
  return components_;
}


void ShopUiSystem::RenderNpc() {
  if (!npc_.has_value()) {
    return;
  }
  // 商店里的 NPC 是静止的：不逐帧推进动画，只在动作变了的时候回到第一帧。
  // 站位 (55, 76)、镜像朝右（maplegd 把窗口里那尊 NPC 也是 scale.x = -1）。
  auto& npc = *npc_;
  npc.state = NpcState::kStand;
  npc.flip = true;
  const auto& camera = CameraGameInstance::camera_;
  npc.pos.x = camera.x + pos_.x + kNpcX;
  npc.pos.y = camera.y + pos_.y + kNpcY;
  const auto action = ShopNpcAction(npc.id);
  if (npc.action != action) {
    npc.action = action;
    NpcLogicSystem::ResetAnimate(npc);
  }
  // 614 号那身 "shop" 动作只有部分 NPC 有；缺动作时 RenderNpc 返回 false，
  // 这里退回 stand，免得整个 NPC 画不出来。
  if (!NpcRenderSystem::RenderNpc(npc) && npc.action != u"stand") {
    npc.action = u"stand";
    NpcLogicSystem::ResetAnimate(npc);
    NpcRenderSystem::RenderNpc(npc);
  }
}

void ShopUiSystem::RenderAvatar() {
  // 人物也是静止的：站定在 (289, 76)、朝左，只画 stand1 的第一帧。
  auto self = CharacterGameInstance::self_;
  CharacterLogicSystem::RunStandAction(self);
  CharacterLogicSystem::ResetUiPreview(self);
  self.action_index = 0;
  self.action_time = 0;
  self.flip = 0;
  const auto& camera = CameraGameInstance::camera_;
  self.pos.x = camera.x + pos_.x + kAvatarX;
  self.pos.y = camera.y + pos_.y + kAvatarY;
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
  // 与背包（PackageUiSystem::RenderMeso）的金币栏一致：12px、黑色，
  // 右对齐到 x=449；y 取 63 让数字在 mesoBox 的内白区里垂直居中。
  Freetype::LoadSize(kMesoFontSize);
  Freetype::LoadBold(false);
  Freetype::LoadColor(kMesoColor, kMesoColor, kMesoColor, 255);
  auto meso = TextGameInstance::FormatWithCommas(PackageGameInstance::meso_);
  std::u16string meso2 = {meso.begin(), meso.end()};
  auto w = Freetype::LoadW(meso2);
  Freetype::DrawLine(meso2, pos_.x + kMesoRight - w, pos_.y + kMesoTop);
  return;
}

bool ShopUiSystem::Render() {
  hovered_shop_item_.reset();
  RenderBackgrnd();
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
    // 清空动作名，让 RenderNpc 进去时重新落到第一帧（NPC 只画一帧，不播动画）。
    if (npc_.has_value()) {
      npc_->action.clear();
    }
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
  // maplegd ShopWindow._buy：装备 / 一格只装得下 1 个 / 可补货道具 ⇒ 只问
  // "Are you sure you want to buy it?"；其余弹数量框（上限是一格的 slotMax）。
  const bool single = itm.item->type == ItemEnum::kEquip ||
                      ItemGameInstance::LoadSlotMax(itm.item->id) <= 1 ||
                      ItemGameInstance::IsRechargeable(itm.item->id);
  if (PackageGameInstance::meso_ < itm.price) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopbuyNoMeso;
  } else if (space) {
    NoticeUiSystem::OpenNoSpace(itm2.item->type);
    return;
  } else {
    NoticeUiSystem::type_ = single ? NoticeUiSystem::NoticeEnum::kShopbuy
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
  // maplegd ShopWindow._sell：装备和可补货道具问 yes/no，其余（哪怕只有 1 个）
  // 一律弹数量框，数量上限是这一格现有的数量。
  if ((*itm)->type == ItemEnum::kEquip ||
      ItemGameInstance::IsRechargeable((*itm)->id)) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopbuySell;
  } else {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopbuySellMul;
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
  if (item == nullptr || (*item)->type == ItemEnum::kEquip ||
      !ItemGameInstance::IsRechargeable((*item)->id)) {
    return;
  }
  auto id = (*item)->id;
  auto num = ItemGameInstance::LoadItemNum(*item);
  auto slot_max = ItemGameInstance::LoadSlotMax(id);
  if (num >= slot_max) {
    return;
  }
  auto info = ItemGameInstance::LoadItemInfo(id, 0);
  auto unit_price = info == nullptr ? nullptr : info->get_child(u"unitPrice");
  if (unit_price == nullptr) {
    return;
  }
  auto price = static_cast<wz::Property<double>*>(unit_price)->get();
  auto cost = static_cast<uint64_t>(std::llround(price * (slot_max - num)));
  NoticeUiSystem::data_ = cost;

  NoticeUiSystem::on_confirm_ = [item]() {
    auto id = (*item)->id;
    auto num = ItemGameInstance::LoadItemNum(*item);
    auto slot_max = ItemGameInstance::LoadSlotMax(id);
    if (num >= slot_max) {
      return;
    }
    auto info = ItemGameInstance::LoadItemInfo(id, 0);
    auto unit_price = info == nullptr ? nullptr : info->get_child(u"unitPrice");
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

std::optional<int> ShopUiSystem::EventItemClick(bool is_sell) {
  // maplegd _get_row_at：整行（y..y+35）都能点，横向按栏分开
  // （买 x 7..205，卖 x 237..435）。
  const auto& mouse_pos = Window::mouse_pos_;
  const float left = pos_.x + (is_sell ? kSellLeft : kBuyLeft);
  const float right = pos_.x + (is_sell ? kSellRight : kBuyRight);
  if (mouse_pos.x < left || mouse_pos.x >= right) {
    return std::nullopt;
  }
  const float top = pos_.y + kRowTop;
  const float bottom = top + kRowPitch * static_cast<float>(kShopRows);
  if (mouse_pos.y < top || mouse_pos.y >= bottom) {
    return std::nullopt;
  }
  return static_cast<int>((mouse_pos.y - top) / kRowPitch);
}

bool ShopUiSystem::EventItem(SDL_Event* event) {
  (void)event;
  auto item0 = EventItemClick(false);
  if (item0.has_value()) {
    const std::vector<GameShopItem>* items =
        (active_tab_[0] == 0) ? &shop_->items : &ShopGameInstance::must_;
    auto index = pages_[0] + item0.value();
    if (index >= static_cast<int>(items->size())) {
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

  auto item1 = EventItemClick(true);
  if (item1.has_value()) {
    auto index = pages_[1] + item1.value();
    auto items = ShopGameInstance::LoadPkgItems(active_tab_[1]);
    if (index >= static_cast<int>(items.size())) {
      return true;
    }
    if (active_item_[1] != index) {
      active_item_[1] = index;
      active_item_[0] = std::nullopt;
      return true;
    }
    SellItem(index);
    return true;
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
      // maplegd：光标在窗口里就滚「光标所在的那一栏」——x < 227
      // 滚左栏，否则右栏。
      auto wh = LoadWh();
      SDL_FRect window{pos_.x, pos_.y, wh.x, wh.y};
      if (!SDL_PointInRectFloat(&mouse, &window)) {
        break;
      }
      int size = 0;
      int* page = nullptr;
      if ((mouse.x - pos_.x) < kWheelSplitX) {
        size = (active_tab_[0] == 0)
                   ? static_cast<int>(shop_->items.size())
                   : static_cast<int>(ShopGameInstance::must_.size());
        page = &pages_[0];
      } else {
        size = static_cast<int>(
            ShopGameInstance::LoadPkgItems(active_tab_[1]).size());
        page = &pages_[1];
      }
      const int max_page = std::max(0, size - kShopRows);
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
