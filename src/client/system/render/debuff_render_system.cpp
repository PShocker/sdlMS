#include "src/client/system/render/debuff_render_system.h"

#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/game_instance/trap_game_instance.h"
#include "src/client/system/logic/mob_logic_system.h"
#include "src/client/window/window.h"
#include "src/common/wz/wz_resource.h"
#include "src/common/wz/wz_value.h"

#include <SDL3/SDL_rect.h>
#include <wz/Node.h>
#include <wz/Property.h>

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

namespace {

// maplegd SkillData.mob_effect_pos：读取技能 "mob" 或 "mob/loop" 上的 pos。
// 没学到来源技能（src_skill == 0）或技能没有 mob 节点时返回 nullopt；有 mob
// 节点但没有 pos 时按 maplegd 导出器的规则取 0（怪物位置）。
std::optional<int> LoadSkillMobEffectPos(uint32_t skill_id) {
  if (skill_id == 0) {
    return std::nullopt;
  }
  auto* skill = SkillGameInstance::LoadSkiNode(skill_id);
  if (skill == nullptr) {
    return std::nullopt;
  }
  auto* mob = skill->get_child(u"mob");
  if (mob == nullptr) {
    return std::nullopt;
  }
  auto read_pos = [](wz::Node* node) -> std::optional<int> {
    auto* pos = node->get_child(u"pos");
    if (pos == nullptr || pos->type != wz::Type::Int) {
      return std::nullopt;
    }
    return static_cast<wz::Property<int32_t>*>(pos)->get();
  };
  if (auto pos = read_pos(mob); pos.has_value()) {
    return pos;
  }
  if (auto* loop = mob->get_child(u"loop"); loop != nullptr) {
    if (auto pos = read_pos(loop); pos.has_value()) {
      return pos;
    }
  }
  return 0;
}

// 来源缺失时的兜底：本工程当前画出来的 debuff 技能在 WZ 里的 pos 都是
// 按类型一致的（slow/disorder = 身体中心，其余 = 头部），与 maplegd 对齐。
int DefaultMobEffectPos(GameDebuff::DebuffType type) {
  switch (type) {
    case GameDebuff::DebuffType::kSlow:
    case GameDebuff::DebuffType::kDisorder:
      return 3;
    case GameDebuff::DebuffType::kDizz:
    case GameDebuff::DebuffType::kThreaten:
    case GameDebuff::DebuffType::kBurn:
    case GameDebuff::DebuffType::kPoison:
      return 2;
    default:
      return 0;
  }
}

SDL_FPoint MobEffectPos(GameMob& mob, int pos_type) {
  SDL_FPoint pos = mob.pos;
  if (pos_type == 2) {
    // maplegd 把特效挂在 mob.sprite 下，随 sprite.scale.x 一起镜像：
    // 朝右（flip）时头部 x 也要镜像，y 不变。
    if (auto head = MobLogicSystem::LoadHead(mob); head.has_value()) {
      pos.x += mob.flip ? -head->x : head->x;
      pos.y += head->y;
    }
  } else if (pos_type == 3) {
    // maplegd BodyAttack.get_frame_bounds 的 lt/rb 中心；LoadRect 已按
    // 朝向镜像，直接取当前帧身体矩形中心即可。
    if (auto rect = MobLogicSystem::LoadRect(mob); rect.has_value()) {
      pos.x = rect->x + rect->w * 0.5f;
      pos.y = rect->y + rect->h * 0.5f;
    }
  }
  return pos;
}

struct SkillEffectFrame {
  wz::Node* node = nullptr;
  uint64_t delay = 120;
};

std::vector<SkillEffectFrame> CollectSkillEffectFrames(wz::Node* animation) {
  std::vector<std::pair<int, wz::Node*>> indexed;
  if (animation == nullptr || animation->get_children() == nullptr) {
    return {};
  }
  for (const auto& [key, list] : *animation->get_children()) {
    if (list.empty() || list[0] == nullptr) {
      continue;
    }
    int index = -1;
    try {
      index = std::stoi(std::string{key.begin(), key.end()});
    } catch (...) {
      continue;
    }
    if (index < 0) {
      continue;
    }
    auto* frame = WzResolveFrame(list[0]);
    if (frame == nullptr) {
      continue;
    }
    indexed.emplace_back(index, frame);
  }
  std::sort(indexed.begin(), indexed.end(),
            [](const auto& a, const auto& b) { return a.first < b.first; });
  std::vector<SkillEffectFrame> frames;
  for (const auto& [index, node] : indexed) {
    SkillEffectFrame frame;
    frame.node = node;
    frame.delay = static_cast<uint64_t>(
        std::max(1, WzGetInt(node->get_child(u"delay"), 120)));
    frames.push_back(frame);
  }
  return frames;
}

uint64_t SkillEffectTotal(const std::vector<SkillEffectFrame>& frames) {
  uint64_t total = 0;
  for (const auto& frame : frames) {
    total += frame.delay;
  }
  return total;
}

wz::Node* SkillEffectFrameAt(const std::vector<SkillEffectFrame>& frames,
                             uint64_t elapsed) {
  uint64_t at = 0;
  for (const auto& frame : frames) {
    at += frame.delay;
    if (elapsed < at) {
      return frame.node;
    }
  }
  return frames.empty() ? nullptr : frames.back().node;
}

bool DrawSkillEffectFrame(wz::Node* frame, SDL_FPoint pos, bool flip = false) {
  if (frame == nullptr) {
    return false;
  }
  auto* texture = WzResource::LoadTexture(frame);
  if (texture == nullptr) {
    return false;
  }
  auto origin = WzResource::LoadFpoint(frame->get_child(u"origin"));
  SDL_FRect rect = {
      .x = flip ? pos.x - (static_cast<float>(texture->w) - origin.x)
                : pos.x - origin.x,
      .y = pos.y - origin.y,
      .w = static_cast<float>(texture->w),
      .h = static_cast<float>(texture->h),
  };
  auto& camera = CameraGameInstance::camera_;
  if (SDL_HasRectIntersectionFloat(&rect, &camera)) {
    rect.x -= camera.x;
    rect.y -= camera.y;
    Window::RenderRotated(texture, nullptr, &rect, 0, nullptr,
                          flip ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE);
  }
  return true;
}

// maplegd MobStatEffects.refresh：按 source skill 的 mob/pre + mob/loop 画。
// pre 只播一次，之后循环 loop（没有 loop 时用 mob 自己的帧）。
bool RenderSkillMobEffect(uint32_t skill_id, uint64_t start, SDL_FPoint pos,
                          bool flip) {
  auto* skill = SkillGameInstance::LoadSkiNode(skill_id);
  if (skill == nullptr) {
    return false;
  }
  auto* mob = skill->get_child(u"mob");
  if (mob == nullptr) {
    return false;
  }
  auto* pre_node = mob->get_child(u"pre");
  auto* loop_node = mob->get_child(u"loop");
  if (loop_node == nullptr) {
    loop_node = mob;
  }
  auto pre_frames = CollectSkillEffectFrames(pre_node);
  auto loop_frames = CollectSkillEffectFrames(loop_node);
  if (pre_frames.empty() && loop_frames.empty()) {
    return false;
  }
  const uint64_t now = Window::dt_now_;
  uint64_t elapsed = now > start ? now - start : 0;
  if (!pre_frames.empty()) {
    const uint64_t pre_total = SkillEffectTotal(pre_frames);
    if (elapsed < pre_total) {
      return DrawSkillEffectFrame(SkillEffectFrameAt(pre_frames, elapsed), pos,
                                  flip);
    }
    elapsed -= pre_total;
  }
  if (!loop_frames.empty()) {
    const uint64_t loop_total = SkillEffectTotal(loop_frames);
    if (loop_total > 0) {
      elapsed %= loop_total;
    }
    return DrawSkillEffectFrame(SkillEffectFrameAt(loop_frames, elapsed), pos,
                                flip);
  }
  return false;
}

}  // namespace

