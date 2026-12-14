#include "src/client/system/ui/package_ui_system.h"

#include "src/client/game/game_item.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/ball_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/pet_game_instance.h"
#include "src/client/game_instance/text_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/client/system/ui/component/tab.h"
#include "src/client/system/ui/equip_ui_system.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system/ui/component/scroll.h"
#include "src/client/system/ui/shop_ui_system.h"
#include "src/client/system/ui/tooltip_ui_system.h"
#include "src/client/system/ui/trade_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/freetype/freetype.h"
#include "src/common/request/client_request.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_character_instance.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <SDL3/SDL_scancode.h>
#include <wz/Property.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace sdlms {

namespace {

// 同 id、无到期时间、非飞镖/子弹的普通堆叠才能合并（maplegd Inventory.move）：
// 带 expire 的道具合并会丢掉一个到期时间；207/233 每组的充能数据不能混。
bool CanMergeStacks(int tab, const GameItem& dst, const GameItem& src) {
  if (dst.id.empty() || dst.id != src.id) {
    return false;
  }
  if (tab != (int)ItemEnum::kConsume && tab != (int)ItemEnum::kEtc &&
      tab != (int)ItemEnum::kCash) {
    return false;
  }
  if (dst.expire != 0 || src.expire != 0) {
    return false;
  }
  return !ItemGameInstance::IsRechargeable(src.id);
}

// 把 src 合并进 dst；返回 true 表示“同 id 已处理”（包括目标已满，不能交换）。
bool MergeStacks(std::polymorphic<GameItem>& dst,
                 std::polymorphic<GameItem>& src) {
  if (!CanMergeStacks(static_cast<int>(dst->type), *dst, *src)) {
    return false;
  }
  const int dst_num = ItemGameInstance::LoadItemNum(dst);
  const int src_num = ItemGameInstance::LoadItemNum(src);
  if (src_num <= 0) {
    return true;
  }
  const int slot_max = std::max(1, ItemGameInstance::LoadSlotMax(dst->id));
  const int add = std::min(std::max(0, slot_max - dst_num), src_num);
  if (add <= 0) {
    return true;
  }
  ItemGameInstance::AddItemNum(dst, add);
  ItemGameInstance::DecItemNum(src, add);
  return true;
}

// 数量数字的显示规则（maplegd ItemSlot._has_count）：Use/Set-up/Etc/Equip/
// Deco 都画；Cash 只画 568xxxx、5180000 和 slotMax>1 的可堆叠现金道具，
// 宠物永远不画。
bool ShowItemCount(int tab, const GameItem& item) {
  if (tab == (int)ItemEnum::kCash) {
    if (item.id.starts_with(u"0500")) {
      return false;
    }
    if (item.id.starts_with(u"0568") || item.id == u"05180000") {
      return true;
    }
    return ItemGameInstance::LoadSlotMax(item.id) > 1;
  }
  return tab == (int)ItemEnum::kConsume || tab == (int)ItemEnum::kEtc ||
         tab == (int)ItemEnum::kEquip || tab == (int)ItemEnum::kInstall ||
         tab == (int)ItemEnum::kDeco;
}

int ItemCountForDisplay(int tab, std::polymorphic<GameItem>& item) {
  if (tab == (int)ItemEnum::kEquip || tab == (int)ItemEnum::kInstall ||
      tab == (int)ItemEnum::kDeco) {
    return 1;
  }
  return std::max(1, ItemGameInstance::LoadItemNum(item));
}

// maplegd WindowPlacement：位置按分辨率存进本地配置，默认 (30,30)。
constexpr const char* kPlacementPath = "./ui_windows.cfg";

std::string PlacementKey(int w, int h, const char* field) {
  return std::format("ui_{}x{}_{}", w, h, field);
}

std::map<std::string, std::string> ReadPlacementFile() {
  std::map<std::string, std::string> values;
  std::ifstream in(kPlacementPath);
  std::string line;
  while (std::getline(in, line)) {
    const auto eq = line.find('=');
    if (eq == std::string::npos) {
      continue;
    }
    values[line.substr(0, eq)] = line.substr(eq + 1);
  }
  return values;
}

bool LoadWindowPlacement(int w, int h, SDL_FPoint& pos) {
  const auto values = ReadPlacementFile();
  const auto x = values.find(PlacementKey(w, h, "item_x"));
  const auto y = values.find(PlacementKey(w, h, "item_y"));
  if (x == values.end() || y == values.end()) {
    return false;
  }
  try {
    pos.x = std::stof(x->second);
    pos.y = std::stof(y->second);
    return true;
  } catch (...) {
    return false;
  }
}

void SaveWindowPlacement(int w, int h, SDL_FPoint pos) {
  auto values = ReadPlacementFile();
  values[PlacementKey(w, h, "item_x")] =
      std::to_string(static_cast<int>(pos.x));
  values[PlacementKey(w, h, "item_y")] =
      std::to_string(static_cast<int>(pos.y));
  std::ofstream out(kPlacementPath, std::ios::trunc);
  if (!out) {
    return;
  }
  for (const auto& [k, v] : values) {
    out << k << '=' << v << '\n';
  }
}

float SnapToEdge(float value, float max_value) {
  constexpr float kSnap = 10.0f;
  if (std::fabs(value) <= kSnap) {
    return 0.0f;
  }
  if (std::fabs(value - max_value) <= kSnap) {
    return max_value;
  }
  return value;
}

// maplegd ItemWindow.STAT_CHANGE_PREFIXES：只有这些 Use 页道具支持双击使用，
// 204 卷轴必须拖到装备上（不能双击消耗）。
bool IsStatChangeItem(const std::u16string& id) {
  if (id.size() < 4) {
    return false;
  }
  const auto prefix = id.substr(0, 4);
  return prefix == u"0200" || prefix == u"0201" || prefix == u"0202" ||
         prefix == u"0203" || prefix == u"0205" || prefix == u"0210" ||
         prefix == u"0221" || prefix == u"0237" || prefix == u"0245";
}

bool CanUseByDoubleClick(int tab, const GameItem& item) {
  if (tab == (int)ItemEnum::kEquip || tab == (int)ItemEnum::kDeco ||
      tab == (int)ItemEnum::kCash) {
    return true;
  }
  if (tab == (int)ItemEnum::kConsume) {
    return IsStatChangeItem(item.id);
  }
  if (tab == (int)ItemEnum::kInstall) {
    // 椅子 0301、坐骑 0190/0191/0193、小游戏桌 0408。
    return item.id.starts_with(u"0301") || item.id.starts_with(u"0190") ||
           item.id.starts_with(u"0191") || item.id.starts_with(u"0193") ||
           item.id.starts_with(u"0408");
  }
  return false;
}

}  // namespace

