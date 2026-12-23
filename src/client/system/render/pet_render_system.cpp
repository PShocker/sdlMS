#include "src/client/system/render/chatballoon_render_system.h"
#include "src/client/system/render/effect_render_system.h"
#include "src/client/system/render/pet_render_system.h"

#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/pet_game_instance.h"
#include "src/client/system/ui/option_ui_system.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <wz/Property.h>
#include <wz/Wz.h>

#include <cmath>
#include <cstdint>
#include <flat_map>
#include <format>
#include <string>

namespace sdlms {

namespace {

// 宠物装备：Character.wz/PetEquip/<装备 id>.img/<宠物 id>/<动作>/<帧>。
// 装备图里每个动作/帧和宠物本体一一对应，用同一个 origin 叠在宠物身上画
// （095 CPet::GetItemSlot / LoadLayer 的宠物装备层）。装备 id 随宠物
// 消息同步（pet.equip_id）：自己的来自穿戴上报，其他玩家的来自
// ServerCharacterPet，不再读主人角色的装备槽。
void DrawPetEquip(const GamePet& pet, const GameCharacter& owner) {
  if (pet.equip_id == 0) {
    return;
  }
  auto equip_text = std::format("{:08d}", pet.equip_id);
  auto equip_id = std::u16string{equip_text.begin(), equip_text.end()};
  static std::flat_map<std::u16string, wz::Node*> cache;
  wz::Node* image = nullptr;
  if (auto it = cache.find(equip_id); it != cache.end()) {
    image = it->second;
  } else {
    image = WzResource::character_->find(u"PetEquip/" + equip_id + u".img");
    cache.emplace(equip_id, image);
  }
  if (image == nullptr) {
    return;
  }
  auto pet_key = PetGameInstance::LoadPetImageKey(pet.id);
  if (pet_key.empty()) {
    return;
  }
  auto* pet_node = image->get_child(pet_key);
  if (pet_node == nullptr) {
    // 装备图里没有这只宠物的分支：这只宠物穿不了这件装备。
    return;
  }
  auto* action_node = pet_node->get_child(pet.action);
  if (action_node == nullptr) {
    return;
  }
  auto* frame_node = action_node->get_child(std::to_string(pet.ani_index));
  if (frame_node == nullptr) {
    return;
  }
  if (frame_node->type == wz::Type::UOL) {
    frame_node = static_cast<wz::Property<wz::WzUOL>*>(frame_node)->get_uol();
  }
  if (frame_node == nullptr || frame_node->get_child(u"origin") == nullptr) {
    return;
  }
  auto texture = WzResource::LoadTexture(frame_node);
  auto origin = WzResource::LoadFpoint(frame_node->get_child(u"origin"));
  auto& camera = CameraGameInstance::camera_;
  SDL_FRect pos_rect{
      pet.pos.x - origin.x,
      pet.pos.y - origin.y,
      static_cast<float>(texture->w),
      static_cast<float>(texture->h),
  };
  // SDL 的 FLIP_HORIZONTAL 是绕 dst 矩形中心翻的，直接用
  // `pos.x - origin.x` 会让锚点偏掉 (w - 2*origin.x)。翻过来时要把矩形
  // 挪成 `pos.x - (w - origin.x)`，锚点才还在 pos.x 上（同 mob_render_system）。
  if (pet.flip) {
    pos_rect.x = pet.pos.x - (static_cast<float>(texture->w) - origin.x);
  }
  if (!SDL_HasRectIntersectionFloat(&pos_rect, &camera)) {
    return;
  }
  pos_rect.x -= camera.x;
  pos_rect.y -= camera.y;
  Window::RenderRotated(texture, nullptr, &pos_rect, 0,
                           nullptr,
                           pet.flip ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE);
}

// 画一只宠物：本体 + 宠物装备 + 说话气泡（+ 地面名签）。
bool RenderPet(GamePet& pet, const GameCharacter& owner) {
  auto* pet_node = PetGameInstance::LoadPetNode(pet.id);
  if (pet_node == nullptr) {
    return false;
  }
  auto* action_node = pet_node->get_child(pet.action);
  if (action_node == nullptr) {
    return false;
  }
  auto* frame_node = action_node->get_child(std::to_string(pet.ani_index));
  if (frame_node == nullptr) {
    return false;
  }
  if (frame_node->type == wz::Type::UOL) {
    frame_node = static_cast<wz::Property<wz::WzUOL>*>(frame_node)->get_uol();
  }
  if (frame_node == nullptr || frame_node->get_child(u"origin") == nullptr) {
    return false;
  }

  auto& camera = CameraGameInstance::camera_;
  auto texture = WzResource::LoadTexture(frame_node);
  auto origin = WzResource::LoadFpoint(frame_node->get_child(u"origin"));
  SDL_FRect pos_rect{
      pet.pos.x - origin.x,
      pet.pos.y - origin.y,
      static_cast<float>(texture->w),
      static_cast<float>(texture->h),
  };
  // 同 DrawPetEquip：水平翻转是绕矩形中心翻的，翻过来时矩形要换成
  // `pos.x - (w - origin.x)`，宠物和装备层才会对齐在同一个锚点上。
  if (pet.flip) {
    pos_rect.x = pet.pos.x - (static_cast<float>(texture->w) - origin.x);
  }
  if (!SDL_HasRectIntersectionFloat(&pos_rect, &camera)) {
    return false;
  }
  pos_rect.x -= camera.x;
  pos_rect.y -= camera.y;
  Window::RenderRotated(texture, nullptr, &pos_rect, 0,
                            nullptr,
                            pet.flip ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE);
  DrawPetEquip(pet, owner);
  // 095 CPet::ShowEffect：地图特效（跟丢拉回的 PetEff warp 等）。
  // 动画推进/生命周期在 PetLogicSystem::Run 里，这里只画。
  for (auto& e : pet.effect) {
    EffectRenderSystem::Render(pet.pos, e, pet.flip);
  }
  // 挂在主人背上（绳子/梯子上）时不显示宠物名签，和 095 的 HangOnBack 一致。
  if (!pet.hang_back) {
    PetRenderSystem::RenderNametag(pet);
  }
  return true;
}

}  // namespace

bool PetRenderSystem::Render(uint8_t page, bool hanging) {
  auto& self = CharacterGameInstance::self_;
  // maplegd PetClient（Options 的 Pets Back）：开时地面宠物画在角色之前
  // （即身后），关时保留 095 的地面分趟。主人在绳子/梯子上时（hang_back），
  // 宠物挂在背上，固定先画人物、再画宠物，不受该开关影响。
  const bool pets_back = OptionUiSystem::AppliedValue(
                             static_cast<uint8_t>(
                                 OptionUiSystem::TabEnum::kGraphic),
                             u"petBack") != 0;
  auto should_draw = [&](const GamePet& pet) {
    if (pet.page != page) {
      return false;
    }
    // 主人上绳/梯时宠物挂在背上，固定走角色之后的一趟（先人物后宠物），
    // 不受 Pets Back 开关影响。
    if (pet.hang_back) {
      return hanging;
    }
    if (pets_back) {
      return !hanging;
    }
    return pet.hang_back == hanging;
  };
  for (auto& pet : PetGameInstance::data_) {
    if (!should_draw(pet)) {
      continue;
    }
    RenderPet(pet, self);
  }
  for (auto&& [client_id, pet] : PetGameInstance::others_) {
    auto it = CharacterGameInstance::others_.find(client_id);
    if (it == CharacterGameInstance::others_.end()) {
      continue;
    }
    if (!should_draw(pet)) {
      continue;
    }
    RenderPet(pet, it->second.g_character);
  }
  return true;
}

void PetRenderSystem::RenderChatballoons() {
  for (auto& pet : PetGameInstance::data_) {
    RenderChatballoon(pet);
  }
  for (auto&& [client_id, pet] : PetGameInstance::others_) {
    RenderChatballoon(pet);
  }
}

void PetRenderSystem::RenderChatballoon(GamePet& pet) {
  if (!pet.chatballoon.has_value()) {
    return;
  }
  auto* pet_node = PetGameInstance::LoadPetNode(pet.id);
  if (pet_node == nullptr) {
    return;
  }
  auto* action_node = pet_node->get_child(pet.action);
  if (action_node == nullptr) {
    return;
  }
  auto* frame_node = action_node->get_child(std::to_string(pet.ani_index));
  if (frame_node == nullptr) {
    return;
  }
  if (frame_node->type == wz::Type::UOL) {
    frame_node = static_cast<wz::Property<wz::WzUOL>*>(frame_node)->get_uol();
  }
  if (frame_node == nullptr || frame_node->get_child(u"origin") == nullptr) {
    return;
  }
  auto texture = WzResource::LoadTexture(frame_node);
  if (texture == nullptr) {
    return;
  }
  auto origin = WzResource::LoadFpoint(frame_node->get_child(u"origin"));
  // 095 CChatBalloon::MakeBalloon：尾巴尖端贴在宠物头顶上。
  SDL_FPoint balloon_base{
      pet.pos.x,
      pet.pos.y - origin.y - static_cast<float>(texture->h) / 8.0f,
  };
  ChatballoonRenderSystem::Render(pet.chatballoon.value(), balloon_base);
}

void PetRenderSystem::RenderNametag(const GamePet& pet) {
  if (pet.name.empty()) {
    return;
  }
  const auto& camera = CameraGameInstance::camera_;
  Freetype::LoadSize(13);
  auto w = Freetype::LoadW(pet.name);
  auto h = Freetype::LoadLh();

  // 095 MakeNameTag：名签在宠物脚下（和怪物名签的位置一致）。
  auto x = pet.pos.x;
  auto y = pet.pos.y + 4.0f;

  // 095 CPet::OnNameChanged -> CLife::MakeNameTag（maplegd PetView.setup）：
  // 模板 info/nameTag 有值时用 UI/NameTag.img/pet/<n> 的 w/c/e 三段拼彩色
  // 名签，文字仍是白色（本数据集的 pet 名签没有 clr 段）。
  const auto style = PetGameInstance::LoadPetNameTagIndex(pet.id);
  if (style > 0) {
    auto style_name = std::to_string(style);
    const std::u16string style16{style_name.begin(), style_name.end()};
    auto base = u"NameTag.img/pet/" + style16 + u"/";
    auto* left_node = WzResource::ui_->find(base + u"w");
    auto* mid_node = WzResource::ui_->find(base + u"c");
    auto* right_node = WzResource::ui_->find(base + u"e");
    if (left_node != nullptr && mid_node != nullptr && right_node != nullptr) {
      auto left = WzResource::LoadTexture(left_node);
      auto mid = WzResource::LoadTexture(mid_node);
      auto right = WzResource::LoadTexture(right_node);
      const float total = static_cast<float>(left->w) + w +
                          static_cast<float>(right->w);
      SDL_FRect rect{
          x - total / 2,
          y,
          static_cast<float>(left->w),
          static_cast<float>(left->h),
      };
      if (SDL_HasRectIntersectionFloat(
              &rect, &camera)) {
        SDL_FRect dst = rect;
        dst.x -= camera.x;
        dst.y -= camera.y;
        Window::Render(left, nullptr, &dst);
      }
      // 中间段平铺到文字宽度上。
      SDL_FRect mid_rect{rect.x + left->w, y, w, static_cast<float>(mid->h)};
      if (SDL_HasRectIntersectionFloat(&mid_rect, &camera)) {
        SDL_FRect dst = mid_rect;
        dst.x -= camera.x;
        dst.y -= camera.y;
        Window::RenderTiled(mid, nullptr, 1, &dst);
      }
      SDL_FRect right_rect{rect.x + left->w + w, y,
                           static_cast<float>(right->w),
                           static_cast<float>(right->h)};
      if (SDL_HasRectIntersectionFloat(&right_rect, &camera)) {
        SDL_FRect dst = right_rect;
        dst.x -= camera.x;
        dst.y -= camera.y;
        Window::Render(right, nullptr, &dst);
      }
      Freetype::LoadColor(255, 255, 255, 255);
      Freetype::DrawLine(pet.name,
                         rect.x + left->w - camera.x,
                         y + (left->h - h) / 2 - camera.y);
      return;
    }
  }

  // 没有配色信息时用普通黑底白字（和怪物/NPC 名签一致）。
  SDL_FRect rect;
  rect.w = w + 4;
  rect.h = h + 4;
  rect.x = x - rect.w / 2;
  rect.y = y;
  if (SDL_HasRectIntersectionFloat(&rect, &camera)) {
    rect.x -= camera.x;
    rect.y -= camera.y;
    SDL_SetRenderDrawBlendMode(Window::renderer_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(Window::renderer_, 0, 0, 0, 178);
    Window::FillRect(&rect);
    Freetype::LoadColor(255, 255, 255, 255);
    Freetype::DrawLine(pet.name, x - camera.x - w / 2, y - camera.y);
  }
}

}  // namespace sdlms
