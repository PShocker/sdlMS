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
#include "src/client/system/ui/component/tab.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/client/system/ui/effect_settings_ui_system.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system/ui/package_ui_system.h"
#include "src/client/system/ui/tooltip_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <wz/Node.h>
#include <wz/Property.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

namespace {

// 窗口几何全部取自 UI.wz（v95 / CW 2.0.0 是同一套）：
//   Equipment.img/backgrnd                 174 x 308
//   Equipment.img/vector:childwnd_lt       (3, 45)
//   Equipment.img/vector:childwnd_rb       (171, 272)  -> 子窗口 168 x 227
//   Equipment.img/tab:mainTab/lt           (5, 26)
//   Equipment.img/tab:mainTab/rb           (167, 42)   -> tab 底边对齐 42
//   tab 素材 normal 33x18 / selected 33x19，步距 33（maplegd TAB_X = 5/38/71）
constexpr SDL_FPoint kChildLt{3.0f, 45.0f};
constexpr float kTabX = 5.0f;
constexpr float kTabStep = 33.0f;
constexpr float kTabBottom = 42.0f;
constexpr float kTabW = 33.0f;
constexpr float kTabH = 19.0f;
constexpr float kCloseFromRight = 19.0f;
constexpr float kCloseTop = 6.0f;
constexpr float kDragHeight = 25.0f;
constexpr float kSlotSize = 32.0f;
// Item.img/canvas:shadow（26x6）在 32x32 槽里的位置，Item.img/Cash（13x13）同理。
constexpr SDL_FPoint kShadowLt{3.0f, 26.0f};
constexpr SDL_FPoint kCashLt{19.0f, 19.0f};

// 美容页（第 3 个 tab）：三张固定样例图 + Beauty Album 按钮。
// 按钮贴在页面背景底部的空框里（背景 168x222，框在 x 4..164 / y 187..219）。
constexpr float kBeautyAlbumX = 30.0f;
constexpr float kBeautyAlbumY = 190.0f;
constexpr float kBeautyAlbumW = 109.0f;
constexpr float kBeautyAlbumH = 27.0f;
constexpr const char16_t* kBeautyLayers[] = {u"hair", u"face", u"skin"};

// 装饰页底部的 EFFECTS 按钮（Equipment.img/button:effects，42x16，位置 (6,286)）。
constexpr float kEffectsX = 6.0f;
constexpr float kEffectsY = 286.0f;
constexpr float kEffectsW = 42.0f;
constexpr float kEffectsH = 16.0f;

struct PartDef {
  const char16_t* name;
  EquipMouseIndex index;
};

// 槽名 → 字段（顺序即 maplegd EquipmentWindow.PARTS）。两页各画各的：
// equip 页只有 9 个槽；cash 页另有 faceacc / eyeacc / ring1..4 / petwear / pethp / petmp。
constexpr PartDef kParts[] = {
    {u"cap", EquipMouseIndex::kCap},
    {u"cape", EquipMouseIndex::kCape},
    {u"clothes", EquipMouseIndex::kClothes},
    {u"earacc", EquipMouseIndex::kEarcc},
    {u"eyeacc", EquipMouseIndex::kEyeAcc},
    {u"faceacc", EquipMouseIndex::kFaceAcc},
    {u"gloves", EquipMouseIndex::kGloves},
    {u"pants", EquipMouseIndex::kPants},
    {u"shield", EquipMouseIndex::kShield},
    {u"shoes", EquipMouseIndex::kShoes},
    {u"weapon", EquipMouseIndex::kWeapon},
    {u"ring1", EquipMouseIndex::kRing0},
    {u"ring2", EquipMouseIndex::kRing1},
    {u"ring3", EquipMouseIndex::kRing2},
    {u"ring4", EquipMouseIndex::kRing3},
    {u"petwear", EquipMouseIndex::kPetEquip},
    {u"pethp", EquipMouseIndex::kPetHpPotion},
    {u"petmp", EquipMouseIndex::kPetMpPotion},
};

}  // namespace