void PackageUiSystem::CalMouseIndex() {
  mouse_index_ = std::nullopt;
  auto cursor_in = CursorGameInstance::cursor_ui_;
  if (cursor_in != Render) {
    return;
  }
  SDL_FPoint slot_pos{8, 51};
  const auto slot_space_x = 4;
  const auto slot_space_y = 2;

  auto& mouse_pos = Window::mouse_pos_;
  auto lx = pos_.x + slot_pos.x;
  // 5 columns x 4 px gap, last cell 32 px wide (same for the rows below).
  auto rx = lx + 36 * 4 + 32;

  auto ty = pos_.y + slot_pos.y;
  auto by = ty + 34 * 5 + 32;
  if ((lx <= mouse_pos.x && mouse_pos.x < rx) &&
      (ty <= mouse_pos.y && mouse_pos.y < by)) {
    auto dx = int((mouse_pos.x - lx) / 36);
    auto dy = int((mouse_pos.y - ty) / 34);
    auto index = dy * 5 + dx;
    index += page_ * 5;
    mouse_index_ = index;
  }
  return;
}

void PackageUiSystem::RenderBackgrnd() {
  static auto texture =
      WzResource::LoadTexture(WzResource::ui_->find(u"Item.img/backgrnd"));
  SDL_FRect pos_rect{
      pos_.x,
      pos_.y,
      static_cast<float>(texture->w),
      static_cast<float>(texture->h),
  };
  Window::Render(texture, nullptr, &pos_rect);
}

void PackageUiSystem::RenderNumber(uint32_t num, int x, int y) {
  auto node = WzResource::ui_->find(u"Basic.img/ItemNo");
  // 计算数字位数
  int digits = num == 0 ? 1 : static_cast<int>(std::log10(num)) + 1;
  // 从最高位开始遍历
  int w = 0;
  for (int i = digits - 1; i >= 0; --i) {
    int divisor = static_cast<int>(std::pow(10, i));
    int digit = (num / divisor) % 10;
    auto t = WzResource::LoadTexture(node->get_child(std::to_string(digit)));
    SDL_FRect pos_rect = {
        (float)x + w,
        (float)y,
        (float)t->w,
        (float)t->h,
    };
    Window::Render(t, nullptr, &pos_rect);
    w += t->w;
  }
}

void PackageUiSystem::RenderTab() {
  if (new_itm_.has_value()) {
    // render new tab
    if (active_tab_ != (int)new_itm_->type) {
      auto now = Window::dt_now_;
      auto new_item_node = WzResource::ui_->find(u"Item.img/New/Tab0");
      auto sum = new_item_node->children_count() * 100;
      auto offset = now % sum;  // 取余，得到周期内偏移
      auto i = offset / 100;
      new_item_node = new_item_node->get_child(std::to_string(i));
      auto icon = WzResource::LoadTexture(new_item_node);
      auto origin = WzResource::LoadFpoint(new_item_node->get_child(u"origin"));
      auto tab_x = static_cast<float>(5 + (int)new_itm_->type * 33);
      SDL_FRect pos_rect{
          tab_x + pos_.x - origin.x,
          24 + pos_.y - origin.y,
          static_cast<float>(icon->w),
          static_cast<float>(icon->h),
      };
      Window::Render(icon, nullptr, &pos_rect);
    }
  }
}

bool PackageUiSystem::RenderItemsInfo() {
  if (CursorGameInstance::cursor_ui_ != Render) {
    return true;
  }
  if (CursorGameInstance::modal_overlay_) {
    return true;
  }
  // maplegd：手持物品时不显示 hover tooltip（图标已经跟着光标走）。
  if (CursorGameInstance::cursor_hand_.has_value()) {
    return true;
  }
  constexpr int tooltip_offset = 15;
  auto index_opt = mouse_index_;
  if (!index_opt.has_value()) {
    return true;
  }
  const size_t index = static_cast<size_t>(index_opt.value());
  auto& items = PackageGameInstance::data_[active_tab_];

  if (index >= items.size() || items[index]->id.empty()) {
    return true;
  }
  const SDL_FPoint show_pos{
      Window::mouse_pos_.x + tooltip_offset,
      Window::mouse_pos_.y + tooltip_offset,
  };

  // 统一使用指针，通过重载或模板区分类型
  if (active_tab_ == (int)ItemEnum::kEquip) {
    auto& equip = static_cast<GameEquipItem&>(*items[index]);
    TooltipUiSystem::RenderEquip(equip, show_pos.x, show_pos.y);
  } else if (active_tab_ == (int)ItemEnum::kDeco) {
    auto& deco = static_cast<GameDecoItem&>(*items[index]);
    TooltipUiSystem::RenderDeco(deco, show_pos.x, show_pos.y);
  } else {
    TooltipUiSystem::RenderItem(*items[index], show_pos.x, show_pos.y);
  }
  return true;
}

