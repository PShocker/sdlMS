#include "src/client/game/game_effect.h"
#include "src/client/game/game_skill.h"
#include "src/client/game_instance/ball_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/foothold_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/keyboard_game_instance.h"
#include "src/client/game_instance/map_info_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/party_game_instance.h"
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
#include "src/server/server_main.h"

#include <SDL3/SDL_rect.h>
#include <wz/Node.h>
#include <wz/Property.h>
#include <algorithm>
#include <cmath>
#include <random>
#include <any>
#include <cstdint>
#include <memory>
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

void MpEaterPassive() {
  GameSkill g_skill;
  g_skill.id = u"2300000";
  g_skill.passive = [](int) {};
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 2301003 Bless 激活时给 Heal 的增幅（maplegd server_buffs.gd:49-52）：只有当
// 施法者自己的临时状态 reason 就是 Bless 时，才把治疗量乘 1 + x/100。
double BlessHealBonus() {
  for (const auto& buff : SkillGameInstance::ski_) {
    if (buff.id == u"2301003" && buff.lv > 0) {
      const double x = SkillInt(u"2301003", buff.lv, u"x", 0);
      return 1.0 + x / 100.0;
    }
  }
  return 1.0;
}

// 给组队面板里的某个成员加血（上限 max_hp），返回实际回复量。
// 队友的 HP 只存在于 GameParty 的成员条目里，没有独立角色对象。
int32_t HealPartyMember(uint64_t client_id, int32_t amount) {
  if (amount <= 0 || !PartyGameInstance::data_.has_value()) {
    return 0;
  }
  for (auto& m : PartyGameInstance::data_->members) {
    if (m.player.client_id != client_id) {
      continue;
    }
    const uint32_t before = m.hp;
    const uint32_t cap =
        m.max_hp != 0 ? m.max_hp : m.hp + static_cast<uint32_t>(amount);
    m.hp = std::min<uint32_t>(cap, m.hp + static_cast<uint32_t>(amount));
    return static_cast<int32_t>(m.hp - before);
  }
  return 0;
}

// 2301001 Heal 的技能包：在"不死怪命中条目"之外，把被治疗到的队友也写进去，
// HandleSki 会据此给这些角色播 affected（maplegd server_buffs.gd 的 AFFECTED）。
// 施法者本人不写：maplegd 不给施法者播 affected，而且 HandleSki 会对
// local_addr_ 重放一次 use()，把他写进去会导致二次治疗。
void SendHealSkill(uint32_t id, int lv, const fbs::ClientCharacterAttackT& cat,
                   const std::vector<uint64_t>& members) {
  auto ckt = SkillGameInstance::CreateSkillPayload(cat, id, lv);
  for (const uint64_t cid : members) {
    fbs::CharacterSkillT c;
    c.delay = 0;
    c.player = cid;
    ckt.payload.push_back(
        std::make_unique<fbs::CharacterSkillT>(std::move(c)));
  }
  ServerCharacterInstance::HandleSki(ckt.ski_id, lv, ckt.payload, 0);
  ClientRequest::SendToHost(ckt);
}

// 2301000 Teleport：按方向键瞬移 WZ range。
void Teleport() {
  GameSkill g_skill;
  g_skill.id = u"2301000";
  g_skill.can_use = [](int) {
    return !CharacterLogicSystem::IsTeleportLocked() &&
           IsMagicWeapon(CharacterGameInstance::self_);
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
    e->id = u"2301000";
    return true;
  };
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    if (CharacterLogicSystem::IsTeleportLocked() || !IsMagicWeapon(sf)) {
      return;
    }
    // 095：Teleport 无 cooltime（WZ 2301000 无该字段），连发频率由
    // 传送动作的动画时延自然限制；原先的 500ms 自创冷却已去掉。
    const int range = std::max(1, SkillInt(u"2301000", ski_lv, u"range", 110));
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
    CharacterLogicSystem::StartTeleportLockout();
    SendSkill(2301000, ski_lv, fbs::ClientCharacterAttackT{});
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 2301001 Heal：范围恢复队伍 HP，并对范围内 undead 怪物造成治疗量伤害。
// maplegd player_combat._try_heal：绳/梯上不能用（climb 保持 false），
// 所以在绳子上按 Heal 会被 RunSkill 直接拒绝。
//
// 治疗侧照 maplegd server_buffs.gd _heal：治疗对象是"自己 + 技能框（WZ lt/rb，
// maplegd get_party_mask）内的队友"，每人拿 pool / t（t = 被治疗人数），
// 再乘 2301003 Bless 的 x%；受术者拿一个治疗数字（USER_EFFECT 16），
// 队友另播 affected。以前这里写死 healed = 1，组队治疗完全没实现。
void Heal() {
  GameSkill g_skill;
  g_skill.id = u"2301001";
  g_skill.can_use = [](int) {
    return IsMagicWeapon(CharacterGameInstance::self_);
  };
  g_skill.use = [](uint64_t client_id, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsMagicWeapon(sf)) {
      return;
    }
    // 被队友的 Heal 波及（技能包的 player 条目命中本机 client_id）时不再施法：
    // 治疗量和 affected 都在施法者那一侧处理过了，这里重放会把整招再放一遍
    //（和其他组队增益 use() 开头的 client_id != 0 早退是同一个约定）。
    if (client_id != 0) {
      return;
    }
    auto action_type = CharacterLogicSystem::LoadActionType(sf);
    if (action_type != CharacterLogicSystem::ActionEnum::kClimb) {
      CharacterLogicSystem::RunAction(sf, u"alert2");
    } else {
      CharacterLogicSystem::self_climb_animate_cooldown_ =
          Window::dt_now_ + 700;
    }

    // x 是 WZ 的治愈率（40→100）。
    const int heal_base = std::max(1, SkillInt(u"2301001", ski_lv, u"x", 40));
    const double bless_bonus = BlessHealBonus();
    const auto heal_rect = SkillGameInstance::LoadSkiR(u"2301001");
    // 治疗对象 = 自己 + 框内队友（RunBuffCheck 已经把"必须在队伍里、
    // 在同一张图、不在 dead 状态、坐标落在半开框内"都判过了）。
    const auto healed_players =
        CharacterLogicSystem::RunBuffCheck(sf, heal_rect);
    const int heal_t = std::max(1, static_cast<int>(healed_players.size()));
    const uint64_t self_id = ServerMain::local_addr_;

    // maplegd DamageFormulas.get_heal_pool + server_buffs._heal：
    //   pool = trunc(((INT×r + LUK) / 1000 + 2.5) × MagicTotal × x/100
    //                × ((t-1)×0.5 + 1))，r ~ U(0.1, 1.2) 每个受术者各摇一次
    //   amount = pool / t × (1 + Bless.x/100)
    const auto roll_heal = [heal_base, bless_bonus, heal_t]() -> int32_t {
      std::uniform_real_distribution<double> heal_roll(0.1, 1.2);
      const double raw =
          ((static_cast<double>(CharacterStatGameInstance::GetIntPoint()) *
                heal_roll(RandomGameInstance::gen_) +
            static_cast<double>(CharacterStatGameInstance::GetLukPoint())) /
               1000.0 +
           2.5) *
          static_cast<double>(CharacterStatGameInstance::GetMagicTotal()) *
          (static_cast<double>(heal_base) / 100.0) *
          ((static_cast<double>(heal_t) - 1.0) * 0.5 + 1.0);
      const double amount = std::trunc(raw) / heal_t * bless_bonus;
      return static_cast<int32_t>(std::max(1.0, std::trunc(amount)));
    };

    // 自己：本地加血 + 蓝色治疗数字（maplegd USER_EFFECT 16，只报实际回复量）。
    {
      const int32_t amount = roll_heal();
      const int32_t before = CharacterStatGameInstance::GetHp();
      CharacterStatGameInstance::SetHp(std::min(
          CharacterStatGameInstance::GetHpMax(), before + amount));
      CharacterLogicSystem::ShowHealNumber(
          CharacterStatGameInstance::GetHp() - before);
    }
    // 队友：HP 只在组队面板的成员条目里，直接加；他们的 affected 由
    // HandleSki 按技能包里的 player 条目播。
    std::vector<uint64_t> affected_members;
    for (const uint64_t cid : healed_players) {
      if (cid == self_id) {
        continue;
      }
      HealPartyMember(cid, roll_heal());
      affected_members.push_back(cid);
    }

    const int mob_count =
        std::max(1, SkillInt(u"2301001", ski_lv, u"mobCount", 6));
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, heal_rect, mob_count);
    CheckMobs damage_cm;
    for (auto& mob : cm.data) {
      auto* info = MobGameInstance::LoadMobInfo(mob.mob.id);
      auto* undead = info == nullptr ? nullptr : info->get_child(u"undead");
      if (undead == nullptr || undead->type != wz::Type::Int ||
          static_cast<wz::Property<int>*>(undead)->get() == 0) {
        continue;
      }
      damage_cm.data.push_back(std::move(mob));
    }
    if (!damage_cm.data.empty()) {
      // MeowDB Heal（对不死怪伤害分支，maplegd DamageFormulas.roll_heal）：
      //   Raw = trunc(pool) / t / 1.5，t = max(2, 人物 + 不死怪数)，
      //   r ~ U(0.1, 1.2)，S = 治愈率 x / 100。
      // 这里只算到 Raw；魔防 / 等级差 / 暴击由 CreateAttackPayload 的
      // base_damage 分支（RollPrecomputedMagicDamage）补上 —— 以前走 raw_damage
      // 直接当最终值，等于跳过了魔防和暴击，伤害系统性偏高。
      std::uniform_real_distribution<double> r_dist(0.1, 1.2);
      const double r = r_dist(RandomGameInstance::gen_);
      const double pool =
          ((static_cast<double>(CharacterStatGameInstance::GetIntPoint()) * r +
            static_cast<double>(CharacterStatGameInstance::GetLukPoint())) /
               1000.0 +
           2.5) *
          static_cast<double>(CharacterStatGameInstance::GetMagicTotal()) *
          (static_cast<double>(heal_base) / 100.0);
      const int t = std::max(2, static_cast<int>(damage_cm.data.size()) + 1);
      const double base =
          std::trunc(pool) * (1.0 + 0.5 * (t - 1)) / t / 1.5;
      // maplegd cast_heal：先按距离取最近 mobCount 只，再随机洗牌
      //（每项与一个随机下标交换，不是 Fisher-Yates），落点顺序按洗牌后排。
      auto& picked = damage_cm.data;
      for (size_t i = 0; i < picked.size(); ++i) {
        std::uniform_int_distribution<int> pick(
            0, static_cast<int>(picked.size()) - 1);
        std::swap(picked[i], picked[pick(RandomGameInstance::gen_)]);
      }
      // 每只怪 50ms 间隔（maplegd CharacterAttack.LEGACY_AREA_DELAY_MS）。
      for (size_t i = 0; i < picked.size(); ++i) {
        picked[i].base_damage = base;
        picked[i].delay = static_cast<uint64_t>(50 * i);
      }
    }
    auto delay = SkillGameInstance::LoadSkiTime(sf);
    // 只有不死系会被治疗术攻击；其中没掷中的才显示/上报 MISS。
    CheckMobs missed_undead;
    for (const auto& mob : cm.miss) {
      auto* info = MobGameInstance::LoadMobInfo(mob.mob.id);
      auto* undead = info == nullptr ? nullptr : info->get_child(u"undead");
      if (undead != nullptr && undead->type == wz::Type::Int &&
          static_cast<wz::Property<int>*>(undead)->get() != 0) {
        missed_undead.miss.push_back(mob);
      }
    }
    SkillGameInstance::HandleMisses(missed_undead, sf.pos, delay);
    fbs::ClientCharacterAttackT cat;
    if (!damage_cm.data.empty()) {
      cat = SkillGameInstance::CreateAttackPayload(damage_cm, sf.pos, delay);
      ClientRequest::SendToHost(cat);
    }
    SendHealSkill(2301001, ski_lv, cat, affected_members);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 2301002 Invincible：减少物理伤害，并让接触伤害来源受到无属性魔法伤害。
void Invincible() {
  GameSkill g_skill;
  g_skill.id = u"2301002";
  g_skill.climb = true;
  g_skill.can_use = [](int) {
    // 前置（Heal 5 级）走本地 WZ req 表（RunSkill 统一判定）。
    return IsMagicWeapon(CharacterGameInstance::self_);
  };
  g_skill.buff_stat = [](int lv, SkillBuffStat& stat) {
    // 095 nInvincible：x% 直接削减最终物理伤害（不是加防）。
    stat.damage_reduce += SkillInt(u"2301002", lv, u"x", 0);
  };
  // h1：「受到的物理伤害-10%，以基础攻击力10造成无属性魔法伤害，持续100秒」
  // → 被击时按 WZ 的 dot% 反弹一次无属性伤害（和 Power Guard 1111005
  // 同一套回包方式）。以前只做了减伤，dot 部分没实现。
  g_skill.hit = [](GameMob* mob, uint64_t damage) -> uint64_t {
    const uint8_t lv = JobSkillGameInstance::LoadSkiLevel(u"2301002");
    if (lv == 0 || mob == nullptr) {
      return damage;
    }
    const int dot = std::max(0, SkillInt(u"2301002", lv, u"dot", 0));
    if (dot <= 0) {
      return damage;
    }
    // maplegd player_hits._roll_reflect → DamageFormulas.roll_dot：
    //   dot/100 × MAD × (INT/125 + 1) ÷ 等级差，**不除魔防、不摇 mastery 浮动**。
    // 以前这里走 RollMagicDamage（会除魔防 + 摇 mastery 1 的浮动），
    // 反伤比 maplegd 低一截。
    const uint32_t reflect =
        CharacterStatGameInstance::RollDotDamage(dot, *mob, nullptr);
    fbs::ClientCharacterAttackT cat;
    fbs::CharacterAttackT ct;
    ct.mob_index = mob->index;
    ct.attack = std::make_unique<fbs::AttackT>();
    ct.attack->num = std::max<uint64_t>(1, reflect);
    // maplegd player_hits.REFLECT_DELAY_MS：反伤数字在触碰后 100ms 才落地。
    ct.attack->delay = Window::dt_time_ + 100;
    ct.left = CharacterGameInstance::self_.pos.x < mob->pos.x;
    cat.payload.push_back(
        std::make_unique<fbs::CharacterAttackT>(std::move(ct)));
    ClientRequest::SendToHost(cat);
    return damage;
  };
  g_skill.end = []() {
    std::erase_if(SkillGameInstance::ski_,
                  [](const GameSkill& s) { return s.id == u"2301002"; });
    CharacterStatGameInstance::Update();
  };
  g_skill.use = [g_skill](uint64_t client_id, int ski_lv) mutable {
    g_skill.end();
    g_skill.lv = static_cast<uint8_t>(std::clamp(ski_lv, 1, 20));
    const uint64_t duration =
        static_cast<uint64_t>(
            std::max(1, SkillInt(u"2301002", g_skill.lv, u"time", 100))) *
        1000;
    g_skill.duration = duration;
    g_skill.destroy = Window::dt_now_ + duration;
    SkillGameInstance::ski_.push_back(g_skill);
    CharacterStatGameInstance::Update();
    SendBuffState(2301002, 1);
    if (client_id == 0) {
      auto& sf = CharacterGameInstance::self_;
      auto action_type = CharacterLogicSystem::LoadActionType(sf);
      if (action_type != CharacterLogicSystem::ActionEnum::kClimb) {
        CharacterLogicSystem::RunAction(sf, u"alert2");
      } else {
        CharacterLogicSystem::self_climb_animate_cooldown_ =
            Window::dt_now_ + 700;
      }
      SendSkill(2301002, g_skill.lv, fbs::ClientCharacterAttackT{});
    }
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 2301003 Bless：全队减伤 + 提高 Heal 的治疗量。
//
// 本版本的 Bless 只有这两个效果（WZ level 里的 y 和 x；h1/h20 文案：
// "All Damage taken is reduced by 5%..15%, and HP recovery from the Heal
//  skill is increased by 1%..10%"）。以前这里读 indieAcc / indieEva —— 本地
// 2301003 根本没有这两个键，等于一个什么都不做的空 buff。
void Bless() {
  GameSkill g_skill;
  g_skill.id = u"2301003";
  g_skill.climb = true;
  g_skill.can_use = [](int) {
    // 前置（Invincible 5 级）走本地 WZ req 表（RunSkill 统一判定）。
    return IsMagicWeapon(CharacterGameInstance::self_);
  };
  g_skill.buff_stat = [](int lv, SkillBuffStat& stat) {
    // y = 所有受到的伤害 -y%（maplegd get_bless_absorbed，见 ApplyDamageAbsorb）。
    // x = Heal 的治疗量 +x%：在 2301001 里按施法者当前的 Bless 等级读取
    //（maplegd server_buffs.gd:49-52），所以这里不用记。
    stat.damage_absorb += SkillInt(u"2301003", lv, u"y", 0);
  };
  g_skill.end = []() {
    std::erase_if(SkillGameInstance::ski_,
                  [](const GameSkill& s) { return s.id == u"2301003"; });
    CharacterStatGameInstance::Update();
  };
  g_skill.use = [g_skill](uint64_t client_id, int ski_lv) mutable {
    g_skill.end();
    g_skill.lv = static_cast<uint8_t>(std::clamp(ski_lv, 1, 20));
    const uint64_t duration =
        static_cast<uint64_t>(
            std::max(1, SkillInt(u"2301003", g_skill.lv, u"time", 100))) *
        1000;
    g_skill.duration = duration;
    g_skill.destroy = Window::dt_now_ + duration;
    SkillGameInstance::ski_.push_back(g_skill);
    CharacterStatGameInstance::Update();
    SendBuffState(2301003, 1);
    if (client_id != 0) {
      return;
    }
    auto& sf = CharacterGameInstance::self_;
    auto action_type = CharacterLogicSystem::LoadActionType(sf);
    if (action_type != CharacterLogicSystem::ActionEnum::kClimb) {
      CharacterLogicSystem::RunAction(sf, u"alert2");
    } else {
      CharacterLogicSystem::self_climb_animate_cooldown_ =
          Window::dt_now_ + 700;
    }
    auto g_r = SkillGameInstance::LoadSkiR(u"2301003");
    auto players = CharacterLogicSystem::RunBuffCheck(sf, g_r);
    auto ckt =
        SkillGameInstance::CreateSkillPayload(players, 2301003, g_skill.lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, g_skill.lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 2301004 Holy Arrow：发射 3 支圣箭，最多命中 3 个目标。
void HolyArrow() {
  GameSkill g_skill;
  g_skill.id = u"2301004";
  g_skill.can_use = [](int) {
    return IsMagicWeapon(CharacterGameInstance::self_);
  };
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsMagicWeapon(sf)) {
      return;
    }
    CharacterLogicSystem::RunAction(sf, u"shoot1");

    const int mad = std::max(0, SkillInt(u"2301004", ski_lv, u"mad", 0));
    const int mastery =
        std::clamp(SkillInt(u"2301004", ski_lv, u"mastery", 1), 1, 10);
    const int attack_count =
        std::max(1, SkillInt(u"2301004", ski_lv, u"attackCount", 1));
    const int bullet_count =
        std::max(1, SkillInt(u"2301004", ski_lv, u"bulletCount", 3));
    // 095：弹道穿透型技能，目标数取 WZ mobCount（本地 2301004 = 3）。
    const int target_count =
        std::max(1, SkillInt(u"2301004", ski_lv, u"mobCount", 1));

    // maplegd CharacterAttack.cast：2301004 的 processtype 是 116（魔法弹），
    // 从身前 MAGIC_START(50) 起、y = feet - SHOT_HEIGHT(28) 按 20px 分带扫到
    // range（缺省 MAGIC_RANGE 300）。maplegd 的 cast 只取一个目标，这里保留
    // 本地的 WZ mobCount 目标数，几何仍走同一套分带。
    const int raw_range = SkillInt(u"2301004", ski_lv, u"range", 0);
    const int spell_range = raw_range > 0 ? raw_range : 300;
    const int direction = sf.flip ? 1 : -1;
    const SDL_FPoint arrow_origin{sf.pos.x, sf.pos.y - 28.0f};
    const int near_x = static_cast<int>(sf.pos.x) + direction * 50;
    const int far_x = static_cast<int>(sf.pos.x) + direction * spell_range;
    auto cm = CharacterLogicSystem::RunBandLineAttackCheck(
        sf, arrow_origin, near_x, far_x, target_count, 0, false, false);
    // 2301004 elemAttr is read from WZ by CreateAttackPayload; do not force 'P'.
    for (auto& mob : cm.data) {
      // One damage packet for all three arrows: 3 hits, 120ms apart.
      mob.hits.assign(static_cast<size_t>(attack_count * bullet_count), mad);
      mob.magic_mastery = mastery;
    }

    const auto delay = SkillGameInstance::LoadSkiTime(sf);
    const int ball_delay =
        std::max(0, SkillInt(u"2301004", ski_lv, u"ballDelay", 150));
    auto pos = sf.pos;
    pos.y -= 28;
    SDL_FPoint goal = pos;
    goal.x += sf.flip ? static_cast<float>(spell_range)
                      : -static_cast<float>(spell_range);

    uint64_t impact = delay;
    bool hit = false;
    const bool had_target = !cm.data.empty();
    bool blocked = false;
    SDL_FPoint shared_end = goal;
    for (int i = 0; i < bullet_count; ++i) {
      // All arrows share the first arrow's resolved target/terrain result.
      auto ball_cm = cm;
      SDL_FPoint arrow_goal = blocked ? shared_end : goal;
      auto cct = BallGameInstance::CreateBallPayload(
          ball_cm, pos, arrow_goal, delay + i * ball_delay, sf.page, 700,
          u"230.img/skill/2301004/ball");
      if (blocked) {
        // Terrain stopped the first arrow; later arrows stop at the same point.
        cct.payload->ball->x2 = shared_end.x;
        cct.payload->ball->y2 = shared_end.y;
      }
      ClientRequest::SendToHost(cct);
      ServerBallInstance::HandleServerB(cct.payload);
      if (i == 0) {
        cm = std::move(ball_cm);
        impact = BallGameInstance::LoadBallTime(cct);
        hit = !cm.data.empty();
        if (had_target && !hit) {
          blocked = true;
          shared_end = {cct.payload->ball->x2, cct.payload->ball->y2};
        }
      }
    }

    fbs::ClientCharacterAttackT cat;
    if (hit) {
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, impact, 120,
                                                  "", "");
      ClientRequest::SendToHost(cat);
    }
    SendSkill(2301004, ski_lv, cat);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

}  // namespace

[[maybe_unused]] static const bool r = [] {
  MpEaterPassive();
  Teleport();
  Heal();
  Invincible();
  Bless();
  HolyArrow();
  return true;
}();

}  // namespace sdlms
