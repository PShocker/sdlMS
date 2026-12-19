
#include "src/client/game/game_ball.h"
#include "src/client/game/game_character.h"
#include "src/client/game/game_effect.h"
#include "src/client/game/game_skill.h"
#include "src/client/game_instance/afterimage_game_instance.h"
#include "src/client/game_instance/ball_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/logic/effect_logic_system.h"
#include "src/client/system/render/effect_render_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/request/client_request.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_character_instance.h"
#include "src/server/server_instance/server_mob_instance.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>

#include <array>
#include <cstdint>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

namespace sdlms {

static void ComboAttack() {
  GameSkill g_skill;
  g_skill.climb = true;
  g_skill.id = u"1111000";

  struct DataPack {
    GameCharacter* c;
    std::array<float, 5> zoom = {0, 0, 0, 0, 0};
  };

  const static auto end_ski = [](GameCharacter* c) {
    if (c == nullptr) {
      auto& ccs = CharacterLogicSystem::ccs_;
      fbs::StateT st;
      st.state = fbs::StateEnum_BUFF_SKILL;
      st.val = 1111000;
      st.sub_val = 0;
      ccs.payload.push_back(std::make_unique<fbs::StateT>(st));
      c = &CharacterGameInstance::self_;
    }
    auto& eff = c->effect;
    std::erase_if(eff, [&](const auto& ef) { return ef.id == u"1111000"; });
  };

  g_skill.end = []() {
    auto& ski = SkillGameInstance::ski_;
    auto it = std::ranges::find_if(
        ski, [](const GameSkill& s) { return s.id == u"1111000"; });
    if (it != ski.end()) {
      ski.erase(it);
      end_ski(nullptr);
    }
    SkillGameInstance::combo_count_ = 0;
    SkillGameInstance::combo_max_ = 0;
    CharacterStatGameInstance::Update();
  };

  // 连击至少 1 时，所有攻击伤害 +x%（WZ x=5..20）。
  g_skill.buff_stat = [](int lv, SkillBuffStat& stat) {
    if (SkillGameInstance::combo_count_ > 0) {
      stat.damage_rate += std::max(
          0, static_cast<int>(SkillGameInstance::LoadSkiLevelInt(
                 u"1111000", static_cast<uint8_t>(std::max(1, lv)), u"x",
                 0)));
    }
  };

  g_skill.frame = []() { return; };

  g_skill.state = [](GameCharacter* c, int index) {
    if (index > 6) {
      return;
    }
    auto& eff = c->effect;
    bool find_ski = false;
    if (index > 1) {
      for (auto& e : eff) {
        if (e.id == u"1111000") {
          find_ski = true;
          const std::type_info& tp = e.data.type();
          if (tp == typeid(GameCharacter*) && index == 2) {
            DataPack dp;
            dp.c = c;
            dp.zoom[0] = 3;
            e.data = dp;
            break;
          }
          auto dp = std::any_cast<DataPack>(&e.data);
          dp->zoom[index - 2] = 3;
          break;
        }
      }
      if (!find_ski) {
        GameEffect e = {
            .id = u"1111000",
            .index = 0,
            .time = 0,
            .delay = Window::dt_now_,
            .lv = 1,
            .type = GameEffect::EffectType::kSkillCustom,
            .pos = std::nullopt,
            .z = false,
            .data = c,
        };
        DataPack dp;
        dp.c = c;
        std::ranges::fill_n(dp.zoom.begin(), index - 1, 1.0f);
        e.data = dp;
        eff.push_back(e);
      }
    } else {
      GameEffect e = {
          .id = u"1111000",
          .index = 0,
          .time = 0,
          .delay = Window::dt_now_,
          .lv = 1,
          .type = GameEffect::EffectType::kSkillCustom,
          .pos = std::nullopt,
          .z = false,
          .data = c,
      };
      eff.push_back(e);
    }
    if (c == &CharacterGameInstance::self_) {
      auto& ccs = CharacterLogicSystem::ccs_;
      fbs::StateT st;
      st.state = fbs::StateEnum_BUFF_SKILL;
      st.val = 1111000;
      st.sub_val = index;
      ccs.payload.push_back(std::make_unique<fbs::StateT>(st));
    }
  };

  g_skill.action = [g_skill](GameSkill* s, std::u16string ski_id) {
    if (ski_id.empty()) {
      return;
    }
    auto& sf = CharacterGameInstance::self_;
    auto& eff = sf.effect;
    for (auto& e : eff) {
      if (e.id == u"1111000") {
        const std::type_info& tp = e.data.type();
        if (tp == typeid(GameCharacter*)) {
          break;
        }
        auto dp = std::any_cast<DataPack>(&e.data);
        int i = 0;
        for (auto& f : dp->zoom) {
          if (f == 0) {
            break;
          }
          i++;
        }
        g_skill.state(&sf, i + 2);
        return;
      }
    }
    g_skill.state(&sf, 2);
    return;
  };

  g_skill.effect = [](SDL_FPoint p, GameEffect* e, bool f) {
    GameCharacter* g_character = nullptr;
    DataPack* dp = nullptr;

    const std::type_info& tp = e->data.type();
    if (tp == typeid(GameCharacter*)) {
      g_character = std::any_cast<GameCharacter*>(e->data);
    } else {
  
      dp = std::any_cast<DataPack>(&e->data);
      if (dp == nullptr) {
        return false;
      }
      g_character = dp->c;
    }
    if (g_character == nullptr) {
      return false;
    }
    if (e->lv == 0) {
      e->type = GameEffect::EffectType::kSkillUse;
      auto origin_data = e->data;
      e->data = g_character;
      if (EffectLogicSystem::RunSkillUse(*e)) {
        e->lv = 1;
      } else {
        EffectRenderSystem::RenderSkiUse(g_character->pos, *e,
                                         g_character->flip);
      }
      e->type = GameEffect::EffectType::kSkillCustom;
      e->data = origin_data;
    }
    static auto t = WzResource::LoadTexture(
        WzResource::skill_->find(u"111.img/skill/1111000/special/0"));

    auto x = g_character->pos.x - CameraGameInstance::camera_.x;
    auto y = g_character->pos.y - CameraGameInstance::camera_.y - 28;
    const auto origin = SDL_FPoint{36, 37};
    SDL_FRect pos_rect{
        x - origin.x,
        y - origin.y,
        static_cast<float>(t->w),
        static_cast<float>(t->h),
    };
    if (g_character->flip == 1) {
      pos_rect.x = x;
      pos_rect.x = (pos_rect.x - (t->w - origin.x));
    }
    Window::RenderRotated(t, nullptr, &pos_rect,
                             Window::dt_now_ / 10, nullptr, (SDL_FlipMode)0);
    if (dp) {
      static auto node =
          WzResource::skill_->find(u"111.img/skill/1111000/state");
      auto& z = dp->zoom;
      const int count = static_cast<int>(z.size());
      for (int i = 0; i < count; i++) {
        auto texture_node = node->get_child(std::to_string(i));
        auto t = WzResource::LoadTexture(texture_node);
        auto origin =
            WzResource::LoadFpoint(texture_node->get_child(u"origin"));

        // 每个 state 的角度：均匀分布 + 随时间旋转
        float angle =
            (2.0f * std::numbers::pi / count) * i + Window::dt_now_ / 800.0f;

        // 围绕原点 (x, y) 的圆周位置
        const float radius = 36.0f;
        float cx = x + radius * std::cos(angle);
        float cy = y + radius * std::sin(angle);

        auto& scale = z[i];
        if (scale == 0) {
          continue;
        }
        // 以 cx,cy 为中心摆放贴图（origin 是贴图的旋转/中心锚点）
        SDL_FRect pos_rect{
            cx - origin.x * scale,
            cy - origin.y * scale,
            static_cast<float>(t->w * scale),
            static_cast<float>(t->h * scale),
        };

        Window::RenderRotated(t, nullptr, &pos_rect,
                                 angle, nullptr, (SDL_FlipMode)0);
        scale -= 0.08;
        scale = std::max(scale, 1.0f);
      }
    }

    return true;
  };

  g_skill.use = [g_skill](uint64_t client_id, int ski_lv) mutable {
    auto& ski = SkillGameInstance::ski_;
    g_skill.end();
    g_skill.lv = ski_lv;
    g_skill.duration = 0;
    g_skill.destroy = 0;
    g_skill.start = 0;
    ski.push_back(g_skill);
    // 连击上限 y（3..5），开启时从 0 开始累积。
    SkillGameInstance::combo_max_ = std::max(
        1, static_cast<int>(SkillGameInstance::LoadSkiLevelInt(
               u"1111000", static_cast<uint8_t>(std::max(1, ski_lv)), u"y",
               3)));
    SkillGameInstance::combo_count_ = 0;
    CharacterStatGameInstance::Update();

    auto& sf = CharacterGameInstance::self_;
    auto ckt = SkillGameInstance::CreateSkillPayload(1111000, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);

    CharacterLogicSystem::RunAction(sf, u"alert4");
    auto& ccs = CharacterLogicSystem::ccs_;
    fbs::StateT st;
    st.state = fbs::StateEnum_BUFF_SKILL;
    st.val = 1111000;
    st.sub_val = 1;
    ccs.payload.push_back(std::make_unique<fbs::StateT>(st));
  };

  auto& skills = SkillGameInstance::Skis();
  skills[g_skill.id] = g_skill;
}

// 三转辅助函数（定义在文件后面），Shout 也要用。
namespace {

int SkillValue(const char16_t* id, int lv, const char16_t* key, int def);
bool RollPercent(int percent);
void ApplyMobDebuff(GameDebuff::DebuffType type, CheckMobs& cm,
                    uint64_t delay, uint64_t duration, int64_t sub_val = 0);

}  // namespace

static void Shout() {
  GameSkill g_skill;
  g_skill.id = u"1111003";
  g_skill.use = [](uint64_t client_id, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    CharacterLogicSystem::RunAction(sf, u"alert3");
    const auto id = u"1111003";
    const int mob_count =
        std::max(1, SkillGameInstance::LoadSkiMobCount(id, ski_lv));
    auto g_r = SkillGameInstance::LoadSkiR(u"1111003");
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, g_r, mob_count);
    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty()) {
      auto delay = SkillGameInstance::LoadSkiTime(sf);
      const int damage = std::max(0, SkillValue(id, ski_lv, u"damage", 30));
      // 1111003 Shout：单段伤害；x 是回避降低值（不是段数），
      // prop/time 是触发概率与持续秒数（见 h1 "回避率-2，持续5秒"）。
      const int attack_count =
          std::max(1, SkillGameInstance::LoadSkiAtkCount(id, ski_lv));
      const int x = std::max(0, SkillValue(id, ski_lv, u"x", 2));
      for (auto& data : cm.data) {
        data.hits.assign(attack_count, damage);
      }
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, delay);
      ClientRequest::SendToHost(cat);
      if (RollPercent(SkillValue(id, ski_lv, u"prop", 0))) {
        ApplyMobDebuff(GameDebuff::DebuffType::kAvoidDown, cm, delay,
                       static_cast<uint64_t>(
                           std::max(1, SkillValue(id, ski_lv, u"time", 5))) *
                           1000,
                       x);
      }
      // 连击开启时，命中后按 prop% 获得 2 点连击（h1 70%）。
      if (SkillGameInstance::IsComboActive() &&
          RollPercent(SkillValue(id, ski_lv, u"prop", 70))) {
        SkillGameInstance::AddCombo(2);
      }
    } else {
      SkillGameInstance::HandleMisses(cm, sf.pos,
                                      SkillGameInstance::LoadSkiTime(sf));
    }
    auto ckt = SkillGameInstance::CreateSkillPayload(cat, 1111003, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  auto& skills = SkillGameInstance::Skis();
  skills[g_skill.id] = g_skill;
}