void PackageUiSystem::RenderItems() {
  constexpr SDL_FPoint slot_pos{8, 51};
  constexpr int slot_space_x = 4;
  constexpr int slot_space_y = 2;
  constexpr int slot_size = 32;
  // 格子贴图实际是 33x33（item.img/canvas:disabled），现金标记要按格子
  // 的真实大小贴右下角，否则会偏进格子里面 1px。
  float cell_w = static_cast<float>(slot_size) + 1.0f;
  float cell_h = static_cast<float>(slot_size) + 1.0f;
  if (auto* slot_tex = WzResource::LoadTexture(
          WzResource::ui_->find(u"Item.img/canvas:disabled"))) {
    cell_w = static_cast<float>(slot_tex->w);
    cell_h = static_cast<float>(slot_tex->h);
  }
  constexpr int slots_per_row = 5;
  constexpr int max_rows = 6;
  constexpr int items_per_page = slots_per_row * max_rows;

  // 获取数据
  auto& items = PackageGameInstance::data_[active_tab_];

  const size_t start_index = static_cast<size_t>(page_) * slots_per_row;
  const size_t end_index = std::min(start_index + items_per_page, items.size());
  const int slot_count = PackageGameInstance::GetSlotCount(active_tab_);

  for (size_t i = start_index; i < start_index + 30; ++i) {
    // 只画当前页真实拥有的格数（普通页 30，Cash/Deco 150，旧档可扩）。
    if (i >= static_cast<size_t>(slot_count)) {
      break;
    }
    // 计算行列
    const size_t local_index = i - start_index;
    const int row = local_index / slots_per_row;
    const int col = local_index % slots_per_row;
    if (i >= items.size()) {
      auto x = pos_.x + slot_pos.x + col * (slot_size + slot_space_x);
      auto y = pos_.y + slot_pos.y + row * (slot_size + slot_space_y);

      auto icon = WzResource::LoadTexture(
          WzResource::ui_->find(u"Item.img/canvas:disabled"));
      SDL_FRect pos_rect{
          std::floor(x),
          std::floor(y),
          static_cast<float>(icon->w),
          static_cast<float>(icon->h),
      };
      Window::Render(icon, nullptr, &pos_rect);
      continue;
    }
    auto& item = items[i];
    if (item->id.empty())
      continue;

    wz::Node* info;
    // 加载信息
    if (active_tab_ == (int)ItemEnum::kEquip ||
        active_tab_ == (int)ItemEnum::kDeco) {
      info = EquipGameInstance::LoadEquipInfo(item->id);
    } else {
      info = ItemGameInstance::LoadItemInfo(item->id, 0);
    }

    auto icon = info == nullptr ? nullptr
                                : WzResource::LoadTexture(info->get_child(u"icon"));
    // 变娃娃的宠物（寿命到期）在背包里用死亡图标 info/iconD（095 CPetTemplate）。
    if (info != nullptr && active_tab_ == (int)ItemEnum::kCash &&
        PetGameInstance::IsPetItem(item->id)) {
      const auto pet_id = static_cast<uint32_t>(
          std::stoi(std::string{item->id.begin(), item->id.end()}));
      if (auto it = PetGameInstance::pets_.find(pet_id);
          it != PetGameInstance::pets_.end() &&
          PetGameInstance::IsPetDead(it->second)) {
        if (auto* dead = info->get_child(u"iconD"); dead != nullptr) {
          if (auto dead_icon = WzResource::LoadTexture(dead);
              dead_icon != nullptr) {
            icon = dead_icon;
          }
        }
      }
    }
    if (!icon)
      continue;

    // 格子左上角与图标位置。
    const float cell_x =
        pos_.x + slot_pos.x + col * (slot_size + slot_space_x);
    const float cell_y =
        pos_.y + slot_pos.y + row * (slot_size + slot_space_y);
    const float x = cell_x + (slot_size - icon->w) * 0.5f;
    const float y = cell_y + (slot_size - icon->h) * 0.5f;

    SDL_FRect pos_rect{
        std::floor(x),
        std::floor(y),
        static_cast<float>(icon->w),
        static_cast<float>(icon->h),
    };

    // 装备阴影：maplegd ItemSlot 只给 Equip 页的道具画 Item.img/canvas:shadow，
    // 其他道具的图标自带阴影。
    if (active_tab_ == (int)ItemEnum::kEquip) {
      if (auto* shadow = WzResource::LoadTexture(
              WzResource::ui_->find(u"Item.img/canvas:shadow"));
          shadow != nullptr) {
        SDL_FRect shadow_rect{
            std::floor(cell_x + 3.0f),
            std::floor(cell_y + 26.0f),
            static_cast<float>(shadow->w),
            static_cast<float>(shadow->h),
        };
        Window::Render(shadow, nullptr, &shadow_rect);
      }
    }

    // 当前在场宠物：Cash 页对应格子铺一层 #BBCCDD 底色（maplegd
    // ItemWindow.ACTIVE_PET_FILL），不是 activeIcon2 徽章。
    if (active_tab_ == (int)ItemEnum::kCash && PetGameInstance::active_ &&
        PetGameInstance::pet_id_ == item->id) {
      SDL_SetRenderDrawColor(Window::renderer_, 0xBB, 0xCC, 0xDD, 255);
      SDL_FRect fill_rect{std::floor(cell_x), std::floor(cell_y),
                          static_cast<float>(slot_size),
                          static_cast<float>(slot_size)};
      Window::FillRect(&fill_rect);
    }

    Window::Render(icon, nullptr, &pos_rect);

    // 到期时钟：有到期时间的道具在图标左上角贴 ItemIcon.img/timeLimit
    // （11x11，maplegd item_slot.gd 的 show_expiry）。
    if (item->expire != 0) {
      if (auto* clock = WzResource::LoadTexture(
              WzResource::ui_->find(u"ItemIcon.img/timeLimit"));
          clock != nullptr) {
        SDL_FRect badge{
            pos_rect.x,
            pos_rect.y,
            static_cast<float>(clock->w),
            static_cast<float>(clock->h),
        };
        Window::Render(clock, nullptr, &badge);
      }
    }

    // 现金道具标记：Cash / Deco 页签都贴一个 Item.img/Cash 到格子右下角
    // （maplegd item_slot.gd 用的就是 Item 的 Cash，13x13）。
    if (active_tab_ == (int)ItemEnum::kCash ||
        active_tab_ == (int)ItemEnum::kDeco) {
      auto* mark = WzResource::LoadTexture(
          WzResource::ui_->find(u"Item.img/Cash"));
      if (mark != nullptr) {
        pos_rect.x = std::floor(cell_x + cell_w - static_cast<float>(mark->w));
        pos_rect.y = std::floor(cell_y + cell_h - static_cast<float>(mark->h));
        pos_rect.w = static_cast<float>(mark->w);
        pos_rect.h = static_cast<float>(mark->h);
        Window::Render(mark, nullptr, &pos_rect);
      }
    }

    // render new item
    if (new_itm_.has_value()) {
      if (active_tab_ == (int)new_itm_->type && i == new_itm_->index) {
        auto now = Window::dt_now_;
        auto new_item_node = WzResource::ui_->find(u"Item.img/New/inventory");
        auto sum = new_item_node->children_count() * 100;
        auto offset = now % sum;  // 取余，得到周期内偏移
        auto i = offset / 100;
        new_item_node = new_item_node->get_child(std::to_string(i));
        icon = WzResource::LoadTexture(new_item_node);
        pos_rect.x = static_cast<int>(cell_x) - 1;
        pos_rect.y = static_cast<int>(cell_y) - 2;
        pos_rect.w = icon->w;
        pos_rect.h = icon->h;
        Window::Render(icon, nullptr, &pos_rect);
      }
    }
    // render active ball
    if (active_tab_ == (int)ItemEnum::kConsume) {
      auto active_ball = PackageGameInstance::LoadActiveBall();
      if (active_ball == &item) {
        auto node = WzResource::ui_->find(u"Item.img/canvas:activeIcon");
        icon = WzResource::LoadTexture(node);
        pos_rect.x = static_cast<int>(cell_x) - 1;
        pos_rect.y = static_cast<int>(cell_y) - 2;
        pos_rect.w = icon->w;
        pos_rect.h = icon->h;
        Window::Render(icon, nullptr, &pos_rect);
      }
    }

    // render num
    if (ShowItemCount(active_tab_, *item)) {
      PackageUiSystem::RenderNumber(ItemCountForDisplay(active_tab_, item),
                                    static_cast<int>(cell_x) + 1,
                                    static_cast<int>(cell_y) + 20);
    }

    // 冷却遮罩（maplegd ItemWindow._get_cooldown_frame）：Use/Cash 页，
    // 按已过去比例从 Item.img/cooltime/0..14 取一帧，压在图标和数量上。
    if (active_tab_ == (int)ItemEnum::kConsume ||
        active_tab_ == (int)ItemEnum::kCash) {
      const int frame = ItemGameInstance::GetItemCooldownFrame(item->id);
      if (frame >= 0) {
        const auto text = std::to_string(frame);
        const std::u16string frame_str{text.begin(), text.end()};
        auto* node =
            WzResource::ui_->find(u"Item.img/cooltime/" + frame_str);
        if (auto* cool = WzResource::LoadTexture(node); cool != nullptr) {
          const auto origin = WzResource::LoadFpoint(node->get_child(u"origin"));
          SDL_FRect cool_rect{
              std::floor(cell_x - origin.x),
              std::floor(cell_y - origin.y),
              static_cast<float>(cool->w),
              static_cast<float>(cool->h),
          };
          Window::Render(cool, nullptr, &cool_rect);
        }
      }
    }
  }
}


