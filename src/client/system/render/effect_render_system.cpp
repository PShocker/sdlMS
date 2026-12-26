#include "src/client/system/render/effect_render_system.h"

#include "src/client/game/game_effect.h"
#include "src/client/game/game_region_skill.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/effect_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/system/ui/option_ui_system.h"
#include "src/client/window/window.h"
#include "src/common/wz/wz_resource.h"

#include <wz/Node.h>
#include <wz/Property.h>

#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace sdlms {

namespace {

// Options 的 My / Other Skill Opacity（maplegd get_skill_alpha）。渲染角色技能
// 特效时由 RenderCharacterEffects 设置，画完恢复 255。
uint8_t g_skill_alpha = 255;

// 技能特效的贴图按 wz 节点缓存，改 alpha 之后必须还原，否则会影响下一帧。
void DrawSkillTexture(SDL_Texture* texture, const SDL_FRect& rect,
                      SDL_FlipMode flip) {
  if (texture == nullptr) {
    return;
  }
  if (g_skill_alpha != 255) {
    SDL_SetTextureAlphaMod(texture, g_skill_alpha);
  }
  Window::RenderRotated(texture, nullptr, &rect, 0, nullptr, flip);
  if (g_skill_alpha != 255) {
    SDL_SetTextureAlphaMod(texture, 255);
  }
}

// MobSkill/<id>.img/level/<lv>/affected/<frame>：怪物技能挂 debuff 时
// 受害者头顶播的动画（affected 里除帧外还有 pos/repeat 配置项）。
wz::Node* LoadMobSkillAffectedFrame(const GameEffect& g_effect) {
  uint32_t skill_id = 0;
  for (char16_t c : g_effect.id) {
    if (c < u'0' || c > u'9') {
      return nullptr;
    }
    skill_id = skill_id * 10 + static_cast<uint32_t>(c - u'0');
  }
  auto* level = SkillGameInstance::LoadMobSkillLevelNode(skill_id, g_effect.lv);
  if (level == nullptr) {
    return nullptr;
  }
  auto* affected = level->get_child(u"affected");
  if (affected == nullptr) {
    return nullptr;
  }
  return affected->get_child(std::to_string(g_effect.index));
}

}  // namespace

void EffectRenderSystem::RenderMobSkillAffected(SDL_FPoint pos,
                                                GameEffect& g_effect,
                                                bool flip) {
  auto* frame = LoadMobSkillAffectedFrame(g_effect);
  if (frame == nullptr) {
    return;
  }
  if (frame->type == wz::Type::UOL) {
    frame = static_cast<wz::Property<wz::WzUOL>*>(frame)->get_uol();
  }
  if (frame == nullptr) {
    return;
  }
  // 帧节点可能是 _outlink 模板（真正画布在 Skill/MobSkill/_Canvas/...），
  // LoadTexture 内部会解 outlink。
  if (frame->type != wz::Type::Canvas &&
      frame->get_child(u"_outlink") == nullptr) {
    return;
  }
  auto texture = WzResource::LoadTexture(frame);
  if (texture == nullptr) {
    return;
  }
  auto origin = WzResource::LoadFpoint(frame->get_child(u"origin"));
  SDL_FRect pos_rect = {
      .x = pos.x - origin.x,
      .y = pos.y - origin.y,
      .w = static_cast<float>(texture->w),
      .h = static_cast<float>(texture->h),
  };
  if (flip) {
    pos_rect.x = pos.x - (texture->w - origin.x);
  }
  auto& camera = CameraGameInstance::camera_;
  if (SDL_HasRectIntersectionFloat(&pos_rect, &camera)) {
    pos_rect.x -= camera.x;
    pos_rect.y -= camera.y;
    Window::RenderRotated(texture, nullptr, &pos_rect, 0,
                             nullptr,
                             flip ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE);
  }
}