// ---------------------------------------------------------------------------
// 三转十字军：强化 MP 恢复 / Panic / Coma / Armor Crash / Power Guard
// 数值全部读本地 Skill.wz 的 111.img/level/<lv>。
// ---------------------------------------------------------------------------

namespace {

// 给命中怪物施加减益（与 fp_wizard.cpp 的同名实现一致）。
void ApplyMobDebuff(GameDebuff::DebuffType type, CheckMobs& cm,
                    uint64_t delay, uint64_t duration, int64_t sub_val) {
  fbs::ClientMobDebuffT cmb;
  cmb.map_id = SceneSystemInstance::map_id_;
  for (auto& mob : cm.data) {
    auto it = MobGameInstance::data_.find(mob.mob.index);
    if (it == MobGameInstance::data_.end()) {
      continue;
    }
    if (!SkillGameInstance::MobDebuffAllowed(mob.mob, type)) {
      continue;
    }
    auto md = std::make_unique<fbs::MobDebuffT>();
    md->mob_index = mob.mob.index;
    md->payload = std::make_unique<fbs::StateT>();
    md->payload->val = static_cast<int64_t>(type);
    SkillGameInstance::TagMobDebuff(*md->payload);
    md->payload->sub_val = sub_val;
    md->payload->delay = delay;
    md->payload->time = delay + duration;
    cmb.payload.push_back(std::move(md));
  }
  if (!cmb.payload.empty()) {
    ClientRequest::SendToHost(cmb);
  }
}

bool RollPercent(int percent) {
  if (percent <= 0) {
    return false;
  }
  std::uniform_int_distribution<int> roll(0, 99);
  return roll(RandomGameInstance::gen_) < percent;
}

int SkillValue(const char16_t* id, int lv, const char16_t* key, int def) {
  return static_cast<int>(SkillGameInstance::LoadSkiLevelInt(
      id, static_cast<uint8_t>(std::max(1, lv)), key, def));
}

// 本次攻击包对某只怪物造成的总伤害（用于"按伤害百分比"的流血/点燃 DoT）。
int64_t PayloadDamageForMob(const fbs::ClientCharacterAttackT& cat,
                            uint32_t mob_index) {
  int64_t total = 0;
  for (const auto& attack : cat.payload) {
    if (attack != nullptr && attack->attack != nullptr &&
        attack->mob_index == mob_index) {
      total += static_cast<int64_t>(attack->attack->num);
    }
  }
  return total;
}

// 施加"累计造成 dot% 攻击伤害、持续 duration 秒"的流血/中毒。
// 伤害结算走 dots 列表（caster/skill/damage/interval/ticks），state 只保留表现。
void ApplyBleedDot(CheckMobs& cm, const fbs::ClientCharacterAttackT& cat,
                   uint64_t delay, int dot_percent, int duration_ms,
                   int interval_ms) {
  if (dot_percent <= 0 || duration_ms <= 0 || interval_ms <= 0) {
    return;
  }
  const int ticks = std::max(1, duration_ms / interval_ms);
  fbs::ClientMobDebuffT cmb;
  cmb.map_id = SceneSystemInstance::map_id_;
  for (auto& mob : cm.data) {
    auto it = MobGameInstance::data_.find(mob.mob.index);
    if (it == MobGameInstance::data_.end() ||
        !SkillGameInstance::MobDebuffAllowed(
            mob.mob, GameDebuff::DebuffType::kPoison)) {
      continue;
    }
    const int64_t total = PayloadDamageForMob(cat, mob.mob.index);
    const int64_t per_tick = std::clamp<int64_t>(
        total * dot_percent / 100 / ticks, 1, 0xFFFF);
    auto md = std::make_unique<fbs::MobDebuffT>();
    md->mob_index = mob.mob.index;
    md->payload = std::make_unique<fbs::StateT>();
    md->payload->val = static_cast<int64_t>(GameDebuff::DebuffType::kPoison);
    SkillGameInstance::TagMobDebuff(*md->payload);
    // DoT 结算走 dots 列表；state 只保留表现。
    md->payload->sub_val = 0;
    md->payload->delay = delay;
    md->payload->time = delay + duration_ms;
    cmb.payload.push_back(std::move(md));
    SkillGameInstance::AddMobDot(
        cmb, mob.mob.index, per_tick,
        static_cast<uint32_t>(std::max(1, interval_ms)), ticks);
  }
  if (!cmb.payload.empty() || !cmb.dots.empty()) {
    ClientRequest::SendToHost(cmb);
  }
}

// 1110000 强化 MP 恢复：被动提升 MP 恢复率。
void ImprovedMpRecovery() {
  GameSkill g_skill;
  g_skill.id = u"1110000";
  g_skill.passive = [](int ski_lv) {
    const int x = std::max(0, SkillValue(u"1110000", ski_lv, u"x", 0));
    CharacterStatGameInstance::ApplyPassiveMpRecovery(
        static_cast<uint32_t>(x));
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 1111001 Panic：单体重击，按 prop 造成黑暗。
void Panic() {
  GameSkill g_skill;
  g_skill.id = u"1111001";
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    CharacterLogicSystem::RunAttackAction(sf, false);
    const auto id = u"1111001";
    // 消耗全部连击（描述：消耗连击数，消耗越多威力越高；本地伤害公式未
    // 记录每点连击的精确加成，这里至少保证连击被清空）。
    SkillGameInstance::ResetCombo();
    const int mob_count =
        std::max(1, SkillGameInstance::LoadSkiMobCount(id, ski_lv));
    auto g_r = SkillGameInstance::LoadSkiR(id);
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, g_r, mob_count);
    const int damage = std::max(0, SkillValue(id, ski_lv, u"damage", 100));
    const int attack_count =
        std::max(1, SkillGameInstance::LoadSkiAtkCount(id, ski_lv));
    for (auto& mob : cm.data) {
      mob.hits.assign(attack_count, damage);
    }
    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty()) {
      auto delay = SkillGameInstance::LoadSkiTime(sf);
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, delay);
      ClientRequest::SendToHost(cat);
      if (RollPercent(SkillValue(id, ski_lv, u"prop", 0))) {
        ApplyMobDebuff(GameDebuff::DebuffType::kDarkness, cm, delay,
                       static_cast<uint64_t>(
                           std::max(1, SkillValue(id, ski_lv, u"time", 5))) *
                           1000);
      }
    } else {
      SkillGameInstance::HandleMisses(cm, sf.pos,
                                      SkillGameInstance::LoadSkiTime(sf));
    }
    auto ckt = SkillGameInstance::CreateSkillPayload(cat, 1111001, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 1111002 Coma：范围重击 + 眩晕。
void Coma() {
  GameSkill g_skill;
  g_skill.id = u"1111002";
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    CharacterLogicSystem::RunAttackAction(sf, false);
    const auto id = u"1111002";
    // 消耗全部连击；每消耗 1 点，流血概率 +20%（描述明确给出）。
    const int combo = SkillGameInstance::combo_count_;
    SkillGameInstance::ResetCombo();
    const int mob_count =
        std::max(1, SkillGameInstance::LoadSkiMobCount(id, ski_lv));
    auto g_r = SkillGameInstance::LoadSkiR(id);
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, g_r, mob_count);
    const int damage = std::max(0, SkillValue(id, ski_lv, u"damage", 100));
    const int attack_count =
        std::max(1, SkillGameInstance::LoadSkiAtkCount(id, ski_lv));
    for (auto& mob : cm.data) {
      mob.hits.assign(attack_count, damage);
    }
    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty()) {
      auto delay = SkillGameInstance::LoadSkiTime(sf);
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, delay);
      ClientRequest::SendToHost(cat);
      // 1111002 Coma：prop% 概率造成流血（dot% 总伤害，持续 dotTime 秒），
      // 每消耗 1 点连击额外 +20% 概率。
      const int bleed_chance = std::min(
          100, SkillValue(id, ski_lv, u"prop", 0) + combo * 20);
      if (RollPercent(bleed_chance)) {
        const int dot_percent = std::max(0, SkillValue(id, ski_lv, u"dot", 0));
        const int dot_time = std::max(1, SkillValue(id, ski_lv, u"dotTime", 3));
        const int dot_interval =
            std::max(1, SkillValue(id, ski_lv, u"dotInterval", 1));
        ApplyBleedDot(cm, cat, delay, dot_percent, dot_time * 1000,
                      dot_interval * 1000);
      }
    } else {
      SkillGameInstance::HandleMisses(cm, sf.pos,
                                      SkillGameInstance::LoadSkiTime(sf));
    }
    auto ckt = SkillGameInstance::CreateSkillPayload(cat, 1111002, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 1111004 Armor Crash：把最多 mobCount 只怪物的物理防御降到 0（WZ 无 x，
// time 为持续秒数）。伤害计算侧 ApplyMobModifiers 会把 PDD 视为 0。
void ArmorCrash() {
  GameSkill g_skill;
  g_skill.id = u"1111004";
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    CharacterLogicSystem::RunAttackAction(sf, false);
    const auto id = u"1111004";
    const int mob_count =
        std::max(1, SkillGameInstance::LoadSkiMobCount(id, ski_lv));
    auto g_r = SkillGameInstance::LoadSkiR(id);
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, g_r, mob_count);
    SkillGameInstance::HandleMisses(cm, sf.pos,
                                    SkillGameInstance::LoadSkiTime(sf));
    if (!cm.data.empty()) {
      const auto delay = SkillGameInstance::LoadSkiTime(sf);
      const int time_s = std::max(1, SkillValue(id, ski_lv, u"time", 8));
      ApplyMobDebuff(GameDebuff::DebuffType::kArmorCrash, cm, delay,
                     static_cast<uint64_t>(time_s) * 1000);
    }
    auto ckt = SkillGameInstance::CreateSkillPayload(1111004, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 1111005 Power Guard：反弹受到的物理伤害的 x%（单次不超过怪物最大 HP 的
// 10%），本身不减免伤害。反弹包按普通攻击发回服务端结算。
void SendReflectDamage(GameMob* mob, uint64_t damage) {
  if (mob == nullptr || damage == 0) {
    return;
  }
  fbs::ClientCharacterAttackT cat;
  fbs::CharacterAttackT ct;
  ct.mob_index = mob->index;
  ct.attack = std::make_unique<fbs::AttackT>();
  ct.attack->num = std::max<uint64_t>(1, damage);
  ct.attack->delay = 0;
  ct.left = CharacterGameInstance::self_.pos.x < mob->pos.x;
  cat.payload.push_back(
      std::make_unique<fbs::CharacterAttackT>(std::move(ct)));
  ClientRequest::SendToHost(cat);
}

void PowerGuard() {
  GameSkill g_skill;
  g_skill.id = u"1111005";
  g_skill.hit = [](GameMob* mob, uint64_t damage) -> uint64_t {
    const int lv = JobSkillGameInstance::LoadSkiLevel(u"1111005");
    if (lv <= 0 || damage == 0 || mob == nullptr) {
      return damage;
    }
    const int x =
        std::clamp(SkillValue(u"1111005", lv, u"x", 20), 0, 100);
    uint64_t reflect = damage * static_cast<uint64_t>(x) / 100;
    if (mob->max_hp > 0) {
      reflect = std::min<uint64_t>(
          reflect, std::max<uint64_t>(1, mob->max_hp / 10));
    }
    SendReflectDamage(mob, reflect);
    return damage;
  };
  g_skill.use = [g_skill](uint64_t, int ski_lv) mutable {
    auto& ski = SkillGameInstance::ski_;
    std::erase_if(ski, [](const GameSkill& s) { return s.id == u"1111005"; });
    auto& sf = CharacterGameInstance::self_;
    g_skill.lv = static_cast<uint8_t>(ski_lv);
    const int time_s =
        std::max(1, SkillValue(u"1111005", ski_lv, u"time", 1));
    g_skill.duration = static_cast<uint64_t>(time_s) * 1000;
    g_skill.destroy = Window::dt_now_ + g_skill.duration;
    g_skill.end = [] {
      std::erase_if(SkillGameInstance::ski_,
                    [](const GameSkill& s) { return s.id == u"1111005"; });
      fbs::StateT st;
      st.state = fbs::StateEnum_BUFF_SKILL;
      st.val = 1111005;
      st.sub_val = 0;
      CharacterLogicSystem::ccs_.payload.push_back(
          std::make_unique<fbs::StateT>(st));
      CharacterStatGameInstance::Update();
    };
    ski.push_back(g_skill);
    {
      fbs::StateT st;
      st.state = fbs::StateEnum_BUFF_SKILL;
      st.val = 1111005;
      st.sub_val = 1;
      CharacterLogicSystem::ccs_.payload.push_back(
          std::make_unique<fbs::StateT>(st));
    }
    CharacterStatGameInstance::Update();
    CharacterLogicSystem::RunAction(sf, u"alert2");
    auto ckt = SkillGameInstance::CreateSkillPayload(1111005, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

}  // namespace

[[maybe_unused]] static const bool r = [] {
  ComboAttack();
  Shout();
  ImprovedMpRecovery();
  Panic();
  Coma();
  ArmorCrash();
  PowerGuard();
  return true;
}();

}  // namespace sdlms