UIComponents& PackageUiSystem::GetComponent() {
  const static std::array<Button::Callback, 4> kCallbacks = {
      EventClose,
      EventButtonCoin,
      EventButtonGather,
      EventButtonSort,
  };

  components_.clear();
  const static std::array buttons_nodes = {
      WzResource::ui_->find(u"Basic.img/BtClose"),
      WzResource::ui_->find(u"Item.img/AutoBuild/button:Coin"),
      WzResource::ui_->find(u"Item.img/AutoBuild/button:Gather"),
      WzResource::ui_->find(u"Item.img/AutoBuild/button:Sort"),
  };
  auto wh = LoadWh();
  const std::array buttons_rect = {
      SDL_FRect{wh.x - 18, 6, 12, 12},  //
      SDL_FRect{8, 268, 14, 14},        //
      SDL_FRect{164, 6, 12, 12},        //
      SDL_FRect{177, 6, 12, 12},        //
  };

  for (size_t i = 0; i < buttons_nodes.size(); ++i) {
    SDL_FRect rect = buttons_rect[i];
    rect.x += pos_.x;
    rect.y += pos_.y;
    rect.x = (int)rect.x;
    rect.y = (int)rect.y;
    Button button{.node = buttons_nodes[i],
                  .rect = rect,
                  // Gather/Sort 和 maplegd 一样死亡时禁用；Coin/Close 保持可点。
                  .enable = i < 2 || CharacterStatGameInstance::GetHp() > 0,
                  .focused = CursorGameInstance::cursor_ui_ == Render &&
                             !CursorGameInstance::modal_overlay_};
    components_.push_back(button);
    if (i < kCallbacks.size()) {
      std::get<Button>(components_.back()).callback = kCallbacks[i];
    }
  }

  const static auto tab_node = WzResource::ui_->find(u"Item.img/Tab");
  std::vector<SDL_FRect> tab_rects;
  for (uint8_t i = 0; i < 6; i++) {
    tab_rects.push_back(
        SDL_FRect{static_cast<float>(int(pos_.x + 5 + i * 33)),
                  static_cast<float>(int(pos_.y + 24)), 33, 19});
  }
  components_.push_back(
      Tab{tab_node, u"enabled", u"disabled", tab_rects, active_tab_});

  const SDL_FPoint vscr_lt{188, 51};
  const uint32_t vscr_length = 202;
  auto size = static_cast<size_t>(std::ceil(
      PackageGameInstance::GetSlotCount(active_tab_) / 5.0));
  auto cursor_in = CursorGameInstance::cursor_ui_;
  bool top = cursor_in == Render && !CursorGameInstance::modal_overlay_;
  Scroll scroll(page_, static_cast<uint32_t>(size), vscr_length, 6);
  scroll.pos = {static_cast<float>((int)pos_.x + vscr_lt.x),
                static_cast<float>((int)pos_.y + vscr_lt.y)};
  scroll.top = top;
  components_.push_back(scroll);
  return components_;
}


void PackageUiSystem::RenderMeso() {
  Freetype::LoadSize(12);
  Freetype::LoadColor(0, 0, 0, 255);
  auto meso = TextGameInstance::FormatWithCommas(PackageGameInstance::meso_);
  std::u16string meso2 = {meso.begin(), meso.end()};
  auto w = Freetype::LoadW(meso2);
  Freetype::DrawLine(meso2, pos_.x + 165 - w, pos_.y + 266);
}

