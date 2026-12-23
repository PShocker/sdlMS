
#include "src/client/game/game_drop.h"
#include "src/client/game/game_skill.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/drop_game_instance.h"
#include "src/client/game_instance/effect_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/logic/effect_logic_system.h"
#include "src/client/system/render/effect_render_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/request/client_request.h"
#include "src/server/server_instance/server_character_instance.h"

#include <SDL3/SDL_rect.h>

#include <algorithm>
#include <cstdint>
#include <vector>

namespace sdlms {

static void MesoExplosion() {
  GameSkill g_skill;
  g_skill.id = u"4211004";
  g_skill.use = [](uint64_t client_id, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    const auto id = u"4211004";
    CharacterLogicSystem::RunAction(sf, u"prone2");
    auto g_r = SkillGameInstance::LoadSkiR(id);
    const int mob_count = std::max(
        1, static_cast<int>(SkillGameInstance::LoadSkiMobCount(
               id, static_cast<uint8_t>(std::max(1, ski_lv)))));
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, g_r, mob_count);
    fbs::ClientCharacterAttackT cat;
    fbs::ClientDropFadeT ccdf;
    ccdf.map_id = SceneSystemInstance::map_id_;
    uint64_t meso = 0;
    for (const auto& [k, v] : DropGameInstance::data_) {
      if (v.type != GameDrop::DropEnum::kLand) {
        continue;
      }
      if (SDL_PointInRectFloat(&v.pos, &g_r)) {
        if (v.data->id == u"00000000") {
          meso += ItemGameInstance::LoadItemNum(v.data);
          ccdf.random_id.push_back(v.random_id);
        }
      }
    }
    if (!ccdf.random_id.empty()) {
      ClientRequest::SendToHost(ccdf);
    }
    if (!cm.data.empty() && meso > 0) {
      auto delay = SkillGameInstance::LoadSkiTime(sf);
      // WZ x=900..1500：每枚楓币按 x% 结算（h1 的"熟练度90%"对应
      // 90%~110% 浮动，这里保留 x% 的整数结算）。
      const int x = std::max(
          1, static_cast<int>(SkillGameInstance::LoadSkiLevelInt(
                 id, static_cast<uint8_t>(std::max(1, ski_lv)), u"x", 900)));
      for (auto& data : cm.data) {
        data.hits = {static_cast<int64_t>(meso) * x / 100};
        data.raw_damage = true;
      }
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, delay);
      ClientRequest::SendToHost(cat);
    } else if (meso > 0) {
      SkillGameInstance::HandleMisses(cm, sf.pos,
                                      SkillGameInstance::LoadSkiTime(sf));
    }
    auto ckt = SkillGameInstance::CreateSkillPayload(cat, 4211004, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  auto& skills = SkillGameInstance::Skis();
  skills[g_skill.id] = g_skill;
}

static void Assaulter() {
  GameSkill g_skill;
  g_skill.id = u"4211001";

  struct DataPack {
    GameCharacter* c;
    std::vector<GameEffect> es;
  };

  g_skill.effect = [](SDL_FPoint p, GameEffect* e, bool f) {

    const std::type_info& tp = e->data.type();
    if (tp == typeid(GameCharacter*)) {
      DataPack d;
      auto g_character = std::any_cast<GameCharacter*>(e->data);
      d.c = g_character;
      GameEffect ef = {
          .id = u"4211001",
          .index = 0,
          .time = 0,
          .delay = 0,
          .type = GameEffect::EffectType::kSkillUse,
          .pos = std::nullopt,
          .data = g_character,
      };
      d.es.emplace_back(ef);
      ef.order = 0;
      d.es.emplace_back(ef);
      e->data = d;
    }


    if (EffectLogicSystem::RunEffect(*e)) {
      return false;
    }
    // e->data was replaced with the DataPack above, so casting it back to
    // GameCharacter* throws std::bad_any_cast (uncaught -> terminate).
    auto* pack = std::any_cast<DataPack>(&e->data);
    if (pack == nullptr || pack->c == nullptr) {
      return false;
    }
    EffectRenderSystem::RenderEffect(pack->c->pos, *e);
    return false;
  };
  g_skill.use = [](uint64_t client_id, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    CharacterLogicSystem::RunAttackAction(sf, false);
    auto g_r = SkillGameInstance::LoadSkiR(u"4211001");
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, g_r);
    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty()) {
      auto delay = SkillGameInstance::LoadSkiTime(sf);
      const int damage = std::max(
          0, static_cast<int>(SkillGameInstance::LoadSkiLevelInt(
                 u"4211001", static_cast<uint8_t>(ski_lv), u"damage", 480)));
      for (auto& data : cm.data) {
        data.hits = {damage};
      }
      // Create and send attack payload
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, delay);
      ClientRequest::SendToHost(cat);
      // 4211001 突击者：冲到目标身后（WZ 描述"并移动到其身后"）。
      // 全 Miss 时 cm 已在 CreateAttackPayload 里被清空，不能取 [0]。
      if (!cm.data.empty()) {
        const auto& target = cm.data[0].mob;
        const float dir = target.pos.x >= sf.pos.x ? 1.0f : -1.0f;
        sf.pos.x = target.pos.x + dir * 40.0f;
        sf.pos.y = target.pos.y;
        CharacterLogicSystem::self_hspeed_ = 0;
        CharacterLogicSystem::self_vspeed_ = 0;
      }
    } else {
      SkillGameInstance::HandleMisses(cm, sf.pos,
                                      SkillGameInstance::LoadSkiTime(sf));
    }
    auto ckt = SkillGameInstance::CreateSkillPayload(cat, 4211001, ski_lv);
    ckt.x = sf.pos.x;
    ckt.y = sf.pos.y;
    ckt.flip = sf.flip;
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0,
                                       ckt.x, ckt.y, ckt.flip);
    ClientRequest::SendToHost(ckt);
    // 地面位移，与瞬移不同
  };
  auto& skills = SkillGameInstance::Skis();
  skills[g_skill.id] = g_skill;
}