const std::vector<EquipUiSystem::SlotView>& EquipUiSystem::Slots(int page) {
  static std::array<std::vector<SlotView>, 2> cache;
  static std::array<bool, 2> built{};
  const int index = std::clamp(page, 0, 1);
  if (built[index]) {
    return cache[index];
  }
  built[index] = true;
  const char16_t* page_name = index == 0 ? u"equip" : u"cash";
  auto& slots = cache[index];
  auto* node = WzResource::ui_->find(
      std::u16string(u"Equipment.img/") + page_name + u"/slots");
  if (node == nullptr) {
    return slots;
  }
  // 按数据里真实存在的槽建表：equip 页 9 个，cash 页 18 个。
  for (auto it = node->children.begin(); it != node->children.end(); ++it) {
    const std::u16string& name = it->first;
    const auto& children = it->second;
    if (children.empty()) {
      continue;
    }
    const PartDef* part = nullptr;
    for (const auto& candidate : kParts) {
      if (name == candidate.name) {
        part = &candidate;
        break;
      }
    }
    if (part == nullptr) {
      continue;  // 数据里这一页有、但现在的模型没有对应字段的槽
    }
    SlotKind kind = SlotKind::kEquip;
    if (index == 1) {
      if (part->index == EquipMouseIndex::kPetEquip) {
        kind = SlotKind::kPetEquip;
      } else if (part->index == EquipMouseIndex::kPetHpPotion ||
                 part->index == EquipMouseIndex::kPetMpPotion) {
        kind = SlotKind::kPotion;
      } else {
        kind = SlotKind::kDeco;
      }
    }
    slots.push_back(
        {part->index, kind, WzResource::LoadFpoint(children.front())});
  }
  return slots;
}


SDL_FPoint EquipUiSystem::SlotPos(const SlotView& slot) {
  return {pos_.x + kChildLt.x + slot.lt.x, pos_.y + kChildLt.y + slot.lt.y};
}


bool EquipUiSystem::IsCashItem(const std::u16string& id) {
  return EquipGameInstance::IsCashEquip(id);
}


bool EquipUiSystem::PantsBlocked() {
  const auto& self = CharacterGameInstance::self_;
  return active_tab_ == 0 ? self.longcoat.has_value()
                          : self.longcoat_deco.has_value();
}


std::u16string EquipUiSystem::PantsBlockedText() {
  static const std::u16string text = WzResource::LoadMSString(
      u"equipOverallPants", u"Not usable while equipped with an Overall item.");
  return text;
}


int EquipUiSystem::RingOrdinal(const std::optional<EquipMouseIndex>& index) {
  if (!index.has_value()) {
    return -1;
  }
  switch (*index) {
    case EquipMouseIndex::kRing0:
      return 0;
    case EquipMouseIndex::kRing1:
      return 1;
    case EquipMouseIndex::kRing2:
      return 2;
    case EquipMouseIndex::kRing3:
      return 3;
    default:
      return -1;
  }
}


SDL_FPoint EquipUiSystem::LoadWh() {
  // 窗口尺寸按 UI.wz 的 backgrnd（174 x 308）算。sdlMS.wz 里的本地化
  // 覆盖背景只有 175 x 289（少了 EFFECTS 所在的底部条），不能拿它当窗口
  // 尺寸，否则 (6,286) 的按钮会掉到背景外面。
  static const SDL_FPoint wh = [] {
    auto* node = WzResource::ui_->find_fallback(u"Equipment.img/backgrnd");
    if (node == nullptr) {
      node = WzResource::ui_->find(u"Equipment.img/backgrnd");
    }
    auto* texture = WzResource::LoadTexture(
        node);
    if (texture == nullptr) {
      return SDL_FPoint{174.0f, 308.0f};
    }
    return SDL_FPoint{static_cast<float>(texture->w),
                      static_cast<float>(texture->h)};
  }();
  return wh;
}


