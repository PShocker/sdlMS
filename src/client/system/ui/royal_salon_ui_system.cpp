#include "src/client/system/ui/royal_salon_ui_system.h"

#include "src/client/game/game_item.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/keyboard_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/system/input/keyboard_input_system.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/render/character_render_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/component/button.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_scancode.h>
#include <wz/Node.h>
#include <wz/Property.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sdlms {

namespace {

constexpr const char16_t* kVipHairCouponId = u"05150100";
constexpr const char16_t* kVipFaceCouponId = u"05152200";

struct Style {
  std::u16string id;
  std::u16string name;
};

struct PageSlot {
  std::u16string id;
  std::u16string name;
  GameCharacter character;
};

struct RoyalRect {
  SDL_FPoint pos;
  SDL_FPoint size;
};

struct RoyalLayout {
  SDL_FPoint window;
  SDL_FPoint grid_start;
  SDL_FPoint grid_step;
  int grid_cols;
  int grid_rows;
  SDL_FPoint avatar_foot;
  RoyalRect name;
  float name_width;
  RoyalRect apply;
  RoyalRect tab_face;
  RoyalRect tab_hair;
  RoyalRect search;
  RoyalRect search_text;
  RoyalRect close;
  RoyalRect previous;
  RoyalRect next;
  RoyalRect count;
  RoyalRect page;
  RoyalRect outfit;
  SDL_FPoint notice_pos;
  SDL_FPoint notice_size;
  RoyalRect notice_ok;
  RoyalRect notice_cancel;
  RoyalRect notice_text;
  int notice_line_height;
  int search_limit;
};

struct RoyalState {
  SDL_FPoint pos{};
  bool confirm_open = false;
  int tab = 1;  // 0 = 脸型，1 = 发型
  // 由打开窗口的 NPC 类型锁定：理发 NPC 只允许发型，整容 NPC 只允许脸型。
  bool tab_locked = true;
  int page = 0;
  // 预览默认沿用当前人物的衣服、眼睛/脸饰和全部装备，只替换造型格里的
  // 发型（或脸型）；「原型」按钮只是可选的去装备视图，不改变默认表现。
  bool outfit_hidden = false;
  std::u16string pending_id;
  std::u16string pending_name;
  TextInput search{};
  std::u16string last_search;
  std::vector<Style> hair_styles;
  std::vector<Style> face_styles;
  std::vector<Style> filtered;
  std::vector<PageSlot> page_slots;
  bool hair_loaded = false;
  bool face_loaded = false;
};

RoyalState state;

std::u16string NumText(size_t value) {
  const auto s = std::to_string(value);
  return {s.begin(), s.end()};
}

SDL_FPoint ReadConfigVec(const std::u16string& path, SDL_FPoint fallback) {
  if (WzResource::ui_ == nullptr) {
    return fallback;
  }
  auto* node = WzResource::ui_->find(path);
  if (node == nullptr || node->type != wz::Type::Vector2D) {
    return fallback;
  }
  return WzResource::LoadFpoint(node);
}

int ReadConfigInt(const std::u16string& path, int fallback) {
  if (WzResource::ui_ == nullptr) {
    return fallback;
  }
  auto* node = WzResource::ui_->find(path);
  if (node == nullptr || node->type != wz::Type::Int) {
    return fallback;
  }
  return static_cast<wz::Property<int32_t>*>(node)->get();
}

const RoyalLayout& LoadRoyalLayout() {
  static const RoyalLayout layout = [] {
    RoyalLayout l{};
    const auto config = [](const char16_t* path) {
      return std::u16string(u"RoyalSalon.img/Config/") + path;
    };
    const auto vec = [&](const char16_t* path, SDL_FPoint fallback) {
      return ReadConfigVec(config(path), fallback);
    };
    const auto num = [&](const char16_t* path, int fallback) {
      return ReadConfigInt(config(path), fallback);
    };
    const auto rect = [&](const char16_t* path, SDL_FPoint pos,
                          SDL_FPoint size) {
      return RoyalRect{ReadConfigVec(config(path) + u"/pos", pos),
                       ReadConfigVec(config(path) + u"/size", size)};
    };

    l.window = vec(u"window", {593, 600});
    l.grid_start = vec(u"gridStart", {9, 49});
    l.grid_step = vec(u"gridStep", {116, 128});
    l.grid_cols = std::max(1, num(u"gridCols", 5));
    l.grid_rows = std::max(1, num(u"gridRows", 4));
    l.avatar_foot = vec(u"slot/avatarFoot", {60, 78});
    l.name = rect(u"slot/name", {5, 87}, {100, 17});
    l.name_width = static_cast<float>(std::max(1, num(u"slot/nameWidth", 100)));
    l.apply = rect(u"slot/apply", {25, 105}, {60, 17});
    l.tab_face = rect(u"tabFace", {5, 23}, {34, 19});
    l.tab_hair = rect(u"tabHair", {39, 23}, {34, 19});
    l.search = rect(u"search", {371, 24}, {210, 16});
    l.search_text = rect(u"searchText", {373, 24}, {206, 16});
    l.close = rect(u"close", {574, 4}, {15, 15});
    l.previous = rect(u"previous", {196, 566}, {58, 22});
    l.next = rect(u"next", {339, 566}, {58, 22});
    l.count = rect(u"count", {12, 565}, {167, 24});
    l.page = rect(u"page", {261, 565}, {71, 24});
    l.outfit = rect(u"outfit", {500, 568}, {81, 18});
    l.notice_pos = vec(u"notice/pos", {164, 242});
    l.notice_size = vec(u"notice/size", {266, 116});
    l.notice_ok = rect(u"notice/ok", {155, 86}, {47, 19});
    l.notice_cancel = rect(u"notice/cancel", {205, 86}, {47, 19});
    l.notice_text = rect(u"notice/text", {15, 15}, {234, 56});
    l.notice_line_height = std::max(1, num(u"notice/lineHeight", 14));
    l.search_limit = std::max(1, num(u"searchLimit", 64));
    return l;
  }();
  return layout;
}

std::u16string RoyalTxt(const char16_t* key, const char16_t* fallback) {
  if (WzResource::ui_ != nullptr) {
    auto* node =
        WzResource::ui_->find(std::u16string(u"RoyalSalon.img/Txt/") + key);
    if (node != nullptr && node->type == wz::Type::String) {
      return static_cast<wz::Property<std::u16string>*>(node)->get();
    }
  }
  return fallback;
}

std::u16string ReplaceToken(std::u16string text, std::u16string_view token,
                            const std::u16string& value) {
  size_t at = 0;
  while ((at = text.find(token, at)) != std::u16string::npos) {
    text.replace(at, token.size(), value);
    at += value.size();
  }
  return text;
}

std::u16string LowerText(std::u16string text) {
  for (char16_t& c : text) {
    if (c >= u'A' && c <= u'Z') {
      c = static_cast<char16_t>(c - u'A' + u'a');
    }
  }
  return text;
}

std::u16string CouponIdForTab(int tab) {
  return tab == 1 ? std::u16string(kVipHairCouponId)
                  : std::u16string(kVipFaceCouponId);
}

int CountCoupon(const std::u16string& id) {
  int count = 0;
  for (auto& bucket : PackageGameInstance::data_) {
    for (auto& item : bucket) {
      if (item->id != id) {
        continue;
      }
      const int num = ItemGameInstance::LoadItemNum(item);
      count += std::max(1, num);
    }
  }
  return count;
}

bool ConsumeCoupon(const std::u16string& id) {
  for (auto& bucket : PackageGameInstance::data_) {
    for (auto& item : bucket) {
      if (item->id != id) {
        continue;
      }
      const int num = ItemGameInstance::LoadItemNum(item);
      if (num > 1) {
        ItemGameInstance::DecItemNum(item, 1);
      } else if (item->type == ItemEnum::kCash) {
        item = std::polymorphic<GameItem>(std::in_place_type<GameCashItem>);
      } else if (item->type == ItemEnum::kConsume) {
        item = std::polymorphic<GameItem>(std::in_place_type<GameConsumeItem>);
      } else {
        item = std::polymorphic<GameItem>(std::in_place_type<GameEtcItem>);
      }
      return true;
    }
  }
  return false;
}

// maplegd Beauty.get_style_gender：造型 id 的千位是性别（3x0xx / 2x0xx 男，
// 3x1xx / 2x1xx 女，其余（如 32xxx / 22xxx 等）为男女通用）。
bool StyleAllowedForGender(const std::u16string& id) {
  uint32_t value = 0;
  for (char16_t c : id) {
    if (c < u'0' || c > u'9') {
      return true;
    }
    value = value * 10 + static_cast<uint32_t>(c - u'0');
  }
  const uint32_t style_gender = (value / 1000) % 10;
  if (style_gender > 1) {
    return true;
  }
  const uint32_t gender = CharacterGameInstance::self_.gender == 1 ? 1 : 0;
  return style_gender == gender;
}

std::u16string CouponName(const std::u16string& id) {
  auto name = ItemGameInstance::LoadItemText(id, u"name");
  if (name.empty()) {
    name = id;
  }
  return name;
}

std::u16string CutToWidth(const std::u16string& text, float width) {
  if (Freetype::LoadW(text) <= width) {
    return text;
  }
  const std::u16string dots = u"...";
  float used = Freetype::LoadW(dots);
  std::u16string out;
  for (char16_t c : text) {
    const float w = Freetype::LoadW(std::u16string(1, c));
    if (used + w > width) {
      break;
    }
    out.push_back(c);
    used += w;
  }
  return out + dots;
}

float CenteredTextY(float top, float height) {
  return std::floor(top + (height - 12.0f) / 2.0f - 4.0f);
}

std::vector<std::u16string> WrapLines(const std::u16string& text,
                                      float width) {
  std::vector<std::u16string> lines;
  std::u16string line;
  for (char16_t c : text) {
    if (c == u'\r') {
      continue;
    }
    if (c == u'\n') {
      lines.push_back(line);
      line.clear();
      continue;
    }
    if (!line.empty() && Freetype::LoadW(line + c) > width) {
      lines.push_back(line);
      line.clear();
    }
    line.push_back(c);
  }
  if (!line.empty() || lines.empty()) {
    lines.push_back(line);
  }
  return lines;
}

void EnsureStylesLoaded(bool hair) {
  bool& loaded = hair ? state.hair_loaded : state.face_loaded;
  if (loaded) {
    return;
  }
  loaded = true;
  if (WzResource::character_ == nullptr) {
    return;
  }
  auto* root = WzResource::character_->find(hair ? u"Hair" : u"Face");
  if (root == nullptr || root->get_children() == nullptr) {
    return;
  }
  auto& dest = hair ? state.hair_styles : state.face_styles;
  for (const auto& [key, value] : *root->get_children()) {
    (void)value;
    if (key.size() <= 4 || key.compare(key.size() - 4, 4, u".img") != 0) {
      continue;
    }
    auto id = key.substr(0, key.size() - 4);
    auto name = CharacterGameInstance::LoadStyleName(id, hair);
    if (name.empty()) {
      continue;
    }
    dest.push_back({std::move(id), std::move(name)});
  }
  std::ranges::sort(dest, {}, &Style::id);
}

void StripOutfit(GameCharacter& g) {
  g.weapon.reset();
  g.cap.reset();
  g.cape.reset();
  g.coat.reset();
  g.glove.reset();
  g.pant.reset();
  g.shoes.reset();
  g.shield.reset();
  g.longcoat.reset();
  g.ring0.reset();
  g.ring1.reset();
  g.ring2.reset();
  g.ring3.reset();
  g.accessory.reset();
  g.eye_accessory.reset();
  g.face_accessory.reset();
  g.pet_equip.reset();
  g.weapon_deco.reset();
  g.cap_deco.reset();
  g.cape_deco.reset();
  g.coat_deco.reset();
  g.glove_deco.reset();
  g.pant_deco.reset();
  g.shoes_deco.reset();
  g.shield_deco.reset();
  g.longcoat_deco.reset();
  g.ring0_deco.reset();
  g.ring1_deco.reset();
  g.ring2_deco.reset();
  g.ring3_deco.reset();
  g.accessory_deco.reset();
  g.eye_accessory_deco.reset();
  g.face_accessory_deco.reset();
  // 不能清 hide_part：AddEar 把当前人物的耳朵种类（humanEar/elf 等）记在这里，
  // 其他耳朵会被隐藏；清掉后「原型」视图会画出多出来的耳朵。
}

GameCharacter MakePreviewCharacter(const Style& style, bool hair,
                                   bool outfit_hidden) {
  GameCharacter g = CharacterGameInstance::self_;
  g.page = 0;
  g.effect.clear();
  g.debuffs.clear();
  g.skill.reset();
  g.chatballoon.reset();
  g.chair.reset();
  g.tomb.reset();
  g.morph.clear();
  g.action.clear();
  g.action_index = 0;
  g.action_time = 0;
  g.action_animate = true;
  g.flip = 0;
  g.scale = 1.0f;
  if (outfit_hidden) {
    StripOutfit(g);
  }
  CharacterLogicSystem::ResetUiPreview(g);
  if (hair) {
    CharacterGameInstance::AddHair(g, style.id);
  } else {
    CharacterGameInstance::AddFace(g, style.id);
  }
  CharacterLogicSystem::RunStandAction(g);
  g.action_index = 0;
  g.action_time = 0;
  // AddFace 会把脸的 action 重置为 default；再刷一次颜色/表情首帧，
  // 保证预览不使用地图上的无敌灰或受击表情。
  CharacterLogicSystem::ResetUiPreview(g);
  return g;
}

int PageSize() {
  const auto& layout = LoadRoyalLayout();
  return std::max(1, layout.grid_cols * layout.grid_rows);
}

int PageCount() {
  const int per = PageSize();
  return (static_cast<int>(state.filtered.size()) + per - 1) / per;
}

void SyncSearch();

void RebuildPage() {
  state.page_slots.clear();
  const int per = PageSize();
  const int pages = PageCount();
  if (pages <= 0) {
    state.page = 0;
    return;
  }
  state.page = std::clamp(state.page, 0, pages - 1);
  const int start = state.page * per;
  const int end =
      std::min(static_cast<int>(state.filtered.size()), start + per);
  for (int i = start; i < end; ++i) {
    const auto& style = state.filtered[static_cast<size_t>(i)];
    PageSlot slot;
    slot.id = style.id;
    slot.name = style.name;
    slot.character =
        MakePreviewCharacter(style, state.tab == 1, state.outfit_hidden);
    state.page_slots.push_back(std::move(slot));
  }
}

void RebuildFilter() {
  EnsureStylesLoaded(state.tab == 1);
  const auto& source =
      state.tab == 1 ? state.hair_styles : state.face_styles;
  const auto needle = LowerText(state.search.text);
  state.filtered.clear();
  state.filtered.reserve(source.size());
  for (const auto& style : source) {
    if (!StyleAllowedForGender(style.id)) {
      continue;
    }
    if (!needle.empty() && style.id.find(needle) == std::u16string::npos &&
        LowerText(style.name).find(needle) == std::u16string::npos) {
      continue;
    }
    state.filtered.push_back(style);
  }
  RebuildPage();
}

void SyncSearch() {
  if (state.search.text == state.last_search) {
    return;
  }
  state.last_search = state.search.text;
  state.page = 0;
  RebuildFilter();
}

bool IsOpenInternal() {
  return std::ranges::contains(System::render_systems_,
                               &RoyalSalonUiSystem::Render);
}

void RestoreKeyboard() {
  state.search.Close();
  // 插回原位（push_back 会把它挤到队尾，后面的系统就收不到事件了）。
  KeyboardInputSystem::Restore();
}

void CloseWindow() {
  state.search.Close();
  RestoreKeyboard();
  state.confirm_open = false;
  state.pending_id.clear();
  state.pending_name.clear();
  std::erase(System::render_systems_, &RoyalSalonUiSystem::Render);
  std::erase(System::event_systems_, &RoyalSalonUiSystem::Event);
}

bool IsInside(const RoyalRect& rect, SDL_FPoint point) {
  const SDL_FRect r{state.pos.x + rect.pos.x, state.pos.y + rect.pos.y,
                    rect.size.x, rect.size.y};
  return SDL_PointInRectFloat(&point, &r);
}

void SwitchTab(int tab) {
  if (state.confirm_open || state.tab_locked || tab == state.tab) {
    return;
  }
  state.tab = tab;
  state.page = 0;
  state.search.text.clear();
  state.search.composition.clear();
  state.search.cur = 0;
  state.search.cur_next = std::nullopt;
  state.search.Close();
  state.last_search.clear();
  AudioGameInstance::PlayNow(u"UI.img/Tab");
  RebuildFilter();
}

void OpenConfirm(const std::u16string& id, const std::u16string& name) {
  if (state.confirm_open) {
    return;
  }
  state.pending_id = id;
  state.pending_name = name;
  state.confirm_open = true;
  state.search.Close();
  AudioGameInstance::PlayNow(u"UI.img/DlgNotice");
}

void EventConfirmCancel() {
  state.confirm_open = false;
  state.pending_id.clear();
  state.pending_name.clear();
}

void EventConfirmOk() {
  const bool hair = state.tab == 1;
  const auto coupon = CouponIdForTab(state.tab);
  const auto id = state.pending_id;
  state.confirm_open = false;
  state.pending_id.clear();
  state.pending_name.clear();
  if (id.empty() || CountCoupon(coupon) <= 0) {
    return;
  }
  const auto current = hair ? CharacterGameInstance::self_.hair
                            : CharacterGameInstance::self_.face.id;
  if (id == current) {
    return;
  }
  ConsumeCoupon(coupon);
  if (hair) {
    CharacterGameInstance::AddHair(CharacterGameInstance::self_, id);
  } else {
    CharacterGameInstance::AddFace(CharacterGameInstance::self_, id);
  }
  // 和普通美容券一样：造型改动要重新上报整份角色数据，服务端才会广播
  // ServerCharacter 给同图其他人（见 HandleCharacter）。
  CharacterLogicSystem::cct_.map_id = SceneSystemInstance::map_id_;
  CloseWindow();
}

void EventButtonClose() { CloseWindow(); }

void EventButtonPrev() {
  if (state.page <= 0) {
    return;
  }
  --state.page;
  RebuildPage();
}

void EventButtonNext() {
  if (state.page + 1 >= PageCount()) {
    return;
  }
  ++state.page;
  RebuildPage();
}

void EventButtonOutfit() {
  state.outfit_hidden = !state.outfit_hidden;
  RebuildPage();
}

Button MakeRoyalButton(const char16_t* path, SDL_FPoint offset,
                       SDL_FPoint size, Button::Callback callback, bool enable,
                       bool focused) {
  Button button;
  button.node = WzResource::ui_->find(std::u16string(path));
  button.rect = SDL_FRect{std::floor(state.pos.x + offset.x),
                          std::floor(state.pos.y + offset.y), size.x, size.y};
  button.callback = std::move(callback);
  button.enable = enable;
  button.focused = focused;
  return button;
}

UIComponents BuildMainComponents() {
  UIComponents buttons;
  const auto& layout = LoadRoyalLayout();
  const bool hair = state.tab == 1;
  const bool focused =
      !state.confirm_open &&
      CursorGameInstance::cursor_ui_ == &RoyalSalonUiSystem::Render;
  const auto current = hair ? CharacterGameInstance::self_.hair
                            : CharacterGameInstance::self_.face.id;
  const bool has_coupon = CountCoupon(CouponIdForTab(state.tab)) > 0;
  for (size_t i = 0; i < state.page_slots.size(); ++i) {
    const int col = static_cast<int>(i) % layout.grid_cols;
    const int row = static_cast<int>(i) / layout.grid_cols;
    const auto& slot = state.page_slots[i];
    const SDL_FPoint apply_pos{
        layout.grid_start.x + col * layout.grid_step.x + layout.apply.pos.x,
        layout.grid_start.y + row * layout.grid_step.y + layout.apply.pos.y,
    };
    buttons.push_back(MakeRoyalButton(
        hair ? u"RoyalSalon.img/BtApplyHair"
             : u"RoyalSalon.img/BtApplyFace",
        apply_pos, layout.apply.size,
        [id = slot.id, name = slot.name] { OpenConfirm(id, name); },
        has_coupon && slot.id != current, focused));
  }
  buttons.push_back(MakeRoyalButton(
      u"RoyalSalon.img/BtPrev", layout.previous.pos, layout.previous.size,
      EventButtonPrev, state.page > 0, focused));
  buttons.push_back(MakeRoyalButton(
      u"RoyalSalon.img/BtNext", layout.next.pos, layout.next.size,
      EventButtonNext, state.page + 1 < PageCount(), focused));
  buttons.push_back(MakeRoyalButton(
      u"RoyalSalon.img/BtClose", layout.close.pos, layout.close.size,
      EventButtonClose, true, focused));
  buttons.push_back(MakeRoyalButton(
      state.outfit_hidden ? u"RoyalSalon.img/BtOn" : u"RoyalSalon.img/BtOff",
      layout.outfit.pos, layout.outfit.size, EventButtonOutfit, true,
      focused));
  return buttons;
}

UIComponents BuildConfirmComponents() {
  UIComponents buttons;
  if (!state.confirm_open) {
    return buttons;
  }
  const auto& layout = LoadRoyalLayout();
  const bool focused =
      CursorGameInstance::cursor_ui_ == &RoyalSalonUiSystem::Render;
  const SDL_FPoint ok_pos{layout.notice_pos.x + layout.notice_ok.pos.x,
                          layout.notice_pos.y + layout.notice_ok.pos.y};
  const SDL_FPoint cancel_pos{
      layout.notice_pos.x + layout.notice_cancel.pos.x,
      layout.notice_pos.y + layout.notice_cancel.pos.y};
  buttons.push_back(MakeRoyalButton(
      u"RoyalSalon.img/BtOK2", ok_pos, layout.notice_ok.size,
      EventConfirmOk, true, focused));
  buttons.push_back(MakeRoyalButton(
      u"RoyalSalon.img/BtCancel2", cancel_pos, layout.notice_cancel.size,
      EventConfirmCancel, true, focused));
  return buttons;
}

void RenderBackgrnd() {
  const auto& layout = LoadRoyalLayout();
  auto* texture = WzResource::LoadTexture(
      WzResource::ui_->find(u"RoyalSalon.img/backgrnd"));
  if (texture == nullptr) {
    return;
  }
  SDL_FRect rect{state.pos.x, state.pos.y, layout.window.x, layout.window.y};
  Window::Render(texture, nullptr, &rect);
}

void RenderTabs() {
  const auto& layout = LoadRoyalLayout();
  const std::array<RoyalRect, 2> tabs = {layout.tab_face, layout.tab_hair};
  for (int tab = 0; tab < 2; ++tab) {
    const std::u16string path =
        std::u16string(tab == state.tab ? u"RoyalSalon.img/Tab/enabled/"
                                        : u"RoyalSalon.img/Tab/disabled/") +
        (tab == 0 ? u"0" : u"1");
    auto* texture = WzResource::LoadTexture(WzResource::ui_->find(path));
    if (texture == nullptr) {
      continue;
    }
    SDL_FRect rect{state.pos.x + tabs[tab].pos.x,
                   state.pos.y + tabs[tab].pos.y, tabs[tab].size.x,
                   tabs[tab].size.y};
    Window::Render(texture, nullptr, &rect);
  }
}

void RenderSlots() {
  const auto& layout = LoadRoyalLayout();
  const auto& camera = CameraGameInstance::camera_;
  const float px = std::floor(state.pos.x);
  const float py = std::floor(state.pos.y);
  for (size_t i = 0; i < state.page_slots.size(); ++i) {
    const int col = static_cast<int>(i) % layout.grid_cols;
    const int row = static_cast<int>(i) / layout.grid_cols;
    const float slot_x = layout.grid_start.x + col * layout.grid_step.x;
    const float slot_y = layout.grid_start.y + row * layout.grid_step.y;
    auto& character = state.page_slots[i].character;
    character.pos.x = camera.x + px + slot_x + layout.avatar_foot.x;
    character.pos.y = camera.y + py + slot_y + layout.avatar_foot.y;
    CharacterRenderSystem::RenderCharacter(character);
  }

  // 造型名下的名牌与 MapleChat 聊天室同名素材一致（消息框 89x19），
  // 拉伸铺满 Config 的 slot/name 区域后再把白色名称居中盖在上面。
  static SDL_Texture* const name_tag = [] {
    if (WzResource::ui_ == nullptr) {
      return static_cast<SDL_Texture*>(nullptr);
    }
    return WzResource::LoadTexture(
        WzResource::ui_->find(u"_Canvas/MapleChat.img/NameTag/1"));
  }();

  Freetype::LoadBold(false);
  Freetype::LoadSize(12);
  Freetype::LoadColor(255, 255, 255, 255);
  for (size_t i = 0; i < state.page_slots.size(); ++i) {
    const int col = static_cast<int>(i) % layout.grid_cols;
    const int row = static_cast<int>(i) / layout.grid_cols;
    const float slot_x = layout.grid_start.x + col * layout.grid_step.x;
    const float slot_y = layout.grid_start.y + row * layout.grid_step.y;
    const SDL_FRect tag_rect{
        px + slot_x + layout.name.pos.x,
        py + slot_y + layout.name.pos.y,
        layout.name.size.x,
        layout.name.size.y,
    };
    Window::Render(name_tag, nullptr, &tag_rect);

    const auto name =
        CutToWidth(state.page_slots[i].name, layout.name_width);
    const float w = Freetype::LoadW(name);
    const float x =
        std::floor(px + slot_x + layout.name.pos.x +
                   (layout.name.size.x - w) / 2.0f);
    const float y = std::floor(py + slot_y +
                               CenteredTextY(layout.name.pos.y,
                                             layout.name.size.y));
    Freetype::DrawLine(name, x, y);
  }
}

void RenderFooter() {
  const auto& layout = LoadRoyalLayout();
  const int pages = PageCount();
  const auto count_text =
      ReplaceToken(RoyalTxt(u"count", u"共 {0} 款"), u"{0}",
                   NumText(state.filtered.size()));
  auto page_text = pages <= 0
                       ? RoyalTxt(u"emptyPage", u"0 / 0 页")
                       : ReplaceToken(
                             ReplaceToken(RoyalTxt(u"page", u"第 {0} / {1} 页"),
                                          u"{0}", NumText(state.page + 1)),
                             u"{1}", NumText(static_cast<size_t>(pages)));
  Freetype::LoadBold(false);
  Freetype::LoadSize(12);
  Freetype::LoadColor(0, 0, 0, 255);
  const float count_x = std::floor(state.pos.x + layout.count.pos.x);
  const float count_y =
      std::floor(state.pos.y + CenteredTextY(layout.count.pos.y,
                                             layout.count.size.y));
  Freetype::DrawLine(count_text, count_x, count_y);
  const float page_w = Freetype::LoadW(page_text);
  const float page_x = std::floor(
      state.pos.x + layout.page.pos.x +
      (layout.page.size.x - page_w) / 2.0f);
  const float page_y = std::floor(state.pos.y +
                                  CenteredTextY(layout.page.pos.y,
                                                layout.page.size.y));
  Freetype::DrawLine(page_text, page_x, page_y);
}

void RenderSearch() {
  const auto& layout = LoadRoyalLayout();
  if (state.search.text.empty() && !state.search.active) {
    Freetype::LoadBold(false);
    Freetype::LoadSize(12);
    Freetype::LoadColor(128, 128, 128, 255);
    const auto placeholder = state.tab == 1
                                 ? RoyalTxt(u"findHair", u"发型名称 / ID")
                                 : RoyalTxt(u"findFace", u"脸型名称 / ID");
    const float x = std::floor(state.pos.x + layout.search_text.pos.x);
    const float y = std::floor(
        state.pos.y + CenteredTextY(layout.search_text.pos.y,
                                    layout.search_text.size.y));
    Freetype::DrawLine(placeholder, x, y);
  }
  state.search.Render();
}

void RenderConfirm() {
  const auto& layout = LoadRoyalLayout();
  const float px = std::floor(state.pos.x + layout.notice_pos.x);
  const float py = std::floor(state.pos.y + layout.notice_pos.y);
  auto* background = WzResource::LoadTexture(
      WzResource::ui_->find(u"RoyalSalon.img/Notice3/backgrnd"));
  if (background != nullptr) {
    SDL_FRect rect{px, py, layout.notice_size.x, layout.notice_size.y};
    Window::Render(background, nullptr, &rect);
  }

  const bool hair = state.tab == 1;
  auto ask = RoyalTxt(hair ? u"askHair" : u"askFace",
                      hair ? u"确定要应用发型「{0}」吗？"
                           : u"确定要应用脸型「{0}」吗？");
  ask = ReplaceToken(std::move(ask), u"{0}", state.pending_name);
  std::u16string cost;
  if (hair) {
    cost = RoyalTxt(u"cost", u"将消耗 1 张皇家理发券。");
  } else {
    cost = u"将消耗 1 张 " + CouponName(CouponIdForTab(state.tab)) + u"。";
  }
  const auto lines = WrapLines(ask + u"\n" + cost, layout.notice_text.size.x);

  Freetype::LoadBold(false);
  Freetype::LoadSize(12);
  Freetype::LoadColor(255, 255, 255, 255);
  const int max_lines =
      std::max(1, static_cast<int>(layout.notice_text.size.y) /
                      std::max(1, layout.notice_line_height));
  const float tx = px + layout.notice_text.pos.x;
  float ty = py + layout.notice_text.pos.y;
  for (int i = 0; i < static_cast<int>(lines.size()) && i < max_lines; ++i) {
    Freetype::DrawLine(lines[static_cast<size_t>(i)], tx, ty);
    ty += static_cast<float>(layout.notice_line_height);
  }
}

bool EventRoyal(SDL_Event* event) {
  if (event == nullptr) {
    return false;
  }
  switch (event->type) {
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (!state.confirm_open &&
          (event->button.button == SDL_BUTTON_LEFT ||
           event->button.button == SDL_BUTTON_RIGHT)) {
        state.search.Event(event);
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (event->button.button != SDL_BUTTON_LEFT) {
        break;
      }
      if (state.confirm_open) {
        auto buttons = BuildConfirmComponents();
        DispatchButtonClick(buttons, true);
        break;
      }
      auto buttons = BuildMainComponents();
      if (DispatchButtonClick(buttons, true)) {
        break;
      }
      const auto& layout = LoadRoyalLayout();
      const auto& mouse = Window::mouse_pos_;
      if (IsInside(layout.tab_face, mouse)) {
        SwitchTab(0);
      } else if (IsInside(layout.tab_hair, mouse)) {
        SwitchTab(1);
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      if (!state.confirm_open) {
        state.search.Event(event);
      }
      break;
    }
    case SDL_EVENT_TEXT_INPUT:
    case SDL_EVENT_TEXT_EDITING: {
      if (!state.confirm_open && state.search.active) {
        state.search.Event(event);
        SyncSearch();
      }
      break;
    }
    case SDL_EVENT_KEY_DOWN: {
      if (event->key.scancode == SDL_SCANCODE_ESCAPE) {
        if (state.confirm_open) {
          EventConfirmCancel();
        } else {
          CloseWindow();
        }
      } else if (event->key.scancode == SDL_SCANCODE_RETURN ||
                 event->key.scancode == SDL_SCANCODE_KP_ENTER) {
        if (state.confirm_open) {
          EventConfirmOk();
        }
      } else if (!state.confirm_open && state.search.active) {
        state.search.Event(event);
        SyncSearch();
      }
      break;
    }
    default: {
      break;
    }
  }
  return false;
}

void OpenWindow(bool hair_tab) {
  if (IsOpenInternal() || WzResource::ui_ == nullptr ||
      WzResource::ui_->find(u"RoyalSalon.img/backgrnd") == nullptr) {
    return;
  }
  auto render_it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (render_it == System::render_systems_.end()) {
    return;
  }
  const auto& layout = LoadRoyalLayout();
  const auto& camera = CameraGameInstance::camera_;
  state.pos.x = std::floor((camera.w - layout.window.x) / 2.0f);
  state.pos.y = std::floor((camera.h - layout.window.y) / 2.0f);
  state.confirm_open = false;
  state.tab = hair_tab ? 1 : 0;
  state.tab_locked = true;
  state.page = 0;
  state.outfit_hidden = false;
  state.pending_id.clear();
  state.pending_name.clear();
  state.search = TextInput{
      .max_size = layout.search_limit,
      .text = u"",
      .composition = u"",
      .disable = false,
      .active = false,
      .r =
          SDL_Rect{
              static_cast<int>(state.pos.x + layout.search.pos.x),
              static_cast<int>(state.pos.y + layout.search.pos.y),
              static_cast<int>(layout.search.size.x),
              static_cast<int>(layout.search.size.y),
          },
      .pos =
          SDL_FPoint{
              layout.search_text.pos.x - layout.search.pos.x,
              layout.search_text.pos.y - layout.search.pos.y,
          },
      .font_color = {0, 0, 0, 255},
      .cur_color = {0, 0, 0, 255},
      .font_size = 12,
  };
  state.search.type.set(TextInput::kDigit);
  state.search.type.set(TextInput::kLetter);
  state.search.type.set(TextInput::kSymbol);
  state.search.type.set(TextInput::kIme);
  state.search.cur = 0;
  state.last_search.clear();
  EnsureStylesLoaded(state.tab == 1);
  RebuildFilter();
  System::render_systems_.insert(render_it, &RoyalSalonUiSystem::Render);
  System::event_systems_.insert(System::event_systems_.begin(),
                                &RoyalSalonUiSystem::Event);
  KeyboardInputSystem::Reset();
  std::erase(System::event_systems_, &KeyboardInputSystem::Event);
}

bool RenderRoyal() {
  SyncSearch();
  RenderBackgrnd();
  RenderSlots();
  RenderTabs();
  RenderFooter();
  RenderSearch();
  {
    auto buttons = BuildMainComponents();
    RenderComponents(buttons);
  }
  if (state.confirm_open) {
    RenderConfirm();
    auto buttons = BuildConfirmComponents();
    RenderComponents(buttons);
  }
  return true;
}

}  // namespace

bool RoyalSalonUiSystem::IsOpen() {
  return std::ranges::contains(System::render_systems_,
                               &RoyalSalonUiSystem::Render);
}

void RoyalSalonUiSystem::Open(bool hair_tab) { OpenWindow(hair_tab); }

void RoyalSalonUiSystem::Close() {
  if (IsOpen()) {
    CloseWindow();
  }
}

bool RoyalSalonUiSystem::Render() { return RenderRoyal(); }

bool RoyalSalonUiSystem::Event(SDL_Event* event) { return EventRoyal(event); }

bool RoyalSalonUiSystem::CursorIn() {
  const auto& layout = LoadRoyalLayout();
  const SDL_FRect rect{state.pos.x, state.pos.y, layout.window.x,
                       layout.window.y};
  const auto& mouse = Window::mouse_pos_;
  return SDL_PointInRectFloat(&mouse, &rect);
}

}  // namespace sdlms