void DebuffRenderSystem::Render(GameDebuff::DebuffType type, SDL_FPoint pos,
                                bool flip) {
  wz::Node* n;
  switch (type) {
    case GameDebuff::DebuffType::kDizz: {
      // 新资源里这张图的条目名是 Attacktype.img（小写 t）。
      // 帧在 level/<n>/mob 下；直接取 level/1 会在 get_child(index) 得到空指针。
      static auto node =
          WzResource::skill_->find(u"Attacktype.img/1001/level/1/mob");
      n = node;
      break;
    }
    case GameDebuff::DebuffType::kSlow: {
      static auto root = WzResource::skill_->find(u"210.img/skill/2101002/mob");
      if (root == nullptr) {
        return;
      }
      constexpr uint32_t kFrameCount = 5;
      constexpr uint64_t kFrameMs = 100;
      const uint32_t index =
          static_cast<uint32_t>((Window::dt_now_ / kFrameMs) % kFrameCount);
      auto* frame = root->get_child(std::to_string(index));
      if (frame == nullptr) {
        return;
      }
      DrawSkillEffectFrame(frame, pos, flip);
      return;
    }
    case GameDebuff::DebuffType::kDisorder: {
      // Disorder 使用技能自带的 mob 动画，循环播放。
      static auto root = WzResource::skill_->find(u"400.img/skill/4001000/mob");
      if (root == nullptr) {
        return;
      }
      constexpr uint32_t kFrameCount = 10;
      constexpr uint64_t kFrameMs = 100;
      const uint32_t index =
          static_cast<uint32_t>((Window::dt_now_ / kFrameMs) % kFrameCount);
      auto* frame = root->get_child(std::to_string(index));
      if (frame == nullptr) {
        return;
      }
      DrawSkillEffectFrame(frame, pos, flip);
      return;
    }
    case GameDebuff::DebuffType::kThreaten: {
      static auto root = WzResource::skill_->find(u"120.img/skill/1201004/mob");
      if (root == nullptr) {
        return;
      }
      constexpr uint32_t kFrameCount = 8;
      constexpr uint64_t kFrameMs = 100;
      const uint32_t index =
          static_cast<uint32_t>((Window::dt_now_ / kFrameMs) % kFrameCount);
      auto* frame = root->get_child(std::to_string(index));
      if (frame == nullptr) {
        return;
      }
      DrawSkillEffectFrame(frame, pos, flip);
      return;
    }
    case GameDebuff::DebuffType::kBurn: {
      static auto root = WzResource::skill_->find(u"210.img/skill/2101003/mob");
      if (root == nullptr) {
        return;
      }
      constexpr uint32_t kFrameCount = 6;
      constexpr uint64_t kFrameMs = 100;
      const uint32_t index =
          static_cast<uint32_t>((Window::dt_now_ / kFrameMs) % kFrameCount);
      auto* frame = root->get_child(std::to_string(index));
      if (frame == nullptr) {
        return;
      }
      DrawSkillEffectFrame(frame, pos, flip);
      return;
    }
    case GameDebuff::DebuffType::kPoison: {
      static auto root = WzResource::skill_->find(u"210.img/skill/2101004/mob");
      if (root == nullptr) {
        return;
      }
      constexpr uint32_t kFrameCount = 5;
      constexpr uint64_t kFrameMs = 100;
      const uint32_t index =
          static_cast<uint32_t>((Window::dt_now_ / kFrameMs) % kFrameCount);
      auto* frame = root->get_child(std::to_string(index));
      if (frame == nullptr) {
        return;
      }
      DrawSkillEffectFrame(frame, pos, flip);
      return;
    }
    default: {
      return;
    }
  }
  if (n == nullptr) {
    return;
  }
  auto delays = TrapGameInstance::LoadAnimateDelays(n);
  auto data = TrapGameInstance::LoadAnimateIndex(delays);
  auto index = data.index;
  n = n->get_child(std::to_string(index));
  if (n == nullptr) {
    return;
  }
  DrawSkillEffectFrame(n, pos, flip);
}