void EquipUiSystem::RenderBackgrnd() {
  static auto* base_node =
      WzResource::ui_->find_fallback(u"Equipment.img/backgrnd");
  static auto* localized_node =
      WzResource::ui_->find(u"Equipment.img/backgrnd");
  static auto backgrnd = WzResource::LoadTexture(base_node);
  static auto localized = WzResource::LoadTexture(localized_node);
  auto draw = [](SDL_Texture* texture) {
    if (texture == nullptr) {
      return;
    }
    SDL_FRect pos_rect{pos_.x, pos_.y, static_cast<float>(texture->w),
                       static_cast<float>(texture->h)};
    Window::Render(texture, nullptr, &pos_rect);
  };
  // 先画 WZ 原本的 174x308（带底部条），再叠本地化覆盖的 175x289：
  // 中文字保留，EFFECTS 按钮仍按 (6,286) 落在底部条里。
  draw(backgrnd);
  if (localized_node != base_node) {
    draw(localized);
  }
}


void EquipUiSystem::RenderBackgrnd2() {
  static auto equip_backgrnd = WzResource::LoadTexture(
      WzResource::ui_->find(u"Equipment.img/equip/backgrnd"));
  static auto cash_backgrnd = WzResource::LoadTexture(
      WzResource::ui_->find(u"Equipment.img/cash/backgrnd"));
  static auto beauty_backgrnd = WzResource::LoadTexture(
      WzResource::ui_->find(u"Equipment.img/beauty/backgrnd"));
  auto* texture = active_tab_ == 0   ? equip_backgrnd
                  : active_tab_ == 1 ? cash_backgrnd
                                     : beauty_backgrnd;
  if (texture == nullptr) {
    return;
  }
  SDL_FRect pos_rect = {
      static_cast<float>(int(pos_.x + kChildLt.x)),
      static_cast<float>(int(pos_.y + kChildLt.y)),
      static_cast<float>(texture->w),
      static_cast<float>(texture->h),
  };
  Window::Render(texture, nullptr, &pos_rect);
}


void EquipUiSystem::RenderShadow(SDL_FPoint lt) {
  // 装备窗的格子阴影在客户端会被叠两层（maplegd ItemSlot.shadow_alpha_twice），
  // 所以这里用 alpha 平方过的纹理；背包格仍用正常版本。
  static auto* shadow = WzResource::LoadTextureAlphaSquared(
      WzResource::ui_->find(u"Item.img/canvas:shadow"));
  if (shadow == nullptr) {
    return;
  }
  SDL_FRect pos_rect{
      static_cast<float>(int(lt.x + kShadowLt.x)),
      static_cast<float>(int(lt.y + kShadowLt.y)),
      static_cast<float>(shadow->w),
      static_cast<float>(shadow->h),
  };
  Window::Render(shadow, nullptr, &pos_rect);
}


void EquipUiSystem::RenderIcon(wz::Node* canvas_node, SDL_FPoint lt) {
  if (canvas_node == nullptr) {
    return;
  }
  auto* icon = WzResource::LoadTexture(canvas_node);
  if (icon == nullptr) {
    return;
  }
  // 和客户端 / maplegd ItemSlot 一致：图标画在槽位的 (0,32) 基准上再减 origin
  // （重打包后的画布把 origin 放在 1x1 占位节点上，像素在 outlink 目标里）。
  const auto origin = WzResource::LoadFpoint(canvas_node->get_child(u"origin"));
  SDL_FRect pos_rect{
      static_cast<float>(int(lt.x - origin.x)),
      static_cast<float>(int(lt.y + kSlotSize - origin.y)),
      static_cast<float>(icon->w),
      static_cast<float>(icon->h),
  };
  Window::Render(icon, nullptr, &pos_rect);
}


void EquipUiSystem::RenderItemIcon(const std::u16string& id, SDL_FPoint lt) {
  auto* info = EquipGameInstance::LoadEquipInfo(id);
  RenderIcon(info == nullptr ? nullptr : info->get_child(u"icon"), lt);
  // 现金标记：Item.img/Cash（13x13），位置和 maplegd ItemSlot 一样贴槽位右下角。
  if (!IsCashItem(id)) {
    return;
  }
  auto* cash_mark =
      WzResource::LoadTexture(WzResource::ui_->find(u"Item.img/Cash"));
  if (cash_mark == nullptr) {
    return;
  }
  SDL_FRect pos_rect{
      static_cast<float>(int(lt.x + kCashLt.x)),
      static_cast<float>(int(lt.y + kCashLt.y)),
      static_cast<float>(cash_mark->w),
      static_cast<float>(cash_mark->h),
  };
  Window::Render(cash_mark, nullptr, &pos_rect);
}


