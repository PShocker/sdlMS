#include "src/client/game/game_effect.h"
#include "src/client/game/game_debuff.h"
#include "src/client/game/game_skill.h"
#include "src/client/game/game_triangle.h"
#include "src/client/game_instance/ball_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/foothold_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/keyboard_game_instance.h"
#include "src/client/game_instance/map_info_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/logic/effect_logic_system.h"
#include "src/client/system/render/effect_render_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/physic/physic.h"
#include "src/common/request/client_request.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_ball_instance.h"
#include "src/server/server_instance/server_character_instance.h"
#include "src/server/server_instance/server_mob_instance.h"

#include <SDL3/SDL_rect.h>
#include <wz/Property.h>
#include <algorithm>
#include <any>
#include <array>
#include <cstdint>
#include <flat_map>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace sdlms {

namespace {

int SkillInt(const std::u16string& id, int lv, const char16_t* key,
             int32_t def) {
  return SkillGameInstance::LoadSkiLevelInt(
      id, static_cast<uint8_t>(std::max(1, lv)), key, def);
}

bool IsMagicWeapon(const GameCharacter& c) {
  auto weapon = EquipGameInstance::LoadWeaponType(c);
  return weapon == EquipGameInstance::WeaponType::kWand;
}

void SendBuffState(int ski_id, int sub_val) {
  fbs::StateT st;
  st.state = fbs::StateEnum_BUFF_SKILL;
  st.val = ski_id;
  st.sub_val = sub_val;
  CharacterLogicSystem::ccs_.payload.push_back(
      std::make_unique<fbs::StateT>(st));
}

void SendSkill(uint32_t id, int lv, const fbs::ClientCharacterAttackT& cat) {
  auto ckt = SkillGameInstance::CreateSkillPayload(cat, id, lv);
  ServerCharacterInstance::HandleSki(ckt.ski_id, lv, ckt.payload, 0);
  ClientRequest::SendToHost(ckt);
}

void ApplyMobDebuff(GameDebuff::DebuffType type, CheckMobs& cm,
                    uint64_t delay, uint64_t duration, int64_t sub_val = 0,
                    int64_t dot_damage = 0, int64_t dot_interval = 1000) {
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
    if (type == GameDebuff::DebuffType::kBurn ||
        type == GameDebuff::DebuffType::kPoison) {
      // MeowDB：DoT 对高于自身等级的目标使用与普通命中相同的等级差
      // 缩放（1..9 级 1/(1+Gap²×0.005)，≥10 级 1/(1+Gap×0.05)），
      // 每只怪按自己的等级结算。
      auto* mob_info = MobGameInstance::LoadMobInfo(it->second.mob.id);
      int32_t mob_lv = 1;
      if (auto* lv_node =
              mob_info == nullptr ? nullptr : mob_info->get_child(u"level");
          lv_node != nullptr && lv_node->type == wz::Type::Int) {
        mob_lv = static_cast<wz::Property<int32_t>*>(lv_node)->get();
      }
      const auto scaled = static_cast<int64_t>(
          static_cast<double>(dot_damage) *
          CharacterStatGameInstance::GetLevelGapScale(
              static_cast<uint32_t>(std::max<int32_t>(1, mob_lv))));
      // DOT：低 16 位为每跳伤害（已按等级差缩放），高 16 位为间隔。
      // 旧式打包（sub_val）只留给未迁移的路径；DoT 结算统一走 dots 列表。
      md->payload->sub_val = 0;
      const int ticks = std::max(
          1, static_cast<int>(duration) /
                 static_cast<int>(std::max<int64_t>(1, dot_interval)));
      SkillGameInstance::AddMobDot(
          cmb, mob.mob.index, scaled,
          static_cast<uint32_t>(std::max<int64_t>(1, dot_interval)), ticks);
    } else {
      md->payload->sub_val = sub_val;
    }
    md->payload->delay = delay;
    md->payload->time = delay + duration;
    cmb.payload.push_back(std::move(md));
  }
  if (!cmb.payload.empty()) {
    ClientRequest::SendToHost(cmb);
  }
}