void EffectRenderSystem::RenderEffect(SDL_FPoint pos, GameEffect& g_effect) {
  auto current_time = Window::dt_time_;
  if (current_time <= g_effect.delay) {
    return;
  }
  wz::Node* node = nullptr;
  switch ((GameEffect::EffectSubType)g_effect.lv) {
    case GameEffect::EffectSubType::kCharacter: {
      if (WzResource::character_ != nullptr) {
        node = WzResource::character_->find(g_effect.id);
      }
      break;
    }
    case GameEffect::EffectSubType::kEffect: {
      if (WzResource::effect_ != nullptr) {
        node = WzResource::effect_->find(g_effect.id);
      }
      // 组队任务的 clear/wrong 全屏特效在 Map.wz 的 Effect.img 下。
      if (node == nullptr && WzResource::map_ != nullptr &&
          g_effect.id.starts_with(u"Effect.img/")) {
        node = WzResource::map_->find(g_effect.id);
      }
      break;
    }
    case GameEffect::EffectSubType::kItem: {
      if (WzResource::item_ != nullptr) {
        node = WzResource::item_->find(g_effect.id);
      }
      break;
    }
    case GameEffect::EffectSubType::kSkill: {
      if (WzResource::skill_ != nullptr) {
        node = WzResource::skill_->find(g_effect.id);
      }
      break;
    }
    default:
      return;
  }
  auto pos2 = g_effect.pos.value();
  auto index = std::to_string(g_effect.index);
  if (node == nullptr) {
    return;
  }
  wz::Node* texture_node = node;
  if (node->type != wz::Type::Canvas) {
    texture_node = node->get_child(index);
  }
  if (texture_node == nullptr) {
    return;
  }
  auto texture = WzResource::LoadTexture(texture_node);
  if (texture == nullptr) {
    return;
  }
  // hit/0 等技能命中帧末尾会用 UOL 复用前面的帧；画布本身没有 origin，
  // 必须沿 UOL 找到真实画布再取原点，否则最后几帧会以 (0,0) 为原点往下画。
  auto* origin_node = texture_node;
  if (origin_node->type == wz::Type::UOL) {
    origin_node =
        static_cast<wz::Property<wz::WzUOL>*>(origin_node)->get_uol();
    if (origin_node == nullptr) {
      return;
    }
  }
  auto origin = WzResource::LoadFpoint(origin_node->get_child(u"origin"));
  // 095 HITEFFECT 在生成时固定攻击方向，之后不跟随怪物 flip。
  const bool flip = g_effect.flip.value_or(false);
  const float effect_x = pos.x + pos2.x;
  const float effect_y = pos.y + pos2.y;
  SDL_FRect pos_rect = {
      .x = effect_x - origin.x,
      .y = effect_y - origin.y,
      .w = static_cast<float>(texture->w),
      .h = static_cast<float>(texture->h),
  };
  if (flip) {
    pos_rect.x = effect_x - (texture->w - origin.x);
  }
  auto& camera = CameraGameInstance::camera_;
  if (SDL_HasRectIntersectionFloat(&pos_rect, &camera)) {
    pos_rect.x -= camera.x;
    pos_rect.y -= camera.y;
    const auto subtype =
        static_cast<GameEffect::EffectSubType>(g_effect.lv);
    const bool skill_visual =
        subtype == GameEffect::EffectSubType::kCharacter ||
        subtype == GameEffect::EffectSubType::kSkill;
    const SDL_FlipMode flip_mode =
        flip ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE;
    if (skill_visual) {
      DrawSkillTexture(texture, pos_rect, flip_mode);
    } else {
      Window::RenderRotated(texture, nullptr, &pos_rect, 0, nullptr,
                            flip_mode);
    }
  }
}