void EquipUiSystem::RenderDisableTexture(SDL_FPoint lt) {
  static auto icon = WzResource::LoadTexture(
      WzResource::ui_->find(u"Equipment.img/equip/canvas:disabled0"));
  if (icon == nullptr) {
    return;
  }
  SDL_FRect pos_rect{
      static_cast<float>(int(lt.x)),
      static_cast<float>(int(lt.y)),
      static_cast<float>(icon->w),
      static_cast<float>(icon->h),
  };
  Window::Render(icon, nullptr, &pos_rect);
}


void EquipUiSystem::RenderWearDisabled(SDL_FPoint lt, const char16_t* page) {
  auto path = u"Equipment.img/" + std::u16string{page} + u"/canvas:wearDisabled";
  auto* node = WzResource::ui_->find(path);
  if (node == nullptr) {
    return;
  }
  auto* icon = WzResource::LoadTexture(node);
  if (icon == nullptr) {
    return;
  }
  SDL_FRect pos_rect{
      static_cast<float>(int(lt.x)),
      static_cast<float>(int(lt.y)),
      static_cast<float>(icon->w),
      static_cast<float>(icon->h),
  };
  Window::Render(icon, nullptr, &pos_rect);
}


// 宠物药剂槽（maplegd EquipmentWindow._show_pet_potion）：图标 + 消耗栏里这种
// 药的总数；宠物不在场或没有 Auto HP/MP Potion 技能位时盖红罩。
void EquipUiSystem::RenderPetPotionSlot(int kind, SDL_FPoint lt, EquipMouseIndex i) {
  const auto& id = PetGameInstance::pet_potion_[kind];
  if (!id.empty()) {
    auto* info = ItemGameInstance::LoadItemInfo(id, 0);
    RenderIcon(info == nullptr ? nullptr : info->get_child(u"icon"), lt);
    const int num = PetGameInstance::CountConsumeItem(id);
    // maplegd EquipmentWindow._show_pet_potion / ItemSlot.show_count：宠物药剂栏
    // 始终显示消耗栏里的总数，包括 0 和 1（只有空槽不画，因为 id 为空）。
    // 以前这里只在 num > 1 时画，只剩 1 瓶或 0 瓶时数量会消失。
    // 数量样式和位置参考背包格：Basic.img/ItemNo 的数字图，格子 (1, 20)。
    PackageUiSystem::RenderNumber(static_cast<uint32_t>(num),
                                  static_cast<int>(lt.x) + 1,
                                  static_cast<int>(lt.y) + 20);
  }
  const uint32_t flag = kind == 0 ? PetGameInstance::kSkillConsumeHP
                                  : PetGameInstance::kSkillConsumeMP;
  if (PetGameInstance::data_.empty() ||
      (PetGameInstance::ActivePetSkill() & flag) == 0) {
    RenderWearDisabled(lt, u"cash");
  }
}