void DebuffRenderSystem::RenderCharacter(GameCharacter& character) {
  for (auto k : character.debuffs | std::views::keys) {
    Render(k, character.pos);
  }
}

void DebuffRenderSystem::RenderMob(GameMob& mob) {
  // maplegd IndieSlow：每个来源各播自己的 mob/pre + mob/loop。
  for (const auto& [src, debuff] : mob.slows) {
    const auto skill_pos = LoadSkillMobEffectPos(src);
    const int pos_type = skill_pos.has_value()
                             ? *skill_pos
                             : DefaultMobEffectPos(
                                   GameDebuff::DebuffType::kSlow);
    const SDL_FPoint pos = MobEffectPos(mob, pos_type);
    if (RenderSkillMobEffect(src, debuff.start, pos, mob.flip)) {
      continue;
    }
    Render(GameDebuff::DebuffType::kSlow, pos, mob.flip);
  }
  for (const auto& [type, debuff] : mob.debuffs) {
    const auto skill_pos = LoadSkillMobEffectPos(debuff.src_skill);
    const int pos_type =
        skill_pos.has_value() ? *skill_pos : DefaultMobEffectPos(type);
    const SDL_FPoint pos = MobEffectPos(mob, pos_type);
    if (debuff.src_skill != 0 &&
        RenderSkillMobEffect(debuff.src_skill, debuff.start, pos, mob.flip)) {
      continue;
    }
    Render(type, pos, mob.flip);
  }
}

