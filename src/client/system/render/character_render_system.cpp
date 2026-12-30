#include "src/client/system/render/character_render_system.h"
#include "src/client/system/ui/user_list_ui_system.h"
#include "src/server/server_main.h"
#include "src/server/server_instance/server_heartbeat_instance.h"
#include "src/client/game_instance/party_game_instance.h"

#include "src/client/game_instance/afterimage_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/render/chatballoon_render_system.h"
#include "src/client/system/render/effect_render_system.h"
#include "src/client/system/ui/craft_ui_system.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/wz/wz_resource.h"
#include "src/common/wz/wz_value.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <SDL3/SDL_surface.h>
#include <wz/Property.h>
#include <wz/Wz.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <flat_map>
#include <flat_set>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>


namespace sdlms {

namespace {

// ---- 穿戴道具自带的特效（Effect/ItemEff.img/<id>） -------------------------
// 客户端按角色当前动作选一个状态；状态的 "pos" 为 1 时挂在头部 brow 锚点，
// 否则挂在角色脚下；"z" 为负画在人物身后，为正画在人物前面。
// Effects Settings 的开关位：帽子 bit4、披风 bit3、武器普通 bit0。

bool IsBackViewAction(const std::u16string& action) {
  return action == u"ladder" || action == u"rope" || action == u"ladder2" ||
         action == u"rope2";
}

wz::Node* ItemEffectRoot(const std::u16string& id) {
  static std::flat_map<std::u16string, wz::Node*> cache;
  if (auto it = cache.find(id); it != cache.end()) {
    return it->second;
  }
  // 道具 id 是 8 位（"01107010"），ItemEff.img 的键是去掉前导零的
  // 7 位（"1107010"）。
  std::u16string key = id;
  const auto first = key.find_first_not_of(u'0');
  if (first != std::u16string::npos) {
    key = key.substr(first);
  }
  // 先解析 ItemEff.img 整张图，再按道具 id 取子节点。ItemEff 里只有极少数
  // 装备有 effect（例如 1107010/1107063 披风、1032024 耳环），绝大多数装备
  //（包括默认鞋子 01072000）都没有。直接 find 完整路径会让 wz::Files::find
  // 对每个不存在的 id 打 "missing ..." 日志（Debug 下还会 assert），这里改为
  // 在已解析的节点上 get_child，看不到时安静地返回 nullptr。
  static bool item_eff_loaded = false;
  static wz::Node* item_eff = nullptr;
  if (!item_eff_loaded) {
    item_eff_loaded = true;
    if (WzResource::effect_ != nullptr) {
      item_eff = WzResource::effect_->find(u"ItemEff.img");
    }
  }
  wz::Node* node = nullptr;
  if (item_eff != nullptr) {
    if (auto* item = item_eff->get_child(key); item != nullptr) {
      node = item->get_child(u"effect");
    }
  }
  cache[id] = node;
  return node;
}

wz::Node* ItemEffectState(wz::Node* effect, const std::u16string& action) {
  if (effect == nullptr) {
    return nullptr;
  }
  if (auto* node = effect->get_child(action); node != nullptr) {
    return node;
  }
  if (IsBackViewAction(action)) {
    if (auto* node = effect->get_child(u"backDefault"); node != nullptr) {
      return node;
    }
  }
  return effect->get_child(u"default");
}

int EffectInt(wz::Node* node, const char16_t* key, int fallback) {
  auto* child = node == nullptr ? nullptr : node->get_child(key);
  if (child == nullptr || child->type != wz::Type::Int) {
    return fallback;
  }
  return static_cast<wz::Property<int>*>(child)->get();
}

// 状态里 "0".."N" 帧的 delay（毫秒），按状态节点缓存。
const std::vector<int>& ItemEffectDelays(wz::Node* state) {
  static std::flat_map<wz::Node*, std::vector<int>> cache;
  if (auto it = cache.find(state); it != cache.end()) {
    return it->second;
  }
  std::vector<int> delays;
  for (int i = 0;; ++i) {
    auto* frame = state->get_child(std::to_string(i));
    if (frame == nullptr) {
      break;
    }
    delays.push_back(std::max(1, EffectInt(frame, u"delay", 100)));
  }
  return cache[state] = delays;
}

void DrawItemEffect(GameCharacter& g, const std::u16string& id, int gate,
                    const std::u16string& action, uint32_t action_index,
                    bool front) {
  if (id.empty()) {
    return;
  }
  auto* root = ItemEffectRoot(id);
  // maplegd ItemEffects.IGNORE_OPTION：效果节点带 ignoreEffectOption 时无视
  // Effects Settings 的开关。本数据集的三个道具都没有这个字段，只是照规则留的例外。
  if (gate >= 0 && (g.effect_options & (1 << gate)) == 0 &&
      EffectInt(root, u"ignoreEffectOption", 0) == 0) {
    return;
  }
  auto* state = ItemEffectState(root, action);
  if (state == nullptr) {
    return;
  }
  const int z = EffectInt(state, u"z", 0);
  if (front ? z < 0 : z >= 0) {
    return;
  }
  const auto& delays = ItemEffectDelays(state);
  if (delays.empty()) {
    return;
  }
  int total = 0;
  for (int delay : delays) {
    total += delay;
  }
  int t = static_cast<int>(Window::dt_now_ % static_cast<uint64_t>(total));
  int frame = 0;
  for (int delay : delays) {
    if (t < delay) {
      break;
    }
    t -= delay;
    ++frame;
  }
  auto* canvas = state->get_child(std::to_string(frame));
  auto* texture = canvas == nullptr ? nullptr : WzResource::LoadTexture(canvas);
  if (texture == nullptr) {
    return;
  }
  const auto origin = WzResource::LoadFpoint(canvas->get_child(u"origin"));
  const float scale = g.scale;
  SDL_FPoint anchor{g.pos.x, g.pos.y};
  if (EffectInt(state, u"pos", 0) == 1) {
    // 挂在头部 brow 点（没有则用脸部画布的偏移兜底）。
    if (auto brow = CharacterGameInstance::LoadFaceOrigin(g);
        brow.has_value()) {
      anchor.x += brow->x * scale;
      anchor.y += brow->y * scale;
    }
  }
  SDL_FRect rect{
      anchor.x - origin.x * scale,
      anchor.y - origin.y * scale,
      static_cast<float>(texture->w) * scale,
      static_cast<float>(texture->h) * scale,
  };
  if (g.flip == 1) {
    rect.x = g.pos.x - (rect.x - g.pos.x) - rect.w;
  }
  auto& camera = CameraGameInstance::camera_;
  const SDL_FRect screen{rect.x, rect.y, rect.w, rect.h};
  const SDL_FRect view{camera.x, camera.y, camera.w, camera.h};
  if (!SDL_HasRectIntersectionFloat(&screen, &view)) {
    return;
  }
  rect.x -= camera.x;
  rect.y -= camera.y;
  SDL_SetTextureColorMod(texture, 255, 255, 255);
  SDL_SetTextureAlphaMod(texture, 255);
  Window::RenderRotated(texture, nullptr, &rect, 0, nullptr,
                        static_cast<SDL_FlipMode>(g.flip));
}

// ---- 现金效果道具（501xxxx）自身的环绕特效（Item/Cash/0501.img/<id>/effect）
// 画在人物身后（z=-1），挂在头顶：以站立第一帧的 brow 为基准跟随头部移动，
// 右向时整体水平镜像（素材是朝左画的）；变身/骑乘时不画。

// Item/Cash/0501.img 整张图只解析一次，之后按道具 id 用 get_child 取子节点。
// 直接 find 完整路径会让 wz::Files::find 对每个缺失节点打 "missing ..." 日志
// （Debug 下还会 assert）；例如 05010005 只有 spectrum 参数、没有 effect/default。
wz::Node* CashEffectItemRoot() {
  static bool loaded = false;
  static wz::Node* root = nullptr;
  if (!loaded) {
    loaded = true;
    if (WzResource::item_ != nullptr) {
      root = WzResource::item_->find(u"Cash/0501.img");
    }
  }
  return root;
}

wz::Node* CashEffectItemNode(uint32_t item_id) {
  auto* root = CashEffectItemRoot();
  if (root == nullptr || item_id == 0) {
    return nullptr;
  }
  auto text = std::format("{:08d}", item_id);
  return root->get_child(std::u16string{text.begin(), text.end()});
}

// Item/Cash/0501.img/<id>/effect（spectrum 残影的参数节点）。
wz::Node* EffectItemEffectRoot(uint32_t item_id) {
  static std::flat_map<uint32_t, wz::Node*> cache;
  if (auto it = cache.find(item_id); it != cache.end()) {
    return it->second;
  }
  wz::Node* node = nullptr;
  if (auto* item = CashEffectItemNode(item_id); item != nullptr) {
    node = item->get_child(u"effect");
  }
  cache[item_id] = node;
  return node;
}

wz::Node* EffectItemRoot(uint32_t item_id) {
  static std::flat_map<uint32_t, wz::Node*> cache;
  if (auto it = cache.find(item_id); it != cache.end()) {
    return it->second;
  }
  wz::Node* node = nullptr;
  if (auto* item = CashEffectItemNode(item_id); item != nullptr) {
    if (auto* effect = item->get_child(u"effect"); effect != nullptr) {
      node = effect->get_child(u"default");
    }
  }
  cache[item_id] = node;
  return node;
}

// ---- 残影效果道具（Item/Cash/0501.img/<id>/effect/spectrum）
// 095 CUser::SetActiveEffectItem：effect 下的 spectrum 非 0 时注册
// CAnimationDisplayer::MOTIONBLURINFO；delay（默认 1000ms）、interval（默认
// 100ms）、alpha（默认 128）是采样参数。MOTIONBLURINFO::Update 每隔 interval
// 复制一份角色当前五层（underCharacter/underFace/face/overCharacter/overlay）
// 的当前画布，固定在采样位置，初始 alpha = min(源层 alpha, alpha)，delay 内
// 线性淡出到 0 后移除。这里和 maplegd 的残影一样用角色快照重画：冻结采样时
// 的装备、动作、帧和位置，再按同一条 alpha 曲线淡出。

struct EffectItemSpectrumInfo {
  bool enabled = false;
  int delay = 1000;
  int interval = 100;
  int alpha = 128;
};

struct EffectItemSpectrumGhost {
  GameCharacter character;
  uint64_t born_ms = 0;
  int delay = 1;
  uint8_t initial_alpha = 0;
};

struct EffectItemSpectrumState {
  // 正在采样的道具（0 = 没有采样）；已经产生的残影仍各自淡出。
  uint32_t item_id = 0;
  uint64_t next_ms = 0;
  uint32_t map_id = 0;
  uint64_t character_id = 0;
  std::vector<EffectItemSpectrumGhost> ghosts;
};

// 地图里每个角色各自一份（key = 角色 id）；残影是角色自己的快照。
std::flat_map<uint64_t, EffectItemSpectrumState> g_effect_item_spectrum;
// 上次采样时的地图：换地图时 095 会重建 CUser 图层，旧残影全部丢弃。
uint32_t g_effect_item_spectrum_map = 0;
EffectItemSpectrumState g_effect_item_spectrum_preview;

EffectItemSpectrumInfo EffectItemSpectrum(uint32_t item_id) {
  static std::flat_map<uint32_t, EffectItemSpectrumInfo> cache;
  if (auto it = cache.find(item_id); it != cache.end()) {
    return it->second;
  }
  EffectItemSpectrumInfo info;
  auto* effect = item_id == 0 ? nullptr : EffectItemEffectRoot(item_id);
  if (effect != nullptr) {
    info.enabled = WzGetInt(effect->find(u"spectrum"), 0) != 0;
    if (info.enabled) {
      info.delay = std::max(1, WzGetInt(effect->find(u"delay"), 1000));
      info.interval = std::max(1, WzGetInt(effect->find(u"interval"), 100));
      info.alpha =
          std::clamp(WzGetInt(effect->find(u"alpha"), 128), 0, 255);
    }
  }
  cache[item_id] = info;
  return info;
}

// 站立第一帧的 brow 点（头顶基准）；角色/脸变了就重算。
std::optional<SDL_FPoint> StandBrow(const GameCharacter& g) {
  static std::optional<SDL_FPoint> brow;
  static std::u16string face_id;
  if (brow.has_value() && face_id == g.face.id) {
    return brow;
  }
  GameCharacter stand = g;
  stand.action = u"stand1";
  stand.action_index = 0;
  stand.flip = 0;
  brow = CharacterGameInstance::LoadFaceOrigin(stand);
  face_id = g.face.id;
  return brow;
}

void DrawEffectItemLayer(GameCharacter& g, uint32_t item_id) {
  if (item_id == 0) {
    return;
  }
  auto* state = EffectItemRoot(item_id);
  if (state == nullptr) {
    return;
  }
  const auto& delays = ItemEffectDelays(state);
  if (delays.empty()) {
    return;
  }
  int total = 0;
  for (int delay : delays) {
    total += delay;
  }
  int t = static_cast<int>(Window::dt_now_ % static_cast<uint64_t>(total));
  int frame = 0;
  for (int delay : delays) {
    if (t < delay) {
      break;
    }
    t -= delay;
    ++frame;
  }
  auto* canvas = state->get_child(std::to_string(frame));
  auto* texture = canvas == nullptr ? nullptr : WzResource::LoadTexture(canvas);
  if (texture == nullptr) {
    return;
  }
  const auto origin = WzResource::LoadFpoint(canvas->get_child(u"origin"));
  const float scale = g.scale;
  // 站立时脚底 + (4,-53)；随后跟随头部 brow 的位移。
  SDL_FPoint base{g.pos.x + 4.0f * scale, g.pos.y - 53.0f * scale};
  // g.flip == 1 才是朝右（角色素材本身朝左画，朝右时才镜像）。
  // 之前这里写成了 != 1：朝左时把 brow 的横向位移也取反了，
  // 挥剑这类头部横向偏移大的动作里，特效会被甩到角色另一侧。
  const bool mirrored = g.flip == 1;
  if (auto brow = CharacterGameInstance::LoadFaceOrigin(g); brow.has_value()) {
    if (auto stand = StandBrow(g); stand.has_value()) {
      float dx = (brow->x - stand->x) * scale;
      const float dy = (brow->y - stand->y) * scale;
      if (mirrored) {
        dx = -dx;
      }
      base.x += dx;
      base.y += dy;
    }
  }
  SDL_FRect rect{
      base.x - origin.x * scale,
      base.y - origin.y * scale,
      static_cast<float>(texture->w) * scale,
      static_cast<float>(texture->h) * scale,
  };
  if (mirrored) {
    // 以 base 点为中心水平镜像（Godot 的 scale.x = -1）。
    rect.x = base.x - (rect.x - base.x) - rect.w;
  }
  auto& camera = CameraGameInstance::camera_;
  const SDL_FRect screen{rect.x, rect.y, rect.w, rect.h};
  const SDL_FRect view{camera.x, camera.y, camera.w, camera.h};
  if (!SDL_HasRectIntersectionFloat(&screen, &view)) {
    return;
  }
  rect.x -= camera.x;
  rect.y -= camera.y;
  SDL_SetTextureColorMod(texture, 255, 255, 255);
  SDL_SetTextureAlphaMod(texture, 255);
  Window::RenderRotated(texture, nullptr, &rect, 0, nullptr,
                        mirrored ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE);
}

// 画角色身上"已启用"的效果道具（自己的与远端角色都画，来自同步的
// Character.effect_item_id）；变身 / 骑乘时不画。商城试穿走
// RenderEffectItemPreview（那件道具还没启用）。
void DrawEffectItemLayer(GameCharacter& g) {
  if (!g.morph.empty() || !g.mount_item.empty()) {
    return;
  }
  DrawEffectItemLayer(g, g.effect_item_id);
}

void DrawWornItemEffects(GameCharacter& g, const std::u16string& action,
                         uint32_t action_index, bool front,
                         bool cash_weapon_worn) {
  auto draw = [&](const std::optional<GameEquipItem>& equip,
                  const std::optional<GameDecoItem>& deco, int gate) {
    if (equip.has_value()) {
      DrawItemEffect(g, equip->id, gate, action, action_index, front);
    }
    if (deco.has_value()) {
      DrawItemEffect(g, deco->id, gate, action, action_index, front);
    }
  };
  draw(g.cap, g.cap_deco, 4);
  draw(g.cape, g.cape_deco, 3);
  // 穿着点装武器时（含没有可画帧的透明点装）用点装的 id；没有点装才用
  // 普通武器的 id。
  if (cash_weapon_worn && g.weapon_deco.has_value()) {
    DrawItemEffect(g, g.weapon_deco->id, 0, action, action_index, front);
  } else if (g.weapon.has_value()) {
    DrawItemEffect(g, g.weapon->id, 0, action, action_index, front);
  }
  draw(g.coat, g.coat_deco, -1);
  draw(g.longcoat, g.longcoat_deco, -1);
  draw(g.pant, g.pant_deco, -1);
  draw(g.shoes, g.shoes_deco, -1);
  draw(g.glove, g.glove_deco, -1);
  draw(g.shield, g.shield_deco, -1);
  draw(g.accessory, g.accessory_deco, -1);
  draw(g.face_accessory, g.face_accessory_deco, -1);
  draw(g.eye_accessory, g.eye_accessory_deco, -1);
}

}  // namespace

void CharacterRenderSystem::RenderEffectItemPreview(GameCharacter& g_character,
                                                    uint32_t item_id) {
  if (item_id == 0) {
    g_effect_item_spectrum_preview = EffectItemSpectrumState{};
    return;
  }
  const EffectItemSpectrumInfo info = EffectItemSpectrum(item_id);
  if (info.enabled) {
    UpdateEffectItemSpectrumState(g_character, true, item_id);
    RenderEffectItemSpectrumGhosts(true);
    return;
  }
  g_effect_item_spectrum_preview = EffectItemSpectrumState{};
  DrawEffectItemLayer(g_character, item_id);
}

bool CharacterRenderSystem::RenderCharacter(GameCharacter& g_character) {
  return RenderCharacterBody(g_character, true);
}

bool CharacterRenderSystem::RenderCharacterBody(GameCharacter& g_character,
                                                bool extras) {
  std::flat_multimap<std::u16string, const CharacterAvatar*> renders;
  std::flat_map<std::u16string, const CharacterAvatarRender*> render_parts;
  auto& camera = CameraGameInstance::camera_;
  const auto& avatar_data = CharacterGameInstance::avatar_data_;

  // 把某个部位加进渲染表：avatar 缓存里没有就跳过（避免 .at 抛异常）。
  auto add_part = [&render_parts, &avatar_data](const std::u16string& id,
                                                const char16_t* slot = nullptr) {
    if (id.empty()) {
      return false;
    }
    auto it = avatar_data.find(id);
    if (it == avatar_data.end() || it->second.data.empty()) {
      return false;
    }
    // 有些装备的 islot 是组合值（如武器 WpSi、长袍 MaPn），要显式指定槽位，
    // 否则 SplitIslot 可能落到错误的分组上（武器会被盾牌挤掉）。
    render_parts.emplace(slot ? std::u16string(slot) : it->second.islot,
                         &it->second);
    return true;
  };

  add_part(g_character.head);
  add_part(g_character.body);
  add_part(g_character.hair);

  // 长袍会同时覆盖上衣和裤子；没有长袍才画上衣/裤子（点装优先）。
  // 点装存在就算穿着——即使没有任何可画帧（透明点装）也要盖住普通装备。
  // 上衣 / 裤子都空着时按性别补默认内衣（maplegd Avatar.implicit_parts）：
  // 男 01040000 Blue Striped Undershirt / 01060000 Blue-Striped Boxers，
  // 女 01041000 Pink Tank Top / 01061000 Pink Cotton Boxers。
  const bool female = g_character.gender == 1;
  bool longcoat = false;
  if (g_character.longcoat_deco.has_value()) {
    longcoat = true;
    add_part(g_character.longcoat_deco->id, u"Ma");
  } else if (g_character.longcoat.has_value()) {
    longcoat = add_part(g_character.longcoat->id, u"Ma");
  }
  if (!longcoat) {
    bool coat = false;
    if (g_character.coat_deco.has_value()) {
      coat = true;
      add_part(g_character.coat_deco->id);
    } else {
      if (g_character.coat.has_value()) {
        coat = add_part(g_character.coat->id);
      }
      if (!coat) {
        add_part(female ? u"01041000" : u"01040000");
      }
    }
    bool pant = false;
    if (g_character.pant_deco.has_value()) {
      pant = true;
      add_part(g_character.pant_deco->id);
    } else {
      if (g_character.pant.has_value()) {
        pant = add_part(g_character.pant->id);
      }
      if (!pant) {
        add_part(female ? u"01061000" : u"01060000");
      }
    }
  }

  // 帽子 / 披风 / 手套 / 鞋 / 盾牌 / 饰品：点装优先，其次普通装备。
  // 有点装就不再画普通装备：透明点装没有可画帧，但不能因此回退去画
  // 被盖住的普通装备。
  auto add_slot = [&add_part](const std::optional<GameDecoItem>& deco,
                              const std::optional<GameEquipItem>& equip) {
    if (deco.has_value()) {
      add_part(deco->id);
      return;
    }
    if (equip.has_value()) {
      add_part(equip->id);
    }
  };

  add_slot(g_character.cap_deco, g_character.cap);
  add_slot(g_character.cape_deco, g_character.cape);
  add_slot(g_character.glove_deco, g_character.glove);
  add_slot(g_character.shoes_deco, g_character.shoes);
  add_slot(g_character.shield_deco, g_character.shield);
  add_slot(g_character.ring0_deco, g_character.ring0);
  add_slot(g_character.ring1_deco, g_character.ring1);
  add_slot(g_character.ring2_deco, g_character.ring2);
  add_slot(g_character.ring3_deco, g_character.ring3);

  std::u16string action = g_character.action;
  auto action_index = g_character.action_index;
  if (CharacterGameInstance::extern_action_.contains(action)) {
    action = CharacterGameInstance::extern_action_[action][action_index].action;
    action_index =
        CharacterGameInstance::extern_action_[g_character.action][action_index]
            .frame;
  }

  // maplegd Avatar._frame_of / CashWeaponSkin：点装武器按手上武器的类型
  // 画在 Wp 槽，某个动作在精确子类里没有帧时改用链接子类的同名动作。
  // 点装当前动作取不到帧（类型不匹配，或没有这个动作）时回退普通武器。
  const std::u16string weapon_id =
      g_character.weapon.has_value() ? g_character.weapon->id : std::u16string{};
  bool cash_weapon_shown = false;
  if (!weapon_id.empty()) {
    if (g_character.weapon_deco.has_value()) {
      const std::u16string sub = CharacterGameInstance::LoadCashWeaponSub(
          g_character.weapon_deco->id, weapon_id, action);
      if (!sub.empty()) {
        cash_weapon_shown =
            add_part(g_character.weapon_deco->id + u"/" + sub, u"Wp");
      }
      // 点装武器存在时普通武器永远不画（maplegd：拿不到帧 = 这个动作不画
      // 武器）；透明武器（没有子目录/帧）也靠这一点把普通武器盖掉。
    } else {
      add_part(weapon_id, u"Wp");
    }
  } else {
    // maplegd Avatar.BAREHANDS：空手时画伪武器 01392000（islot Wp、
    // info/hide 1、攻击类型 39），空手这才有手部贴图和空手攻击动作。
    add_part(u"1392000", u"Wp");
  }

  // 个别脸型某个表情缺 map/brow（加载时已跳过该帧），这里按数据是否存在
  // 安全取脸，避免换脸型后预览某页时 at()/越界闪退。
  // 注意脸的数据要活到函数末尾：render_parts 只存指针。
  std::optional<CharacterAvatarRender> face_part;
  auto face_it = CharacterGameInstance::face_data_.find(g_character.face.id);
  auto bone_it = CharacterGameInstance::bone_data_.find(action);
  if (face_it != CharacterGameInstance::face_data_.end() &&
      bone_it != CharacterGameInstance::bone_data_.end() &&
      action_index < bone_it->second.size() &&
      bone_it->second[action_index].face) {
    auto expression_it =
        face_it->second.data.find(g_character.face.action);
    if (expression_it != face_it->second.data.end()) {
      auto frame_it = expression_it->second.data.find(action);
      if (frame_it != expression_it->second.data.end() &&
          action_index < frame_it->second.size() &&
          g_character.face.index < frame_it->second[action_index].size()) {
        face_part = expression_it->second;
        face_part->data.at(action)[action_index] = {
            frame_it->second[action_index][g_character.face.index],
        };
        render_parts.emplace(face_part->islot, &*face_part);
      }
    }
  }

  // 饰品（Af 脸饰 / Ay 眼饰 / Ae 耳饰 …）的数据由 LoadAccessoryFace 解析，
  // 这里按当前表情取出来放进 render_parts，和脸一样交给 zmap 顺序渲染。
  // 脸饰、眼饰、耳饰各占一个存储槽，可以同时戴（095 的三个饰品槽）。
  const std::array<const std::optional<GameDecoItem>*, 3> acc_decos = {
      &g_character.face_accessory_deco, &g_character.eye_accessory_deco,
      &g_character.accessory_deco};
  const std::array<const std::optional<GameEquipItem>*, 3> acc_equips = {
      &g_character.face_accessory, &g_character.eye_accessory,
      &g_character.accessory};
  std::array<std::optional<CharacterAvatarRender>, 3> accessory_parts;
  for (size_t i = 0; i < accessory_parts.size(); ++i) {
    std::u16string acc_id;
    if (acc_decos[i]->has_value()) {
      acc_id = acc_decos[i]->value().id;
    } else if (acc_equips[i]->has_value()) {
      acc_id = acc_equips[i]->value().id;
    }
    if (acc_id.empty() ||
        !CharacterGameInstance::bone_data_.at(action)[action_index].face) {
      continue;
    }
    CharacterGameInstance::LoadAccessoryFace(acc_id);
    auto fit = CharacterGameInstance::face_data_.find(acc_id);
    if (fit == CharacterGameInstance::face_data_.end()) {
      continue;
    }
    auto& emotions = fit->second.data;
    // 有些脸饰没有 blink / 其它表情帧，用 default 顶上，
    // 否则人物眨眼的那几帧脸饰会突然消失。
    std::u16string acc_emotion = g_character.face.action;
    if (!emotions.contains(acc_emotion)) {
      acc_emotion = u"default";
    }
    if (!emotions.contains(acc_emotion)) {
      continue;
    }
    const auto& acc = emotions.at(acc_emotion);
    if (!acc.data.contains(action) ||
        action_index >= acc.data.at(action).size()) {
      continue;
    }
    accessory_parts[i] = acc;
    render_parts.emplace(accessory_parts[i]->islot, &*accessory_parts[i]);
  }

  // maplegd EffectOptions：点装武器的 effect* 部件按 Default Effects（bit0，
  // 普通动作）/ Jump Effects（bit1，jump 动作）开关决定是否绘制。
  const bool cash_weapon_effects_visible =
      (g_character.effect_options & (1 << (action == u"jump" ? 1 : 0))) != 0;
  std::flat_set<std::u16string> smaps_cover;
  for (const auto& index : CharacterGameInstance::zmap2_) {
    if (render_parts.contains(index)) {
      auto r = render_parts.at(index);
      if (!r->data.contains(action)) {
        continue;
      }
      const auto& pts = r->data.at(action)[action_index];
      const bool cash_weapon_part = index == u"Wp" && cash_weapon_shown;
      std::flat_set<std::u16string> smaps_inter;
      for (const auto& pt : pts) {
        if (cash_weapon_part && pt.name.starts_with(u"effect") &&
            !cash_weapon_effects_visible) {
          continue;
        }
        // 获取默认的smap
        // 有些点装的 z 不在遮挡表里（例如 pantsOverShoesBelowMailChest），
        // 查不到就把这件直接排进渲染队列，不能 at() 抛异常。
        auto smap_it = CharacterGameInstance::smap_.find(pt.z);
        if (smap_it == CharacterGameInstance::smap_.end()) {
          if (!g_character.hide_part.contains(pt.name)) {
            renders.emplace(pt.z, &pt);
          }
          continue;
        }
        const auto& smaps = smap_it->second;
        // 求交集
        std::flat_set<std::u16string> smaps_inter2;
        std::ranges::set_intersection(
            smaps, r->vslot, std::inserter(smaps_inter2, smaps_inter2.begin()));
        //  判断是否被占据
        bool part_cover = false;
        for (const auto& cover : smaps_cover) {
          if (smaps_inter2.contains(cover)) {
            part_cover = true;
            break;
          }
        }
        if (!part_cover) {
          // 如果装备部分没有遮挡,占据cover栏
          smaps_inter.insert_range(smaps_inter2);
          // 放入渲染队列里面
          if (!g_character.hide_part.contains(pt.name)) {
            renders.emplace(pt.z, &pt);
          }
        }
      }
      smaps_cover.insert_range(smaps_inter);
    }
  }

  if (extras) {
    // 现金效果道具的环绕特效在最底层（人物身后）。
    DrawEffectItemLayer(g_character);
    // 穿戴道具自带的特效：z<0 的先画（人物身后），z>=0 的在人物之后画。
    DrawWornItemEffects(g_character, action, action_index, false,
                        g_character.weapon_deco.has_value());
  }

  for (const auto& index : CharacterGameInstance::zmap_) {
    if (renders.contains(index)) {
      auto [first, last] = renders.equal_range(index);
      for (auto it = first; it != last; ++it) {
        const CharacterAvatar* avatar = it->second;
        // 处理 avatar
        auto texture = avatar->texture;
        auto origin = avatar->origin;

        // 获取缩放倍数
        float scale = g_character.scale;

        // 应用缩放 - 只有尺寸和相对偏移乘以 scale，位置不变
        SDL_FRect pos_rect = {
            .x = g_character.pos.x + avatar->pos.x * scale - origin.x * scale,
            .y = g_character.pos.y + avatar->pos.y * scale - origin.y * scale,
            .w = static_cast<float>(texture->w * scale),
            .h = static_cast<float>(texture->h * scale),
        };

        // 翻转处理
        if (g_character.flip == 1) {
          // 以角色位置为中心进行水平翻转
          float center_x = g_character.pos.x;
          // 计算翻转后的位置
          pos_rect.x = center_x - (pos_rect.x - center_x) - pos_rect.w;
        }

        auto& camera = CameraGameInstance::camera_;
        // 相机不缩放（因为 pos_rect 的位置没缩放）
        if (SDL_HasRectIntersectionFloat(&pos_rect, &camera)) {
          pos_rect.x -= camera.x;
          pos_rect.y -= camera.y;
          SDL_SetTextureColorMod(texture, g_character.color.r,
                                 g_character.color.g, g_character.color.b);
          SDL_SetTextureAlphaMod(texture, g_character.color.a);
          Window::RenderRotated(texture, nullptr,
                                   &pos_rect, 0, nullptr,
                                   (SDL_FlipMode)g_character.flip);
          SDL_SetTextureColorMod(texture, 255, 255, 255);
          SDL_SetTextureAlphaMod(texture, 255);
        }
      }
    }
  }
  if (extras) {
    DrawWornItemEffects(g_character, action, action_index, true,
                        g_character.weapon_deco.has_value());
  }
  return true;
}

void CharacterRenderSystem::UpdateEffectItemSpectrumState(
    GameCharacter& g_character, bool preview, uint32_t item_id) {
  const uint64_t now = Window::dt_now_;
  const uint32_t map_id = SceneSystemInstance::map_id_;
  EffectItemSpectrumState* state_ptr = nullptr;
  if (preview) {
    state_ptr = &g_effect_item_spectrum_preview;
  } else {
    if (g_effect_item_spectrum_map != map_id) {
      g_effect_item_spectrum.clear();
      g_effect_item_spectrum_map = map_id;
    }
    auto it = g_effect_item_spectrum.find(g_character.id);
    if (it == g_effect_item_spectrum.end()) {
      // 普通角色没有效果道具/残影，不为每个角色建空状态。
      if (item_id == 0 || !EffectItemSpectrum(item_id).enabled ||
          !g_character.morph.empty() || !g_character.mount_item.empty()) {
        return;
      }
      it = g_effect_item_spectrum
               .emplace(g_character.id, EffectItemSpectrumState{})
               .first;
    }
    state_ptr = &it->second;
  }
  auto& state = *state_ptr;
  // 换角色/换地图时 095 会重建 CUser 的图层，旧残影随之消失。
  if (state.character_id != g_character.id ||
      state.map_id != map_id) {
    state = EffectItemSpectrumState{};
    state.character_id = g_character.id;
    state.map_id = map_id;
  }
  std::erase_if(state.ghosts, [now](const EffectItemSpectrumGhost& ghost) {
    return now >= ghost.born_ms &&
           now - ghost.born_ms >= static_cast<uint64_t>(ghost.delay);
  });
  const EffectItemSpectrumInfo info = EffectItemSpectrum(item_id);
  // 095 SetActiveEffectItem：变身（morphEffect）或骑乘时把道具 id 当作 0。
  if (!info.enabled || !g_character.morph.empty() ||
      !g_character.mount_item.empty()) {
    state.item_id = 0;
    state.next_ms = 0;
    return;
  }
  if (state.item_id != item_id) {
    state.item_id = item_id;
    state.next_ms = now;
    if (preview) {
      // 商城里换一件试穿道具时，不保留上一件试穿道具的残影。
      state.ghosts.clear();
    }
  }
  // 095 MOTIONBLURINFO::Update：每次更新最多采样一次，然后
  // tUpdateNext += interval。
  if (now >= state.next_ms) {
    EffectItemSpectrumGhost ghost;
    ghost.character = g_character;
    ghost.born_ms = now;
    ghost.delay = info.delay;
    ghost.initial_alpha = static_cast<uint8_t>(
        std::min<int>(g_character.color.a, info.alpha));
    state.ghosts.push_back(std::move(ghost));
    state.next_ms += static_cast<uint64_t>(info.interval);
  }
}

void CharacterRenderSystem::UpdateEffectItemSpectrum(
    GameCharacter& g_character) {
  UpdateEffectItemSpectrumState(g_character, false, g_character.effect_item_id);
}

void CharacterRenderSystem::RenderEffectItemSpectrumGhosts(
    bool preview, uint64_t character_id) {
  const EffectItemSpectrumState* state_ptr = nullptr;
  if (preview) {
    state_ptr = &g_effect_item_spectrum_preview;
  } else {
    auto it = g_effect_item_spectrum.find(character_id);
    if (it == g_effect_item_spectrum.end()) {
      return;
    }
    state_ptr = &it->second;
  }
  const auto& state = *state_ptr;
  const uint64_t now = Window::dt_now_;
  for (const auto& ghost : state.ghosts) {
    const uint64_t elapsed = now >= ghost.born_ms ? now - ghost.born_ms : 0;
    if (elapsed >= static_cast<uint64_t>(ghost.delay)) {
      continue;
    }
    const uint64_t delay = static_cast<uint64_t>(ghost.delay);
    const uint64_t remaining = delay - elapsed;
    // 初始 alpha = min(源 alpha, 道具 alpha)，在 delay 内线性降到 0。
    const uint8_t alpha = static_cast<uint8_t>(
        (static_cast<uint64_t>(ghost.initial_alpha) * remaining + delay / 2) /
        delay);
    if (alpha == 0) {
      continue;
    }
    GameCharacter copy = ghost.character;
    copy.color.a = alpha;
    RenderCharacterBody(copy, false);
  }
}

void CharacterRenderSystem::RenderPartyHpBarFor(GameCharacter& g_character) {
  // 队伍窗口里 Display HP 未勾选时不画（095 的复选框）
  if (!UserListUiSystem::show_hp_) {
    return;
  }
  auto& party = PartyGameInstance::data_;
  if (!party.has_value()) {
    return;
  }
  for (const auto& m : party->members) {
    if (m.player.client_id == ServerMain::local_addr_) {
      continue;  // 自己不画
    }
    if (!m.online) {
      continue;
    }
    auto it = CharacterGameInstance::others_.find(m.player.client_id);
    if (it == CharacterGameInstance::others_.end()) {
      continue;  // 不同地图
    }
    if (&it->second.g_character != &g_character) {
      continue;
    }
    RenderPartyHpBar(g_character, m);
    return;
  }
}

void CharacterRenderSystem::RenderPartyHpBar(GameCharacter& g_character,
                                            const GamePartyMember& member) {
  // 只有队伍成员的头顶画 GaugeBar2（095 CUser::DrawPartyHP）
  if (!ServerHeartbeatInstance::client_started || !member.online) {
    return;
  }
  if (member.player.client_id == ServerMain::local_addr_) {
    return;
  }
  static auto grad = WzResource::LoadTexture(
      WzResource::ui_->find(u"PartyHP.img/GaugeBar2/graduation"));
  static auto gauge = WzResource::LoadTexture(
      WzResource::ui_->find(u"PartyHP.img/GaugeBar2/gauge"));
  if (grad == nullptr) {
    return;
  }
  auto& camera = CameraGameInstance::camera_;
  constexpr float kHeadOffset = 70.0f;
  const float x =
      g_character.pos.x - camera.x - static_cast<float>(grad->w) / 2.0f;
  const float y = g_character.pos.y - camera.y - kHeadOffset -
                  static_cast<float>(grad->h) - 2.0f;
  SDL_FRect frame{x, y, static_cast<float>(grad->w),
                  static_cast<float>(grad->h)};
  SDL_FRect view{camera.x, camera.y, camera.w, camera.h};
  SDL_FRect screen{x + camera.x, y + camera.y, frame.w, frame.h};
  if (!SDL_HasRectIntersectionFloat(&screen, &view)) {
    return;
  }
  Window::Render(grad, nullptr, &frame);
  if (gauge != nullptr && member.max_hp > 0) {
    const float ratio =
        std::clamp(static_cast<float>(member.hp) /
                       static_cast<float>(member.max_hp),
                   0.0f, 1.0f);
    const float inner_w = static_cast<float>(grad->w) - 4.0f;
    SDL_FRect fill{x + 2.0f, y + 3.0f, inner_w * ratio,
                   static_cast<float>(gauge->h)};
    if (fill.w > 0.0f) {
      Window::Render(gauge, nullptr, &fill);
    }
  }
}

bool CharacterRenderSystem::RenderAfterimage(GameCharacter& g_character) {
  // 用户要求：魔法师（一转 200、二转 210/220/230、三转 211/221/231，
  // 即所有 job 以 2 开头的职业）使用技能时不显示武器 afterimage；
  // 普通攻击（skill 为空）仍按武器 afterImage/action 轨道显示。
  // 这是有意与 maplegd 的纯 action 轨行为不同。
  const bool is_magician =
      !g_character.job.empty() && g_character.job[0] == u'2';
  if (is_magician && g_character.skill.has_value()) {
    return false;
  }
  // 通常情况下,attack和skill都会有afterimag的渲染
  auto r = AfterimageGameInstance::LoadData(g_character);
  if (r.has_value()) {
    auto texture = r.value().texture;
    auto alpha = r.value().alpha;
    auto origin = r.value().origin;
    auto& camera = CameraGameInstance::camera_;
    SDL_FRect pos_rect = {
        .x = g_character.pos.x - origin.x,
        .y = g_character.pos.y - origin.y,
        .w = static_cast<float>(texture->w),
        .h = static_cast<float>(texture->h),
    };
    if (g_character.flip == 1) {
      pos_rect.x = g_character.pos.x;
      pos_rect.x = (pos_rect.x - (texture->w - origin.x));
    }
    if (SDL_HasRectIntersectionFloat(&pos_rect, &camera)) {
      pos_rect.x -= camera.x;
      pos_rect.y -= camera.y;
      SDL_SetTextureAlphaMod(texture, alpha);
      Window::RenderRotated(texture, nullptr, &pos_rect,
                               0, nullptr, (SDL_FlipMode)g_character.flip);
      SDL_SetTextureAlphaMod(texture, 255);
    }
  }
  return true;
}

void CharacterRenderSystem::RenderNametag(GameCharacter& g_character) {
  // 095 CLife::MakeNameTag / maplegd NameTag.TOP：名牌顶边一律在脚底下方 2 px。
  constexpr float kNameTagTop = 2.0f;
  // 名片戒指（info/nameTag）的文字锚在「文字区」左上角，再整体上移 2 px
  // （maplegd NameTag.STYLED_TEXT_SHIFT.y、095 MakeNameTag 的
  // DrawTextA(..., y - 2, ...)）。注意它**不是**垂直居中——按 origin 锚定和
  // 按名片高度均分在样式 6/7/10/11/13/14 上会差 1~2 px。
  constexpr float kNameTagTextShiftY = -2.0f;
  // 白色名牌戒指（info/nameTag = 1）：数据里 NameTag.img 没有编号 1 的素材
  //（只有 3..19 + pet），它走的是**白底黑字**的专门分支 —— maplegd 的
  // NameTag.WHITE_LABEL_STYLE / 095 MakeNameTag 的 bWhiteNameTagRing
  //（`nType == 1000 && nIdx == 1`，画 0xB2FFFFFF 的白色底）。
  constexpr int32_t kWhiteLabelStyle = 1;
  const auto& camera = CameraGameInstance::camera_;
  Freetype::LoadSize(13);
  auto w = Freetype::LoadW(g_character.name);
  auto h = Freetype::LoadLh();

  auto x = g_character.pos.x;
  auto y = g_character.pos.y;

  std::u16string nametag = u"";
  // 095 CUser::SetAbilityEquip + MakeNameTag：点装戒指的 info/nameTag。
  auto style = EquipGameInstance::LoadRingStyle(g_character, u"nameTag", 0);
  if (style != 0) {
    auto tmp2 = std::to_string(style);
    nametag = {tmp2.begin(), tmp2.end()};
  }
  auto render_plain = [&](bool white_label) {
    // maplegd NameTag._repaint / _add_box：普通条 = 文字宽 + 4 × 字体行高 + 1，
    // 四个角各空 1 px，文字的字面框顶贴着条顶（0 px on top）。
    // 颜色两支：普通 = #000000 @ alpha 160 + 白字；白色名牌（style 1）=
    // #FFFFFF @ alpha 0xB2 + **黑字**（maplegd WHITE_LABEL_COLOR / Color.BLACK）。
    SDL_FRect rect;
    rect.w = w + 4;
    rect.h = h + 1;
    rect.x = x - rect.w / 2;
    rect.y = y + kNameTagTop;
    if (SDL_HasRectIntersectionFloat(&rect, &camera)) {
      const float box_x = rect.x - camera.x;
      const float box_y = rect.y - camera.y;
      SDL_SetRenderDrawBlendMode(Window::renderer_, SDL_BLENDMODE_BLEND);
      if (white_label) {
        SDL_SetRenderDrawColor(Window::renderer_, 255, 255, 255, 0xB2);
      } else {
        SDL_SetRenderDrawColor(Window::renderer_, 0, 0, 0, 160);
      }
      // 顶行/底行左右各缩 1 px、中间行满宽 → 四个角各空 1 px。
      SDL_FRect row;
      row = {box_x + 1.0f, box_y, rect.w - 2.0f, 1.0f};
      Window::FillRect(&row);
      row = {box_x, box_y + 1.0f, rect.w, rect.h - 2.0f};
      Window::FillRect(&row);
      row = {box_x + 1.0f, box_y + rect.h - 1.0f, rect.w - 2.0f, 1.0f};
      Window::FillRect(&row);
      if (white_label) {
        Freetype::LoadColor(0, 0, 0, 255);
      } else {
        Freetype::LoadColor(255, 255, 255, 255);
      }
      // 字面框顶 = 条顶：DrawLine 的 y 是行框顶、基线在 y + LoadLh()，而字面框顶
      // 在 y + (LoadLh() - LoadAscent())，所以要上移这段。
      Freetype::DrawLine(
          g_character.name, x - camera.x - w / 2,
          box_y - (Freetype::LoadLh() - Freetype::LoadAscent()));
    }
  };
  if (nametag.empty()) {
    render_plain(false);
    return;
  }
  static auto nametag_node = WzResource::ui_->find(u"NameTag.img");
  auto* texture_node = nametag_node == nullptr
                           ? nullptr
                           : nametag_node->get_child(nametag);
  auto* w_node =
      texture_node == nullptr ? nullptr : texture_node->get_child(u"w");
  auto* c_node =
      texture_node == nullptr ? nullptr : texture_node->get_child(u"c");
  auto* e_node =
      texture_node == nullptr ? nullptr : texture_node->get_child(u"e");
  auto texture_w = WzResource::LoadTexture(w_node);
  auto texture_c = WzResource::LoadTexture(c_node);
  auto texture_e = WzResource::LoadTexture(e_node);
  if (texture_w == nullptr || texture_c == nullptr || texture_e == nullptr) {
    // 数据包的 NameTag.img 不一定有这个编号（例如 190）：按 maplegd 的规则
    // 退回普通条，不能对空节点解引用。白色名牌（style 1）本来就没有素材，
    // 走的是白底黑字那一支。
    render_plain(style == kWhiteLabelStyle);
    return;
  }

  // maplegd NameTag._add_styled：w/c/e 三片**各按自己的 origin** 摆，三片的
  // origin 并不相同（样式 19 是 w=10 / c=4 / e=6，样式 11/18 的 w 和 c 也不同），
  // 所以不能只读 w、c 再互相抵消。
  auto ow = WzResource::LoadFpoint(texture_node->find(u"w/origin"));
  auto oc = WzResource::LoadFpoint(texture_node->find(u"c/origin"));
  auto oe = WzResource::LoadFpoint(texture_node->find(u"e/origin"));
  // 文字区的锚点 = 三片 origin.y 的最大值：maplegd 的
  //   text_at.y = TOP - plaque_top，而 plaque_top = min(0, -origin.y)
  //   ⇒ text_at.y = TOP + max(origin.y)
  const float max_oy = std::max({ow.y, oc.y, oe.y});
  const float text_at_y = y + kNameTagTop + max_oy;

  auto a = (float)texture_c->w;
  auto b = w;
  auto result = a * ((b + a - 1) / a);  // 095：中间片按整片向上取整

  SDL_FRect rect;
  rect.w = result + texture_w->w + texture_e->w;
  rect.h = texture_c->h;
  rect.x = x - rect.w / 2;      // 名片在人物 x 上居中
  rect.y = text_at_y - max_oy;  // 名片顶边 = 脚底 + kNameTagTop
  if (SDL_HasRectIntersectionFloat(&rect, &camera)) {
    const float plaque_x = (float)(int)(rect.x - camera.x);
    const float text_x0 = plaque_x + (float)texture_w->w;  // 文字区左边缘
    // 左片 w：数据里 origin.x 恒等于片宽，右边缘正好贴文字区左边缘。
    rect = {plaque_x,
            (float)(int)(text_at_y - ow.y - camera.y),
            (float)texture_w->w,
            (float)texture_w->h};
    Window::Render(texture_w, nullptr, &rect);
    // 中间片 c：按整片平铺铺满 result 宽。
    rect = {text_x0,
            (float)(int)(text_at_y - oc.y - camera.y),
            result,
            (float)texture_c->h};
    Window::RenderTiled(texture_c, nullptr, 1, &rect);
    // 右片 e：用它自己的 origin（和 w/c 经常不一致）。
    rect = {text_x0 + result,
            (float)(int)(text_at_y - oe.y - camera.y),
            (float)texture_e->w,
            (float)texture_e->h};
    Window::Render(texture_e, nullptr, &rect);
    int32_t clr = -1;
    if (auto* clr_node = texture_node->get_child(u"clr");
        clr_node != nullptr && clr_node->type == wz::Type::Int) {
      clr = static_cast<wz::Property<int32_t>*>(clr_node)->get();
    }
    uint8_t a, r, g, b;
    a = (clr >> 24) & 0xFF;
    r = (clr >> 16) & 0xFF;
    g = (clr >> 8) & 0xFF;
    b = clr & 0xFF;
    Freetype::LoadColor(r, g, b, a);
    // 水平：095 的 x + (区域宽 - 文字宽) / 2。区域宽被向上取整过，这一步正好把
    // 文字拉回"名片在人物 x 上居中"，和 maplegd 的
    // text_at.x - textWidth/2 完全等价。
    // 垂直：**不**在名片高度里居中，而是文字区顶 + kNameTagTextShiftY；
    // DrawLine 的 y 是行框顶、基线在 y + LoadLh()，所以再换算成
    // 「基线 = 文字区顶 + LoadAscent()」。
    Freetype::DrawLine(g_character.name, text_x0 + (result - w) / 2,
                       text_at_y - camera.y + kNameTagTextShiftY +
                           Freetype::LoadAscent() - Freetype::LoadLh());
  }
  return;
}

void CharacterRenderSystem::RenderTomb(GameCharacter& g_character) {
  if (!g_character.tomb.has_value()) {
    return;
  }
  auto tomb = g_character.tomb.value();
  static auto tomb_node = WzResource::effect_->find(u"Tomb.img");
  auto type = tomb.ani_type;
  auto ani_node = tomb_node->get_child(type);
  auto ani_index = std::to_string(tomb.ani_index);
  auto texture_node = ani_node->get_child(ani_index);
  if (texture_node->type == wz::Type::UOL) {
    texture_node =
        static_cast<wz::Property<wz::WzUOL>*>(texture_node)->get_uol();
  }
  auto texture = WzResource::LoadTexture(texture_node);
  auto origin = WzResource::LoadFpoint(texture_node->get_child(u"origin"));
  SDL_FRect pos_rect = {
      .x = tomb.pos.x - origin.x,
      .y = tomb.pos.y - origin.y,
      .w = static_cast<float>(texture->w),
      .h = static_cast<float>(texture->h),
  };
  auto& camera = CameraGameInstance::camera_;
  if (SDL_HasRectIntersectionFloat(&pos_rect, &camera)) {
    pos_rect.x -= camera.x;
    pos_rect.y -= camera.y;
    Window::Render(texture, nullptr, &pos_rect);
  }
}

bool CharacterRenderSystem::RenderEffectFront(GameCharacter& g_character) {
  return EffectRenderSystem::RenderCharacterEffects(&g_character, true);
}

bool CharacterRenderSystem::RenderEffectBack(GameCharacter& g_character) {
  return EffectRenderSystem::RenderCharacterEffects(&g_character, false);
}

void CharacterRenderSystem::RenderChatballoon(GameCharacter& g_character) {
  if (!g_character.chatballoon.has_value()) {
    return;
  }
  auto chatballoon = g_character.chatballoon.value();
  auto name = g_character.name + u":";
  chatballoon.text = name + chatballoon.text;
  Freetype::LoadSize(chatballoon.size);
  SDL_FPoint pos{
      .x = g_character.pos.x,
      .y = g_character.pos.y - 70,
  };
  ChatballoonRenderSystem::Render(chatballoon, pos);
}

void CharacterRenderSystem::RenderChair(GameCharacter& g_character) {
  auto chair_id = g_character.chair->id;
  auto chair_node =
      WzResource::item_->find(u"Install/0301.img/" + chair_id + u"/effect");
  chair_node =
      chair_node->get_child(std::to_string(g_character.chair->ani_index));
  auto t = WzResource::LoadTexture(chair_node);
  auto origin = WzResource::LoadFpoint(chair_node->get_child(u"origin"));
  SDL_FRect pos_rect = {
      .x = g_character.pos.x - origin.x,
      .y = g_character.pos.y - origin.y - (t->h - origin.y),
      .w = static_cast<float>(t->w),
      .h = static_cast<float>(t->h),
  };
  if (g_character.flip == 1) {
    pos_rect.x = g_character.pos.x;
    pos_rect.x = (pos_rect.x - (t->w - origin.x));
  }
  auto& camera = CameraGameInstance::camera_;
  if (SDL_HasRectIntersectionFloat(&pos_rect, &camera)) {
    pos_rect.x -= camera.x;
    pos_rect.y -= camera.y;
    Window::RenderRotated(t, nullptr, &pos_rect, 0,
                             nullptr, (SDL_FlipMode)g_character.flip);
  }
}

void CharacterRenderSystem::RenderChair(GameCharacter& g_character,
                                        bool front) {
  if (!g_character.chair.has_value()) {
    return;
  }

  auto chair_id = g_character.chair->id;
  auto z_node =
      WzResource::item_->find(u"Install/0301.img/" + chair_id + u"/effect/z");
  auto z = static_cast<wz::Property<int>*>(z_node)->get();

  if ((front && z < 0) || (!front && z > 0)) {
    RenderChair(g_character);
  }
}

void CharacterRenderSystem::RenderMorph(GameCharacter& g_character) {
  auto node = WzResource::morph_->find(g_character.morph + u".img");
  auto action = CharacterLogicSystem::LoadMorphType(g_character);
  node = node->get_child(action);
  node = node->get_child(std::to_string(g_character.action_index));
  auto t = WzResource::LoadTexture(node);
  auto origin = WzResource::LoadFpoint(node->get_child(u"origin"));
  SDL_FRect pos_rect{
      .x = g_character.pos.x - origin.x,
      .y = g_character.pos.y - origin.y - (t->h - origin.y),
      .w = static_cast<float>(t->w),
      .h = static_cast<float>(t->h),
  };
  if (g_character.flip == 1) {
    pos_rect.x = g_character.pos.x;
    pos_rect.x = (pos_rect.x - (t->w - origin.x));
  }
  auto& camera = CameraGameInstance::camera_;
  if (SDL_HasRectIntersectionFloat(&pos_rect, &camera)) {
    pos_rect.x -= camera.x;
    pos_rect.y -= camera.y;
    SDL_SetTextureColorMod(t, g_character.color.r, g_character.color.g,
                           g_character.color.b);
    SDL_SetTextureAlphaMod(t, g_character.color.a);
    Window::RenderRotated(t, nullptr, &pos_rect, 0,
                             nullptr, (SDL_FlipMode)g_character.flip);
    SDL_SetTextureColorMod(t, 255, 255, 255);
    SDL_SetTextureAlphaMod(t, 255);
  }
}


namespace {
void RenderCraftGauge(GameCharacter& g_character) {
  auto* graduation_node =
      WzResource::ui_->find(u"Crafting.img/Guage/1/graduation");
  auto* gauge_node = WzResource::ui_->find(u"Crafting.img/Guage/1/gauge");
  auto* success_node =
      WzResource::ui_->find(u"Crafting.img/Guage/2/graduation");
  if (graduation_node == nullptr || gauge_node == nullptr) {
    return;
  }
  static auto graduation = WzResource::LoadTexture(graduation_node);
  static auto gauge = WzResource::LoadTexture(gauge_node);
  static auto success =
      success_node != nullptr ? WzResource::LoadTexture(success_node) : nullptr;
  if (graduation == nullptr || gauge == nullptr) {
    return;
  }
  SDL_Texture* gr = graduation;
  const auto& camera = CameraGameInstance::camera_;
  float x = g_character.pos.x - camera.x - 21;
  float y = g_character.pos.y - camera.y - 32 - 45;
  int fill_w =
      static_cast<int>(std::lround(36 * CraftUiSystem::CraftProgress()));
  SDL_FRect fill{x + 3, y + 3, static_cast<float>(fill_w),
                 static_cast<float>(gauge->h)};
  if (!CraftUiSystem::Crafting()) {
    if (success != nullptr) {
      gr = success;
      x = g_character.pos.x - camera.x - 30;
      y = g_character.pos.y - camera.y - 41 - 45;
      fill = {x + 3, y + 3, static_cast<float>(fill_w),
              static_cast<float>(gauge->h)};
      fill.x += 9;
      fill.y += 9;
      fill_w = 36;
      fill.w = 36;
    }
  }
  SDL_FRect bg{x, y, static_cast<float>(gr->w), static_cast<float>(gr->h)};
  Window::Render(gr, nullptr, &bg);
  if (fill_w <= 0) {
    return;
  }
  Window::Render(gauge, nullptr, &fill);
}
}  // namespace
bool CharacterRenderSystem::Render(GameCharacter& g_character) {
  // 只有地图里真实存在的角色才采样残影（组队/召唤物克隆出来的临时角色不算）。
  bool scene_character = &g_character == &CharacterGameInstance::self_;
  if (!scene_character) {
    for (const auto& [client_id, data] : CharacterGameInstance::others_) {
      (void)client_id;
      if (&data.g_character == &g_character) {
        scene_character = true;
        break;
      }
    }
  }
  if (scene_character) {
    UpdateEffectItemSpectrum(g_character);
  }
  if (g_character.morph.empty()) {
    RenderEffectFront(g_character);
    RenderChair(g_character, true);
    RenderTomb(g_character);
    if (scene_character) {
      RenderEffectItemSpectrumGhosts(false, g_character.id);
    }
    RenderCharacter(g_character);
    // 095 的层序：影分身(-2) < 本体 underCharacter(-1) < 本体 underFace(0，武器也
    // 在这层) < 脸(1) < overFace(2) < overCharacter(3) < **残影(5)**。
    // 见 Avatar\CAvatar\Init_462330.c 的 CreateLayer z 阶梯，以及
    // User\CUser\Init_900610.c 里 m_pLayerAfterimage 的 z=5（之后没有 put_z 改过）。
    // 所以残影画在人物与武器之上，不是身后。
    // （曾引用的「z = 源层 z - 10」是 Other\MOTIONBLURINFO\Update_447EF0.c 里
    //  CAnimationDisplayer 特效模糊那套，和人物攻击残影不是同一机制。）
    RenderAfterimage(g_character);
    RenderChair(g_character, false);
    RenderEffectBack(g_character);
  } else {
    RenderMorph(g_character);
    RenderEffectBack(g_character);
  }
  RenderNametag(g_character);
  // maplegd 的 PartyHpBar 是 RemoteCharacter 的子节点，排在 NameTag 之后，
  // 跟着所属角色一起排遮挡；不能等整个场景画完再统一画，否则血条会盖住
  // 更靠前的角色、传送门和前景。
  RenderPartyHpBarFor(g_character);
  if (&g_character == &CharacterGameInstance::self_ &&
      (CraftUiSystem::Crafting() || CraftUiSystem::CraftSuccess())) {
    RenderCraftGauge(g_character);
  }
  // 气泡由 SceneSystemInstance 在场景全部绘制完后再统一画一遍，
  // 保证它盖在前景 / 其他角色之上，这里不能再画第二次。
  // auto r = character_logic_system::load_rect(g_character);
  // auto &camera = camera_game_instance::camera;
  // r.x -= camera.x;
  // r.y -= camera.y;
  // SDL_RenderFillRect(window::renderer, &r);

  // auto pos = g_character.pos;
  // auto &camera = camera_game_instance::camera;
  // pos.x -= camera.x;
  // pos.y -= camera.y;
  // pos.y -= 30;
  // SDL_FPoint p1{pos.x - 350, pos.y - 100};
  // SDL_FPoint p2{pos.x - 350, pos.y + 100};
  // SDL_SetRenderDrawColor(window::renderer, 255, 0, 0, 255);
  // SDL_RenderLine(window::renderer, p1.x, p1.y, p2.x, p2.y);
  // SDL_RenderLine(window::renderer, p1.x, p1.y, pos.x, pos.y);
  // SDL_RenderLine(window::renderer, p2.x, p2.y, pos.x, pos.y);
  return true;
}

// 影分身（4111001）：素材在 Skill/411.img/skill/4111001/special 下，
// 是一套独立的角色动作帧（stand1/walk1/jump/alert/...，每帧带 origin）。
// 按角色当前动作和帧号同步绘制，画在角色本体之前（本体在上层）。
void CharacterRenderSystem::RenderShadowPartner(
    const GameCharacter& g_character) {
  if (WzResource::skill_ == nullptr) {
    return;
  }
  auto* special = WzResource::skill_->find(u"411.img/skill/4111001/special");
  if (special == nullptr) {
    return;
  }
  // 动作同步：优先用角色当前动作，素材缺这个动作时退回 stand1。
  wz::Node* action = special->get_child(g_character.action);
  if (action == nullptr || action->get_children() == nullptr) {
    action = special->get_child(u"stand1");
  }
  if (action == nullptr || action->get_children() == nullptr) {
    return;
  }
  // 只把数字子节点当帧。
  std::vector<std::u16string> frames;
  for (const auto& [key, value] : *action->get_children()) {
    (void)value;
    if (key.empty()) {
      continue;
    }
    bool digits = true;
    for (char16_t c : key) {
      if (c < u'0' || c > u'9') {
        digits = false;
        break;
      }
    }
    if (digits) {
      frames.push_back(key);
    }
  }
  if (frames.empty()) {
    return;
  }
  auto* frame =
      action->get_child(frames[g_character.action_index % frames.size()]);
  if (frame == nullptr) {
    return;
  }
  if (frame->type == wz::Type::UOL) {
    frame = static_cast<wz::Property<wz::WzUOL>*>(frame)->get_uol();
  }
  if (frame == nullptr) {
    return;
  }
  auto texture = WzResource::LoadTexture(frame);
  if (texture == nullptr) {
    return;
  }
  auto origin = WzResource::LoadFpoint(frame->get_child(u"origin"));
  // 影分身站在人物身后（与 095 一致）：朝右时画在左边，朝左时画在右边。
  // 人物转身时影分身平滑滑到另一侧，形成 095 的转身过渡，而不是瞬移。
  static float shadow_offset = 0.0f;
  static bool shadow_offset_ready = false;
  const float target_offset = g_character.flip == 1 ? -26.0f : 26.0f;
  if (!shadow_offset_ready) {
    shadow_offset = target_offset;
    shadow_offset_ready = true;
  }
  // 约 150ms 完成一次换边（两侧各 26px，共 52px）。
  const float max_step = 52.0f * (Window::delta_time_ / 150.0f);
  shadow_offset +=
      std::clamp(target_offset - shadow_offset, -max_step, max_step);
  const float base_x = g_character.pos.x + shadow_offset;
  SDL_FRect pos_rect{
      .x = base_x - origin.x,
      .y = g_character.pos.y - origin.y,
      .w = static_cast<float>(texture->w),
      .h = static_cast<float>(texture->h),
  };
  if (g_character.flip == 1) {
    pos_rect.x = base_x - (texture->w - origin.x);
  }
  auto& camera = CameraGameInstance::camera_;
  if (SDL_HasRectIntersectionFloat(&pos_rect, &camera)) {
    pos_rect.x -= camera.x;
    pos_rect.y -= camera.y;
    Window::RenderRotated(texture, nullptr, &pos_rect, 0,
                             nullptr,
                             g_character.flip == 1 ? SDL_FLIP_HORIZONTAL
                                                   : SDL_FLIP_NONE);
  }
}

}  // namespace sdlms