void EquipUiSystem::RenderSlot(const SlotView& slot) {
  const SDL_FPoint at = SlotPos(slot);
  const SDL_FRect hit{at.x, at.y, kSlotSize, kSlotSize};
  if (SDL_PointInRectFloat(&Window::mouse_pos_, &hit)) {
    mouse_index_ = slot.index;
  }

  if (slot.kind == SlotKind::kPotion) {
    RenderPetPotionSlot(slot.index == EquipMouseIndex::kPetHpPotion ? 0 : 1, at,
                        slot.index);
    return;
  }

  std::u16string id;
  if (slot.kind == SlotKind::kDeco) {
    auto* deco = EquipGameInstance::LoadDeco(static_cast<int>(slot.index));
    if (deco != nullptr && deco->has_value()) {
      id = deco->value().id;
    }
  } else {
    auto* equip = EquipGameInstance::LoadEquip(static_cast<int>(slot.index));
    if (equip != nullptr && equip->has_value()) {
      id = equip->value().id;
    }
  }

  if (!id.empty()) {
    // 和 maplegd ItemSlot 一致：只有装备栏（Equip 页）的非现金道具画阴影，
    // 点装 / 现金道具不画。
    if (slot.kind == SlotKind::kEquip && !IsCashItem(id)) {
      RenderShadow(at);
    }
    RenderItemIcon(id, at);
  }

  const auto& self = CharacterGameInstance::self_;
  const char16_t* page = active_tab_ == 0 ? u"equip" : u"cash";

  // maplegd _is_wearable：空盾槽 + 双手武器（装备页）；裤子槽被套服占住（两页）。
  bool disabled = false;
  if (slot.index == EquipMouseIndex::kShield && active_tab_ == 0 &&
      !self.shield.has_value() && self.weapon.has_value() &&
      EquipGameInstance::IsTwoHandedWeapon(self.weapon->id)) {
    disabled = true;
  }
  if (slot.index == EquipMouseIndex::kPants && PantsBlocked()) {
    disabled = true;
  }
  // maplegd CharacterStats.unusable_ids：宠物不在场时，挂在身上的宠物装备不生效。
  if (slot.index == EquipMouseIndex::kPetEquip && self.pet_equip.has_value() &&
      PetGameInstance::data_.empty()) {
    disabled = true;
  }
  if (disabled) {
    RenderWearDisabled(at, page);
  }

  // 点装武器和当前武器类型对不上时人物画的是普通武器，沿用原来的红罩提示。
  if (slot.kind == SlotKind::kDeco && slot.index == EquipMouseIndex::kWeapon &&
      self.weapon_deco.has_value()) {
    bool renders = false;
    if (self.weapon.has_value()) {
      const auto sub = CharacterGameInstance::LoadCashWeaponFitSub(
          self.weapon_deco->id, self.weapon->id);
      renders = !sub.empty() && CharacterGameInstance::avatar_data_.contains(
                                     self.weapon_deco->id + u"/" + sub);
    }
    if (!renders) {
      RenderDisableTexture(at);
    }
  }
}


void EquipUiSystem::RenderPage() {
  mouse_index_ = std::nullopt;
  if (active_tab_ == 2) {
    RenderBeautyPage();
    return;
  }
  for (const auto& slot : Slots(active_tab_)) {
    RenderSlot(slot);
  }
}


// 美容页（maplegd EquipmentWindow 的第 3 个 tab）：三张固定样例图
// （beauty/slots/layer:hair|face|skin）+ Beauty Album 按钮。
void EquipUiSystem::RenderBeautyPage() {
  beauty_hover_ = -1;
  const SDL_FPoint origin{pos_.x + kChildLt.x, pos_.y + kChildLt.y};
  for (int i = 0; i < 3; ++i) {
    const std::u16string base = u"Equipment.img/beauty/slots/";
    auto* vector_node =
        WzResource::ui_->find(base + u"vector:" + kBeautyLayers[i]);
    if (vector_node == nullptr) {
      continue;
    }
    const auto vector = WzResource::LoadFpoint(vector_node);
    const SDL_FRect hit{origin.x + vector.x, origin.y + vector.y, 33, 33};
    if (SDL_PointInRectFloat(&Window::mouse_pos_, &hit)) {
      beauty_hover_ = i;
    }
    auto* layer = WzResource::LoadTexture(
        WzResource::ui_->find(base + u"layer:" + kBeautyLayers[i]));
    if (layer == nullptr) {
      continue;
    }
    // 样例图 36x35/36x37，居中放进 33x33 的槽里。
    SDL_FRect dst{
        static_cast<float>(int(origin.x + vector.x +
                               (33.0f - static_cast<float>(layer->w)) / 2.0f)),
        static_cast<float>(int(origin.y + vector.y +
                               (33.0f - static_cast<float>(layer->h)) / 2.0f)),
        static_cast<float>(layer->w),
        static_cast<float>(layer->h),
    };
    Window::Render(layer, nullptr, &dst);
  }
}