// MP Eater：攻击魔法命中后 5 秒一次，按 WZ prop 触发，吸取目标 MP。
void MpEaterPassive() {
  GameSkill g_skill;
  g_skill.id = u"2100000";
  g_skill.passive = [](int) {};
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

void FireArrow() {
  GameSkill g_skill;
  g_skill.id = u"2101003";
  g_skill.can_use = [](int) {
    return IsMagicWeapon(CharacterGameInstance::self_);
  };
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsMagicWeapon(sf)) {
      return;
    }
    CharacterLogicSystem::RunAction(sf, u"shoot1");

    const int mad = std::max(0, SkillInt(u"2101003", ski_lv, u"mad", 0));
    const int mastery =
        std::clamp(SkillInt(u"2101003", ski_lv, u"mastery", 1), 1, 10);
    const int dot = std::max(0, SkillInt(u"2101003", ski_lv, u"dot", 0));
    const int dot_time =
        std::max(0, SkillInt(u"2101003", ski_lv, u"dotTime", 0));
    const int dot_interval =
        std::max(1, SkillInt(u"2101003", ski_lv, u"dotInterval", 1)) * 1000;
    // MeowDB Damage over time：每跳 = (dot / 100) × MagicTotal ×
    // (TotalINT / 125 + 1)，WZ 的 dot 即 ConfiguredDoT，dotInterval 秒一拍。
    const int dot_damage =
        dot > 0 && dot_time > 0
            ? static_cast<int>(
                  (static_cast<double>(dot) / 100.0) *
                  CharacterStatGameInstance::GetMagicTotal() *
                  (static_cast<double>(
                       CharacterStatGameInstance::GetIntPoint()) /
                       125.0 +
                   1.0))
            : 0;

    GameTriangle tri = {{
        SDL_FPoint{-400, -100},
        SDL_FPoint{-400, 100},
        SDL_FPoint{0, -30},
    }};
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, tri, 1);
    cm.element = u'F';

    for (auto& mob : cm.data) {
      mob.hits = {mad};
      mob.magic_mastery = mastery;
    }

    auto delay = SkillGameInstance::LoadSkiTime(sf);
    auto pos = sf.pos;
    pos.y -= 30;
    SDL_FPoint goal = pos;
    goal.x += sf.flip ? 400 : -400;
    auto cct = BallGameInstance::CreateBallPayload(
        cm, pos, goal, delay, sf.page, 700, u"210.img/skill/2101003/ball");
    ClientRequest::SendToHost(cct);
    ServerBallInstance::HandleServerB(cct.payload);

    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty()) {
      auto d = BallGameInstance::LoadBallTime(cct);
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, d);
      ClientRequest::SendToHost(cat);
      ApplyMobDebuff(GameDebuff::DebuffType::kBurn, cm, d,
                     static_cast<uint64_t>(dot_time) * 1000, 0, dot_damage,
                     dot_interval);
    }
    SendSkill(2101003, ski_lv, cat);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

