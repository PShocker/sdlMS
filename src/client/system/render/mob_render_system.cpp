#include "src/client/system/render/mob_render_system.h"

#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/system/logic/mob_logic_system.h"
#include "src/client/system/ui/option_ui_system.h"
#include "src/client/system/render/debuff_render_system.h"
#include "src/client/system/render/effect_render_system.h"
#include "src/client/system/render/gauge_render_system.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/wz/wz_resource.h"

#include <wz/Property.h>

#include <algorithm>
#include <string>
#include <vector>

namespace sdlms {

namespace {

// 动作节点下的纯数字帧数：攻击动作在帧之外还挂着 info 子节点，
// 直接 children_count() 会多算一帧，ani_index 走到 info 上就取不到画布。
int32_t CountFrameChildren(wz::Node* action_node) {
  if (action_node == nullptr) {
    return 0;
  }
  int32_t count = 0;
  for (auto&& [name, nodes] : action_node->children) {
    (void)nodes;
    if (!name.empty() && name[0] >= u'0' && name[0] <= u'9') {
      ++count;
    }
  }
  return count;
}

// 怪物模板 info 的整型字段（缺键或类型不对时给默认值）。
int32_t MobInfoInt(wz::Node* info, const char16_t* key, int32_t def) {
  if (info == nullptr) {
    return def;
  }
  auto* node = info->get_child(key);
  if (node == nullptr || node->type != wz::Type::Int) {
    return def;
  }
  return static_cast<wz::Property<int32_t>*>(node)->get();
}

// 095 CMobTemplate::IsLevelVisible：名签上的等级徽章什么时候画
// （IsLevelVisible_659140.c）。hideLevel / hideHP / hideName / boss 任一非 0 都不画；
// 模板 id ≥ 9000000 也不画，但 94xxxxx / 96xxxxx 例外（id / 100000 == 94 或 96）。
bool IsMobLevelVisible(wz::Node* info, const std::u16string& id) {
  if (MobInfoInt(info, u"hideLevel", 0) != 0 ||
      MobInfoInt(info, u"hideHP", 0) != 0 ||
      MobInfoInt(info, u"hideName", 0) != 0 ||
      MobInfoInt(info, u"boss", 0) != 0) {
    return false;
  }
  int32_t template_id = 0;
  for (auto c : id) {
    if (c < u'0' || c > u'9') {
      return true;  // 非纯数字 id 不套这条规则
    }
    template_id = template_id * 10 + static_cast<int32_t>(c - u'0');
  }
  if (template_id / 1000000 != 9) {
    return true;
  }
  const int32_t prefix = template_id / 100000;
  return prefix == 94 || prefix == 96;
}

}  // namespace

bool MobRenderSystem::RenderMob(GameMob& g_mob) {
  // 召唤出场：还没到现身时刻就完全不画（maplegd _summon 的 hold）。
  if (g_mob.appear_at != 0 && Window::dt_now_ < g_mob.appear_at) {
    return false;
  }
  auto action_type = MobLogicSystem::LoadActionType(g_mob.action);
  if (action_type == MobLogicSystem::ActionEnum::kRevive) {
    return false;
  }
  // 2311004 末日：morph 期间用 0000003 的外观渲染（逻辑仍是原怪物）。
  if (!g_mob.morph_id.empty() &&
      (g_mob.morph_end == 0 || Window::dt_time_ >= g_mob.morph_end)) {
    g_mob.morph_id.clear();
    g_mob.morph_end = 0;
  }
  auto mob_node = MobGameInstance::LoadLinkMobNode(
      g_mob.morph_id.empty() ? g_mob.id : g_mob.morph_id);
  if (mob_node == nullptr) {
    return false;
  }

  auto action_node = mob_node->get_child(g_mob.action);
  if (action_node == nullptr) {
    // 兜底：动作名在 WZ 里不存在时退回 stand/fly，不让怪物整只消失。
    action_node = mob_node->get_child(u"stand");
    if (action_node == nullptr) {
      action_node = mob_node->get_child(u"fly");
    }
  }
  if (action_node == nullptr) {
    return false;
  }

  bool zigzag = action_node->get_child(u"zigzag") == nullptr ? false : true;
  int32_t canvas_count = CountFrameChildren(action_node);
  if (canvas_count <= 0) {
    return false;
  }
  std::string frame_index;
  if (zigzag && g_mob.ani_index >= canvas_count) {
    uint32_t period = 2 * (canvas_count - 1);
    uint32_t phase = g_mob.ani_index % period;
    uint32_t frame_i = (phase <= canvas_count - 1) ? phase : (period - phase);
    frame_index = std::to_string(frame_i);
  } else {
    frame_index = std::to_string(g_mob.ani_index);
  }

  mob_node = action_node->get_child(frame_index);
  if (mob_node == nullptr) {
    // 兜底：帧号超出数据（老存档/异常动作）时退回第 0 帧，
    // 宁可画错一帧也不要让整只怪凭空消失。
    mob_node = action_node->get_child(u"0");
  }
  if (mob_node == nullptr) {
    return false;
  }
  if (mob_node->type == wz::Type::UOL) {
    mob_node = static_cast<wz::Property<wz::WzUOL>*>(mob_node)->get_uol();
  }
  if (mob_node == nullptr || mob_node->type != wz::Type::Canvas) {
    return false;
  }
  if (mob_node->get_child(u"origin") == nullptr) {
    return false;
  }

  auto texture = WzResource::LoadTexture(mob_node);

  auto v =
      static_cast<wz::Property<wz::WzVec2D>*>(mob_node->get_child(u"origin"))
          ->get();
  auto origin = SDL_FPoint{static_cast<float>(v.x), static_cast<float>(v.y)};

  SDL_FRect pos_rect = {
      .x = g_mob.pos.x - origin.x,
      .y = g_mob.pos.y - origin.y,
      .w = static_cast<float>(texture->w),
      .h = static_cast<float>(texture->h),
  };
  if (g_mob.flip == 1) {
    pos_rect.x = g_mob.pos.x;
    pos_rect.x = (pos_rect.x - (texture->w - origin.x));
  }
  auto& camera = CameraGameInstance::camera_;
  if (SDL_HasRectIntersectionFloat(&pos_rect, &camera)) {
    pos_rect.x -= camera.x;
    pos_rect.y -= camera.y;
    SDL_SetTextureAlphaMod(texture, g_mob.alpha);
    // 095：冰冻通过 setcolormod 将怪物染成冰蓝色 0xA9E1FE。
    if (g_mob.debuffs.contains(GameDebuff::DebuffType::kFreeze)) {
      SDL_SetTextureColorMod(texture, 169, 225, 254);
    } else {
      SDL_SetTextureColorMod(texture, 255, 255, 255);
    }
    Window::RenderRotated(texture, nullptr, &pos_rect, 0,
                             nullptr, (SDL_FlipMode)g_mob.flip);
    // The texture is cached and shared, so the fade/tint must not leak out.
    SDL_SetTextureAlphaMod(texture, 255);
    SDL_SetTextureColorMod(texture, 255, 255, 255);
  }

  return true;
}

bool MobRenderSystem::RenderGauge(GameMob& g_mob) {
  // Enemy Info: 0 = No Labels, 1 = Name Only, 2 = HP Only, 3 = Name and HP
  auto enemy_info = OptionUiSystem::EnemyInfo();
  if (enemy_info == 0 || enemy_info == 1) {
    return false;
  }
  // maplegd MobInfoView._show_mob_info：hideHP 的怪物不显示血条。
  if (MobInfoInt(MobGameInstance::LoadMobInfo(g_mob.id), u"hideHP", 0) != 0) {
    return false;
  }
  if (g_mob.gauge.has_value()) {
    // 095 CMob::Update：普通怪血条在最后受击（m_tLastHitted）5 秒后隐藏。
    if (g_mob.gauge->last_hit == 0 ||
        Window::dt_now_ - g_mob.gauge->last_hit > 5000) {
      g_mob.gauge.reset();
      return false;
    }
    auto r = MobLogicSystem::LoadRect(g_mob);
    if (!r.has_value()) {
      return false;
    }
    auto pos = g_mob.pos;
    auto head = MobLogicSystem::LoadHead(g_mob);
    // 动作帧没有 head 标记时 LoadHead 返回 nullopt，直接解引用会读野指针。
    if (!head.has_value()) {
      return false;
    }
    pos.y = pos.y + head->y - 20;
    auto hp_percent_now = (float)g_mob.hp / g_mob.max_hp;
    hp_percent_now = std::max(0.0f, hp_percent_now);
    // 显示时间只由自己的命中续（HandleServerState 里按攻击者 client_id 判断），
    // 别人的伤害不再刷新这 5 秒窗口。
    g_mob.gauge->hp_percent =
        std::lerp(g_mob.gauge->hp_percent, hp_percent_now, 0.03);
    g_mob.gauge->hp_percent_now = hp_percent_now;
    GaugeRenderSystem::RenderMob(pos, g_mob.gauge.value());
    return true;
  }
  return false;
}

bool MobRenderSystem::RenderEffectBack(GameMob& g_mob) {
  return EffectRenderSystem::RenderMobEffects(g_mob, false);
}

void MobRenderSystem::RenderDebuff(GameMob& g_mob) {
  DebuffRenderSystem::RenderMob(g_mob);
}

void MobRenderSystem::RenderBuff(GameMob& g_mob) {
  DebuffRenderSystem::RenderMobBuff(g_mob);
}

// 怪物特效（v95 sEffect / sHit / areaWarning / MobSkill effect）
void MobRenderSystem::RenderMobEffect(GameMob& g_mob) {
  for (const auto& effect : MobGameInstance::effect_) {
    if (effect.mob_index != g_mob.index || effect.done) {
      continue;
    }
    if (Window::dt_now_ < effect.start) {
      continue;
    }
    auto* frame = MobGameInstance::LoadEffectFrameNode(effect, effect.index);
    if (frame == nullptr) {
      continue;
    }
    // 帧节点可能是 UOL：先解引用，非 canvas 且没有 _outlink 的直接跳过，
    // 避免 WzResource::LoadTexture 对非 canvas 节点 abort
    if (frame->type == wz::Type::UOL) {
      frame = static_cast<wz::Property<wz::WzUOL>*>(frame)->get_uol();
    }
    if (frame == nullptr) {
      continue;
    }
    if (frame->type != wz::Type::Canvas &&
        frame->get_child(u"_outlink") == nullptr) {
      continue;
    }
    SDL_Texture* texture = WzResource::LoadTexture(frame);
    if (texture == nullptr) {
      continue;
    }
    // origin 缺失时按 (0,0) 处理（LoadFpoint 不判空）
    auto* origin_node = frame->get_child(u"origin");
    if (origin_node != nullptr && origin_node->type == wz::Type::UOL) {
      origin_node = static_cast<wz::Property<wz::WzUOL>*>(origin_node)->get_uol();
    }
    SDL_FPoint origin{0.0f, 0.0f};
    if (origin_node != nullptr && origin_node->type == wz::Type::Vector2D) {
      origin = WzResource::LoadFpoint(origin_node);
    }
    float x = g_mob.pos.x + effect.ox;
    float y = g_mob.pos.y + effect.oy;
    // 飞行体（子弹）：按已飞时间在起点与终点之间插值
    if (effect.move_ms > 0) {
      const uint64_t elapsed = Window::dt_now_ - effect.start;
      const float t = std::clamp(
          static_cast<float>(elapsed) / static_cast<float>(effect.move_ms), 0.0f,
          1.0f);
      x = effect.mx + (effect.mx2 - effect.mx) * t;
      y = effect.my + (effect.my2 - effect.my) * t;
    }
    SDL_FRect pos_rect = {
        .x = x - origin.x,
        .y = y - origin.y,
        .w = static_cast<float>(texture->w),
        .h = static_cast<float>(texture->h),
    };
    if (effect.flip) {
      pos_rect.x = x - (texture->w - origin.x);
    }
    auto& camera = CameraGameInstance::camera_;
    if (SDL_HasRectIntersectionFloat(&pos_rect, &camera)) {
      pos_rect.x -= camera.x;
      pos_rect.y -= camera.y;
      Window::RenderRotated(texture, nullptr, &pos_rect, 0,
                               nullptr,
                               effect.flip ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE);
    }
  }
}

bool MobRenderSystem::Render(GameMob& g_mob) {
  RenderMob(g_mob);
  RenderMobEffect(g_mob);
  RenderEffectBack(g_mob);
  RenderDebuff(g_mob);
  RenderBuff(g_mob);
  RenderGauge(g_mob);
  RenderNametag(g_mob);
  // auto r = mob_logic_system::load_rect(g_mob);
  // if (r.has_value()) {
  //   SDL_FRect rr = r.value();
  //   auto &camera = camera_game_instance::camera;
  //   rr.x -= camera.x;
  //   rr.y -= camera.y;
  //   SDL_RenderFillRect(window::renderer, &rr);
  // }

  return true;
}

void MobRenderSystem::RenderNametag(const std::u16string& text, int32_t level,
                                    SDL_FPoint p) {
  if (text.empty()) {
    return;
  }
  // maplegd MobNameTag（decomp/spec/ui-drawing.md "Mobs"；095 CMob::MakeNameTag）：
  //   * 等级徽章 = Basic.img/ShowLevel/0 的 left("Lv.") + 各位数字 +
  //     ShowLevel/Bracket/right，首尾相接，宽度再 +1（levelW）；
  //   * 框宽 = 文字宽 + 5、框高 = 文字高 + 4、#000000 @ alpha 160，
  //     四个角各空 1 px；
  //   * 文字在 (框左 + 2, 框顶 + 2)；
  //   * 框在怪物 x 上居中，徽章往左挑出去，顶边在脚底下方 2 px。
  //   * 徽章在框顶下方 2 px（maplegd MobNameTag.BADGE_TOP），不是贴框顶。
  constexpr float kNameTagTop = 2.0f;
  constexpr float kTextInset = 2.0f;
  constexpr float kBadgeTop = 2.0f;
  const auto& camera = CameraGameInstance::camera_;
  // 字号沿用 sdlMS 全局名牌字号 13（SimSun，LoadLh() = 13、LoadAscent() = 11），
  // 对应 maplegd 的 Arial 12。
  Freetype::LoadSize(13);
  auto w = Freetype::LoadW(text);
  auto h = Freetype::LoadLh();

  // 徽章：level > 0 才有；任何一片取不到图就整枚不画（框退回纯文字宽）。
  std::vector<SDL_Texture*> badge;
  float level_w = 0.0f;
  if (level > 0) {
    auto add = [&](const std::u16string& key) {
      auto* texture = WzResource::LoadTexture(WzResource::ui_->find(key));
      if (texture == nullptr) {
        return false;
      }
      badge.push_back(texture);
      level_w += static_cast<float>(texture->w);
      return true;
    };
    bool ok = add(u"Basic.img/ShowLevel/0/left");
    for (auto c : std::to_string(level)) {
      ok = ok && add(u"Basic.img/ShowLevel/0/" +
                     std::u16string(1, static_cast<char16_t>(c)));
    }
    ok = ok && add(u"Basic.img/ShowLevel/Bracket/right");
    if (ok) {
      level_w += 1.0f;  // maplegd：levelW = 各片宽度之和 + 1
    } else {
      badge.clear();
      level_w = 0.0f;
    }
  }

  // 框高：maplegd 的 H = FONT_SIZE + 4 = 16（它的 Arial 12）。这里字号 13 → 17，
  // 而 SimSun 13 px 的 LoadLh() 恰好也等于 13（upem 256 / ascender 220 /
  // descender -36），所以 h + 4 与「字号 + 4」等价，且正好是
  // 2（上）+ 13（字）+ 2（下）上下对称。
  const float box_w = w + 5.0f;
  const float box_h = h + 4.0f;
  SDL_FRect plaque{
      p.x - box_w / 2 - level_w,
      p.y + kNameTagTop,
      box_w + level_w,
      box_h,
  };
  if (!SDL_HasRectIntersectionFloat(&plaque, &camera)) {
    return;
  }
  const float box_x = static_cast<float>((int)(p.x - box_w / 2 - camera.x));
  const float box_y = static_cast<float>((int)(p.y + kNameTagTop - camera.y));
  // 徽章从框左边往左排（右边缘贴框左缘，只隔 maplegd 那 1 px 的 levelW），
  // 纵坐标从框顶下移 BADGE_TOP = 2 px（maplegd：子节点位置 (x, 2)）。
  const float badge_y = box_y + kBadgeTop;
  float badge_x = box_x - level_w;
  for (auto* texture : badge) {
    SDL_FRect dst{badge_x, badge_y, static_cast<float>(texture->w),
                  static_cast<float>(texture->h)};
    Window::Render(texture, nullptr, &dst);
    badge_x += static_cast<float>(texture->w);
  }
  // 框体：顶行/底行左右各缩 1 px、中间行满宽 → 四个角各空 1 px。
  SDL_SetRenderDrawBlendMode(Window::renderer_, SDL_BLENDMODE_BLEND);
  SDL_SetRenderDrawColor(Window::renderer_, 0, 0, 0, 160);
  SDL_FRect row;
  row = {box_x + 1.0f, box_y, box_w - 2.0f, 1.0f};
  Window::FillRect(&row);
  row = {box_x, box_y + 1.0f, box_w, box_h - 2.0f};
  Window::FillRect(&row);
  row = {box_x + 1.0f, box_y + box_h - 1.0f, box_w - 2.0f, 1.0f};
  Window::FillRect(&row);
  // 文字的字面框顶部在 框顶 + 2；DrawLine 的 y 是行框顶、基线在 y + LoadLh()，
  // 所以再换算成「基线 = 框顶 + 2 + LoadAscent()」。
  Freetype::LoadColor(255, 255, 255, 255);
  Freetype::DrawLine(text, box_x + kTextInset,
                     box_y + kTextInset + Freetype::LoadAscent() - h);
}

bool MobRenderSystem::RenderNametag(GameMob& g_mob) {
  // 召唤出场：现身之前不画名签（和身体一起 hold）。
  if (g_mob.appear_at != 0 && Window::dt_now_ < g_mob.appear_at) {
    return false;
  }
  // Enemy Info: 0 = No Labels, 1 = Name Only, 2 = HP Only, 3 = Name and HP
  const auto enemy_info = OptionUiSystem::EnemyInfo();
  if (enemy_info == 0 || enemy_info == 2) {
    return false;
  }
  if (!g_mob.gauge.has_value()) {
    return false;
  }
  auto r = MobLogicSystem::LoadRect(g_mob);
  if (!r.has_value()) {
    return false;
  }
  auto* info = MobGameInstance::LoadMobInfo(g_mob.id);
  // maplegd MobInfoView：hideName 的怪物整条名签都不建。
  if (MobInfoInt(info, u"hideName", 0) != 0) {
    return false;
  }
  // 徽章等级：IsLevelVisible 为假时不画徽章（传 0）。
  const int32_t level =
      IsMobLevelVisible(info, g_mob.id) ? MobInfoInt(info, u"level", 0) : 0;
  auto mob_name = MobGameInstance::LoadMobName(g_mob.id);
  RenderNametag(mob_name, level, {g_mob.pos.x, g_mob.pos.y});
  return true;
}

}  // namespace sdlms