void EffectRenderSystem::RenderDamage(SDL_FPoint pos, GameEffect& g_effect) {
  enum class DamageType {
    kN0,
    kN1,
    kN2,
    kN3,
    kN4,
    kN5,
    kN6,
    kN7,
    kN8,
    kN9,
    kMiss,
    kGuard,
  };
  auto current_time = Window::dt_time_;
  if (current_time <= g_effect.delay) {
    return;
  }
  if (g_effect.z == false) {
    return;
  }
  static auto red = WzResource::effect_->find(u"BasicEff.img/NoRed0");
  static auto viole = WzResource::effect_->find(u"BasicEff.img/NoViolet0");
  static auto blue = WzResource::effect_->find(u"BasicEff.img/NoBlue0");
  static auto crit = WzResource::effect_->find(u"BasicEff.img/NoCri0");

  const std::vector<std::u16string> damage_vector = {
      u"0", u"1", u"2", u"3", u"4",    u"5",
      u"6", u"7", u"8", u"9", u"Miss", u"guard",
  };
  auto& camera = CameraGameInstance::camera_;
  auto d_data = std::any_cast<DamageData>(g_effect.data);
  const bool critical = d_data.type == DamageData::DamageColor::kCrit;
  // Options → Damage Skin Effects（graphic/damage 0~5）。套用规则同 maplegd
  // DamageNumber.setup：角色自己的回复（kBlue）与人物 Miss 不套用。
  const bool damage_miss = d_data.num == 0;
  const bool damage_dealt =
      d_data.type == DamageData::DamageColor::kRed ||
      d_data.type == DamageData::DamageColor::kCrit ||
      d_data.type == DamageData::DamageColor::kFinalAttack ||
      d_data.type == DamageData::DamageColor::kMiss;
  int damage_effect = 0;
  if (d_data.type != DamageData::DamageColor::kBlue) {
    damage_effect = std::clamp(
        OptionUiSystem::AppliedValue(
            static_cast<uint8_t>(OptionUiSystem::TabEnum::kGraphic),
            u"damage"),
        0, 5);
  }
  if (damage_miss && !damage_dealt) {
    damage_effect = 0;
  }
  const int damage_motion =
      damage_effect % 3;  // 0 Basic / 1 Cascading / 2 Blade
  const bool damage_mini = damage_effect >= 3 && !damage_miss;
  if (d_data.type == DamageData::DamageColor::kMiss ||
      d_data.type == DamageData::DamageColor::kMissViolet) {
    // 玩家打怪 miss 用红色（NoRed0），人物被回避用紫色（NoViolet0），
    // 和伤害数字的颜色规则保持一致。
    auto* palette = red;
    if (d_data.type == DamageData::DamageColor::kMissViolet &&
        viole != nullptr) {
      palette = viole;
    }
    if (palette == nullptr) {
      return;
    }
    auto* miss_node = palette->get_child(u"Miss");
    if (miss_node == nullptr) {
      return;
    }
    auto* texture_node = miss_node;
    if (texture_node->type != wz::Type::Canvas) {
      if (auto* frame = texture_node->get_child(u"0"); frame != nullptr) {
        texture_node = frame;
      }
    }
    auto* texture = WzResource::LoadTexture(texture_node);
    if (texture == nullptr) {
      return;
    }
    auto* origin_node = texture_node->get_child(u"origin");
    SDL_FPoint origin{};
    if (origin_node != nullptr) {
      origin = WzResource::LoadFpoint(origin_node);
    }
    // Blade Effects 里 Miss 原地不动（maplegd DamageNumber）；其它选项
    // 的 Miss 仍用原来的淡出上飘。
    const int miss_rise =
        damage_motion == 2 ? 0 : (255 - g_effect.alpha) / 5;
    SDL_FRect pos_rect = {
        .x = pos.x - origin.x,
        .y = pos.y - origin.y - g_effect.index * texture->h - 32 -
             miss_rise,
        .w = static_cast<float>(texture->w),
        .h = static_cast<float>(texture->h),
    };
    if (SDL_HasRectIntersectionFloat(&pos_rect, &camera)) {
      pos_rect.x -= camera.x;
      pos_rect.y -= camera.y;
      SDL_SetTextureAlphaMod(texture, g_effect.alpha);
      Window::Render(texture, nullptr, &pos_rect);
      SDL_SetTextureAlphaMod(texture, 255);
    }
    return;
  }
  auto num_str = std::to_string(d_data.num);
  wz::Node* node = red;  // 兜底：未识别的颜色按红色处理，避免野指针
  switch (d_data.type) {
    case DamageData::DamageColor::kRed: {
      node = red;
      break;
    }
    case DamageData::DamageColor::kBlue: {
      node = blue;
      break;
    }
    case DamageData::DamageColor::kWhite: {
      node = viole;
      break;
    }
    // 人物受伤：095 用紫色数字（BasicEff.img/NoViolet0）。
    case DamageData::DamageColor::kPurple: {
      node = viole != nullptr ? viole : red;
      break;
    }
    case DamageData::DamageColor::kCrit: {
      node = crit != nullptr ? crit : red;
      break;
    }
    default: {
      break;
    }
  }
  if (node == nullptr) {
    return;
  }

  // 数字布局照 maplegd DamageNumber._layout：底边对齐、交替抬高、按
  // 3/5 的 (宽 - origin.x) 重叠，整串以击中点为中心。
  struct Digit {
    SDL_Texture* texture;
    SDL_FPoint origin;
  };
  std::vector<Digit> digits;
  int tallest = 0;
  for (size_t i = 0; i < num_str.size(); ++i) {
    const auto n = num_str[i];
    // 首位用大号那套（NoRed1 / NoBlue1 / NoViolet1 / NoCri1），其余 *0。
    wz::Node* digit_set = node;
    if (i == 0) {
      const char16_t* first_path = u"BasicEff.img/NoRed1";
      if (critical) {
        first_path = u"BasicEff.img/NoCri1";
      } else if (node == blue) {
        first_path = u"BasicEff.img/NoBlue1";
      } else if (node == viole) {
        first_path = u"BasicEff.img/NoViolet1";
      }
      if (auto* set = WzResource::effect_->find(first_path); set != nullptr) {
        digit_set = set;
      }
    }
    auto texture_node = digit_set->get_child(std::string{n});
    auto texture = WzResource::LoadTexture(texture_node);
    auto origin = WzResource::LoadFpoint(texture_node->get_child(u"origin"));
    digits.push_back({texture, origin});
    tallest = std::max(tallest, static_cast<int>(texture->h));
  }

  std::vector<int> lefts(digits.size());
  int right = 0;
  int overlap = 0;
  for (size_t i = 0; i < digits.size(); ++i) {
    lefts[i] = right - overlap;
    right = lefts[i] + digits[i].texture->w;
    // maplegd _get_overlap：3/5 × (宽 − 原点 x)，整数除法。
    overlap = 3 * (digits[i].texture->w -
                   static_cast<int>(digits[i].origin.x)) /
              5;
  }
  const float start_x = pos.x + static_cast<float>(std::lround(
                                    -static_cast<double>(right) / 2.0));
  const float start_y = pos.y - 57.0f -
                        static_cast<float>(g_effect.index) * 30.0f;
  const float origin_x = pos.x - start_x;

  // ---- Damage Skin Effects（Options → graphic/damage 0~5）：1 Cascading
  // Numbers / 2 Blade Effects，3~5 是它们的 Mini（再整体 ×0.75）。
  // 0 Basic Numbers 不改原来的淡出上飘动画，只套用 Mini 的 0.75 倍缩放。
  float offset_x = 0.0f;
  float offset_y = -static_cast<float>((255 - g_effect.alpha) / 5);
  float size_scale = damage_mini ? 0.75f : 1.0f;
  int alpha = g_effect.alpha;
  if (damage_motion != 0 && !damage_miss) {
    const float elapsed = static_cast<float>(g_effect.time);
    const float t = elapsed / 1000.0f;
    alpha = static_cast<int>(std::lround(
        std::clamp((600.0f - elapsed) / 200.0f, 0.0f, 1.0f) * 255.0f));
    if (damage_motion == 1) {
      // maplegd Volcano：dx = 166.67 t² · side，dy = −26 |dx|^0.3。
      uint32_t h = static_cast<uint32_t>(d_data.num) ^
                   static_cast<uint32_t>(g_effect.index) * 0x9E3779B9u ^
                   0x9E3779B9u;
      h ^= h >> 16;
      const float side = (h & 1u) == 0 ? 1.0f : -1.0f;
      offset_x = 166.67f * t * t * side;
      offset_y = -26.0f * std::pow(std::abs(offset_x), 0.3f);
      // 0~0.15s 从 2.0 倍缩到 1.0，之后每 0.03s 缩 0.02。
      const float steps = t / 0.03f;
      if (t < 0.15f) {
        size_scale = 2.0f - steps * 0.2f;
      } else {
        size_scale = 1.0f - 0.02f * (steps - 5.0f);
      }
    } else {
      // maplegd Blade：原地，0.12s 内从 1.4 倍缩到 1。
      size_scale = std::clamp(1.4f - 3.3333f * t, 1.0f, 1.4f);
    }
    if (damage_mini) {
      size_scale *= 0.75f;
    }
  }

  // 缩放绕整串的顶边中点进行（maplegd DamageNumber._origin）。
  const float node_x =
      std::round(start_x + origin_x * (1.0f - size_scale) + offset_x);
  const float node_y = std::round(start_y + offset_y);
  auto draw_piece = [&](SDL_Texture* texture, float dx, float dy) {
    SDL_FRect pos_rect{
        .x = node_x + dx * size_scale,
        .y = node_y + dy * size_scale,
        .w = static_cast<float>(texture->w) * size_scale,
        .h = static_cast<float>(texture->h) * size_scale,
    };
    if (SDL_HasRectIntersectionFloat(&pos_rect, &camera)) {
      pos_rect.x -= camera.x;
      pos_rect.y -= camera.y;
      SDL_SetTextureAlphaMod(texture, static_cast<Uint8>(alpha));
      Window::Render(texture, nullptr, &pos_rect);
      SDL_SetTextureAlphaMod(texture, 255);
    }
  };

  // 暴击底图 NoCri1/effect：相对整串起点 (-31, -12)，画在数字后面。
  if (critical) {
    if (auto* crit_effect =
            WzResource::effect_->find(u"BasicEff.img/NoCri1/effect");
        crit_effect != nullptr) {
      if (auto* texture = WzResource::LoadTexture(crit_effect);
          texture != nullptr) {
        draw_piece(texture, -31.0f, -12.0f);
      }
    }
  }

  for (size_t i = 0; i < digits.size(); ++i) {
    const auto& digit = digits[i];
    // 交替的基线：偶数位抬 4、奇数位抬 1，再各随机多抬 0/1 px。
    uint32_t h = static_cast<uint32_t>(d_data.num) ^
                 static_cast<uint32_t>(g_effect.index) * 2654435761u ^
                 static_cast<uint32_t>(i) * 2246822519u;
    h ^= h >> 16;
    const int base_raise = (i % 2 == 0) ? 4 : 1;
    const int top = tallest - base_raise - static_cast<int>(h & 1u) -
                    digit.texture->h;
    draw_piece(digit.texture, static_cast<float>(lefts[i]),
               static_cast<float>(top));
  }
}