bool PackageUiSystem::Render() {
  CalMouseIndex();
  // 整理/丢弃后页签里的行数可能变少：把滚动位置夹回最大页，避免停在空白页。
  {
    const int slot_count = PackageGameInstance::GetSlotCount(active_tab_);
    const int max_page = std::max(
        0, static_cast<int>(std::ceil(
               std::max(0, slot_count - 30) / 5.0)));
    if (page_ > max_page) {
      page_ = static_cast<uint8_t>(max_page);
      tab_rows_[active_tab_] = page_;
    }
  }
  RenderBackgrnd();
  RenderUI();
  RenderTab();
  RenderItems();
  RenderMeso();
  return true;
}

SDL_FPoint PackageUiSystem::LoadWh() {
  return {209, 289};
}

void PackageUiSystem::Open() {
  const bool was_open = std::ranges::contains(System::render_systems_, &Render);
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    auto wh = LoadWh();
    auto& camera = CameraGameInstance::camera_;
    pos_ = last_pos_;
    const bool placed = LoadWindowPlacement(
        static_cast<int>(camera.w), static_cast<int>(camera.h), pos_);
    if (!placed) {
      // sdlMS 的小地图占着左上角，不能照搬 maplegd 的 (30,30)；
      // 没有存档时沿用原来的居中位置，拖动后再按分辨率记住。
      pos_.x = (camera.w - wh.x) / 2;
      pos_.y = (camera.h - wh.y) / 2;
    }
    pos_.x = std::clamp(pos_.x, 0.0f, std::max(0.0f, camera.w - wh.x));
    pos_.y = std::clamp(pos_.y, 0.0f, std::max(0.0f, camera.h - wh.y));
    last_pos_ = pos_;

    active_tab_ = last_tab_;
    page_ = tab_rows_[active_tab_];
    const int max_page = std::max(
        0, static_cast<int>(std::ceil(
               std::max(0, static_cast<int>(
                                   PackageGameInstance::GetSlotCount(active_tab_)) -
                               30) /
               5.0)));
    page_ = std::min<uint8_t>(page_, static_cast<uint8_t>(max_page));

    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);

    EventMotion(nullptr);
    if (!was_open) {
      AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
    }
  }
}

void PackageUiSystem::Close() {
  const bool was_open = std::ranges::contains(System::render_systems_, &Render);
  std::erase(System::render_systems_, Render);
  std::erase(System::render_systems_, RenderItemsInfo);
  std::erase(System::event_systems_, Event);

  EventDragEnd();
  last_pos_ = pos_;
  SaveWindowPlacement(static_cast<int>(CameraGameInstance::camera_.w),
                      static_cast<int>(CameraGameInstance::camera_.h), pos_);
  // 关窗时把手持物放回格子（数据一直都在原位，清掉手持状态即可）。
  // 网络丢弃还没回包时先别清，等服务端用光标槽位扣物品。
  if (!CursorGameInstance::cursor_hand_net_.has_value()) {
    CursorGameInstance::cursor_hand_ = std::nullopt;
  }
  new_itm_ = std::nullopt;
  if (was_open) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
  }
}

