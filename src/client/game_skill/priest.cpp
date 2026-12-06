
#include "src/client/game/game_skill.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/map_info_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/game_skill/summon_attack.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/request/client_request.h"
#include "src/server/server_instance/server_character_instance.h"
#include "src/server/server_instance/server_mob_instance.h"
#include "src/server/server_main.h"

#include <SDL3/SDL_rect.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include <wz/Property.h>

namespace sdlms {

namespace {

int SkillInt(const std::u16string& id, int lv, const char16_t* key,
             int32_t def) {
  return SkillGameInstance::LoadSkiLevelInt(
      id, static_cast<uint8_t>(std::max(1, lv)), key, def);
}

bool IsMagicWeapon(const GameCharacter& c) {
  return EquipGameInstance::LoadWeaponType(c) ==
         EquipGameInstance::WeaponType::kWand;
}

void SendBuffState(int id, int sub) {
  fbs::StateT st;
  st.state = fbs::StateEnum_BUFF_SKILL;
  st.val = id;
  st.sub_val = sub;
  CharacterLogicSystem::ccs_.payload.push_back(
      std::make_unique<fbs::StateT>(st));
}

void SendSkill(uint32_t id, int lv, const fbs::ClientCharacterAttackT& cat) {
  auto ckt = SkillGameInstance::CreateSkillPayload(cat, id, lv);
  ServerCharacterInstance::HandleSki(ckt.ski_id, lv, ckt.payload, 0);
  ClientRequest::SendToHost(ckt);
}

void ApplyMobDebuff(GameDebuff::DebuffType type, CheckMobs& cm,
                    uint64_t delay, uint64_t duration, int64_t sub_val = 0) {
  fbs::ClientMobDebuffT cmb;
  cmb.map_id = SceneSystemInstance::map_id_;
  for (auto& mob : cm.data) {
    auto it = MobGameInstance::data_.find(mob.mob.index);
    if (it == MobGameInstance::data_.end() ||
        it->second.mob.debuffs.contains(type)) {
      continue;
    }
    auto md = std::make_unique<fbs::MobDebuffT>();
    md->mob_index = mob.mob.index;
    md->payload = std::make_unique<fbs::StateT>();
    md->payload->val = static_cast<int64_t>(type);
    md->payload->sub_val = sub_val;
    md->payload->delay = delay;
    md->payload->time = delay + duration;
    cmb.payload.push_back(std::move(md));
  }
  if (!cmb.payload.empty()) {
    ServerMobInstance::HandleDebuff(0, cmb);
  }
}

void StartBuff(GameSkill buff, int lv, int seconds, int id,
               const std::u16string& skill_id) {
  std::erase_if(SkillGameInstance::ski_,
                [&skill_id](const GameSkill& s) { return s.id == skill_id; });
  buff.lv = static_cast<uint8_t>(lv);
  buff.duration = static_cast<uint64_t>(std::max(1, seconds)) * 1000;
  buff.destroy = Window::dt_now_ + buff.duration;
  buff.end = [skill_id, id] {
    std::erase_if(SkillGameInstance::ski_,
                  [&skill_id](const GameSkill& s) { return s.id == skill_id; });
    SendBuffState(id, 0);
    CharacterStatGameInstance::Update();
  };
  SkillGameInstance::ski_.push_back(std::move(buff));
  SendBuffState(id, 1);
  CharacterStatGameInstance::Update();
}

// 2310000 元素抗性（本地无元素抗性模型，按魔法防御近似）。
void ElementalResistance() {
  GameSkill g_skill;
  g_skill.id = u"2310000";
  g_skill.passive = [](int lv) {
    const int res = std::max(
        {SkillInt(u"2310000", lv, u"resF", 0),
         SkillInt(u"2310000", lv, u"resI", 0),
         SkillInt(u"2310000", lv, u"resL", 0)});
    CharacterStatGameInstance::SetSkiMdef(res);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 2311000 净化（Dispel）：按 prop% 治愈队伍成员（含自己）的中毒/黑暗/
// 虚弱/诅咒。WZ 的 processtype=17 是组队技能，作用对象不是全地图。
void Dispel() {
  GameSkill g_skill;
  g_skill.id = u"2311000";
  g_skill.use = [](uint64_t client_id, int lv) {
    auto& sf = CharacterGameInstance::self_;
    const int prop = std::clamp(SkillInt(u"2311000", lv, u"prop", 40), 0, 100);
    std::uniform_int_distribution<int> roll(0, 99);
    const auto g_r = SkillGameInstance::LoadSkiR(u"2311000");
    auto players = CharacterLogicSystem::RunBuffCheck(sf, g_r);
    const uint64_t self_id = ServerMain::local_addr_;
    const GameDebuff::DebuffType curable[] = {
        GameDebuff::DebuffType::kPoison,
        GameDebuff::DebuffType::kDarkness,
        GameDebuff::DebuffType::kWeaken,
        GameDebuff::DebuffType::kCurse,
    };
    for (auto id : players) {
      GameCharacter* target = nullptr;
      if (id == self_id) {
        target = &sf;
      } else if (CharacterGameInstance::others_.contains(id)) {
        target = &CharacterGameInstance::others_.at(id).g_character;
      }
      if (target == nullptr) {
        continue;
      }
      for (auto type : curable) {
        if (roll(RandomGameInstance::gen_) < prop) {
          target->debuffs.erase(type);
        }
      }
    }
    // 服务端 HandleSki 会以 client_id != 0 回调一次本函数（表示“给别人
    // 施加/被施加”）。此时只结算效果，不再广播，否则会无限递归。
    if (client_id != 0) {
      CharacterStatGameInstance::Update();
      return;
    }
    CharacterStatGameInstance::Update();
    CharacterLogicSystem::RunAction(sf, u"alert2");
    auto ckt = SkillGameInstance::CreateSkillPayload(players, 2311000, lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 2311002 神圣祈祷（Holy Symbol）：组队经验 +x%。
void HolySymbol() {
  GameSkill g_skill;
  g_skill.id = u"2311002";
  g_skill.buff_stat = [](int lv, SkillBuffStat& stat) {
    stat.exp_rate += std::max(0, SkillInt(u"2311002", lv, u"x", 0));
  };
  g_skill.use = [g_skill](uint64_t client_id, int lv) mutable {
    StartBuff(g_skill, lv, SkillInt(u"2311002", lv, u"time", 900), 2311002,
              u"2311002");
    if (client_id != 0) {
      return;
    }
    auto& sf = CharacterGameInstance::self_;
    CharacterLogicSystem::RunAction(sf, u"alert2");
    auto g_r = SkillGameInstance::LoadSkiR(u"2311002");
    auto players = CharacterLogicSystem::RunBuffCheck(sf, g_r);
    auto ckt = SkillGameInstance::CreateSkillPayload(players, 2311002, lv);
    ServerCharacterInstance::HandleSki(ckt.ski_id, lv, ckt.payload, 0);
    ClientRequest::SendToHost(ckt);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 2311003 圣光：范围魔法攻击。
void ShiningRay() {
  GameSkill g_skill;
  g_skill.id = u"2311003";
  g_skill.can_use = [](int) {
    return IsMagicWeapon(CharacterGameInstance::self_);
  };
  g_skill.use = [](uint64_t, int lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsMagicWeapon(sf)) {
      return;
    }
    CharacterLogicSystem::RunAction(sf, u"alert2");
    auto g_r = SkillGameInstance::LoadSkiR(u"2311003");
    auto cm = CharacterLogicSystem::RunAttackCheck(
        sf, g_r,
        std::max(1, SkillGameInstance::LoadSkiMobCount(u"2311003", lv)));
    // 2311003 elemAttr=h（圣）；由 CreateAttackPayload 自动读取，
    // 不再手写 u'P'（旧写法与 095 的 H 元素码不匹配，等于无属性）。
    const int mad = std::max(0, SkillInt(u"2311003", lv, u"mad", 70));
    const int mastery =
        std::clamp(SkillInt(u"2311003", lv, u"mastery", 1), 1, 10);
    for (auto& mob : cm.data) {
      int hit = mad;
      // 描述"对不死系和恶魔系造成巨额伤害"：本地数据只有 info/undead，
      // 按 1.5 倍结算（095 圣属性对不死系的常用倍率）。
      auto* info = MobGameInstance::LoadMobInfo(mob.mob.id);
      if (info != nullptr) {
        if (auto* undead = info->get_child(u"undead");
            undead != nullptr && undead->type == wz::Type::Int &&
            static_cast<wz::Property<int32_t>*>(undead)->get() != 0) {
          hit = hit * 3 / 2;
        }
      }
      mob.hits = {hit};
      mob.magic_mastery = mastery;
    }
    fbs::ClientCharacterAttackT cat;
    if (!cm.data.empty()) {
      auto delay = SkillGameInstance::LoadSkiTime(sf);
      cat = SkillGameInstance::CreateAttackPayload(cm, sf.pos, delay);
      ClientRequest::SendToHost(cat);
    }
    SendSkill(2311003, lv, cat);
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

// 2311001 神圣之门：本地没有可交互的传送门实体，简化成"消耗 2 颗魔法石，
// 打开回城之门把自己送回射手村"（相当于一次有代价的组队回城）。
void MysticDoor() {
  GameSkill g_skill;
  g_skill.id = u"2311001";
  g_skill.can_use = [](int lv) {
    return PackageGameInstance::LoadItemNum(u"04006000") >=
           std::max(1, SkillInt(u"2311001", lv, u"itemConNo", 2));
  };
  g_skill.use = [](uint64_t, int ski_lv) {
    auto& sf = CharacterGameInstance::self_;
    const auto map_id = SceneSystemInstance::map_id_;
    const int item_count =
        std::max(1, SkillInt(u"2311001", ski_lv, u"itemConNo", 2));
    if (MapInfoGameInstance::LoadIsTown(map_id)) {
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
      NoticeUiSystem::notice_text_ = u"这里已经是城镇了，不需要开传送门。";
      NoticeUiSystem::Open();
      return;
    }
    if (PackageGameInstance::LoadItemNum(u"04006000") < item_count) {
      const auto count_text = std::to_string(item_count);
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
      NoticeUiSystem::notice_text_ =
          u"需要 " +
          std::u16string(count_text.begin(), count_text.end()) +
          u" 颗魔法石才能打开传送门。";
      NoticeUiSystem::Open();
      return;
    }
    if (auto* item = PackageGameInstance::LoadItem(u"04006000");
        item != nullptr) {
      ItemGameInstance::DecItemNum(*item, item_count);
    }
    CharacterLogicSystem::RunAction(sf, u"alert2");
    // 用 RSkill 协议生成一个真正的场上传送门实体：持续 time 秒，
    // 队伍成员站在门上按上即可进入（目标：最近城镇 10001000）。
    const int time_s = std::max(1, SkillInt(u"2311001", ski_lv, u"time", 40));
    SkillGameInstance::SendRegionSkill(
        2311001, static_cast<uint8_t>(std::max(1, ski_lv)),
        SDL_FPoint{sf.pos.x + (sf.flip == 1 ? 40.0f : -40.0f), sf.pos.y},
        sf.page, sf.flip == 1, static_cast<uint64_t>(time_s) * 1000, 0,
        10001000, SDL_FPoint{0.0f, 0.0f});
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}


// 2311004 末日（Doom）：本地没有怪物 morph 外观系统，无法真正变成蜗牛；
// 这里按描述改变其"攻击能力和移动速度"：降攻 + 减速（不再用眩晕）。
void Doom() {
  GameSkill g_skill;
  g_skill.id = u"2311004";
  g_skill.can_use = [](int) {
    return IsMagicWeapon(CharacterGameInstance::self_);
  };
  g_skill.use = [](uint64_t, int lv) {
    auto& sf = CharacterGameInstance::self_;
    if (!IsMagicWeapon(sf)) {
      return;
    }
    CharacterLogicSystem::RunAction(sf, u"alert2");
    auto g_r = SkillGameInstance::LoadSkiR(u"2311004");
    auto cm = CharacterLogicSystem::RunAttackCheck(
        sf, g_r,
        std::max(1, SkillGameInstance::LoadSkiMobCount(u"2311004", lv)));
    const int prop = std::clamp(SkillInt(u"2311004", lv, u"prop", 0), 0, 100);
    std::uniform_int_distribution<int> roll(0, 99);
    if (!cm.data.empty() && roll(RandomGameInstance::gen_) < prop) {
      const auto delay = SkillGameInstance::LoadSkiTime(sf);
      const int time_s = std::max(1, SkillInt(u"2311004", lv, u"time", 15));
      const uint64_t duration = static_cast<uint64_t>(time_s) * 1000;
      // 攻击力 -50（服务端 nDisorder 是 flat 扣减）、移速 -50%
      // （近似"变成蜗牛"后的弱化）。
      ApplyMobDebuff(GameDebuff::DebuffType::kDisorder, cm, delay, duration,
                     50);
      ApplyMobDebuff(GameDebuff::DebuffType::kSlow, cm, delay, duration, 50);
      // 外观：morph 成本地可用的 0000003（客户端渲染替换 id）。
      for (auto& mob : cm.data) {
        auto it = MobGameInstance::data_.find(mob.mob.index);
        if (it != MobGameInstance::data_.end()) {
          it->second.mob.morph_id = u"0000003";
          it->second.mob.morph_end = Window::dt_time_ + duration;
        }
      }
    }
    SendSkill(2311004, lv, fbs::ClientCharacterAttackT{});
  };
  SkillGameInstance::Skis()[g_skill.id] = g_skill;
}

}  // namespace

[[maybe_unused]] static const bool r = [] {
  ElementalResistance();
  Dispel();
  MysticDoor();
  HolySymbol();
  ShiningRay();
  Doom();
  // 2311005 召唤神龙：消耗召唤石，按 mad 每 1.5 秒自动攻击附近一只怪物。
  RegisterSummonAttack(u"2311005", u"04006001", u"mad", true, 1500);
  return true;
}();

}  // namespace sdlms
