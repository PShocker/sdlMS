#include "src/client/game_instance/character_game_instance.h"

#include "src/client/game/game_character.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <wz/Node.h>
#include <wz/Property.h>
#include <wz/Wz.h>

#include <chrono>
#include <cstdint>
#include <flat_map>
#include <flat_set>
#include <optional>
#include <ranges>
#include <string>
#include <vector>


namespace sdlms {

namespace {

// 部分转换后的发型/装备把 UOL 指向不存在的 default 节点（如
// Hair/00030580.img 的 .../default/hairBelowBody）。wzlib 的
// Property<WzUOL>::get_uol() 会直接解引用空的 parent->find 结果并崩溃，
// 这里自己逐级解析，解析不到就返回空让调用方跳过该部件。
wz::Node* ResolveAvatarUol(wz::Node* node) {
  for (int depth = 0; node != nullptr && node->type == wz::Type::UOL; ++depth) {
    if (depth >= 16) {
      return nullptr;
    }
    const auto path = static_cast<wz::Property<wz::WzUOL>*>(node)->get().uol;
    if (path.empty() || node->parent == nullptr) {
      return nullptr;
    }
    node = node->parent->find(path);
  }
  return node;
}

// LinkCashWeaponData.img/weaponType/<武器子类> → 点装没有当前子类时改用的
// 子目录。值在数据里可能是 Int（多数）或 UnsignedShort（45/46/54/55 等）。
int32_t LoadCashWeaponLinkedType(const std::u16string& sub) {
  static wz::Node* weapon_types = nullptr;
  static bool loaded = false;
  if (!loaded) {
    loaded = true;
    if (WzResource::character_ != nullptr) {
      if (auto* link =
              WzResource::character_->find(u"Weapon/LinkCashWeaponData.img")) {
        weapon_types = link->get_child(u"weaponType");
      }
    }
  }
  if (weapon_types == nullptr) {
    return 0;
  }
  auto* node = weapon_types->get_child(sub);
  if (node == nullptr) {
    return 0;
  }
  if (node->type == wz::Type::Int) {
    return static_cast<wz::Property<int32_t>*>(node)->get();
  }
  if (node->type == wz::Type::UnsignedShort) {
    return static_cast<wz::Property<uint16_t>*>(node)->get();
  }
  return 0;
}

}  // namespace

void CharacterGameInstance::InitCharacterBone() {
  auto character_node = WzResource::character_;

  auto body_node = character_node->find(u"00002000.img");
  auto head_node = character_node->find(u"00012000.img");

  struct TmpBone {
    std::u16string name;
    wz::Node* node;
  };
  struct TmpBoneData {
    // z node
    std::flat_multimap<std::u16string, TmpBone> bones;
  };
  // action index
  std::flat_map<std::u16string, std::vector<TmpBoneData>> tmp_bone_map;
  for (auto [key, val] : *body_node->get_children()) {
    if (key == u"info") {
      continue;
    }
    auto action_node = val[0];

    for (uint8_t frame = 0; frame < action_node->children_count(); frame++) {
      auto format2 = std::to_string(frame);
      auto body_frame_node = action_node->get_child(format2);
      if (body_frame_node->get_child(u"action") == nullptr) {
        tmp_bone_map[key].resize(action_node->children_count());
        bone_data_[key].resize(action_node->children_count());

        if (body_frame_node->get_child(u"delay")) {
          auto delay = static_cast<wz::Property<int>*>(
                           body_frame_node->get_child(u"delay"))
                           ->get();
          bone_data_[key][frame].delay = delay;
        }

        auto face = static_cast<wz::Property<int16_t>*>(
                        body_frame_node->get_child(u"face"))
                        ->get();
        bone_data_[key][frame].face = face;

        //  基础动作，身体
        auto format3 = std::u16string{format2.begin(), format2.end()};
        auto head_frame_node = head_node->find(key + u"/" + format3);
        if (head_frame_node == nullptr) {
          // 默认default
          head_frame_node = head_node->find(u"front");
        }

        for (auto parts : {*body_frame_node->get_children(),
                           *head_frame_node->get_children()}) {
          for (auto [k, v] : parts) {
            auto part_node = v[0];
            if (part_node->type == wz::Type::UOL) {
              part_node = ResolveAvatarUol(part_node);
            }
            if (part_node == nullptr) {
              continue;
            }
            if (!part_node->get_child(u"z")) {
              continue;
            }
            auto z = static_cast<wz::Property<std::u16string>*>(
                         part_node->get_child(u"z"))
                         ->get();
            auto map_node = part_node->get_child(u"map");
            tmp_bone_map[key][frame].bones.insert({z, {k, part_node}});
          }
        }
      } else {
        CharacterExternAction e_action;
        // 引用动作
        e_action.action = static_cast<wz::Property<std::u16string>*>(
                              body_frame_node->get_child(u"action"))
                              ->get();
        e_action.frame = static_cast<wz::Property<int>*>(
                             body_frame_node->get_child(u"frame"))
                             ->get();
        e_action.delay = static_cast<wz::Property<int>*>(
                             body_frame_node->get_child(u"delay"))
                             ->get();
        SDL_FPoint Move = {0, 0};
        if (body_frame_node->get_child(u"move")) {
          auto v = static_cast<wz::Property<wz::WzVec2D>*>(
                       body_frame_node->get_child(u"move"))
                       ->get();
          e_action.move = {static_cast<float>(v.x), static_cast<float>(v.y)};
        }
        extern_action_[key].push_back(e_action);
      }
    }
  }
  for (const auto [k, v] : tmp_bone_map) {
    for (uint8_t i = 0; i < v.size(); i++) {
      const auto& tbd = v[i];
      for (const auto& zp : zmap_) {
        if (!tbd.bones.contains(zp)) {
          continue;
        }
        // const auto &bones = tbd.bones.at(zp);
        auto [beg, end] = tbd.bones.equal_range(zp);
        for (auto it = beg; it != end; ++it) {
          auto& bones = it->second;
          // 构建骨骼
          std::u16string parent_bone_name = u"";
          for (auto [pk, pv] : *bones.node->get_child(u"map")->get_children()) {
            if (bone_data_[k][i].bone_pos.contains(pk)) {
              parent_bone_name = pk;
            }
          }
          if (parent_bone_name == u"") {
            // 无父节点
            for (auto [pk, pv] :
                 *bones.node->get_child(u"map")->get_children()) {
              auto vec = static_cast<wz::Property<wz::WzVec2D>*>(pv[0])->get();
              bone_data_[k][i].bone_pos[pk] = {float(vec.x), float(vec.y)};
            }
            bone_data_[k][i].part_pos[bones.name] = {0, 0};
          } else {
            // 有父节点
            auto parent_bone_pos =
                bone_data_[k][i].bone_pos.at(parent_bone_name);
            auto parent_vec = bones.node->find(u"map/" + parent_bone_name);
            auto vec =
                static_cast<wz::Property<wz::WzVec2D>*>(parent_vec)->get();
            SDL_FPoint cur_pos{parent_bone_pos.x - vec.x,
                               parent_bone_pos.y - vec.y};
            bone_data_[k][i].part_pos[bones.name] = cur_pos;
            for (auto [pk, pv] :
                 *bones.node->get_child(u"map")->get_children()) {
              if (bone_data_[k][i].bone_pos.contains(pk)) {
                continue;
              }
              auto vec = static_cast<wz::Property<wz::WzVec2D>*>(pv[0])->get();
              bone_data_[k][i].bone_pos[pk] = {float(cur_pos.x + vec.x),
                                               float(cur_pos.y + vec.y)};
            }
          }
        }
      }
    }
  }
}

// 渲染时「空槽补默认」要用的那几件：男 / 女默认内衣各一套（Coat + Pants）和
// 空手伪武器（maplegd Avatar.implicit_parts 的 DEFAULT_COAT / DEFAULT_PANTS /
// BAREHANDS）。它们不进任何装备栏，所以这里只把它们解析进 avatar_data_ 缓存
// —— CharacterRenderSystem::RenderCharacterBody 的 add_part 只查缓存，没预热
// 就画不出来（也不该在渲染中途插入：avatar_data_ 是 flat_map，插入会让先前
// 取到的指针失效）。
void CharacterGameInstance::InitDefaultClothes() {
  // 男：Blue Striped Undershirt / Blue-Striped Boxers
  AddAvatarCache(u"01040000", u"");
  AddAvatarCache(u"01060000", u"");
  // 女：Pink Tank Top / Pink Cotton Boxers
  AddAvatarCache(u"01041000", u"");
  AddAvatarCache(u"01061000", u"");
  // 空手：barehands（islot Wp，攻击类型 39）
  AddAvatarCache(u"01392000", u"");
}

// 当前动作帧的脸部锚点（相对人物原点 pos 的偏移）。
// v95 CAvatar::m_pFaceOrigin 每帧 RelMove(ptBrow)，所以 GetFaceOrigin 给的是
// 眉骨(brow)点；怪物技能 affected 的 pos=1 就挂在这里。
std::optional<SDL_FPoint> CharacterGameInstance::LoadFaceOrigin(
    const GameCharacter& g) {
  // 动作/帧：与渲染保持一致，先解析 extern action（例如 ladder/rope 引用）。
  std::u16string action = g.action;
  uint32_t index = g.action_index;
  if (extern_action_.contains(action)) {
    if (index >= extern_action_.at(action).size()) {
      return std::nullopt;
    }
    action = extern_action_.at(action)[index].action;
    index = static_cast<uint32_t>(extern_action_.at(g.action)[index].frame);
  }
  // 优先用骨骼表里的 brow 点（= GetFaceOrigin）。
  auto bit = bone_data_.find(action);
  if (bit != bone_data_.end() && index < bit->second.size()) {
    const auto& bone_pos = bit->second[index].bone_pos;
    if (auto brow = bone_pos.find(u"brow"); brow != bone_pos.end()) {
      return brow->second;
    }
  }
  // 兜底：用脸部画布的绘制偏移（brow 缺失时）。
  auto fit = face_data_.find(g.face.id);
  if (fit == face_data_.end()) {
    return std::nullopt;
  }
  auto eit = fit->second.data.find(g.face.action);
  if (eit == fit->second.data.end()) {
    return std::nullopt;
  }
  auto ait = eit->second.data.find(action);
  if (ait == eit->second.data.end() || index >= ait->second.size()) {
    return std::nullopt;
  }
  const auto& parts = ait->second[index];
  if (g.face.index >= parts.size()) {
    return std::nullopt;
  }
  return SDL_FPoint{parts[g.face.index].pos.x, parts[g.face.index].pos.y};
}

void CharacterGameInstance::LoadSelfCharacter() {
  self_.id = 1;
  AddBody(self_, u"00002000");
  AddHead(self_, u"00012000");
  AddCoat(self_, u"01040002");
  AddCap(self_, u"01002005");
  AddWeapon(self_, u"01472000");
  AddPants(self_, u"01060001");
  AddFace(self_, u"00020000");
  AddHair(self_, u"00030000");
  AddShield(self_, u"01092003");
  AddEar(self_, u"humanEar");

  AddCapDeco(self_, u"01007002");
  AddRing0Deco(self_, u"01112219");
  AddRing1Deco(self_, u"01112108");

  self_.weapon->scroll = {
      {u"02040000", true},
      {u"02040001", true},
      {u"02040002", true},
      {u"02040003", true},
  };
}

std::flat_set<std::u16string> CharacterGameInstance::SplitVslot(
    const std::u16string& vslot) {
  std::flat_set<std::u16string> result;
  for (size_t i = 0; i < vslot.size(); i += 2) {
    result.insert(vslot.substr(i, 2));
  }
  return result;
}

std::u16string CharacterGameInstance::SplitIslot(const std::u16string& islot) {
  auto result = SplitVslot(islot);
  for (auto k : zmap2_) {
    if (result.contains(k)) {
      return k;
    }
  }
  return islot;
}

void CharacterGameInstance::AddBody(GameCharacter& g,
                                    const std::u16string& val) {
  g.body = val;
  AddAvatarCache(val, u"");
}

void CharacterGameInstance::AddHead(GameCharacter& g,
                                    const std::u16string& val) {
  g.head = val;
  // 肤色编号记录在身体 id 的最后一位（0000200X）；头部也用同一个编号的
  // 0001200X 变体，否则会出现"身体换色、头还是原色"的错位。
  if (val == u"00012000" && g.body.size() == 8 &&
      g.body.starts_with(u"0000200")) {
    g.head = u"0001200" + g.body.substr(7);
  }
  AddAvatarCache(g.head, u"");
}

uint8_t CharacterGameInstance::GetSkin(const GameCharacter& g) {
  if (g.body.size() == 8 && g.body.starts_with(u"0000200")) {
    const char16_t c = g.body.back();
    if (c >= u'0' && c <= u'6') {
      return static_cast<uint8_t>(c - u'0');
    }
  }
  return 0;
}

void CharacterGameInstance::SetSkin(uint8_t skin) {
  auto& self = self_;
  const uint8_t value = static_cast<uint8_t>(std::min<int>(skin, 6));
  const char16_t digit = static_cast<char16_t>(u'0' + value);
  AddBody(self_, std::u16string(u"0000200") + digit);
  AddHead(self_, std::u16string(u"0001200") + digit);
}

void CharacterGameInstance::AddEar(GameCharacter& g,
                                   const std::u16string& val) {
  g.ear = val;
  std::flat_set<std::u16string> hide_ear = {
      u"humanEar",
      u"ear",
      u"lefEar",
      u"highlefEar",
  };
  // 从 hide_part 中移除所有耳朵
  for (const auto& ear : hide_ear) {
    g.hide_part.erase(ear);
  }
  hide_ear.erase(val);
  g.hide_part.insert_range(hide_ear);
}

void CharacterGameInstance::AddCoat(GameCharacter& g,
                                    const std::u16string& val) {
  GameEquipItem g_equip;
  g_equip.id = val;
  g.coat = g_equip;
  AddAvatarCache(val, u"");
}

void CharacterGameInstance::AddCoatDeco(GameCharacter& g,
                                        const std::u16string& val) {
  GameDecoItem g_deco;
  g_deco.id = val;
  g.coat_deco = g_deco;
  AddAvatarCache(val, u"");
}

void CharacterGameInstance::AddCap(GameCharacter& g,
                                   const std::u16string& val) {
  GameEquipItem g_equip;
  g_equip.id = val;
  g.cap = g_equip;
  AddAvatarCache(val, u"");
}

void CharacterGameInstance::AddCapDeco(GameCharacter& g,
                                       const std::u16string& val) {
  GameDecoItem g_deco;
  g_deco.id = val;
  g.cap_deco = g_deco;
  AddAvatarCache(val, u"");
}

void CharacterGameInstance::AddPants(GameCharacter& g,
                                     const std::u16string& val) {
  GameEquipItem g_equip;
  g_equip.id = val;
  g.pant = g_equip;
  AddAvatarCache(val, u"");
}

void CharacterGameInstance::AddPantsDeco(GameCharacter& g,
                                         const std::u16string& val) {
  GameDecoItem g_deco;
  g_deco.id = val;
  g.pant_deco = g_deco;
  AddAvatarCache(val, u"");
}

void CharacterGameInstance::AddWeapon(GameCharacter& g,
                                      const std::u16string& val) {
  GameEquipItem g_equip;
  g_equip.id = val;
  g.weapon = g_equip;
  AddAvatarCache(val, u"");
  if (g.weapon_deco.has_value()) {
    CacheCashWeapon(g.weapon_deco->id, val);
  }
}

void CharacterGameInstance::AddWeaponDeco(GameCharacter& g,
                                          const std::u16string& val) {
  GameDecoItem g_deco;
  g_deco.id = val;
  g.weapon_deco = g_deco;
  if (g.weapon.has_value()) {
    CacheCashWeapon(val, g.weapon->id);
  }
}

void CharacterGameInstance::CacheCashWeapon(const std::u16string& skin_id,
                                            const std::u16string& weapon_id) {
  if (WzResource::character_ == nullptr || skin_id.empty() ||
      weapon_id.empty()) {
    return;
  }
  // maplegd AvatarPartData.weapon_types：点装武器按手上武器的类型取帧组，
  // 缺这个动作时再从链接类型的帧组取；只需要把这两个目录读进缓存。
  auto* node = WzResource::character_ == nullptr
                   ? nullptr
                   : WzResource::character_->find(u"Weapon/" + skin_id + u".img");
  if (node == nullptr || node->get_children() == nullptr) {
    return;
  }
  const auto& children = *node->get_children();
  const auto sub = weapon_id.substr(2, 2);
  if (children.contains(sub)) {
    AddAvatarCache(skin_id, sub);
  }
  if (auto* info = node->get_child(u"info"); info != nullptr) {
    if (auto* except = info->get_child(u"exceptLinkCashWeaponData");
        except != nullptr && except->type == wz::Type::Int &&
        static_cast<wz::Property<int32_t>*>(except)->get() != 0) {
      return;
    }
  }
  const int32_t linked = LoadCashWeaponLinkedType(sub);
  if (linked > 0) {
    auto linked_sub = std::to_string(linked);
    if (linked_sub.size() == 1) {
      linked_sub.insert(linked_sub.begin(), '0');
    }
    const std::u16string linked_u16{linked_sub.begin(), linked_sub.end()};
    if (children.contains(linked_u16)) {
      AddAvatarCache(skin_id, linked_u16);
    }
  }
}

std::u16string CharacterGameInstance::LoadCashWeaponSub(
    const std::u16string& skin_id, const std::u16string& weapon_id,
    const std::u16string& action) {
  if (WzResource::character_ == nullptr || skin_id.empty() ||
      weapon_id.empty()) {
    return {};
  }
  auto* node = WzResource::character_->find(u"Weapon/" + skin_id + u".img");
  if (node == nullptr || node->get_children() == nullptr) {
    return {};
  }
  const auto& children = *node->get_children();
  const auto has_action = [&](const std::u16string& sub) {
    const auto it = avatar_data_.find(skin_id + u"/" + sub);
    return it != avatar_data_.end() && it->second.data.contains(action);
  };
  // maplegd CashWeaponSkin.get_frames：先按手上武器的子类（"01472000" → "47"）
  // 取这个动作的帧；该子类没有这个动作时，才按 LinkCashWeaponData.img 链接
  // 到另一个子类再取这个动作。动作粒度，而不是整个目录二选一。
  const auto sub = weapon_id.substr(2, 2);
  if (children.contains(sub) && has_action(sub)) {
    return sub;
  }
  // 带 exceptLinkCashWeaponData 的点装不参与链接。
  if (auto* info = node->get_child(u"info"); info != nullptr) {
    if (auto* except = info->get_child(u"exceptLinkCashWeaponData");
        except != nullptr && except->type == wz::Type::Int &&
        static_cast<wz::Property<int32_t>*>(except)->get() != 0) {
      return {};
    }
  }
  const int32_t linked = LoadCashWeaponLinkedType(sub);
  if (linked > 0) {
    auto linked_sub = std::to_string(linked);
    if (linked_sub.size() == 1) {
      linked_sub.insert(linked_sub.begin(), '0');
    }
    const std::u16string linked_u16{linked_sub.begin(), linked_sub.end()};
    if (children.contains(linked_u16) && has_action(linked_u16)) {
      return linked_u16;
    }
  }
  return {};
}

std::u16string CharacterGameInstance::LoadCashWeaponFitSub(
    const std::u16string& skin_id, const std::u16string& weapon_id) {
  if (WzResource::character_ == nullptr || skin_id.empty() ||
      weapon_id.empty()) {
    return {};
  }
  auto* node = WzResource::character_->find(u"Weapon/" + skin_id + u".img");
  if (node == nullptr || node->get_children() == nullptr) {
    return {};
  }
  const auto& children = *node->get_children();
  const auto sub = weapon_id.substr(2, 2);
  if (children.contains(sub)) {
    return sub;
  }
  if (auto* info = node->get_child(u"info"); info != nullptr) {
    if (auto* except = info->get_child(u"exceptLinkCashWeaponData");
        except != nullptr && except->type == wz::Type::Int &&
        static_cast<wz::Property<int32_t>*>(except)->get() != 0) {
      return {};
    }
  }
  const int32_t linked = LoadCashWeaponLinkedType(sub);
  if (linked > 0) {
    auto linked_sub = std::to_string(linked);
    if (linked_sub.size() == 1) {
      linked_sub.insert(linked_sub.begin(), '0');
    }
    const std::u16string linked_u16{linked_sub.begin(), linked_sub.end()};
    if (children.contains(linked_u16)) {
      return linked_u16;
    }
  }
  return {};
}

void CharacterGameInstance::AddShield(GameCharacter& g,
                                      const std::u16string& val) {
  GameEquipItem g_equip;
  g_equip.id = val;
  g.shield = g_equip;
  AddAvatarCache(val, u"");
}

void CharacterGameInstance::AddShieldDeco(GameCharacter& g,
                                          const std::u16string& val) {
  GameDecoItem g_deco;
  g_deco.id = val;
  g.shield_deco = g_deco;
  AddAvatarCache(val, u"");
}

void CharacterGameInstance::AddCape(GameCharacter& g,
                                    const std::u16string& val) {
  GameEquipItem g_equip;
  g_equip.id = val;
  g.cape = g_equip;
  AddAvatarCache(val, u"");
}

void CharacterGameInstance::AddCapeDeco(GameCharacter& g,
                                        const std::u16string& val) {
  GameDecoItem g_deco;
  g_deco.id = val;
  g.cape_deco = g_deco;
  AddAvatarCache(val, u"");
}

std::optional<GameEquipItem>* CharacterGameInstance::AccessoryField(
    GameCharacter& g, const std::u16string& id) {
  switch (EquipGameInstance::LoadAccessoryPart(id)) {
    case EquipGameInstance::AccessoryPart::kFace:
      return &g.face_accessory;
    case EquipGameInstance::AccessoryPart::kEye:
      return &g.eye_accessory;
    default:
      return &g.accessory;
  }
}

std::optional<GameDecoItem>* CharacterGameInstance::AccessoryDecoField(
    GameCharacter& g, const std::u16string& id) {
  switch (EquipGameInstance::LoadAccessoryPart(id)) {
    case EquipGameInstance::AccessoryPart::kFace:
      return &g.face_accessory_deco;
    case EquipGameInstance::AccessoryPart::kEye:
      return &g.eye_accessory_deco;
    default:
      return &g.accessory_deco;
  }
}

void CharacterGameInstance::AddAccessory(GameCharacter& g,
                                         const std::u16string& val) {
  GameEquipItem g_equip;
  g_equip.id = val;
  *AccessoryField(g, val) = g_equip;
  AddAvatarCache(val, u"");
}

void CharacterGameInstance::AddAccessoryDeco(GameCharacter& g,
                                             const std::u16string& val) {
  GameDecoItem g_deco;
  g_deco.id = val;
  *AccessoryDecoField(g, val) = g_deco;
  AddAvatarCache(val, u"");
}

void CharacterGameInstance::AddGlove(GameCharacter& g,
                                     const std::u16string& val) {
  GameEquipItem g_equip;
  g_equip.id = val;
  g.glove = g_equip;
  AddAvatarCache(val, u"");
}

void CharacterGameInstance::AddGloveDeco(GameCharacter& g,
                                         const std::u16string& val) {
  GameDecoItem g_deco;
  g_deco.id = val;
  g.glove_deco = g_deco;
  AddAvatarCache(val, u"");
}

void CharacterGameInstance::AddLongcoat(GameCharacter& g,
                                        const std::u16string& val) {
  GameEquipItem g_equip;
  g_equip.id = val;
  g.longcoat = g_equip;
  AddAvatarCache(val, u"");
}

void CharacterGameInstance::AddLongcoatDeco(GameCharacter& g,
                                            const std::u16string& val) {
  GameDecoItem g_deco;
  g_deco.id = val;
  g.longcoat_deco = g_deco;
  AddAvatarCache(val, u"");
}

void CharacterGameInstance::AddShoes(GameCharacter& g,
                                     const std::u16string& val) {
  GameEquipItem g_equip;
  g_equip.id = val;
  g.shoes = g_equip;
  AddAvatarCache(val, u"");
}

void CharacterGameInstance::AddShoesDeco(GameCharacter& g,
                                         const std::u16string& val) {
  GameDecoItem g_deco;
  g_deco.id = val;
  g.shoes_deco = g_deco;
  AddAvatarCache(val, u"");
}

void CharacterGameInstance::AddHair(GameCharacter& g,
                                    const std::u16string& val) {
  g.hair = val;
  AddAvatarCache(val, u"");
}

namespace {

std::u16string StyleId(uint32_t value) {
  auto str = std::to_string(value);
  while (str.size() < 8) {
    str.insert(str.begin(), '0');
  }
  return std::u16string(str.begin(), str.end());
}

}  // namespace

std::u16string CharacterGameInstance::RandomStyle(const std::u16string& current,
                                                  bool hair) {
  if (current.empty()) {
    return u"";
  }
  const auto num = static_cast<uint32_t>(
      std::stoul(std::string(current.begin(), current.end())));
  // 发型：00030000 段（男）/ 00031000 段（女），间隔 10；
  // 脸型：00020000 段（男）/ 00021000 段（女），间隔 1。
  const uint32_t base = (num / 10000) * 10000;
  const uint32_t step = hair ? 10 : 1;
  const uint32_t count = hair ? 100 : 40;
  std::vector<std::u16string> candidates;
  for (uint32_t i = 0; i < count; ++i) {
    auto id = StyleId(base + i * step);
    if (id == current) {
      continue;
    }
    auto path = (hair ? std::u16string(u"Hair/") : std::u16string(u"Face/")) +
                id + u".img";
    if (WzResource::character_->find(path) != nullptr) {
      candidates.push_back(id);
    }
  }
  if (candidates.empty()) {
    return u"";
  }
  std::uniform_int_distribution<size_t> dist(0, candidates.size() - 1);
  return candidates[dist(RandomGameInstance::gen_)];
}

std::u16string CharacterGameInstance::LoadStyleName(const std::u16string& id,
                                                    bool hair) {
  // 名字在 String.wz（WzResource::string_）的
  // Eqp.img/ClassicWorld/<类别>/<id>/name， key 里的 id 去掉前导零（00030000 ->
  // 30000）。
  if (id.empty() || WzResource::string_ == nullptr) {
    return u"";
  }
  const auto num =
      static_cast<uint32_t>(std::stoul(std::string(id.begin(), id.end())));
  const auto digits = std::to_string(num);
  auto key =
      std::u16string(u"Eqp.img/ClassicWorld/") + (hair ? u"Hair/" : u"Face/");
  key += std::u16string(digits.begin(), digits.end());
  key += u"/name";
  auto* node = WzResource::LoadStringNode(key);
  if (node == nullptr || node->type != wz::Type::String) {
    return u"";
  }
  return static_cast<wz::Property<std::u16string>*>(node)->get();
}

void CharacterGameInstance::AddFace(GameCharacter& g,
                                    const std::u16string& val) {
  GameFace g_face;
  g_face.id = val;
  g.face = g_face;
  if (!face_data_.contains(val)) {
    auto character_node = WzResource::character_;
    auto face_node = character_node->find(u"Face/" + val + u".img");
    if (face_node == nullptr || face_node->get_children() == nullptr) {
      return;
    }
    for (auto [k, v] : *face_node->get_children()) {
      if (k == u"info" || v.empty() || v[0] == nullptr) {
        continue;
      }
      auto& f = face_data_[val];
      for (const auto& [bk, bv] : bone_data_) {
        for (const auto& cbd : bv) {
          if (!cbd.bone_pos.contains(u"brow")) {
            continue;
          }
          auto brow_pos = cbd.bone_pos.at(u"brow");
          std::vector<CharacterAvatar> vc;
          std::vector<uint32_t> vd;
          for (uint8_t frame = 0; frame < v[0]->children_count(); frame++) {
            auto format2 = std::to_string(frame);
            auto f_node = v[0]->get_child(format2);
            if (frame == 0 && v[0]->get_child(u"face")) {
              // default
              f_node = v[0]->get_child(u"face");
            } else if (f_node == nullptr) {
              break;
            } else {
              f_node = f_node->get_child(u"face");
            }
            if (f_node == nullptr) {
              break;
            }
            if (f_node->type == wz::Type::UOL) {
              f_node = ResolveAvatarUol(f_node);
            }
            if (f_node == nullptr || f_node->type != wz::Type::Canvas) {
              break;
            }
            auto* f_brow_node = f_node->find(u"map/brow");
            auto* f_origin_node = f_node->get_child(u"origin");
            // 个别脸型（如 Face/00020041 的 cheers）没有 map/brow，
            // 不能直接解引用空节点；跳过这一帧，避免预览翻页时闪退。
            if (f_brow_node == nullptr ||
                f_brow_node->type != wz::Type::Vector2D ||
                f_origin_node == nullptr ||
                f_origin_node->type != wz::Type::Vector2D) {
              break;
            }
            CharacterAvatar c;
            auto f_brow = static_cast<wz::Property<wz::WzVec2D>*>(
                              f_brow_node)
                              ->get();
            c.texture = WzResource::LoadTexture(f_node);
            // 直接写face
            c.z = u"face";
            auto ori = static_cast<wz::Property<wz::WzVec2D>*>(f_origin_node)
                           ->get();
            c.origin = {static_cast<float>(ori.x), static_cast<float>(ori.y)};
            c.pos = {brow_pos.x - f_brow.x, brow_pos.y - f_brow.y};
            vc.push_back(c);

            // delay
            uint32_t delay = 0;
            if (f_node->find(u"../delay")) {
              delay = static_cast<wz::Property<int>*>(f_node->find(u"../delay"))
                          ->get();
            }
            vd.push_back(delay);
          }
          f.delay[k] = vd;
          f.data[k].data[bk].push_back(vc);
          f.data[k].islot = u"Fc";
          f.data[k].vslot = {u"Fc"};  // face只占用Fc
        }
      }
    }
  }
}

// 脸饰（眼镜/眼罩等 islot=Af 的点装）是按表情存的单张 canvas，
// 需要像脸一样用 brow 锚点定位，渲染时叠在脸上面（z = accessoryFace）。
void CharacterGameInstance::LoadAccessoryFace(const std::u16string& val) {
  if (face_data_.contains(val)) {
    return;
  }
  auto* node = WzResource::character_->find(u"Accessory/" + val + u".img");
  if (node == nullptr) {
    return;
  }
  auto& f = face_data_[val];
  auto* children = node->get_children();
  if (children == nullptr) {
    return;
  }
  // 槽位从 WZ 读：Af 脸饰 / Ay 眼饰 / Ae 耳饰 / As …
  auto islot = std::u16string{};
  auto vslot = std::u16string{};
  if (auto* info = node->find(u"info")) {
    if (auto* in = info->find(u"islot")) {
      islot = static_cast<wz::Property<std::u16string>*>(in)->get();
    }
    if (auto* vn = info->find(u"vslot")) {
      vslot = static_cast<wz::Property<std::u16string>*>(vn)->get();
    }
  }
  const auto slot = SplitIslot(islot.empty() ? u"Af" : islot);
  for (const auto& [emo, nodes] : *children) {
    if (emo == u"info" || nodes.empty()) {
      continue;
    }
    // 表情节点有时包了一层（default/default 才是 canvas），往下找到 canvas。
    auto* canvas = nodes[0];
    for (int depth = 0;
         depth < 3 && canvas != nullptr && canvas->type != wz::Type::Canvas;
         ++depth) {
      if (canvas->type == wz::Type::UOL) {
        canvas = ResolveAvatarUol(canvas);
        continue;
      }
      auto* cc = canvas->get_children();
      canvas = (cc != nullptr && !cc->empty() && !cc->begin()->second.empty())
                   ? cc->begin()->second[0]
                   : nullptr;
    }
    if (canvas == nullptr || canvas->type != wz::Type::Canvas) {
      continue;
    }
    // 锚点骨骼也从 WZ 的 map 里读（brow / eye / ear / navel …），
    // 不再只认 brow：Censor 这类面罩用的就是别的锚点。
    auto* map_node = canvas->find(u"map");
    auto* origin = canvas->find(u"origin");
    auto* map_children =
        map_node == nullptr ? nullptr : map_node->get_children();
    if (map_children == nullptr || map_children->empty() || origin == nullptr) {
      continue;
    }
    auto ori = static_cast<wz::Property<wz::WzVec2D>*>(origin)->get();
    std::u16string z;
    if (auto* zn = canvas->find(u"z")) {
      z = static_cast<wz::Property<std::u16string>*>(zn)->get();
    }
    // 没有 z 就按槽位在 smap（z -> 槽位）里反查默认图层。
    if (z.empty() || std::ranges::find(zmap_, z) == zmap_.end()) {
      for (const auto& zz : zmap_) {
        auto it = smap_.find(zz);
        if (it != smap_.end() && it->second.contains(slot)) {
          z = zz;
          break;
        }
      }
      if (z.empty()) {
        z = u"accessoryFace";
      }
    }
    auto texture = WzResource::LoadTexture(canvas);
    for (const auto& [bk, bv] : bone_data_) {
      for (const auto& cbd : bv) {
        // 该帧上第一个存在的锚点骨骼。
        const std::u16string* anchor = nullptr;
        float anchor_x = 0.0f;
        float anchor_y = 0.0f;
        for (const auto& [part, part_nodes] : *map_children) {
          if (part_nodes.empty() || !cbd.bone_pos.contains(part)) {
            continue;
          }
          auto off =
              static_cast<wz::Property<wz::WzVec2D>*>(part_nodes[0])->get();
          anchor = &part;
          anchor_x = static_cast<float>(off.x);
          anchor_y = static_cast<float>(off.y);
          break;
        }
        if (anchor == nullptr) {
          continue;
        }
        auto bone_pos = cbd.bone_pos.at(*anchor);
        CharacterAvatar c;
        c.texture = texture;
        c.z = z;
        c.origin = {static_cast<float>(ori.x), static_cast<float>(ori.y)};
        c.pos = {bone_pos.x - anchor_x, bone_pos.y - anchor_y};
        std::vector<CharacterAvatar> vc;
        vc.push_back(c);
        f.data[emo].data[bk].push_back(vc);
      }
    }
    f.data[emo].islot = slot;
    f.data[emo].vslot = SplitVslot(vslot.empty() ? islot : vslot);
    if (f.data[emo].vslot.empty()) {
      f.data[emo].vslot = {slot};
    }
  }
}

void CharacterGameInstance::AddRing0Deco(GameCharacter& g,
                                         const std::u16string& val) {
  GameDecoItem g_deco;
  g_deco.id = val;
  g.ring0_deco = g_deco;
}

void CharacterGameInstance::AddRing1Deco(GameCharacter& g,
                                         const std::u16string& val) {
  GameDecoItem g_deco;
  g_deco.id = val;
  g.ring1_deco = g_deco;
}

void CharacterGameInstance::AddRing2Deco(GameCharacter& g,
                                         const std::u16string& val) {
  GameDecoItem g_deco;
  g_deco.id = val;
  g.ring2_deco = g_deco;
}

void CharacterGameInstance::AddRing3Deco(GameCharacter& g,
                                         const std::u16string& val) {
  GameDecoItem g_deco;
  g_deco.id = val;
  g.ring3_deco = g_deco;
}

void CharacterGameInstance::AddAvatarCache(const std::u16string& val,
                                           const std::u16string& sub) {
  std::u16string v = val;
  if (!sub.empty()) {
    v = val + u"/" + sub;
  }
  if (!avatar_data_.contains(v)) {
    CharacterAvatarRender& r = avatar_data_[v];
    auto character_node = WzResource::character_;
    auto type = EquipGameInstance::LoadEquipType(val);
    wz::Node* node;
    if (type == u"Body" || type == u"Head") {
      node = character_node->find(val + u".img");
    } else {
      node = character_node->find(type + u"/" + val + u".img");
    }
    // 商城里有些商品在 Character.wz 里没有资源，或者武器点装没有当前武器
    // 类型的子目录（例如只有 30/40 没有 45），这里必须判空，否则会崩。
    auto* info_islot = node == nullptr ? nullptr : node->find(u"info/islot");
    auto* info_vslot = node == nullptr ? nullptr : node->find(u"info/vslot");
    if (node == nullptr || info_islot == nullptr || info_vslot == nullptr) {
      avatar_data_.erase(v);
      return;
    }
    r.islot = SplitIslot(
        static_cast<wz::Property<std::u16string>*>(info_islot)->get());
    r.vslot = SplitVslot(
        static_cast<wz::Property<std::u16string>*>(info_vslot)->get());
    if (!sub.empty()) {
      node = node->get_child(sub);
      if (node == nullptr) {
        avatar_data_.erase(v);
        return;
      }
    }
    auto* node_children = node->get_children();
    if (node_children == nullptr) {
      avatar_data_.erase(v);
      return;
    }
    auto child = *node_children;
    child.erase(u"info");
    if (type == u"Hair" || type == u"Cap" || type == u"Head") {
      // 个别造型缺 jump（或 jump 为空）；不能直接 at(0)，否则会抛异常闪退。
      wz::Node* jump_frame = nullptr;
      if (auto it = child.find(u"jump");
          it != child.end() && !it->second.empty()) {
        jump_frame = it->second[0];
      }
      if (jump_frame != nullptr) {
        child[u"dead"] = {jump_frame};
      }
    }
    for (auto [k, v] : child) {
      if (!bone_data_.contains(k)) {
        continue;
      }
      if (v.empty() || v[0] == nullptr) {
        continue;
      }
      auto size = bone_data_[k].size();
      r.data[k].resize(size);
      for (uint8_t frame = 0; frame < size; frame++) {
        auto format2 = std::to_string(frame);
        auto frame_node = v[0]->get_child(format2);
        if (frame_node == nullptr) {
          continue;
        }
        auto* frame_children = frame_node->get_children();
        if (frame_children == nullptr) {
          continue;
        }
        for (auto [bk, bv] : *frame_children) {
          if (bv.empty() || bv[0] == nullptr) {
            continue;
          }
          auto part_node = bv[0];
          if (part_node->type == wz::Type::UOL) {
            part_node = ResolveAvatarUol(part_node);
          }
          if (part_node == nullptr) {
            continue;
          }
          // 有些点装的帧里 canvas 缺 z/origin/map，或者 map 里的骨骼名
          // 在身体数据里不存在；这些都要跳过，不能直接解引用/at。
          auto* z_node = part_node->get_child(u"z");
          auto* ori_node = part_node->get_child(u"origin");
          auto* map_node = part_node->get_child(u"map");
          auto* map_children =
              map_node == nullptr ? nullptr : map_node->get_children();
          if (part_node->type != wz::Type::Canvas || z_node == nullptr ||
              ori_node == nullptr || map_children == nullptr ||
              map_children->empty()) {
            continue;
          }
          auto part_name = map_children->begin()->first;
          if (map_children->begin()->second.empty() ||
              !bone_data_[k][frame].bone_pos.contains(part_name)) {
            continue;
          }
          CharacterAvatar c;
          c.texture = WzResource::LoadTexture(part_node);
          c.z = static_cast<wz::Property<std::u16string>*>(z_node)->get();
          auto ori = static_cast<wz::Property<wz::WzVec2D>*>(ori_node)->get();
          c.origin = {static_cast<float>(ori.x), static_cast<float>(ori.y)};
          auto part_val = map_children->begin()->second[0];
          auto part_val_pos =
              static_cast<wz::Property<wz::WzVec2D>*>(part_val)->get();
          auto parent_pos = bone_data_[k][frame].bone_pos.at(part_name);
          c.pos = {parent_pos.x - part_val_pos.x,
                   parent_pos.y - part_val_pos.y};
          c.name = bk;
          r.data[k][frame].push_back(c);
        }
      }
    }
  }
}

}  // namespace sdlms