void PackageUiSystem::EventTop() {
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

bool PackageUiSystem::EventClickItem(SDL_Event* event) {
  // 网络手占用时拒绝操作
  if (CursorGameInstance::cursor_hand_net_.has_value()) {
    return false;
  }

  auto index = mouse_index_;
  if (!index.has_value()) {
    return false;
  }

  // 新获取的物品
  if (new_itm_.has_value()) {
    if (active_tab_ == (int)new_itm_->type &&
        new_itm_->index == index.value()) {
      new_itm_ = std::nullopt;
    }
  }

  // 无手持物品：拾取
  if (!CursorGameInstance::cursor_hand_.has_value()) {
    const auto& r = PackageGameInstance::data_[active_tab_];
    if (index.value() >= r.size() || r[index.value()]->id.empty()) {
      return false;
    }
    CursorGameInstance::cursor_hand_ = {
        .type = CursorGameInstance::CursorHandType::kPackage,
        .val = active_tab_,
        .sub_val = index.value(),
    };
    pick_time_ = Window::dt_now_;
    pick_pos_ = {event->button.x, event->button.y};
    pick_tab_ = active_tab_;
    pick_index_ = index.value();
    AudioGameInstance::PlayNow(u"UI.img/DragStart");
    return true;
  }

  // 有手持物品
  auto& sf = CharacterGameInstance::self_;
  auto& hand = CursorGameInstance::cursor_hand_.value();
  auto& r = PackageGameInstance::data_[hand.val];
  if (index.value() >= r.size()) {
    AudioGameInstance::PlayNow(u"UI.img/DragEnd");
    CursorGameInstance::cursor_hand_ = std::nullopt;
    return false;
  }
  // maplegd DoubleClick：第二次按压必须在拾起后的 500ms 内、且离第一次
  // 按压位置不超过 4px，否则只是把物品放回原格（不会使用）。
  const bool same_slot =
      hand.type == CursorGameInstance::CursorHandType::kPackage &&
      hand.val == active_tab_ && hand.sub_val == index.value();
  if (same_slot) {
    const bool double_click =
        Window::dt_now_ - pick_time_ <= 500 &&
        std::fabs(event->button.x - pick_pos_.x) <= 4.0f &&
        std::fabs(event->button.y - pick_pos_.y) <= 4.0f;
    // 交易窗口打开时，双击背包格 = 把该物品放进自己的交易栏（maplegd）。
    if (double_click && TradeUiSystem::IsOpen()) {
      const auto tab = hand.val;
      const auto slot = hand.sub_val;
      CursorGameInstance::cursor_hand_ = std::nullopt;
      TradeUiSystem::OfferPackageItem(tab, slot);
      return true;
    }
    auto& it = PackageGameInstance::data_[hand.val][hand.sub_val];
    if (!double_click || !CanUseByDoubleClick(hand.val, *it)) {
      AudioGameInstance::PlayNow(u"UI.img/DragEnd");
      CursorGameInstance::cursor_hand_ = std::nullopt;
      return true;
    }
  }
  // 移动/换位/跨页使用卷轴：500ms 请求闸门（maplegd _can_request）。
  if (!same_slot) {
    if (!CanInventoryAction()) {
      AudioGameInstance::PlayNow(u"UI.img/DragEnd");
      CursorGameInstance::cursor_hand_ = std::nullopt;
      return true;
    }
    MarkInventoryAction();
  }
  switch ((CursorGameInstance::CursorHandType)hand.type) {
    case CursorGameInstance::CursorHandType::kEquipment: {
      if (active_tab_ != (int)ItemEnum::kEquip) {
        break;
      }
      auto& r = PackageGameInstance::data_[(int)ItemEnum::kEquip];
      if (r[index.value()]->id.empty()) {
        auto eqp = EquipGameInstance::LoadEquip(hand.sub_val);
        auto eqp2 = std::polymorphic<GameItem>(eqp->value());
        r[index.value()] = eqp2;
        *eqp = std::nullopt;
        AudioGameInstance::PlayNow(u"UI.img/DragEnd");
        CursorGameInstance::cursor_hand_ = std::nullopt;
        CharacterLogicSystem::cct_.map_id = SceneSystemInstance::map_id_;
      }
      break;
    }
    case CursorGameInstance::CursorHandType::kDeco: {
      if (active_tab_ != (int)ItemEnum::kDeco) {
        break;
      }
      auto& r = PackageGameInstance::data_[(int)ItemEnum::kDeco];
      if (r[index.value()]->id.empty()) {
        auto eqp = EquipGameInstance::LoadDeco(hand.sub_val);
        auto eqp2 = std::polymorphic<GameItem>(eqp->value());
        r[index.value()] = eqp2;
        *eqp = std::nullopt;
        AudioGameInstance::PlayNow(u"UI.img/DragEnd");
        CursorGameInstance::cursor_hand_ = std::nullopt;
        CharacterLogicSystem::cct_.map_id = SceneSystemInstance::map_id_;
      }
      break;
    }
    case CursorGameInstance::CursorHandType::kPackage: {
      if (hand.val != active_tab_) {
        // 只有卷轴类道具可以跨tab使用
        auto& itm = r.at(hand.sub_val);
        if (!((ItemEnum)active_tab_ == ItemEnum::kEquip &&
              hand.val == (int)ItemEnum::kConsume &&
              itm->id.starts_with(u"0204"))) {
          CursorGameInstance::cursor_hand_ = std::nullopt;
          return true;
        }
      }
      switch ((ItemEnum)hand.val) {
        case ItemEnum::kEquip: {
          // 点击的是同一个格子：尝试穿戴
          if (hand.val == active_tab_) {
            AudioGameInstance::PlayNow(u"UI.img/DragEnd");
            if (hand.sub_val == index.value()) {
              // 双击成功判定后先放手：穿戴失败时也不要把物品挂在光标上。
              CursorGameInstance::cursor_hand_ = std::nullopt;
              EquipGameInstance::UseEquip(index.value());
              return true;
            } else {
              auto& equips = r;
              // 点击不同格子：交换
              std::swap(equips[hand.sub_val], equips[index.value()]);
              CursorGameInstance::cursor_hand_ = std::nullopt;
              return true;
            }
          } else {
          }
          break;
        }
        case ItemEnum::kDeco: {
          AudioGameInstance::PlayNow(u"UI.img/DragEnd");
          if (hand.sub_val == index.value()) {
            EquipGameInstance::UseDeco(index.value());
            CursorGameInstance::cursor_hand_ = std::nullopt;
            return true;
          } else {
            auto& decos = r;
            // 点击不同格子：交换
            std::swap(decos[hand.sub_val], decos[index.value()]);
            CursorGameInstance::cursor_hand_ = std::nullopt;
            return true;
          }
          break;
        }
        case ItemEnum::kCash: {
          // 现金栏：宠物/天气/戒指等，双击（拾起后再点同格）= 使用；
          // 同 id 的现金道具按 slotMax 合并，其余情况换位。
          AudioGameInstance::PlayNow(u"UI.img/DragEnd");
          auto& cash = PackageGameInstance::data_[hand.val];
          if (hand.sub_val != index.value()) {
            if (!MergeStacks(cash.at(index.value()), cash.at(hand.sub_val))) {
              std::swap(cash.at(hand.sub_val), cash.at(index.value()));
            }
          } else {
            ItemGameInstance::UseItem(cash.at(index.value()));
          }
          CursorGameInstance::cursor_hand_ = std::nullopt;
          break;
        }
        case ItemEnum::kEtc:
        case ItemEnum::kInstall:
        case ItemEnum::kConsume: {
          AudioGameInstance::PlayNow(u"UI.img/DragEnd");
          // 处理普通背包栏
          auto& r = PackageGameInstance::data_[hand.val];
          if ((int)ItemEnum::kEquip == active_tab_) {
            // 卷轴
            auto& equips = PackageGameInstance::data_[active_tab_];
            auto& equip = equips[index.value()];
            auto& itm = r.at(hand.sub_val);
            auto& eq = static_cast<GameEquipItem&>(*equip);
            auto& it = static_cast<GameConsumeItem&>(*itm);
            EquipGameInstance::UseEquipScroll(eq, it);
            CursorGameInstance::cursor_hand_ = std::nullopt;
            return true;
          }
          if (hand.sub_val != index.value()) {
            // 可堆叠道具合并（带到期时间 / 207、233 的不合并），否则换位。
            auto& itm0 = r.at(index.value());
            auto& itm1 = r.at(hand.sub_val);
            if (!MergeStacks(itm0, itm1)) {
              std::swap(r.at(hand.sub_val), r.at(index.value()));
            }
          } else {
            // 使用道具
            auto& itm = r.at(index.value());
            ItemGameInstance::UseItem(itm);
          }
          CursorGameInstance::cursor_hand_ = std::nullopt;
          break;
        }
        default: {
          break;
        }
      }
      break;
    }
    default: {
      break;
    }
  }
  return true;
}

void PackageUiSystem::EventDragStart(SDL_Event* event) {
  auto wh = LoadWh();
  SDL_FRect pos_rect = {pos_.x, pos_.y, wh.x, 20};
  SDL_FPoint mouse_pos = {event->button.x, event->button.y};
  if (SDL_PointInRectFloat(&mouse_pos, &pos_rect)) {
    drag_ = {pos_.x - event->button.x, pos_.y - event->button.y};
  }
  return;
}

void PackageUiSystem::EventDragEnd() {
  if (drag_.has_value()) {
    SaveWindowPlacement(static_cast<int>(CameraGameInstance::camera_.w),
                        static_cast<int>(CameraGameInstance::camera_.h), pos_);
  }
  drag_ = std::nullopt;
  return;
}

void PackageUiSystem::EventDragMove(SDL_Event* event) {
  if (drag_.has_value()) {
    pos_ = {event->motion.x + drag_->x, event->motion.y + drag_->y};
    auto& camera = CameraGameInstance::camera_;
    auto [w, h] = LoadWh();
    pos_.x = SnapToEdge(pos_.x, camera.w - w);
    pos_.y = SnapToEdge(pos_.y, camera.h - h);
    pos_.x = std::clamp(pos_.x, (float)0, camera.w - w);
    pos_.y = std::clamp(pos_.y, (float)0, camera.h - h);
    last_pos_ = pos_;
  }
  return;
}

void PackageUiSystem::Toggle() {
  auto fn = &Render;
  if (std::ranges::contains(System::render_systems_, fn)) {
    Close();
  } else {
    Open();
  }
}

bool PackageUiSystem::CursorIn() {
  auto [w, h] = LoadWh();
  auto& mouse = Window::mouse_pos_;
  SDL_FRect pos_rect{pos_.x, pos_.y, w, h};
  return SDL_PointInRectFloat(&mouse, &pos_rect);
}

void PackageUiSystem::EventClose() {
  Close();
}

void PackageUiSystem::EventButtonCoin() {
  // maplegd：死亡状态点 Coin 先弹提示，不打开数量框。
  if (CharacterStatGameInstance::GetHp() <= 0) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ = WzResource::LoadMSString(
        u"package2/t0", u"You can't do it once you're dead.");
    NoticeUiSystem::Open();
    return;
  }
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kThrowMul;
  NoticeUiSystem::data_ = nullptr;
  // notice_ui_system::close();
  NoticeUiSystem::Open();
}