void EffectRenderSystem::RenderSkiUse(SDL_FPoint pos, GameEffect& g_effect,
                                      bool flip) {
  auto ski_node = SkillGameInstance::LoadSkiNode(g_effect.id);
  if (g_effect.order.has_value()) {
    ski_node =
        ski_node->get_child("effect" + std::to_string(g_effect.order.value()));
  } else {
    ski_node = ski_node->get_child(u"effect");
  }
  auto index = std::to_string(g_effect.index);
  auto texture_node = ski_node->get_child(index);
  auto texture = WzResource::LoadTexture(texture_node);
  auto origin = WzResource::LoadFpoint(texture_node->get_child(u"origin"));
  auto x = pos.x;
  auto y = pos.y;
  if (g_effect.pos.has_value()) {
    x = g_effect.pos->x;
    y = g_effect.pos->y;
    flip = g_effect.flip.value();
  }
  SDL_FRect pos_rect = {
      .x = x - origin.x,
      .y = y - origin.y,
      .w = static_cast<float>(texture->w),
      .h = static_cast<float>(texture->h),
  };
  if (flip == 1) {
    pos_rect.x = x;
    pos_rect.x = (pos_rect.x - (texture->w - origin.x));
  }
  auto& camera = CameraGameInstance::camera_;
  if (SDL_HasRectIntersectionFloat(&pos_rect, &camera)) {
    pos_rect.x -= camera.x;
    pos_rect.y -= camera.y;
    DrawSkillTexture(texture, pos_rect, (SDL_FlipMode)flip);
  }
}

