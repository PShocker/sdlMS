
#include "src/client/game/game_ball.h"
#include "src/client/game/game_chat.h"
#include "src/client/game/game_skill.h"
#include "src/client/game_instance/afterimage_game_instance.h"
#include "src/client/game_instance/ball_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/chat_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/game_skill/shadow_partner_ball.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/request/client_request.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_ball_instance.h"
#include "src/server/server_instance/server_character_instance.h"
#include "src/server/server_instance/server_mob_instance.h"

#include <SDL3/SDL_rect.h>
#include <wz/Property.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <random>
#include <vector>

namespace sdlms {

static void FlashJump() {
  GameSkill g_skill;
  g_skill.fall = true;
  g_skill.id = u"4111005";
  g_skill.end = []() {};

  g_skill.frame = []() { return; };

  g_skill.use = [g_skill](uint64_t client_id, int ski_lv) mutable {
    auto& ski = SkillGameInstance::ski_;
    auto& sf = CharacterGameInstance::self_;
    auto action_type = CharacterLogicSystem::LoadActionType(sf);
    if (action_type != CharacterLogicSystem::ActionEnum::kJump) {
      return;
    }
    // 095 二段跳：竖直速度重置成一次完整跳跃的速度（不叠加当前下落速度），
    // 水平方向给 WZ x 的固定冲刺速度，并重新播放 jump 动作。
    const int x = std::max(
        1, static_cast<int>(SkillGameInstance::LoadSkiLevelInt(
               u"4111005", static_cast<uint8_t>(std::max(1, ski_lv)), u"x",
               304)));
    CharacterLogicSystem::self_vspeed_ =
        CharacterStatGameInstance::GetVspeedMin() * 0.1f;
    CharacterLogicSystem::self_hspeed_ =
        (sf.flip == 1 ? 1.0f : -1.0f) * static_cast<float>(x);
    CharacterLogicSystem::RunAction(sf, u"jump");
    CharacterLogicSystem::self_two_jump_cooldown_ = UINT64_MAX;
    auto ckt = SkillGameInstance::CreateSkillPayload(4111005, ski_lv);
    ckt.x = sf.pos.x;
    ckt.y = sf.pos.y;
    ckt.flip = sf.flip;
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0,
                                       ckt.x, ckt.y, ckt.flip);
    ClientRequest::SendToHost(ckt);
    SkillGameInstance::Skis()[u"4111005"].cd = Window::dt_now_ + 100;
  };

  auto& skills = SkillGameInstance::Skis();
  skills[g_skill.id] = g_skill;
}

