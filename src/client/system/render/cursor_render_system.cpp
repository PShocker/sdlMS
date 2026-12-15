#include "src/client/system/render/cursor_render_system.h"

#include "src/client/game/game_item.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/keyboard_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/system/ui/equip_ui_system.h"
#include "src/client/system/ui/keybinding_ui_system.h"
#include "src/client/system/ui/quick_slot_ui_system.h"
#include "src/client/system/ui/statusbar_ui_system.h"
#include "src/client/window/window.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_render.h>
#include <wz/Property.h>

#include <string>

namespace sdlms {

void CursorRenderSystem::RenderHand() {
  if (CursorGameInstance::cursor_hand_net_.has_value()) {
    return;
  }
  if (CursorGameInstance::modal_overlay_) {
    return;
  }
  if (CursorGameInstance::cursor_hand_.has_value()) {
    auto hand = CursorGameInstance::cursor_hand_.value();
    const auto& self = CharacterGameInstance::self_;
    // 统一的渲染函数
    auto render_icon = [&](SDL_Texture* icon, uint8_t alpha = 128) {
      SDL_FRect pos_rect{
          Window::mouse_pos_.x - (float)icon->w / 2,
          Window::mouse_pos_.y - (float)icon->h / 2,
          static_cast<float>(icon->w),
          static_cast<float>(icon->h),
      };
      pos_rect.x = (int)pos_rect.x;
      pos_rect.y = (int)pos_rect.y;
      SDL_SetTextureAlphaMod(icon, alpha);
      Window::Render(icon, nullptr, &pos_rect);
      SDL_SetTextureAlphaMod(icon, 255);
    };
    switch (hand.type) {
      case CursorGameInstance::CursorHandType::kEquipment: {
        auto index = hand.sub_val;
        auto eqp = EquipGameInstance::LoadEquip(index);
        auto info = EquipGameInstance::LoadEquipInfo(eqp->value().id);
        auto t = WzResource::LoadTexture(info->get_child(u"iconRaw"));
        render_icon(t);
        break;
      }
      case CursorGameInstance::CursorHandType::kDeco: {
        auto index = hand.sub_val;
        auto deco = EquipGameInstance::LoadDeco(index);
        auto info = EquipGameInstance::LoadEquipInfo(deco->value().id);
        auto t = WzResource::LoadTexture(info->get_child(u"iconRaw"));
        render_icon(t);
        break;
      }
      case CursorGameInstance::CursorHandType::kPackage: {
        SDL_Texture* icon = nullptr;
        if (hand.val == (int)ItemEnum::kEquip ||
            hand.val == (int)ItemEnum::kDeco) {
          auto& equip = PackageGameInstance::data_[hand.val][hand.sub_val];
          auto info = EquipGameInstance::LoadEquipInfo(equip->id);
          icon = WzResource::LoadTexture(info->get_child(u"iconRaw"));
          render_icon(icon);
        } else {
          auto& r = PackageGameInstance::data_[hand.val];
          const auto& item = r.at(hand.sub_val);
          auto info = ItemGameInstance::LoadItemInfo(item->id, 0);
          icon = WzResource::LoadTexture(info->get_child(u"iconRaw"));
          render_icon(icon);
        }
        break;
      }
      case CursorGameInstance::CursorHandType::kSkill: {
        auto tmp = std::format("{:07d}", hand.sub_val);
        std::u16string ski_id{tmp.begin(), tmp.end()};
        auto ski_node = SkillGameInstance::LoadSkiNode(ski_id);
        auto icon = WzResource::LoadTexture(ski_node->get_child(u"icon"));
        render_icon(icon, 172);  // 技能透明度不同
        break;
      }
      case CursorGameInstance::CursorHandType::kKeybind: {
        // 换位时被顶下来的旧绑定只存在 hand.input 里（不属于任何键），
        // 画法要和从键位/快捷栏上直接提起的绑定一致。
        const GameInput* binding = nullptr;
        if (hand.input.has_value()) {
          binding = &hand.input.value();
        } else if (KeyboardGameInstance::data_.contains(
                       (SDL_Scancode)hand.val)) {
          binding = &KeyboardGameInstance::data_.at((SDL_Scancode)hand.val);
        }
        if (binding != nullptr) {
          if (binding->type == "skill") {
            std::u16string ski_id{binding->val.begin(), binding->val.end()};
            auto ski_node = SkillGameInstance::LoadSkiNode(ski_id);
            auto icon = WzResource::LoadTexture(ski_node->get_child(u"icon"));
            render_icon(icon, 172);  // 技能透明度不同
          } else if (binding->type == "item") {
            std::u16string item_id{binding->val.begin(), binding->val.end()};
            auto info = ItemGameInstance::LoadItemInfo(item_id, 0);
            auto icon = WzResource::LoadTexture(info->get_child(u"icon"));
            render_icon(icon, 172);  // 技能透明度不同
          } else {
            auto x = Window::mouse_pos_.x - 16;
            auto y = Window::mouse_pos_.y - 16;
            QuickSlotUiSystem::RenderInputIcon(*binding, x, y, 172);
          }
        } else {
          auto x = Window::mouse_pos_.x - 16;
          auto y = Window::mouse_pos_.y - 16;
          // 从功能面板提起来的功能：画它的图标。
          QuickSlotUiSystem::RenderInputIcon(
              KeyboardGameInstance::FindInputByCursor(
                  static_cast<int>(hand.sub_val)),
              x, y);
        }
        break;
      }
      default: {
        break;
      }
    }
  }
}

void CursorRenderSystem::RenderCursor() {
  static auto cursor_node = WzResource::ui_->find(u"Cursor.img");
  auto cursor_index_node =
      cursor_node->get_child(CursorGameInstance::cursor_type_);
  auto texture_index = std::to_string(CursorGameInstance::cursor_index_);
  auto texture_node = cursor_index_node->get_child(texture_index);
  if (texture_node->type == wz::Type::UOL) {
    texture_node =
        static_cast<wz::Property<wz::WzUOL>*>(texture_node)->get_uol();
  }
  auto texture = WzResource::LoadTexture(texture_node);
  auto origin = WzResource::LoadFpoint(texture_node->get_child(u"origin"));
  SDL_FRect pos_rect = {
      .x = Window::mouse_pos_.x - origin.x,
      .y = Window::mouse_pos_.y - origin.y,
      .w = static_cast<float>(texture->w),
      .h = static_cast<float>(texture->h),
  };
  Window::Render(texture, nullptr, &pos_rect);
}

bool CursorRenderSystem::Render() {
  RenderHand();
  // 画在所有普通 UI 之上，鼠标指针之下（maplegd 的 TextToolTip 是顶层节点）。
  StatusbarUiSystem::RenderExpTooltip();
  RenderCursor();
  return true;
}

}  // namespace sdlms