std::u16string EquipUiSystem::BeautySlotName(int index) {
  auto& self = CharacterGameInstance::self_;
  if (index == 0) {
    return CharacterGameInstance::LoadStyleName(self.hair, true);
  }
  if (index == 1) {
    return CharacterGameInstance::LoadStyleName(self.face.id, false);
  }
  // 肤色名在 String.wz/Eqp.img/ClassicWorld/Skin/<12000 + skin>/name。
  const auto key = std::to_string(12000 + CharacterGameInstance::GetSkin(self));
  auto* node = WzResource::LoadStringNode(
      u"Eqp.img/ClassicWorld/Skin/" + std::u16string(key.begin(), key.end()) +
      u"/name");
  if (node == nullptr || node->type != wz::Type::String) {
    return u"";
  }
  return static_cast<wz::Property<std::u16string>*>(node)->get();
}


// Beauty Album 在 sdlMS 里没有实现；按钮保留（和 maplegd 的窗口一致），
// 点击只响按钮音效。
void EquipUiSystem::EventBeautyAlbum() {}


void EquipUiSystem::EventEffects() { EffectSettingsUiSystem::Open(); }


bool EquipUiSystem::RenderInfo() {
  auto index = mouse_index_;
  // RenderInfo 是插在 Cursor 之前的独立渲染项（EventMotion 每次都把它顶到最上层），
  // 所以不能只看 modal_overlay_：被其它窗口挡住时，光标命中的 UI 已经不是装备窗，
  // 这时再画 tooltip 会盖在上层窗口上面。只有装备窗是最上层时才显示。
  if (CursorGameInstance::modal_overlay_ ||
      CursorGameInstance::cursor_ui_ != EquipUiSystem::Render) {
    return true;
  }
  auto& mouse_pos = Window::mouse_pos_;
  const SDL_FPoint show_pos = {mouse_pos.x + 15, mouse_pos.y + 15};

  // 美容页：悬停发型 / 脸型 / 肤色时显示名字（maplegd _get_line_text）。
  if (active_tab_ == 2) {
    if (beauty_hover_ >= 0) {
      const auto name = BeautySlotName(beauty_hover_);
      if (!name.empty()) {
        TooltipUiSystem::RenderStr(name, show_pos.x, show_pos.y);
      }
    }
    return true;
  }
  if (!index.has_value()) {
    return true;
  }

  // 宠物药剂槽：悬停显示这瓶药的道具 tooltip（maplegd _update_tool_tip 的
  // PET_POTION_SLOTS 分支）。
  if (*index == EquipMouseIndex::kPetHpPotion ||
      *index == EquipMouseIndex::kPetMpPotion) {
    const int kind = *index == EquipMouseIndex::kPetHpPotion ? 0 : 1;
    const auto& id = PetGameInstance::pet_potion_[kind];
    if (!id.empty()) {
      auto item = ItemGameInstance::LoadItem(id, 1);
      TooltipUiSystem::RenderItem(*item, show_pos.x, show_pos.y);
    }
    return true;
  }
  const bool equip_kind = active_tab_ == 0 ||
                          *index == EquipMouseIndex::kPetEquip;
  bool empty = true;
  if (equip_kind) {
    auto equip = EquipGameInstance::LoadEquip(static_cast<int>(index.value()));
    empty = equip == nullptr || !equip->has_value();
    if (!empty) {
      TooltipUiSystem::RenderEquip(equip->value(), show_pos.x, show_pos.y);
    }
  } else {
    auto deco = EquipGameInstance::LoadDeco(static_cast<int>(index.value()));
    empty = deco == nullptr || !deco->has_value();
    if (!empty) {
      TooltipUiSystem::RenderDeco(deco->value(), show_pos.x, show_pos.y);
    }
  }
  // maplegd _get_line_text：裤子槽被套服占住且是空槽时，鼠标旁一行提示。
  if (*index == EquipMouseIndex::kPants && empty && PantsBlocked()) {
    TooltipUiSystem::RenderStr(PantsBlockedText(), show_pos.x, show_pos.y);
  }
  return true;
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
      SDL_FRect{wh.x - kCloseFromRight, kCloseTop, 12, 12},  //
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

  // 美容页的 Beauty Album 按钮（页面背景底部的空框，素材 109x27）。
  if (active_tab_ == 2) {
    static auto album_node =
        WzResource::ui_->find(u"Equipment.img/beauty/button:beautyAlbum");
    components_.push_back(Button{
        .node = album_node,
        .rect = SDL_FRect{static_cast<float>(int(pos_.x + kChildLt.x +
                                                kBeautyAlbumX)),
                          static_cast<float>(int(pos_.y + kChildLt.y +
                                                kBeautyAlbumY)),
                          kBeautyAlbumW, kBeautyAlbumH},
        .callback = EventBeautyAlbum,
        .enable = true,
        .focused = CursorGameInstance::cursor_ui_ == Render &&
                   !CursorGameInstance::modal_overlay_,
    });
  }

  // 装饰页底部的 EFFECTS 按钮：打开 Effects Settings 窗口。
  if (active_tab_ == 1) {
    static auto effects_node =
        WzResource::ui_->find(u"Equipment.img/button:effects");
    components_.push_back(Button{
        .node = effects_node,
        .rect = SDL_FRect{static_cast<float>(int(pos_.x + kEffectsX)),
                          static_cast<float>(int(pos_.y + kEffectsY)),
                          kEffectsW, kEffectsH},
        .callback = EventEffects,
        .enable = true,
        .focused = !CursorGameInstance::modal_overlay_,
    });
  }

  // Equipment.img/tab:mainTab：三个 tab 在 x 5 / 38 / 71，底边对齐 rb.y = 42，
  // 点击区域取选中帧的 33 x 19（maplegd TAB_X / TAB_BOTTOM）。
  static auto tab_node = WzResource::ui_->find(u"Equipment.img/tab:mainTab");
  std::vector<SDL_FRect> tab_rects;
  for (uint8_t i = 0; i < 3; i++) {
    tab_rects.push_back(SDL_FRect{static_cast<float>(int(pos_.x) + kTabX +
                                                     kTabStep * i),
                                  static_cast<float>(int(pos_.y) + kTabBottom -
                                                     kTabH),
                                  kTabW, kTabH});
  }
  components_.push_back(
      Tab{tab_node, u"selected", u"normal", tab_rects, active_tab_});
  return components_;
}