void DebuffRenderSystem::RenderMobBuff(GameMob& mob) {
  struct IconVisual {
    wz::Node* frame = nullptr;
    int pos_type = 0;
    float width = 0.0f;
    float origin_x = 0.0f;
  };
  struct Group {
    int pos_type = 0;
    std::vector<IconVisual> icons;
  };

  const uint64_t now = Window::dt_now_;
  std::vector<Group> groups;
  for (const auto& [slot, buff] : mob.self_buffs) {
    (void)slot;
    if (buff.skill_id == 0) {
      continue;
    }
    if (buff.end != 0 && buff.end <= now) {
      continue;
    }
    auto* level =
        SkillGameInstance::LoadMobSkillLevelNode(buff.skill_id, buff.skill_lv);
    if (level == nullptr) {
      continue;
    }
    // 原版 ShowAffectedSkill 用的是 MobSkill 等级的 mob 节点（不是 effect，
    // 也不是给玩家用的 affected）。它通常是单帧 canvas，pos=2 表示头顶。
    auto* mob_art = WzResolveFrame(level->get_child(u"mob"));
    if (mob_art == nullptr) {
      continue;
    }
    wz::Node* frames_root = mob_art;
    if (mob_art->type != wz::Type::Canvas &&
        WzGetFrame(mob_art, 0) == nullptr) {
      if (auto* loop = WzResolveFrame(mob_art->get_child(u"loop"));
          loop != nullptr) {
        frames_root = loop;
      }
    }
    auto frames = CollectSkillEffectFrames(frames_root);
    if (frames.empty() && mob_art->type == wz::Type::Canvas) {
      frames.push_back(SkillEffectFrame{mob_art, 120});
    }
    if (frames.empty()) {
      continue;
    }
    int pos_type = WzGetInt(mob_art->get_child(u"pos"), -1);
    if (pos_type < 0) {
      pos_type = WzGetInt(frames_root->get_child(u"pos"), 0);
    }
    const uint64_t elapsed = now > buff.start ? now - buff.start : 0;
    const uint64_t total = SkillEffectTotal(frames);
    const uint64_t at = total > 0 ? elapsed % total : 0;
    auto* frame = SkillEffectFrameAt(frames, at);
    if (frame == nullptr) {
      continue;
    }
    auto* texture = WzResource::LoadTexture(frame);
    if (texture == nullptr) {
      continue;
    }
    auto origin = WzResource::LoadFpoint(frame->get_child(u"origin"));
    IconVisual icon{frame, pos_type, static_cast<float>(texture->w),
                    origin.x};
    Group* group = nullptr;
    for (auto& candidate : groups) {
      if (candidate.pos_type == pos_type) {
        group = &candidate;
        break;
      }
    }
    if (group == nullptr) {
      groups.push_back(Group{pos_type, {}});
      group = &groups.back();
    }
    group->icons.push_back(icon);
  }

  // 多个自增益图标并列显示：按图标实际宽度排成一行，以挂点为中心，
  // 图标间留 2px 空隙。单个图标仍落在原挂点上，不改变原来的位置。
  for (const auto& group : groups) {
    const SDL_FPoint base = MobEffectPos(mob, group.pos_type);
    const size_t count = group.icons.size();
    std::vector<float> anchors(count, base.x);
    if (count > 1) {
      constexpr float kGap = 2.0f;
      std::vector<float> left(count, 0.0f);
      std::vector<float> rel(count, 0.0f);
      for (size_t i = 0; i < count; ++i) {
        const IconVisual& icon = group.icons[i];
        left[i] = mob.flip ? -(icon.width - icon.origin_x) : -icon.origin_x;
        if (i > 0) {
          const IconVisual& previous = group.icons[i - 1];
          rel[i] = rel[i - 1] +
                   (left[i - 1] + previous.width - left[i]) + kGap;
        }
      }
      const float min_x = rel.front() + left.front();
      const float max_x =
          rel.back() + left.back() + group.icons.back().width;
      const float shift = base.x - (min_x + max_x) * 0.5f;
      for (size_t i = 0; i < count; ++i) {
        anchors[i] = shift + rel[i];
      }
    }
    for (size_t i = 0; i < count; ++i) {
      DrawSkillEffectFrame(group.icons[i].frame,
                           SDL_FPoint{anchors[i], base.y}, mob.flip);
    }
  }
}

}  // namespace sdlms