void EffectRenderSystem::RenderSkiAffected(SDL_FPoint pos, GameEffect& g_effect,
                                           bool flip) {
  auto ski_node = SkillGameInstance::LoadSkiNode(g_effect.id);
  if (!ski_node->get_child(u"affected")) {
    return;
  }
  ski_node = ski_node->get_child(u"affected");
  auto index = std::to_string(g_effect.index);
  auto texture_node = ski_node->get_child(index);
  auto texture = WzResource::LoadTexture(texture_node);
  auto origin = WzResource::LoadFpoint(texture_node->get_child(u"origin"));
  SDL_FRect pos_rect = {
      .x = pos.x - origin.x,
      .y = pos.y - origin.y,
      .w = static_cast<float>(texture->w),
      .h = static_cast<float>(texture->h),
  };
  if (flip == 1) {
    pos_rect.x = pos.x;
    pos_rect.x = (pos_rect.x - (texture->w - origin.x));
  }
  auto& camera = CameraGameInstance::camera_;
  if (SDL_HasRectIntersectionFloat(&pos_rect, &camera)) {
    pos_rect.x -= camera.x;
    pos_rect.y -= camera.y;
    DrawSkillTexture(texture, pos_rect, (SDL_FlipMode)flip);
  }
}

void EffectRenderSystem::RenderSkiHit(SDL_FPoint pos, GameEffect& g_effect,
                                      bool flip) {
  auto now = Window::dt_time_;
  if (g_effect.delay >= now) {
    return;
  }
  auto ski_node = SkillGameInstance::LoadSkiNode(g_effect.id);
  if (ski_node->find(u"hit/0")) {
    ski_node = ski_node->find(u"hit/0");
  } else {
    ski_node = SkillGameInstance::LoadSkiLevelNode(g_effect.id, g_effect.lv);
    if (ski_node == nullptr) {
      return;
    }
    ski_node = ski_node->find(u"hit/0");
  }
  if (ski_node == nullptr) {
    return;
  }
  auto index = std::to_string(g_effect.index);
  auto texture_node = ski_node->get_child(index);
  if (texture_node == nullptr) {
    return;
  }
  auto texture = WzResource::LoadTexture(texture_node);
  if (texture_node->type == wz::Type::UOL) {
    texture_node =
        static_cast<wz::Property<wz::WzUOL>*>(texture_node)->get_uol();
  }
  auto origin = WzResource::LoadFpoint(texture_node->get_child(u"origin"));
  SDL_FRect pos_rect = {
      .x = pos.x - origin.x + g_effect.pos->x,
      .y = pos.y - origin.y + g_effect.pos->y,
      .w = static_cast<float>(texture->w),
      .h = static_cast<float>(texture->h),
  };
  if (flip == 1) {
    pos_rect.x = pos.x;
    pos_rect.x = (pos_rect.x - (texture->w - origin.x));
  }
  auto& camera = CameraGameInstance::camera_;
  if (SDL_HasRectIntersectionFloat(&pos_rect, &camera)) {
    pos_rect.x -= camera.x;
    pos_rect.y -= camera.y;
    DrawSkillTexture(texture, pos_rect, (SDL_FlipMode)flip);
  }
}