bool EquipUiSystem::Render() {
  RenderBackgrnd();
  RenderBackgrnd2();
  RenderUI();
  RenderPage();

  return true;
}


bool EquipUiSystem::EventClickEquip(SDL_Event* event) {
  if (CursorGameInstance::cursor_hand_net_.has_value()) {
    return false;
  }
  if (!mouse_index_.has_value()) {
    return false;
  }
  const auto index = mouse_index_.value();
  auto& self = CharacterGameInstance::self_;
  auto& cursor_hand = CursorGameInstance::cursor_hand_;
  // 宠物药剂槽（maplegd EquipmentWindow._on_pet_potion_press）：手上拿着消耗品
  // 就把它设成这只药；空手点一个已设的槽就清掉。
  if (index == EquipMouseIndex::kPetHpPotion ||
      index == EquipMouseIndex::kPetMpPotion) {
    const int kind = index == EquipMouseIndex::kPetHpPotion ? 0 : 1;
    if (cursor_hand.has_value() &&
        cursor_hand->type == CursorGameInstance::CursorHandType::kPackage &&
        static_cast<ItemEnum>(cursor_hand->val) == ItemEnum::kConsume) {
      auto& itm = PackageGameInstance::data_[(int)ItemEnum::kConsume]
                                            [cursor_hand->sub_val];
      if (!PetGameInstance::SetPetPotion(kind, itm->id)) {
        // maplegd PetClient 的 SP 2019 / 2020。
        NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
        NoticeUiSystem::notice_text_ =
            kind == 0
                ? WzResource::LoadMSString(
                      u"equip3/t0", u"Only items that restore HP can be used.")
                : WzResource::LoadMSString(
                      u"equip3/t1", u"Only items that restore MP can be used.");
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
  // 戒指拖到哪一个 ring 槽就戴哪一个；其它槽位按空槽顺位（-1）。
  const int ring_slot = RingOrdinal(mouse_index_);
  if (cursor_hand.has_value()) {
    AudioGameInstance::PlayNow(u"UI.img/DragEnd");
    switch (cursor_hand->type) {
      case CursorGameInstance::CursorHandType::kEquipment: {
        // 宠物装备画在现金页，但手上是装备类型。
        const bool same_slot =
            static_cast<EquipMouseIndex>(cursor_hand->sub_val) == index;
        if (same_slot && (active_tab_ == 0 || index == EquipMouseIndex::kPetEquip)) {
          if (EquipGameInstance::UnuseEquip(static_cast<int>(index)) == 0) {
            return true;
          }
        }
        CursorGameInstance::cursor_hand_ = std::nullopt;
        break;
      }
      case CursorGameInstance::CursorHandType::kPackage: {
        switch ((ItemEnum)cursor_hand->val) {
          case ItemEnum::kEquip: {
            if (EquipGameInstance::UseEquip(cursor_hand->sub_val, ring_slot) ==
                0) {
              return true;
            }
            break;
          }
          case ItemEnum::kDeco: {
            if (EquipGameInstance::UseDeco(cursor_hand->sub_val, ring_slot) ==
                0) {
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
                auto eqp = EquipGameInstance::LoadEquip(static_cast<int>(index));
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
        if (static_cast<EquipMouseIndex>(cursor_hand->sub_val) == index &&
            active_tab_ == 1) {
          if (EquipGameInstance::UnuseDeco(static_cast<int>(index)) == 0) {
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
      const bool equip_kind =
          active_tab_ == 0 || index == EquipMouseIndex::kPetEquip;
      if (equip_kind) {
        auto equip = EquipGameInstance::LoadEquip(static_cast<int>(index));
        click = equip != nullptr && equip->has_value();
      } else {
        auto deco = EquipGameInstance::LoadDeco(static_cast<int>(index));
        click = deco != nullptr && deco->has_value();
      }
      if (click) {
        AudioGameInstance::PlayNow(u"UI.img/DragStart");
        CursorGameInstance::cursor_hand_ = {
            .type = equip_kind
                        ? CursorGameInstance::CursorHandType::kEquipment
                        : CursorGameInstance::CursorHandType::kDeco,
            .val = active_tab_,
            .sub_val = static_cast<uint32_t>(index),
        };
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

void EquipUiSystem::Reset() {
  drag_.reset();
  active_tab_ = 0;
  beauty_hover_ = -1;
  mouse_index_.reset();
  pos_ = {0, 0};
}


void EquipUiSystem::Close() {
  const bool was_open = std::ranges::contains(System::render_systems_, &Render);
  EffectSettingsUiSystem::Close();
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


bool EquipUiSystem::CursorOverItem() {
  if (!mouse_index_.has_value() || active_tab_ == 2) {
    return false;
  }
  const auto index = *mouse_index_;
  // 宠物药剂槽：设了药就算有东西。
  if (index == EquipMouseIndex::kPetHpPotion ||
      index == EquipMouseIndex::kPetMpPotion) {
    const int kind = index == EquipMouseIndex::kPetHpPotion ? 0 : 1;
    return !PetGameInstance::pet_potion_[kind].empty();
  }
  const bool equip_kind =
      active_tab_ == 0 || index == EquipMouseIndex::kPetEquip;
  if (equip_kind) {
    auto* equip = EquipGameInstance::LoadEquip(static_cast<int>(index));
    return equip != nullptr && equip->has_value();
  }
  auto* deco = EquipGameInstance::LoadDeco(static_cast<int>(index));
  return deco != nullptr && deco->has_value();
}


bool EquipUiSystem::CursorIn() {
  auto [w, h] = LoadWh();
  auto& mouse = Window::mouse_pos_;
  SDL_FRect pos_rect{pos_.x, pos_.y, w, h};
  if (SDL_PointInRectFloat(&mouse, &pos_rect)) {
    return true;
  }
  // 装饰页底部的 EFFECTS 按钮（位置 (6,286)，42x16）也算进窗口命中。
  if (active_tab_ == 1) {
    SDL_FRect effects_rect{pos_.x + kEffectsX, pos_.y + kEffectsY, kEffectsW,
                           kEffectsH};
    if (SDL_PointInRectFloat(&mouse, &effects_rect)) {
      return true;
    }
  }
  return false;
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
  SDL_FRect pos_rect = {pos_.x, pos_.y, wh.x, kDragHeight};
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
  const bool r = DispatchButtonClick(components, true);
  return r;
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