void PackageUiSystem::BeginSlotCoupon() {
  coupon_tab_ = 0;
  ContinueSlotCoupon();
}

bool PackageUiSystem::CanInventoryAction() {
  return Window::dt_now_ - last_action_ms_ >= 500;
}

void PackageUiSystem::MarkInventoryAction() {
  last_action_ms_ = Window::dt_now_;
}

void PackageUiSystem::ContinueSlotCoupon() {
  // 背包分页名读 sdlMS.wz（tabName/<分页>），首次使用时读取。
  static const std::u16string kTabNames[] = {
      WzResource::LoadMSString(u"tabName/Equip", u"Equip"),
      WzResource::LoadMSString(u"tabName/Use", u"Use"),
      WzResource::LoadMSString(u"tabName/Set-up", u"Set-up"),
      WzResource::LoadMSString(u"tabName/Etc", u"Etc")};
  if (coupon_tab_ >= 4) {
    coupon_tab_ = 4;
    return;
  }
  const uint8_t tab = coupon_tab_;
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kConfirm;
  NoticeUiSystem::notice_text_ =
      WzResource::LoadMSString(u"package2/t1", u"Expand your ") +
      kTabNames[tab] +
      WzResource::LoadMSString(u"package2/t2", u" inventory by 5 slots?");
  NoticeUiSystem::on_confirm_ = [tab] {
    if (PackageGameInstance::ExpandSlotCount(tab, 5)) {
      ItemGameInstance::DecItemById(u"05680001");
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
      NoticeUiSystem::notice_text_ = WzResource::LoadMSString(
          u"package2/t3", u"Inventory expanded by 5 slots.");
      NoticeUiSystem::Open();
    } else {
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
      NoticeUiSystem::notice_text_ = WzResource::LoadMSString(
          u"package2/t4", u"This inventory is already at maximum.");
      NoticeUiSystem::Open();
    }
    coupon_tab_ = 4;
  };
  // No = 问下一个页签；四个都不要就不消耗券。
  NoticeUiSystem::on_cancel_ = [] {
    ++coupon_tab_;
    PackageUiSystem::ContinueSlotCoupon();
  };
  NoticeUiSystem::Open();
}


void PackageUiSystem::EventButtonGather() { ArrangeCurrentTab(false); }

void PackageUiSystem::EventButtonSort() { ArrangeCurrentTab(true); }