void PoisonBreath() {
  GameSkill g_skill;
  g_skill.id = u"2101004";
  g_skill.can_use = [](int) {
    return IsMagicWeapon(CharacterGameInstance::self_);
  };
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsMagicWeapon(sf)) {
      return;
    }
    const std::array actions = {u"swingO1", u"swingO2", u"swingO3"};
    std::uniform_int_distribution<> dis(0, actions.size() - 1);
    CharacterLogicSystem::RunAction(sf,
                                    actions[dis(RandomGameInstance::gen_)]);

    const int mad = std::max(0, SkillInt(u"2101005", ski_lv, u"mad", 0));
    const int mastery =
        std::clamp(SkillInt(u"2101005", ski_lv, u"mastery", 1), 1, 10);
    const int dot = std::max(0, SkillInt(u"2101005", ski_lv, u"dot", 0));
    const int dot_time =
        std::max(0, SkillInt(u"2101005", ski_lv, u"dotTime", 0));
    const int dot_interval =
        std::max(1, SkillInt(u"2101005", ski_lv, u"dotInterval", 1)) * 1000;
    // MeowDB Damage over time：每跳 = (dot / 100) × MagicTotal ×
    // (TotalINT / 125 + 1)，dotInterval 秒一拍。
    const int dot_damage =
        dot > 0 && dot_time > 0
            ? static_cast<int>(
                  (static_cast<double>(dot) / 100.0) *
                  CharacterStatGameInstance::GetMagicTotal() *
                  (static_cast<double>(
                       CharacterStatGameInstance::GetIntPoint()) /
                       125.0 +
                   1.0))
            : 0;
    const int mob_count =
        std::max(1, SkillInt(u"2101005", ski_lv, u"mobCount", 4));

    auto* hidden_level =
        SkillGameInstance::LoadSkiLevelNode(u"2101005", ski_lv);
    if (hidden_level == nullptr) {
      return;
    }
    auto lt = WzResource::LoadFpoint(hidden_level->get_child(u"lt"));
    auto rb = WzResource::LoadFpoint(hidden_level->get_child(u"rb"));
    GameTriangle tri = {{
        SDL_FPoint{-400, -100},
        SDL_FPoint{-400, 100},
        SDL_FPoint{0, -30},
    }};
    auto hit_cm = CharacterLogicSystem::RunAttackCheck(sf, tri, 1);
    hit_cm.element = u'S';

    auto delay = SkillGameInstance::LoadSkiTime(sf);
    auto pos = sf.pos;
    pos.y -= 30;
    SDL_FPoint goal = pos;
    goal.x += sf.flip ? 400 : -400;
    auto cct = BallGameInstance::CreateBallPayload(
        hit_cm, pos, goal, delay, sf.page, 700,
        u"210.img/skill/2101004/ball");
    ClientRequest::SendToHost(cct);
    ServerBallInstance::HandleServerB(cct.payload);

    auto impact = BallGameInstance::LoadBallTime(cct);
    fbs::ClientCharacterAttackT cat;
    if (!hit_cm.data.empty()) {
      const auto impact_pos = hit_cm.data[0].mob.pos;
      auto area_rect =
          SkillGameInstance::LoadR(lt, rb, impact_pos, sf.flip);
      auto cm =
          CharacterLogicSystem::RunAttackCheck(impact_pos, area_rect, mob_count);
      for (auto& mob : cm.data) {
        mob.hits = {mad};
        mob.magic_mastery = mastery;
      }
      if (!cm.data.empty()) {
        cat = SkillGameInstance::CreateAttackPayload(cm, impact_pos, impact);
        ClientRequest::SendToHost(cat);
        const int prop =
            std::clamp(SkillInt(u"2101005", ski_lv, u"prop", 0), 0, 100);
        std::uniform_int_distribution<int> roll(0, 99);
        if (roll(RandomGameInstance::gen_) < prop) {
          ApplyMobDebuff(GameDebuff::DebuffType::kPoison, cm, impact,
                         static_cast<uint64_t>(dot_time) * 1000, 0,
                         dot_damage, dot_interval);
        }
      }
    }
    SendSkill(2101004, ski_lv, cat);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