static void Avenger() {
  GameSkill g_skill;
  g_skill.id = u"4111004";
  g_skill.can_use = [](int lv) {
    return SkillGameInstance::HasAmmo(u"4111004", lv);
  };
  g_skill.use = [](uint64_t client_id, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    // WZ bulletConsume=4：复仇者一次消耗 4 枚飞镖。
    if (!SkillGameInstance::ConsumeAmmo(u"4111004", ski_lv)) {
      return;
    }
    CharacterLogicSystem::RunAction(sf, u"avenger");
    auto delay = SkillGameInstance::LoadSkiTime(sf);
    auto ski_lvl2 = std::to_string(ski_lv);
    std::u16string path = u"411.img/skill/4111004/ball";
    auto pos = sf.pos;
    pos.y -= 30;
    auto page = sf.page;
    SDL_FPoint goal = pos;
    const auto w = 400;
    const auto h = 72;
    if (sf.flip) {
      goal.x += w;
    } else {
      goal.x -= w;
    }
    CheckMobs cm;
    auto cct = BallGameInstance::CreateBallPayload(cm, pos, goal, delay, page,
                                                   800, path);
    // 4111001 影分身：复仇者扔出的飞镖也由影分身补发一颗。
    SendBallWithShadow(cct);

    fbs::ClientCharacterAttackT cat;
    SDL_FPoint lt{-w, -h};
    SDL_FPoint rb{0, 0};
    auto g_r = SkillGameInstance::LoadR(lt, rb, sf.pos, sf.flip);
    cm = CharacterLogicSystem::RunAttackCheck(sf, g_r);
    if (!cm.data.empty()) {
      // WZ damage（lv1 90%）与 mobCount 取代原来固定的 100×直线判定。
      const int damage =
          std::max(0, static_cast<int>(SkillGameInstance::LoadSkiLevelInt(
                          u"4111004", static_cast<uint8_t>(ski_lv), u"damage",
                          90)));
      for (auto& data : cm.data) {
        cct.payload->ball->mob_index = data.mob.index;
        auto mob_pos = MobGameInstance::data_.at(data.mob.index).mob.pos;
        cct.payload->ball->y1 = mob_pos.y;
        cct.payload->ball->x2 = 0;
        cct.payload->ball->y2 = 0;
        data.delay = BallGameInstance::LoadBallTime(cct);
        data.hits = {damage};
      }
      // Create and send attack payload
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, 0);
      for (auto& data : cat.payload) {
        data->effect = "Afterimage/hit.img/sword2";
      }
      ClientRequest::SendToHost(cat);
    } else {
      SkillGameInstance::HandleMisses(cm, sf.pos, 0);
    }
    auto ckt = SkillGameInstance::CreateSkillPayload(4111004, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  auto& skills = SkillGameInstance::Skis();
  skills[g_skill.id] = g_skill;
}

// ---------------------------------------------------------------------------
// 三转隐士：Claw Guard / Meso Saver / Shadow Partner / Shadow Web / Shadow Meso
// 数值读本地 Skill.wz 的 411.img/level/<lv>。
// ---------------------------------------------------------------------------
namespace {

int SkillValue(const char16_t* id, int lv, const char16_t* key, int def) {
  return static_cast<int>(SkillGameInstance::LoadSkiLevelInt(
      id, static_cast<uint8_t>(std::max(1, lv)), key, def));
}

void PushBuffState(int id, int sub) {
  fbs::StateT st;
  st.state = fbs::StateEnum_BUFF_SKILL;
  st.val = id;
  st.sub_val = sub;
  CharacterLogicSystem::ccs_.payload.push_back(std::make_unique<fbs::StateT>(st));
}

void TakeItem(const char16_t* id, int count) {
  if (count <= 0) {
    return;
  }
  auto* item = PackageGameInstance::LoadItem(std::u16string(id));
  if (item != nullptr) {
    ItemGameInstance::DecItemNum(*item, count);
  }
}

// 给命中怪物施加减益；DoT 类型按 fp_wizard.cpp 的打包方式处理。
void ApplyMobDebuff(GameDebuff::DebuffType type, CheckMobs& cm,
                    uint64_t delay, uint64_t duration, int64_t sub_val = 0,
                    int64_t dot_damage = 0, int64_t dot_interval = 1000) {
  fbs::ClientMobDebuffT cmb;
  cmb.map_id = SceneSystemInstance::map_id_;
  for (auto& mob : cm.data) {
    auto it = MobGameInstance::data_.find(mob.mob.index);
    if (it == MobGameInstance::data_.end() ||
        !SkillGameInstance::MobDebuffAllowed(mob.mob, type)) {
      continue;
    }
    auto md = std::make_unique<fbs::MobDebuffT>();
    md->mob_index = mob.mob.index;
    md->payload = std::make_unique<fbs::StateT>();
    md->payload->val = static_cast<int64_t>(type);
    SkillGameInstance::TagMobDebuff(*md->payload);
    if (type == GameDebuff::DebuffType::kPoison) {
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

// 4110000 Claw Guard：被动增加防御（pddX 是百分比，这里按防御值近似）。
void ClawGuard() {
  GameSkill g_skill;
  g_skill.id = u"4110000";
  g_skill.passive = [](int ski_lv) {
    const int pdd_x = std::max(0, SkillValue(u"4110000", ski_lv, u"pddX", 0));
    CharacterStatGameInstance::SetSkiDef(pdd_x);
    // y=3..5：格挡物理攻击的概率（%）。
    SkillGameInstance::claw_guard_chance_ =
        std::clamp(SkillValue(u"4110000", ski_lv, u"y", 0), 0, 100);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 4111000 Meso Saver：消耗"等级×30 楓币 + 魔法石 1 个"，10~20 分钟内
// 抵挡一次致命伤害并恢复 5% 最大 HP（描述 h1）。不是金币折扣。
void MesoSaver() {
  GameSkill g_skill;
  g_skill.id = u"4111000";
  g_skill.can_use = [](int ski_lv) {
    const uint64_t cost = static_cast<uint64_t>(
        std::max(1, CharacterGameInstance::self_.level) * 30);
    return PackageGameInstance::meso_ >= cost;
  };
  g_skill.hit = [](GameMob*, uint64_t damage) -> uint64_t {
    const int hp = CharacterStatGameInstance::GetHp();
    if (hp <= 0 || damage < static_cast<uint64_t>(hp)) {
      return damage;
    }
    // 致命伤害：先恢复 5% 最大 HP，再把伤害压到"剩 1 HP"，然后结束 buff。
    const int hp_max = std::max(1, CharacterStatGameInstance::GetHpMax());
    CharacterStatGameInstance::SetHp(std::min(
        hp_max, hp + std::max(1, hp_max * 5 / 100)));
    std::erase_if(SkillGameInstance::ski_,
                  [](const GameSkill& s) { return s.id == u"4111000"; });
    PushBuffState(4111000, 0);
    CharacterStatGameInstance::Update();
    // 触发提示：说明这次是 Meso Saver 挡下了致命伤害。
    {
      GameChat chat{};
      chat.type = GameChatEnum::kSystem;
      chat.text = WzResource::LoadMSString(
          u"hermit/t0", u"Meso Saver 效果发动：抵挡了致命伤害。");
      chat.time = Window::dt_time_;
      ChatGameInstance::chats_.push_back(std::move(chat));
    }
    return static_cast<uint64_t>(std::max(0, hp - 1));
  };
  g_skill.use = [g_skill](uint64_t, int ski_lv) mutable {
    auto& ski = SkillGameInstance::ski_;
    const uint64_t cost = static_cast<uint64_t>(
        std::max(1, CharacterGameInstance::self_.level) * 30);
    if (PackageGameInstance::meso_ < cost) {
      return;
    }
    PackageGameInstance::meso_ -= cost;
    std::erase_if(ski, [](const GameSkill& s) { return s.id == u"4111000"; });
    g_skill.lv = static_cast<uint8_t>(ski_lv);
    const int time_s = std::max(1, SkillValue(u"4111000", ski_lv, u"time", 600));
    g_skill.duration = static_cast<uint64_t>(time_s) * 1000;
    g_skill.destroy = Window::dt_now_ + g_skill.duration;
    g_skill.end = [] {
      std::erase_if(SkillGameInstance::ski_,
                    [](const GameSkill& s) { return s.id == u"4111000"; });
      PushBuffState(4111000, 0);
      CharacterStatGameInstance::Update();
    };
    ski.push_back(g_skill);
    PushBuffState(4111000, 1);
    CharacterStatGameInstance::Update();
    // 让玩家明确看到 buff 已经激活（避免以为没施放却生效）。
    {
      GameChat chat{};
      chat.type = GameChatEnum::kSystem;
      chat.text =
          WzResource::LoadMSString(u"hermit/t1", u"Meso Saver 已激活。");
      chat.time = Window::dt_time_;
      ChatGameInstance::chats_.push_back(std::move(chat));
    }
    // 必须施放才启动复活 buff；施放动作取 WZ 的 action（alert4）。
    CharacterLogicSystem::RunAction(CharacterGameInstance::self_, u"alert4");
    // 施放特效：发技能包，服务端 HandleSki 会把
    // Skill/411.img/skill/4111000 的 effect / effect0 作为 kSkillUse 特效
    // 挂到角色身上；坐标 INT32_MAX = 不固定位置，特效跟随人物。
    auto& sf = CharacterGameInstance::self_;
    auto ckt = SkillGameInstance::CreateSkillPayload(4111000, ski_lv);
    ckt.x = INT32_MAX;
    ckt.y = INT32_MAX;
    ckt.flip = sf.flip;
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0,
                                       INT32_MAX, INT32_MAX, sf.flip);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 4111001 Shadow Partner：消耗召唤石，持续时间内按 x% 提升攻击（影分身
// 的追加伤害用攻击加成近似）。
void ShadowPartner() {
  GameSkill g_skill;
  g_skill.id = u"4111001";
  // 伤害改为 CreateAttackPayload 里按 x% 追加一条分身伤害线；
  // 不再用平加物攻/魔攻的近似。三转技能不再要求召唤石。
  g_skill.use = [g_skill](uint64_t, int ski_lv) mutable {
    auto& ski = SkillGameInstance::ski_;
    std::erase_if(ski, [](const GameSkill& s) { return s.id == u"4111001"; });
    g_skill.lv = static_cast<uint8_t>(ski_lv);
    const int time_s = std::max(1, SkillValue(u"4111001", ski_lv, u"time", 150));
    g_skill.duration = static_cast<uint64_t>(time_s) * 1000;
    g_skill.destroy = Window::dt_now_ + g_skill.duration;
    g_skill.end = [] {
      std::erase_if(SkillGameInstance::ski_,
                    [](const GameSkill& s) { return s.id == u"4111001"; });
      PushBuffState(4111001, 0);
      CharacterStatGameInstance::Update();
    };
    ski.push_back(g_skill);
    PushBuffState(4111001, 1);
    CharacterStatGameInstance::Update();
    CharacterLogicSystem::RunAction(CharacterGameInstance::self_, u"alert2");
    // 施放特效：发技能包，服务端 HandleSki 会把
    // Skill/411.img/skill/4111001/effect 的帧作为 kSkillUse 特效挂到角色身上。
    // 坐标传 INT32_MAX = 不固定位置，特效每帧跟随人物（移动/转身都跟随）。
    auto& sf = CharacterGameInstance::self_;
    auto ckt = SkillGameInstance::CreateSkillPayload(4111001, ski_lv);
    ckt.x = INT32_MAX;
    ckt.y = INT32_MAX;
    ckt.flip = sf.flip;
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0,
                                       INT32_MAX, INT32_MAX, sf.flip);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 4111002 Shadow Web：范围蛛网 + 持续中毒。
void ShadowWeb() {
  GameSkill g_skill;
  g_skill.id = u"4111002";
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    CharacterLogicSystem::RunAction(sf, u"alert3");
    const auto id = u"4111002";
    const int mob_count =
        std::max(1, SkillGameInstance::LoadSkiMobCount(id, ski_lv));
    auto g_r = SkillGameInstance::LoadSkiR(id);
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, g_r, mob_count);
    SkillGameInstance::HandleMisses(cm, sf.pos,
                                    SkillGameInstance::LoadSkiTime(sf));
    if (!cm.data.empty()) {
      const auto delay = SkillGameInstance::LoadSkiTime(sf);
      const int time_s = std::max(1, SkillValue(id, ski_lv, u"time", 5));
      const int dot_time = std::max(1, SkillValue(id, ski_lv, u"dotTime", 5));
      const int dot = std::max(0, SkillValue(id, ski_lv, u"dot", 0));
      ApplyMobDebuff(GameDebuff::DebuffType::kWeb, cm, delay,
                     static_cast<uint64_t>(time_s) * 1000);
      if (dot > 0) {
        // 描述：5 秒内累计造成 dot% 伤害。以当前一次普通攻击的伤害为
        // 基准，按 dot% 分摊到 dotTime 秒（而不是固定 25 点/秒）。
        fbs::ClientCharacterAttackT base;
        for (auto& mob : cm.data) {
          fbs::CharacterAttackT ct;
          ct.mob_index = mob.mob.index;
          ct.attack = std::make_unique<fbs::AttackT>();
          ct.attack->num = CharacterStatGameInstance::RollAttackDamage(
              100, mob.mob, nullptr);
          base.payload.push_back(
              std::make_unique<fbs::CharacterAttackT>(std::move(ct)));
        }
        SkillGameInstance::ApplyDotFromPayload(
            cm, base, delay, dot, dot_time * 1000, 1000);
      }
    }
    auto ckt = SkillGameInstance::CreateSkillPayload(4111002, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 4111003 Shadow Meso：消耗楓币的固定伤害攻击（WZ moneyCon 200..500，
// x=8 表示每枚楓币 8 倍伤害；h1 "投掷200楓币造成8倍伤害"）。
void ShadowMeso() {
  GameSkill g_skill;
  g_skill.id = u"4111003";
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    const auto id = u"4111003";
    const int base_cost = std::max(1, SkillValue(id, ski_lv, u"moneyCon", 200));
    int cost = std::max(1, base_cost);
    // 按敏捷有 y% 概率把消耗减半。
    std::uniform_int_distribution<int> roll(0, 99);
    const int half_chance =
        std::clamp(SkillValue(id, ski_lv, u"y", 50), 0, 100);
    if (roll(RandomGameInstance::gen_) < half_chance) {
      cost = std::max(1, cost / 2);
    }
    if (PackageGameInstance::meso_ < static_cast<uint64_t>(cost)) {
      return;
    }
    PackageGameInstance::meso_ -= static_cast<uint64_t>(cost);
    CharacterLogicSystem::RunAttackAction(sf, false);
    auto g_r = SkillGameInstance::LoadSkiR(id);
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, g_r, 1);
    const int x = std::max(1, SkillValue(id, ski_lv, u"x", 8));
    // 固定伤害 = 投出的楓币 × x，不再吃武器攻击/熟练度。
    const int damage = std::max(1, cost * x);
    for (auto& mob : cm.data) {
      mob.hits = {damage};
      mob.raw_damage = true;
    }
    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty()) {
      auto delay = SkillGameInstance::LoadSkiTime(sf);
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, delay);
      ClientRequest::SendToHost(cat);
    } else {
      SkillGameInstance::HandleMisses(cm, sf.pos,
                                      SkillGameInstance::LoadSkiTime(sf));
    }
    auto ckt = SkillGameInstance::CreateSkillPayload(cat, 4111003, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

}  // namespace

[[maybe_unused]] static const bool r = [] {
  FlashJump();
  Avenger();
  ClawGuard();
  MesoSaver();
  ShadowPartner();
  ShadowWeb();
  ShadowMeso();
  return true;
}();

}  // namespace sdlms