void PackageUiSystem::ArrangeCurrentTab(bool sorted) {
  // 死亡状态下 maplegd 不允许整理（Gather/Sort 按钮禁用；这里再兜一层，
  // 防止通过其它路径触发）。
  if (CharacterStatGameInstance::GetHp() <= 0) {
    return;
  }
  // maplegd ItemWindow._arrange：整理前先把手持物放回。
  if (CursorGameInstance::cursor_hand_.has_value() &&
      !CursorGameInstance::cursor_hand_net_.has_value()) {
    CursorGameInstance::cursor_hand_ = std::nullopt;
  }
  auto& slots = PackageGameInstance::data_[active_tab_];
  std::vector<std::polymorphic<GameItem>> stacks;
  stacks.reserve(slots.size());

  // Gathering merges same-id plain stacks into the first stack of that id,
  // in slot order (maplegd Inventory.arrange). Expiring items, equips and
  // rechargeables keep their own slot.
  for (auto& item : slots) {
    if (item->id.empty()) {
      continue;
    }
    if (CanMergeStacks(active_tab_, *item, *item)) {
      for (auto& stack : stacks) {
        if (!CanMergeStacks(active_tab_, *stack, *item)) {
          continue;
        }
        const int dst_num = ItemGameInstance::LoadItemNum(stack);
        const int src_num = ItemGameInstance::LoadItemNum(item);
        const int slot_max = std::max(1, ItemGameInstance::LoadSlotMax(stack->id));
        const int add = std::min(std::max(0, slot_max - dst_num), src_num);
        if (add > 0) {
          ItemGameInstance::AddItemNum(stack, add);
          ItemGameInstance::DecItemNum(item, add);
        }
        if (item->id.empty() || ItemGameInstance::LoadItemNum(item) <= 0) {
          break;
        }
      }
    }
    if (!item->id.empty()) {
      stacks.push_back(item);
    }
  }

  if (sorted) {
    // 同 id 的多组（例如带过期时间不能合并的）保持原来的先后顺序。
    std::stable_sort(stacks.begin(), stacks.end(),
                     [](const std::polymorphic<GameItem>& a,
                        const std::polymorphic<GameItem>& b) {
                       return a->id < b->id;
                     });
  }

  const auto make_empty = []() -> std::polymorphic<GameItem> {
    switch (active_tab_) {
      case (int)ItemEnum::kEquip:
        return std::polymorphic<GameItem>(GameEquipItem{});
      case (int)ItemEnum::kConsume:
        return std::polymorphic<GameItem>(GameConsumeItem{});
      case (int)ItemEnum::kInstall:
        return std::polymorphic<GameItem>(GameInstallItem{});
      case (int)ItemEnum::kCash:
        return std::polymorphic<GameItem>(GameCashItem{});
      case (int)ItemEnum::kDeco:
        return std::polymorphic<GameItem>(GameDecoItem{});
      default:
        return std::polymorphic<GameItem>(GameEtcItem{});
    }
  };
  for (auto& slot : slots) {
    slot = make_empty();
  }
  for (size_t i = 0; i < stacks.size() && i < slots.size(); ++i) {
    slots[i] = stacks[i];
  }
}

bool PackageUiSystem::EventUI(SDL_Event* event) {
  EventClickItem(event);
  auto& components = GetComponent();
  for (auto& component : components) {
    if (auto* tab = std::get_if<Tab>(&component)) {
      if (auto i = tab->Click()) {
        // maplegd：手持物品时页签不切换。例外是 sdlMS 的卷轴跨页用法
        //（Use 页的 0204 卷轴需要切到装备页才能拖到装备上）。
        bool scroll_to_equip = false;
        if (CursorGameInstance::cursor_hand_.has_value()) {
          const auto hand = CursorGameInstance::cursor_hand_.value();
          scroll_to_equip =
              hand.type ==
                  CursorGameInstance::CursorHandType::kPackage &&
              hand.val == (int)ItemEnum::kConsume &&
              hand.sub_val <
                  PackageGameInstance::data_[hand.val].size() &&
              PackageGameInstance::data_[hand.val][hand.sub_val]
                  ->id.starts_with(u"0204") &&
              *i == (int)ItemEnum::kEquip;
          if (!scroll_to_equip) {
            return false;
          }
        }
        if (active_tab_ != *i) {
          if (new_itm_.has_value() && (int)new_itm_->type == active_tab_) {
            new_itm_ = std::nullopt;
          }
          tab_rows_[active_tab_] = page_;
          active_tab_ = *i;
          last_tab_ = *i;
          page_ = tab_rows_[active_tab_];
          // components 是按旧 tab 的 page 构建的；这里直接结束本次点击，
          // 避免下面的 Scroll::Click() 把 page_ 写回旧页。
          return false;
        }
      }
    }
  }
  if (DispatchButtonClick(components, true)) {
    return true;
  }
  for (auto& component : components) {
    if (auto* scroll = std::get_if<Scroll>(&component)) {
      page_ = scroll->Click();
      tab_rows_[active_tab_] = page_;
    }
  }
  return false;
}

void PackageUiSystem::EventMotion(SDL_Event* event) {
  auto& sys = System::render_systems_;
  std::erase(sys, RenderItemsInfo);
  auto it = std::ranges::find(sys, &CursorRenderSystem::Render);
  if (it != sys.end()) {
    sys.insert(it, RenderItemsInfo);
  }
}

void PackageUiSystem::EventWheel(SDL_Event* event) {
  if (CursorGameInstance::cursor_ui_ != Render) {
    return;
  }
  auto dy = event->wheel.integer_y;
  if (dy > 0) {
    // up
    if (page_ > 0) {
      page_ -= 1;
    }
  } else {
    // down
    const int item_count = PackageGameInstance::GetSlotCount(active_tab_);
    auto size = static_cast<int>(std::ceil(std::max(0, item_count - 30) / 5.0));
    size = std::max(0, size);
    if (page_ < size) {
      page_++;
    }
  }
  tab_rows_[active_tab_] = page_;
}

void PackageUiSystem::EventMotionBtAudio(SDL_Event* event) {
  static int8_t bt_audio = -1;
  int8_t bt_in = static_cast<int8_t>(ButtonHoverIndex(GetComponent()));
  if (bt_in != -1 && bt_audio != bt_in) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseOver");
  }
  bt_audio = bt_in;
}

bool PackageUiSystem::Event(SDL_Event* event) {
  static int vscroll_drag = -1;
  bool r = true;
  switch (event->type) {
    case SDL_EVENT_KEY_DOWN: {
      auto scan_code = event->key.scancode;
      switch (scan_code) {
        case SDL_SCANCODE_ESCAPE: {
          // maplegd：手持物品时 Esc 只把物品放回，不关窗口。
          if (CursorGameInstance::cursor_hand_.has_value() &&
              !CursorGameInstance::cursor_hand_net_.has_value()) {
            AudioGameInstance::PlayNow(u"UI.img/DragEnd");
            CursorGameInstance::cursor_hand_ = std::nullopt;
            return false;
          }
          if (CursorGameInstance::cursor_hand_.has_value()) {
            return false;
          }
          Toggle();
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
        uint32_t val = page_;
        if (DispatchScrollDragMove(GetComponent(), vscroll_drag,
                                   {event->motion.x, event->motion.y}, val)) {
          page_ = static_cast<uint8_t>(val);
          tab_rows_[active_tab_] = page_;
        }
      }
      EventMotion(event);
      EventDragMove(event);
      EventMotionBtAudio(event);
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

}  // namespace sdlms