// ---------------------------------------------------------------------------
// 三转侠盗：Chakra / Meso Guard / Band of Thieves / 三转二段跳
// 数值读本地 Skill.wz 的 421.img/level/<lv>。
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

// 4210000 Chakra：被动。实际效果挂在 thug（4001001 Dark Sight）的 frame 上：
// 隐身术期间 HP 低于 y% 时，在 time 秒内恢复 z% 最大 HP；触发后进入
// cooltime 冷却（描述为 60 秒）。这里只注册被动让技能树/加点完整。
void Chakra() {
  GameSkill g_skill;
  g_skill.id = u"4210000";
  g_skill.passive = [](int) {};
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 4211000 Meso Guard：持续时间内按 x% 减伤（金币抵伤用减伤近似）。
void MesoGuard() {
  GameSkill g_skill;
  g_skill.id = u"4211000";
  // WZ：x% 的伤害由金币吸收，吸收部分再按 y% 折算成金币消耗。
  g_skill.hit = [](GameMob*, uint64_t damage) -> uint64_t {
    const int lv = JobSkillGameInstance::LoadSkiLevel(u"4211000");
    if (lv <= 0 || damage == 0) {
      return damage;
    }
    const int x = std::clamp(SkillValue(u"4211000", lv, u"x", 30), 0, 90);
    const int y = std::clamp(SkillValue(u"4211000", lv, u"y", 50), 1, 100);
    uint64_t absorbed = damage * static_cast<uint64_t>(x) / 100;
    uint64_t cost = absorbed * static_cast<uint64_t>(y) / 100;
    const uint64_t meso = PackageGameInstance::meso_;
    if (cost > meso) {
      cost = meso;
      absorbed = cost * 100 / static_cast<uint64_t>(y);
    }
    if (cost == 0 || absorbed == 0) {
      return damage;
    }
    PackageGameInstance::meso_ -= cost;
    return damage - std::min(absorbed, damage);
  };
  g_skill.use = [g_skill](uint64_t, int ski_lv) mutable {
    auto& ski = SkillGameInstance::ski_;
    // WZ processtype=113 + 描述"使用时开启，再次使用关闭"：开关型。
    const bool active = std::ranges::any_of(
        ski, [](const GameSkill& s) { return s.id == u"4211000"; });
    if (active) {
      std::erase_if(ski, [](const GameSkill& s) {
        return s.id == u"4211000";
      });
      PushBuffState(4211000, 0);
      CharacterStatGameInstance::Update();
      return;
    }
    g_skill.lv = static_cast<uint8_t>(ski_lv);
    g_skill.duration = 0;
    g_skill.destroy = 0;
    g_skill.end = [] {
      std::erase_if(SkillGameInstance::ski_,
                    [](const GameSkill& s) { return s.id == u"4211000"; });
      PushBuffState(4211000, 0);
      CharacterStatGameInstance::Update();
    };
    ski.push_back(g_skill);
    PushBuffState(4211000, 1);
    CharacterStatGameInstance::Update();
    CharacterLogicSystem::RunAction(CharacterGameInstance::self_, u"alert2");
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 4211002 Band of Thieves：范围连击。
void BandOfThieves() {
  GameSkill g_skill;
  g_skill.id = u"4211002";
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    CharacterLogicSystem::RunAttackAction(sf, false);
    const auto id = u"4211002";
    const int mob_count =
        std::max(1, SkillGameInstance::LoadSkiMobCount(id, ski_lv));
    auto g_r = SkillGameInstance::LoadSkiR(id);
    auto cm = CharacterLogicSystem::RunAttackCheck(sf, g_r, mob_count);
    const int damage = std::max(0, SkillValue(id, ski_lv, u"damage", 160));
    for (auto& mob : cm.data) {
      mob.hits = {damage};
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
    auto ckt = SkillGameInstance::CreateSkillPayload(cat, 4211002, ski_lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 4211003 偷窃：开启后攻击命中按 prop 掉金币（实际掉落逻辑在
// SkillGameInstance::CreateAttackPayload 的 TriggerPickpocket 里）。
void Pickpocket() {
  GameSkill g_skill;
  g_skill.id = u"4211003";
  g_skill.use = [g_skill](uint64_t, int ski_lv) mutable {
    auto& ski = SkillGameInstance::ski_;
    // WZ processtype=113：开关型（描述"使用时开启，再次使用关闭"）。
    const bool active = std::ranges::any_of(
        ski, [](const GameSkill& s) { return s.id == u"4211003"; });
    if (active) {
      std::erase_if(ski, [](const GameSkill& s) {
        return s.id == u"4211003";
      });
      PushBuffState(4211003, 0);
      return;
    }
    g_skill.lv = static_cast<uint8_t>(ski_lv);
    g_skill.duration = 0;
    g_skill.destroy = 0;
    g_skill.end = [] {
      std::erase_if(SkillGameInstance::ski_,
                    [](const GameSkill& s) { return s.id == u"4211003"; });
      PushBuffState(4211003, 0);
    };
    ski.push_back(g_skill);
    PushBuffState(4211003, 1);
    CharacterLogicSystem::RunAction(CharacterGameInstance::self_, u"alert2");
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 4211005 三转二段跳（与隐士 Flash Jump 同机制）。
void ChiefFlashJump() {
  GameSkill g_skill;
  g_skill.fall = true;
  g_skill.id = u"4211005";
  g_skill.end = []() {};
  g_skill.frame = []() { return; };
  g_skill.use = [g_skill](uint64_t, int ski_lv) mutable {
    auto& sf = CharacterGameInstance::self_;
    auto action_type = CharacterLogicSystem::LoadActionType(sf);
    if (action_type != CharacterLogicSystem::ActionEnum::kJump) {
      return;
    }
    // WZ 4211005：x=304..410，y=300（三转二段跳与隐士同机制）。
    const int x = std::max(
        1, static_cast<int>(SkillGameInstance::LoadSkiLevelInt(
               u"4211005", static_cast<uint8_t>(std::max(1, ski_lv)), u"x",
               304)));
    const int y = std::max(
        1, static_cast<int>(SkillGameInstance::LoadSkiLevelInt(
               u"4211005", static_cast<uint8_t>(std::max(1, ski_lv)), u"y",
               300)));
    CharacterLogicSystem::self_vspeed_ -= static_cast<float>(y) * 1.4f;
    if (sf.flip == 1) {
      CharacterLogicSystem::self_hspeed_ += static_cast<float>(x);
    } else {
      CharacterLogicSystem::self_hspeed_ -= static_cast<float>(x);
    }
    CharacterLogicSystem::self_two_jump_cooldown_ = UINT64_MAX;
    auto ckt = SkillGameInstance::CreateSkillPayload(4211005, ski_lv);
    ckt.x = sf.pos.x;
    ckt.y = sf.pos.y;
    ckt.flip = sf.flip;
    ServerCharacterInstance::HandleSki(ckt.ski_id, ski_lv, ckt.payload, 0,
                                       ckt.x, ckt.y, ckt.flip);
    ClientRequest::SendToHost(ckt);
    SkillGameInstance::Skis()[u"4211005"].cd = Window::dt_now_ + 100;
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

}  // namespace

[[maybe_unused]] static const bool r = [] {
  MesoExplosion();
  Assaulter();
  Chakra();
  MesoGuard();
  BandOfThieves();
  Pickpocket();
  ChiefFlashJump();
  return true;
}();

}  // namespace sdlms