void Meditation() {
  GameSkill g_skill;
  g_skill.id = u"2101000";
  g_skill.climb = true;
  g_skill.can_use = [](int) {
    // 前置（MP Eater 3 级）走本地 WZ req 表（RunSkill 统一判定）。
    return true;
  };
  g_skill.buff_stat = [](int lv, SkillBuffStat& stat) {
    stat.mad += SkillInt(u"2101000", lv, u"indieMad", 0);
  };
  g_skill.end = []() {
    std::erase_if(SkillGameInstance::ski_,
                  [](const GameSkill& s) { return s.id == u"2101000"; });
    CharacterStatGameInstance::Update();
  };
  g_skill.use = [g_skill](uint64_t client_id, int ski_lv) mutable {
    g_skill.end();
    g_skill.lv = static_cast<uint8_t>(std::clamp(ski_lv, 1, 20));
    const auto duration =
        static_cast<uint64_t>(std::max(
            1, SkillInt(u"2101000", g_skill.lv, u"time", 1))) *
        1000;
    g_skill.destroy = Window::dt_now_ + duration;
    SkillGameInstance::ski_.push_back(g_skill);
    CharacterStatGameInstance::Update();
    SendBuffState(2101000, 1);
    if (client_id != 0) {
      return;
    }
    auto& sf = CharacterGameInstance::self_;
    CharacterLogicSystem::RunAction(sf, u"alert2");
    auto g_r = SkillGameInstance::LoadSkiR(u"2101000");
    auto players = CharacterLogicSystem::RunBuffCheck(sf, g_r);
    auto ckt =
        SkillGameInstance::CreateSkillPayload(players, 2101000, g_skill.lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, g_skill.lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

void Teleport() {
  GameSkill g_skill;
  g_skill.id = u"2101001";
  g_skill.can_use = [](int) {
    return IsMagicWeapon(CharacterGameInstance::self_);
  };
  g_skill.effect = [](SDL_FPoint p, GameEffect* e, bool f) {
    e->id = u"BasicEff.img/Teleport";
    e->lv = 1;
    e->pos = SDL_FPoint{0, 0};
    if (EffectLogicSystem::RunEffect(*e)) {
      return false;
    }
    auto g_character = std::any_cast<GameCharacter*>(e->data);
    EffectRenderSystem::RenderEffect(g_character->pos, *e);
    e->id = u"2101001";
    return true;
  };
  g_skill.use = [g_skill](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsMagicWeapon(sf)) {
      return;
    }
    // 095：Teleport 无 cooltime（WZ 2101001 无该字段），连发频率由
    // 传送动作的动画时延自然限制；原先的 500ms 自创冷却已去掉。
    const int range = std::max(
        1, SkillInt(u"2101001", ski_lv, u"range", 110));
    auto up = KeyboardGameInstance::FindKeyByVal("up");
    auto down = KeyboardGameInstance::FindKeyByVal("down");
    auto left = KeyboardGameInstance::FindKeyByVal("left");
    auto right = KeyboardGameInstance::FindKeyByVal("right");

    auto x = sf.pos.x;
    auto y = sf.pos.y;
    if (Window::keyboard_state_[right]) {
      x += range;
    } else if (Window::keyboard_state_[left]) {
      x -= range;
    } else if (Window::keyboard_state_[down]) {
      y += range;
    } else if (Window::keyboard_state_[up]) {
      y -= range;
    }

    const auto& fhs = FootholdGameInstance::data_;
    auto border =
        MapInfoGameInstance::LoadMrBorder(SceneSystemInstance::map_id_);
    auto [l, t, r, b] = border;
    x = std::clamp(x, l, r);
    y = std::clamp(y, t, b);
    if (y != sf.pos.y) {
      auto ins = Physic::FallIntersectPos(sf.pos, {x, y}, fhs);
      if (!ins.empty()) {
        if (sf.pos.y < y) {
          sf.pos = ins.rbegin()->second.pos;
          CharacterLogicSystem::self_fh_ = ins.rbegin()->second.fh.id;
        } else {
          sf.pos = ins.begin()->second.pos;
          CharacterLogicSystem::self_fh_ = ins.begin()->second.fh.id;
        }
      }
    } else if (x != sf.pos.x) {
      auto ins = Physic::FallIntersectPos({x, y}, {x, y + 70}, fhs);
      if (!ins.empty()) {
        sf.pos = ins.begin()->second.pos;
        CharacterLogicSystem::self_fh_ = ins.begin()->second.fh.id;
      } else {
        auto ins2 = Physic::FallIntersectPos({x, y}, {x, y - 70}, fhs);
        if (!ins2.empty()) {
          sf.pos = ins2.rbegin()->second.pos;
          CharacterLogicSystem::self_fh_ = ins2.begin()->second.fh.id;
        }
      }
    }
    CharacterLogicSystem::self_hspeed_ = 0;
    CharacterLogicSystem::self_vspeed_ = 0;
    SendSkill(2101001, ski_lv, fbs::ClientCharacterAttackT{});
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

void Slow() {
  GameSkill g_skill;
  g_skill.id = u"2101002";
  g_skill.can_use = [](int) {
    // 前置（Teleport 5 级）走本地 WZ req 表（RunSkill 统一判定）。
    return IsMagicWeapon(CharacterGameInstance::self_);
  };
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsMagicWeapon(sf)) {
      return;
    }
    CharacterLogicSystem::RunAction(sf, u"alert2");
    const int mob_count =
        std::max(1, SkillInt(u"2101002", ski_lv, u"mobCount", 6));
    const int speed =
        std::max(0, SkillInt(u"2101002", ski_lv, u"speed", 0));
    const int time_sec =
        std::max(1, SkillInt(u"2101002", ski_lv, u"time", 10));
    auto rect = SkillGameInstance::LoadSkiR(u"2101002");
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, rect, mob_count);
    auto delay = SkillGameInstance::LoadSkiTime(sf);
    ApplyMobDebuff(GameDebuff::DebuffType::kSlow, cm, delay,
                   static_cast<uint64_t>(time_sec) * 1000, speed);
    // h1：「敌人移动速度-10、回避值-1」——x 是回避降低值，以前只处理了 speed。
    const int avoid_down =
        std::max(0, SkillInt(u"2101002", ski_lv, u"x", 0));
    if (avoid_down > 0) {
      ApplyMobDebuff(GameDebuff::DebuffType::kAvoidDown, cm, delay,
                     static_cast<uint64_t>(time_sec) * 1000, avoid_down);
    }
    SendSkill(2101002, ski_lv, fbs::ClientCharacterAttackT{});
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

}  // namespace

// ---------------------------------------------------------------------------
// 三转火毒巫师（211）：元素抗性 / 魔力激化 / 爆炸 / 毒雾 / 元素组合 / 封印 /
// 法术加速。数值读 Skill.wz/211.img。
// ---------------------------------------------------------------------------

namespace {

// 被动：元素抗性（本地没有元素抗性模型，按魔法防御近似）。
void FpElementalResistance() {
  GameSkill g_skill;
  g_skill.id = u"2110000";
  g_skill.passive = [](int lv) {
    const int res = std::max(
        {SkillInt(u"2110000", lv, u"resF", 0),
         SkillInt(u"2110000", lv, u"resI", 0),
         SkillInt(u"2110000", lv, u"resL", 0)});
    CharacterStatGameInstance::SetSkiMdef(res);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 元素增幅（2111000）：开关型。MP 消耗增加 x%，魔法伤害增加 y%
// （h1：MP 消耗 120%，魔法伤害 105%）。不是 +x 点魔法攻击。
void FpElementAmplification() {
  GameSkill g_skill;
  g_skill.id = u"2111000";
  g_skill.climb = true;
  g_skill.buff_stat = [](int lv, SkillBuffStat& stat) {
    stat.damage_rate += std::max(0, SkillInt(u"2111000", lv, u"y", 5));
    stat.mp_cost_rate += std::max(0, SkillInt(u"2111000", lv, u"x", 20));
  };
  g_skill.use = [g_skill](uint64_t, int lv) mutable {
    auto& ski = SkillGameInstance::ski_;
    const bool active = std::ranges::any_of(
        ski, [](const GameSkill& s) { return s.id == u"2111000"; });
    if (active) {
      std::erase_if(ski, [](const GameSkill& s) {
        return s.id == u"2111000";
      });
      SendBuffState(2111000, 0);
      CharacterStatGameInstance::Update();
      return;
    }
    g_skill.lv = static_cast<uint8_t>(lv);
    g_skill.duration = 0;
    g_skill.destroy = 0;
    g_skill.end = [] {
      std::erase_if(SkillGameInstance::ski_,
                    [](const GameSkill& s) { return s.id == u"2111000"; });
      SendBuffState(2111000, 0);
      CharacterStatGameInstance::Update();
    };
    SkillGameInstance::ski_.push_back(g_skill);
    SendBuffState(2111000, 1);
    CharacterStatGameInstance::Update();
    CharacterLogicSystem::RunAction(CharacterGameInstance::self_, u"alert2");
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 爆炸：前方 4 目标魔法范围攻击。
void Explosion() {
  GameSkill g_skill;
  g_skill.id = u"2111001";
  g_skill.can_use = [](int) {
    return IsMagicWeapon(CharacterGameInstance::self_);
  };
  g_skill.use = [](uint64_t, int lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsMagicWeapon(sf)) {
      return;
    }
    CharacterLogicSystem::RunAction(sf, u"alert2");
    auto g_r = SkillGameInstance::LoadSkiR(u"2111001");
    auto cm = CharacterLogicSystem::RunAttackCheck(
        sf, g_r, std::max(1, SkillGameInstance::LoadSkiMobCount(u"2111001", lv)));
    cm.element = u'F';
    const int mad = std::max(0, SkillInt(u"2111001", lv, u"mad", 90));
    const int mastery = std::clamp(SkillInt(u"2111001", lv, u"mastery", 1), 1, 10);
    for (auto& mob : cm.data) {
      mob.hits = {mad};
      mob.magic_mastery = mastery;
    }
    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty()) {
      auto delay = SkillGameInstance::LoadSkiTime(sf);
      // 描述：若目标处于中毒 DoT，立即结算剩余持续伤害并解除。
      // 客户端镜像里服务端下发的 dots 列表（每跳伤害 × 剩余跳数）。
      std::vector<std::pair<uint32_t, int64_t>> detonated;
      fbs::ClientMobDebuffT remove_cmb;
      remove_cmb.map_id = SceneSystemInstance::map_id_;
      const uint64_t now = Window::dt_time_;
      for (const auto& mob : cm.data) {
        int64_t total = 0;
        auto set = std::make_unique<fbs::MobDotSetT>();
        set->mob_index = mob.mob.index;
        for (const auto& dot : mob.mob.dots) {
          const bool poison = dot.skill_id == 2101005 ||
                              dot.skill_id == 2111002 ||
                              dot.skill_id == 2111006;
          if (!poison || dot.damage <= 0 || dot.ticks <= 0) {
            continue;
          }
          total += std::min<int64_t>(dot.damage * dot.ticks, 99999);
          auto rm = std::make_unique<fbs::MobDotT>();
          rm->caster_id = dot.caster_id;
          rm->skill_id = dot.skill_id;
          rm->ticks = 0;
          set->dots.push_back(std::move(rm));
        }
        if (total <= 0) {
          continue;
        }
        detonated.push_back(
            {mob.mob.index, std::min<int64_t>(total, 99999)});
        remove_cmb.dots.push_back(std::move(set));
      }
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, delay);
      for (const auto& [index, damage] : detonated) {
        fbs::CharacterAttackT ct;
        ct.mob_index = index;
        ct.attack = std::make_unique<fbs::AttackT>();
        ct.attack->num = static_cast<uint64_t>(damage);
        ct.attack->delay = delay;
        ct.attack->type =
            static_cast<uint8_t>(DamageData::DamageColor::kRed);
        cat.payload.push_back(
            std::make_unique<fbs::CharacterAttackT>(std::move(ct)));
      }
      ClientRequest::SendToHost(cat);
      if (!detonated.empty()) {
        for (const auto& [index, damage] : detonated) {
          auto md = std::make_unique<fbs::MobDebuffT>();
          md->mob_index = index;
          md->payload = std::make_unique<fbs::StateT>();
          md->payload->val =
              static_cast<int64_t>(GameDebuff::DebuffType::kPoison);
          md->payload->sub_val = 0;
          md->payload->delay = now;
          md->payload->time = 0;  // reset：移除中毒的美术状态
          remove_cmb.payload.push_back(std::move(md));
        }
        ClientRequest::SendToHost(remove_cmb);
      }
    }
    SendSkill(2111001, lv, cat);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 毒雾（2111002）：主技能负责范围/冷却，隐藏子技能 2111006 提供
// 中毒数据（dot=110..170 固定每跳伤害、dotTime=5s、prop=70..100）。
// 子技能效果节点直接 outlink 到 2111002 的 effect，与 maplegd 的
// extraSkillInfo 子技能是同一套两段式设计。
void PoisonMist() {
  GameSkill g_skill;
  g_skill.id = u"2111002";
  g_skill.can_use = [](int) {
    return IsMagicWeapon(CharacterGameInstance::self_);
  };
  g_skill.use = [](uint64_t, int lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsMagicWeapon(sf)) {
      return;
    }
    CharacterLogicSystem::RunAction(sf, u"alert3");
    auto g_r = SkillGameInstance::LoadSkiR(u"2111002");
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, g_r, 6);
    const std::u16string dot_id = u"2111006";
    const int per_tick = std::max(1, SkillInt(dot_id, lv, u"dot", 110));
    // 毒雾在"前方最近怪物"的位置生成一个 RSkill 区域实体，持续 time 秒；
    // 区域每秒对范围内怪物结算一次 per_tick 伤害（见 RegionSkillGameInstance）。
    SDL_FPoint pos{sf.pos.x + (sf.flip == 1 ? 180.0f : -180.0f),
                   sf.pos.y - 20.0f};
    if (!cm.data.empty()) {
      pos = cm.data[0].mob.pos;
    }
    const int time_s =
        std::max(1, static_cast<int>(SkillGameInstance::LoadSkiLevelInt(
                         dot_id, static_cast<uint8_t>(std::max(1, lv)), u"time",
                         5)));
    SkillGameInstance::SendRegionSkill(
        2111002, static_cast<uint8_t>(std::max(1, lv)), pos, sf.page,
        sf.flip == 1, static_cast<uint64_t>(time_s) * 1000, per_tick);
    SendSkill(2111002, lv, fbs::ClientCharacterAttackT{});
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 元素组合：单体高伤害魔法（2111003）。
void ElementComposition() {
  GameSkill g_skill;
  g_skill.id = u"2111003";
  g_skill.can_use = [](int) {
    return IsMagicWeapon(CharacterGameInstance::self_);
  };
  g_skill.use = [](uint64_t, int lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsMagicWeapon(sf)) {
      return;
    }
    CharacterLogicSystem::RunAction(sf, u"alert2");
    auto g_r = SkillGameInstance::LoadSkiR(u"2111003");
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, g_r, 1);
    // 2111003 elemAttr=fs：火+毒双属性，交给 CreateAttackPayload 自动读取，
    // 双元素倍率取平均（maplegd 双元素规则）。
    const int mad = std::max(0, SkillInt(u"2111003", lv, u"mad", 160));
    const int mastery =
        std::clamp(SkillInt(u"2111003", lv, u"mastery", 1), 1, 10);
    for (auto& mob : cm.data) {
      mob.hits = {mad};
      mob.magic_mastery = mastery;
    }
    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty()) {
      auto delay = SkillGameInstance::LoadSkiTime(sf);
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, delay);
      ClientRequest::SendToHost(cat);
    }
    SendSkill(2111003, lv, cat);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 封印：范围封印（kSeal）。
void Seal() {
  GameSkill g_skill;
  g_skill.id = u"2111004";
  g_skill.can_use = [](int) {
    return IsMagicWeapon(CharacterGameInstance::self_);
  };
  g_skill.use = [](uint64_t, int lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsMagicWeapon(sf)) {
      return;
    }
    CharacterLogicSystem::RunAction(sf, u"alert2");
    auto g_r = SkillGameInstance::LoadSkiR(u"2111004");
    auto cm = CharacterLogicSystem::RunAttackCheck(
        sf, g_r, std::max(1, SkillGameInstance::LoadSkiMobCount(u"2111004", lv)));
    const int prop = std::clamp(SkillInt(u"2111004", lv, u"prop", 0), 0, 100);
    std::uniform_int_distribution<int> roll(0, 99);
    if (!cm.data.empty() && roll(RandomGameInstance::gen_) < prop) {
      const auto delay = SkillGameInstance::LoadSkiTime(sf);
      const int time_s = std::max(1, SkillInt(u"2111004", lv, u"time", 10));
      ApplyMobDebuff(GameDebuff::DebuffType::kSeal, cm, delay,
                     static_cast<uint64_t>(time_s) * 1000);
    }
    SendSkill(2111004, lv, fbs::ClientCharacterAttackT{});
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 法术加速：消耗魔法石，按时间提升攻击速度（与二转 Booster 同思路）。
int mage_booster_base_speed = -1;

void SpellBooster() {
  GameSkill g_skill;
  g_skill.id = u"2111005";
  g_skill.climb = true;
  // 三转技能不再消耗魔法石。
  g_skill.use = [](uint64_t, int lv) {
    auto& sf = CharacterGameInstance::self_;
    std::erase_if(SkillGameInstance::ski_,
                  [](const GameSkill& s) { return s.id == u"2111005"; });
    if (mage_booster_base_speed < 0) {
      mage_booster_base_speed = sf.attack_speed;
    }
    // WZ x=-1/-2：施放速度提升 1~2 阶段（magic booster）。
    const int speed_up =
        std::clamp(SkillInt(u"2111005", lv, u"x", -2), -2, -1);
    sf.attack_speed = mage_booster_base_speed + speed_up;
    GameSkill buff;
    buff.id = u"2111005";
    buff.lv = static_cast<uint8_t>(lv);
    const int time_s = std::max(1, SkillInt(u"2111005", lv, u"time", 100));
    buff.duration = static_cast<uint64_t>(time_s) * 1000;
    buff.destroy = Window::dt_now_ + buff.duration;
    buff.end = [] {
      std::erase_if(SkillGameInstance::ski_,
                    [](const GameSkill& s) { return s.id == u"2111005"; });
      if (mage_booster_base_speed >= 0) {
        CharacterGameInstance::self_.attack_speed = mage_booster_base_speed;
        mage_booster_base_speed = -1;
      }
      SendBuffState(2111005, 0);
    };
    SkillGameInstance::ski_.push_back(buff);
    SendBuffState(2111005, 1);
    CharacterLogicSystem::RunAction(sf, u"alert2");
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

}  // namespace

[[maybe_unused]] static const bool r = [] {
  MpEaterPassive();
  Meditation();
  Teleport();
  Slow();
  FireArrow();
  PoisonBreath();
  FpElementalResistance();
  FpElementAmplification();
  Explosion();
  PoisonMist();
  ElementComposition();
  Seal();
  SpellBooster();
  return true;
}();

}  // namespace sdlms