bool EffectRenderSystem::RenderCustom(SDL_FPoint pos, GameEffect& g_effect,
                                      bool flip) {
  auto skills = SkillGameInstance::Skis();
  if (skills.contains(g_effect.id)) {
    return skills.at(g_effect.id).effect(pos, &g_effect, flip);
  }
  return false;
}

void EffectRenderSystem::RenderSkiRegion(GameEffect& g_effect) {
  auto rski = std::any_cast<GameRegionSkill>(&g_effect.data);
  auto id = rski->id;
  auto ski_node = SkillGameInstance::LoadSkiNode(id);
  if (ski_node->find(u"special/x")) {
    // 311002,
    auto special = ski_node->get_child(u"special");
    auto x = static_cast<wz::Property<int>*>(special->find(u"x"))->get();
    auto y = static_cast<wz::Property<int>*>(special->find(u"y"))->get();
    auto fall = static_cast<wz::Property<int>*>(special->find(u"fall"))->get();
    auto start =
        static_cast<wz::Property<int>*>(special->find(u"start"))->get();
    auto interval =
        static_cast<wz::Property<int>*>(special->find(u"interval"))->get();
    auto count =
        static_cast<wz::Property<int>*>(special->find(u"count"))->get();
    auto duration =
        static_cast<wz::Property<int>*>(special->find(u"duration"))->get();
  } else {
  }
  return;
}

bool EffectRenderSystem::Render(SDL_FPoint pos, GameEffect& g_effect,
                                bool flip) {
  bool r = true;
  switch (g_effect.type) {
    case GameEffect::EffectType::kEffect: {
      RenderEffect(pos, g_effect);
      break;
    }
    case GameEffect::EffectType::kDamage: {
      RenderDamage(pos, g_effect);
      break;
    }
    case GameEffect::EffectType::kSkillUse: {
      RenderSkiUse(pos, g_effect, flip);
      break;
    }
    case GameEffect::EffectType::kSkillAffected: {
      RenderSkiAffected(pos, g_effect, flip);
      break;
    }
    case GameEffect::EffectType::kMobSkillAffected: {
      RenderMobSkillAffected(pos, g_effect, flip);
      break;
    }
    case GameEffect::EffectType::kSkillHit: {
      RenderSkiHit(pos, g_effect, flip);
      break;
    }
    case GameEffect::EffectType::kSkillCustom: {
      r = RenderCustom(pos, g_effect, flip);
      break;
    }
    default: {
      break;
    }
  }

  return r;
}

bool EffectRenderSystem::RenderMobEffects(GameMob& g_mob, bool front) {
  auto& v = g_mob.effect;
  for (auto& e : v) {
    if (e.z.has_value() && e.z.value() == front) {
      Render(g_mob.pos, e, g_mob.flip);
    }
  }
  return true;
}

bool EffectRenderSystem::RenderCharacterEffects(GameCharacter* g_character,
                                                bool front) {
  auto& effect = g_character->effect;
  // Options 的 My / Other Skill Opacity：只影响角色技能特效（见 DrawSkillTexture）。
  const bool mine = g_character == &CharacterGameInstance::self_;
  const uint8_t percent = OptionUiSystem::SkillAlphaPercent(mine);
  g_skill_alpha =
      static_cast<uint8_t>(std::max(1, 255 * static_cast<int>(percent) / 100));
  for (auto it = effect.begin(); it != effect.end();) {
    auto& e = *it;
    if (e.z.has_value() && e.z.value() == front) {
      // 怪物技能 debuff 的 affected 按 v95 CUser::LoadLayer 的 pos 决定挂点：
      //   1 = 脸部/头顶锚点（封印/黑暗/虚弱/眩晕/中毒/减速）；
      //   0(缺省)/3 = 人物原点（诅咒 124 等）；
      //   2 = 身体矩形中心（本地数据里没有该类 debuff，退化到原点）。
      SDL_FPoint pos = g_character->pos;
      if (e.type == GameEffect::EffectType::kMobSkillAffected) {
        const uint8_t affected_pos = e.order.has_value() ? e.order.value() : 0;
        if (affected_pos == 1) {
          if (auto face = CharacterGameInstance::LoadFaceOrigin(*g_character)) {
            // 095 翻面时面部锚点 x 取反（FixCharacterPosition 里 -ptBrow.x）。
            pos.x += g_character->flip == 1 ? -face->x : face->x;
            pos.y += face->y;
          }
        }
      }
      auto r = Render(pos, e, g_character->flip);
      if (r == false) {
        it = effect.erase(it);
        continue;
      }
    }
    ++it;
  }
  g_skill_alpha = 255;
  return true;
}

bool EffectRenderSystem::Render(GameEffect& g_effect) {
  const auto& pos = g_effect.pos.value();
  const auto& flip = g_effect.flip.value();
  EffectRenderSystem::Render(pos, g_effect, flip);
  return true;
}

}  // namespace sdlms
