#include "src/client/system_instance/game_save_system_instance.h"

#include "src/client/game/game_item.h"
#include "src/client/game/game_quest.h"
#include "src/client/game/game_save.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/craft_game_instance.h"
#include "src/client/game_instance/housing_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/keyboard_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/pet_game_instance.h"
#include "src/client/game_instance/portal_game_instance.h"
#include "src/client/game_instance/quest_game_instance.h"
#include "src/client/game_instance/quest_recurring_instance.h"
#include "src/client/game_instance/storage_game_instance.h"
#include "src/client/system/ui/cash_shop_ui_system.h"
#include "src/client/system/ui/character_choose_ui_system.h"
#include "src/client/system/ui/option_ui_system.h"
#include "src/client/system/ui/quest_alarm_ui_system.h"
#include "src/client/system/ui/trade_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/common.h"
#include "src/server/server_instance/server_character_instance.h"

#include <SDL3/SDL_filesystem.h>

#include <array>
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <flat_map>
#include <format>
#include <memory>
#include <string>

namespace sdlms {

bool GameSaveSystemInstance::LoadSave(const std::string& login) {
  save_ = {};
  save_.username = login;
  // 背包格数（扩充券/旧存档自动扩展）单独存一个旁路文件，避免改
  // flatbuffer 存档结构；读失败就保持默认 30/150。
  {
    PackageGameInstance::SetLoadedSlotCounts(
        {30, 30, 30, 30, 150, 150});
    std::ifstream slot_in("./Save/" + login + ".slots");
    if (slot_in) {
      std::array<uint16_t, 6> counts{};
      bool ok = true;
      for (auto& c : counts) {
        int v = 0;
        if (!(slot_in >> v)) {
          ok = false;
          break;
        }
        c = static_cast<uint16_t>(v);
      }
      if (ok) {
        PackageGameInstance::SetLoadedSlotCounts(counts);
      }
    }
  }
  // 目录已存在时 SDL_CreateDirectory 可能返回 false，不算致命错误；
  // 后续 SDL_LoadFile/SDL_IOFromFile 会处理文件不存在的情况。
  SDL_CreateDirectory("./Save");
  size_t file_size = 0;
  std::string path = "./Save/" + login + ".bin";
  void* data = SDL_LoadFile(path.c_str(), &file_size);
  if (data != nullptr) {
    flatbuffers::Verifier verifier(static_cast<const uint8_t*>(data),
                                   file_size);
    if (!verifier.VerifyBuffer<fbs::GameSave>()) {
      SDL_free(data);
      return false;
    }
    auto root = flatbuffers::GetRoot<fbs::GameSave>(data);
    fbs::GameSaveT gst;
    root->UnPackTo(&gst);
    if (gst.data == nullptr) {
      SDL_free(data);
      return false;
    }
    for (const auto& c : gst.data->data) {
      CharacterSaveData cs{};
      cs.map_id = c->map_id;
      cs.character = ServerCharacterInstance::LoadGCharacter(c->character);
      // 存档/读档都从默认表情开始显示。
      cs.character.face.action = u"default";
      cs.character.face.index = 0;
      cs.character.face.time = 0;
      cs.character.face.destroy = Window::dt_now_ + 4000;
      std::u16string name{c->character->name.begin(), c->character->name.end()};
      cs.character.name = name;
      for (auto& item : c->package) {
        switch (item->data.type) {
          case fbs::ItemUnion_Equip: {
            auto eqp = item->data.AsEquip();
            auto tmp = std::format("{:08d}", eqp->equip_id);
            std::u16string equip_id{tmp.begin(), tmp.end()};
            // deco 道具存的是 EquipT，读回时需区分真实装备和 deco。
            auto item_type = ItemGameInstance::LoadItemType(equip_id);
            if (item_type == u"Deco") {
              GameDecoItem g_deco;
              g_deco.id = equip_id;
              g_deco.expire = item->expire;
              cs.package.emplace_back(item->index,
                                      std::polymorphic<GameItem>(g_deco));
            } else {
              GameEquipItem g_equip;
              g_equip.id = equip_id;
              g_equip.expire = item->expire;
              for (const auto& scroll : eqp->scroll) {
                tmp = std::format("{:08d}", scroll->scroll_id);
                std::u16string scroll_id{tmp.begin(), tmp.end()};
                g_equip.scroll.push_back({scroll_id, scroll->success});
              }
              cs.package.emplace_back(
                  item->index, std::polymorphic<GameItem>(
                                   std::in_place_type<GameEquipItem>, g_equip));
            }
            break;
          }
          case fbs::ItemUnion_Item: {
            auto itm = item->data.AsItem();
            auto tmp = std::format("{:08d}", itm->item_id);
            std::u16string item_id{tmp.begin(), tmp.end()};
            uint32_t num = itm->item_num;
            auto item2 = ItemGameInstance::LoadItem(item_id, num);
            item2->expire = item->expire;
            cs.package.emplace_back(item->index, std::move(item2));
            break;
          }
          default: {
            break;
          }
        }
      }
      cs.meso = c->meso;
      if (c->ap != nullptr) {
        cs.ap.hp_ap = c->ap->hp_ap;
        cs.ap.mp_ap = c->ap->mp_ap;
        cs.ap.str_ap = c->ap->str_ap;
        cs.ap.dex_ap = c->ap->dex_ap;
        cs.ap.int_ap = c->ap->int_ap;
        cs.ap.luk_ap = c->ap->luk_ap;
      }

      cs.exp = c->exp;
      cs.remain_ap = c->remain_ap;
      cs.remain_sp = c->remain_sp;
      cs.hp = c->hp;
      cs.mp = c->mp;
      cs.portal_id = c->portal_id;
      cs.return_map_id = c->return_map_id;
      // 房屋归属（0 = 没有，1 = 弓箭手村）。
      cs.house_town = c->house_town;
      // 效果道具 id（0 = 无）。
      cs.effect_item_id = c->effect_item_id;
      cs.pet_potion_hp = c->pet_potion_hp;
      cs.pet_potion_mp = c->pet_potion_mp;

      // 宠物（095 CPet）：每只宠物各自的道具 id / 名字 / 等级 / 饱食度 /
      // 是否激活
      for (const auto& p : c->pets) {
        if (p == nullptr) {
          continue;
        }
        PetSaveData state;
        state.item_id = p->item_id;
        state.name = {p->name.begin(), p->name.end()};
        state.level = p->level;
        state.fullness = p->fullness;
        state.closeness = p->closeness;
        state.active = p->active;
        state.equip_id = p->equip_id;
        state.skill = p->skill;
        state.expire = p->expire;
        cs.pets.push_back(std::move(state));
      }
      // 旧存档只有单只宠物，读进来迁移成 pets 列表。
      if (c->pets.empty() && c->pet != nullptr) {
        PetSaveData state;
        state.item_id = c->pet->item_id;
        state.name = {c->pet->name.begin(), c->pet->name.end()};
        state.level = c->pet->level;
        state.fullness = c->pet->fullness;
        state.closeness = c->pet->closeness;
        state.active = c->pet->active;
        state.equip_id = c->pet->equip_id;
        state.skill = c->pet->skill;
        state.expire = c->pet->expire;
        cs.pets.push_back(std::move(state));
      }

      // 打造进度
      for (const auto& cr : c->craft) {
        if (cr == nullptr) {
          continue;
        }
        CraftSave cs_craft;
        cs_craft.type = cr->type;
        cs_craft.level = cr->level;
        cs_craft.exp = cr->exp;
        cs.craft.push_back(std::move(cs_craft));
      }

      for (const auto& quest : c->quest) {
        GameQuest g_quest;
        g_quest.quest_id = {quest->id.begin(), quest->id.end()};
        g_quest.index = quest->index;
        g_quest.type =
            static_cast<QuestEnum>(std::clamp<uint8_t>(quest->type, 0, 2));
        g_quest.complete_time = quest->time;
        for (const auto& v : quest->mob) {
          QuestMob q_mob;
          auto tmp = std::format("{:07d}", v->mob_id);
          q_mob.id = {tmp.begin(), tmp.end()};
          q_mob.count = v->mob_num;
          g_quest.mob[q_mob.id] = q_mob;
        }
        cs.quests.push_back(g_quest);
      }

      for (const auto& qa : c->quest_alarm) {
        if (qa != nullptr) {
          cs.quest_alarms.push_back({qa->id});
        }
      }
      cs.quest_alarm_auto_off = c->quest_alarm_auto_off;
      cs.quest_alarm_closed = c->quest_alarm_closed;

      // 循环任务池：本周期提供列表（095 QuestRecord qrID/qrKey）。
      for (const auto& qe : c->quest_ex) {
        if (qe == nullptr) {
          continue;
        }
        QuestExSaveData ex;
        ex.qr_id = qe->qr_id;
        ex.key = {qe->key.begin(), qe->key.end()};
        ex.ids = {qe->ids.begin(), qe->ids.end()};
        ex.period = {qe->period.begin(), qe->period.end()};
        cs.quest_ex.push_back(std::move(ex));
      }

      for (const auto& k : c->key) {
        KeySave ks;
        ks.scan_code = k->scan_code;
        ks.type = k->type;
        ks.val = k->val;
        ks.sub_val = k->sub_val;
        cs.keys.push_back(ks);
      }

      for (auto& i : c->sp) {
        cs.sp.ski_sp[i->id] =
            static_cast<uint8_t>(std::min<uint32_t>(i->val, 255));
      }
      save_.characters.push_back(std::move(cs));
    }
    for (const auto& option : gst.data->options) {
      std::u16string key{option->key.begin(), option->key.end()};
      save_.options[key] = option->val;
    }
    for (const auto& s : gst.data->storage) {
      switch (s.type) {
        case fbs::ItemUnion_Equip: {
          auto eqp = s.AsEquip();
          auto tmp = std::format("{:08d}", eqp->equip_id);
          std::u16string equip_id{tmp.begin(), tmp.end()};
          // A deco item is saved as an EquipT too (same as the bag), so the
          // type has to come back from the id prefix; otherwise it is
          // restored as a normal equip and lands in the wrong tab.
          if (ItemGameInstance::LoadItemType(equip_id) == u"Deco") {
            GameDecoItem g_deco;
            g_deco.id = equip_id;
            save_.storage.data.push_back(
                std::polymorphic<GameItem>(g_deco));
            break;
          }
          GameEquipItem g_equip;
          g_equip.id = equip_id;
          for (const auto& scroll : eqp->scroll) {
            tmp = std::format("{:08d}", scroll->scroll_id);
            std::u16string scroll_id{tmp.begin(), tmp.end()};
            g_equip.scroll.push_back({scroll_id, scroll->success});
          }
          auto g_item = std::polymorphic<GameItem>(
              std::in_place_type<GameEquipItem>, g_equip);
          save_.storage.data.push_back(std::move(g_item));
          break;
        }
        case fbs::ItemUnion_Item: {
          auto itm = s.AsItem();
          auto tmp = std::format("{:08d}", itm->item_id);
          std::u16string item_id{tmp.begin(), tmp.end()};
          auto item2 = ItemGameInstance::LoadItem(item_id, itm->item_num);
          save_.storage.data.push_back(std::move(item2));
          break;
        }
        default: {
          break;
        }
      }
    }
    SDL_free(data);
    return true;
  }
  return false;
}

bool GameSaveSystemInstance::SaveGame() {
  if (save_.username.empty()) {
    return false;
  }
  if (CharacterChooseUiSystem::characters_.empty()) {
    return false;
  }
  // 商城开着（正在试穿）时存盘会把试用外观当成真的装备写进去——商城里 Alt+F4
  // 就走这条路。先把点装/装备还原回进店前再快照。商城没开时是空操作。
  CashShopUiSystem::RestoreTrialLook();
  // 备份旧角色数据，写盘失败时回滚，避免内存/磁盘不一致。
  std::optional<CharacterSaveData> backup;
  bool was_replacing = false;
  // save
  auto character = CharacterGameInstance::self_;
  if (!character.name.empty()) {
    CharacterSaveData cs{};
    cs.character = character;
    // 保存时也把表情固定为 default。
    cs.character.face.action = u"default";
    cs.character.face.index = 0;
    cs.character.face.time = 0;
    cs.character.face.destroy = 0;
    cs.ap.hp_ap = CharacterStatGameInstance::GetHpAp(),
    cs.ap.mp_ap = CharacterStatGameInstance::GetMpAp(),
    cs.ap.str_ap = CharacterStatGameInstance::GetStrAp(),
    cs.ap.dex_ap = CharacterStatGameInstance::GetDexAp(),
    cs.ap.int_ap = CharacterStatGameInstance::GetIntAp(),
    cs.ap.luk_ap = CharacterStatGameInstance::GetLukAp(),
    cs.sp = {JobSkillGameInstance::skill_point_};
    cs.remain_ap = CharacterStatGameInstance::GetRemainAp();
    cs.remain_sp = JobSkillGameInstance::remain_point_;

    // 打造（副职业）等级与经验：制作时只更新 CraftGameInstance::datas_，
    // 旧代码保存时没写这一段，读档后副职业等级/经验永远回到 1/0。
    for (uint8_t i = 0;
         i < static_cast<uint8_t>(CraftGameInstance::CraftType::kLength); ++i) {
      const auto& craft = CraftGameInstance::datas_[i];
      cs.craft.push_back({
          .type = i,
          .level = craft.level,
          .exp = craft.exp,
      });
    }

    cs.map_id = SceneSystemInstance::map_id_;

    auto [first, last] = PortalGameInstance::data_.equal_range(u"sp");
    std::flat_map<uint64_t, int> por_dis;
    const auto& character_pos = character.pos;
    for (auto it = first; it != last; ++it) {
      const auto& portal = it->second;
      auto dx = portal.pos.x - character_pos.x;
      auto dy = portal.pos.y - character_pos.y;
      por_dis[dx * dx + dy * dy] = static_cast<int>(std::distance(first, it));
    }
    cs.portal_id = por_dis.empty() ? 0 : por_dis.begin()->second;

    for (auto& save_character : save_.characters) {
      if (save_character.character.name == character.name) {
        cs.return_map_id = save_character.return_map_id;
        break;
      }
    }

    cs.meso = PackageGameInstance::meso_;
    cs.house_town = HousingGameInstance::house_town_;
    cs.effect_item_id = ItemGameInstance::GetActiveEffectItem();

    cs.hp = CharacterStatGameInstance::GetHp();
    cs.mp = CharacterStatGameInstance::GetMp();
    cs.exp = CharacterStatGameInstance::GetExp();

    for (auto&& [k, v] : QuestGameInstance::progress_quests_) {
      cs.quests.push_back(v);
    }
    for (auto&& [k, v] : QuestGameInstance::complete_quests_) {
      cs.quests.push_back(v);
    }
    for (auto&& [k, v] : QuestGameInstance::decline_quests_) {
      cs.quests.push_back(v);
    }

    for (auto& id : QuestAlarmUiSystem::quests_) {
      cs.quest_alarms.push_back({std::string{id.begin(), id.end()}});
    }
    cs.quest_alarm_auto_off = !QuestAlarmUiSystem::auto_;
    cs.quest_alarm_closed = !QuestAlarmUiSystem::visible_;

    cs.quest_ex = QuestRecurringInstance::Save();

    // 三套键位预设：当前编辑写回活动预设后一起存，高 2 位是预设号。
    KeyboardGameInstance::StoreActivePreset();
    for (int preset = 0; preset < 3; ++preset) {
      for (auto&& [k, v] : KeyboardGameInstance::presets_[preset]) {
        cs.keys.push_back({
            .scan_code = static_cast<uint16_t>((preset << 14) |
                                               (static_cast<uint16_t>(k) &
                                                0x3FFF)),
            .type = v.type,
            .val = v.val,
            .sub_val = v.sub_val,
        });
      }
    }

    std::array<std::vector<uint32_t>, 6> used_index;
    for (auto& d : PackageGameInstance::data_) {
      for (uint32_t i = 0; i < d.size(); ++i) {
        auto& v = d[i];
        if (!v->id.empty()) {
          cs.package.push_back({.index = i, .val = v});
          const int tab = std::clamp(static_cast<int>(v->type), 0, 5);
          used_index[static_cast<size_t>(tab)].push_back(i);
        }
      }
    }
    // 交易里"离身"押着的物品已经不在背包里了，存档要带上，
    // 否则边交易边保存（选项/键位窗保存、退出保存）读档后会凭空少件。
    for (auto& offer : TradeUiSystem::my_offers_) {
      if (offer.item->id.empty()) {
        continue;
      }
      // 存档按物品自身 type 还原到哪一页，所以这里也按 type 找空位。
      const int tab = std::clamp(static_cast<int>(offer.item->type), 0, 5);
      auto& taken = used_index[static_cast<size_t>(tab)];
      const uint32_t slot_count =
          static_cast<uint32_t>(PackageGameInstance::data_[tab].size());
      uint32_t idx = offer.src_index;
      auto is_free = [&taken](uint32_t i) {
        return std::ranges::find(taken, i) == taken.end();
      };
      if (idx >= slot_count || !is_free(idx)) {
        idx = 0;
        while (idx < slot_count && !is_free(idx)) {
          ++idx;
        }
      }
      taken.push_back(idx);
      cs.package.push_back({.index = idx, .val = offer.item});
    }

    // 宠物状态（名字/等级/饱食度/是否激活）
    PetGameInstance::Save(cs);

    // 备份旧角色数据，写盘失败时回滚，避免内存/磁盘不一致。
    for (auto& save_character : save_.characters) {
      if (save_character.character.name == character.name) {
        backup = save_character;  // 拷贝旧数据
        was_replacing = true;
        break;
      }
    }
    if (was_replacing) {
      for (auto& save_character : save_.characters) {
        if (save_character.character.name == character.name) {
          save_character = std::move(cs);
          break;
        }
      }
    } else {
      save_.characters.push_back(std::move(cs));
    }
  }

  // save
  fbs::GameSaveT gst;
  fbs::PlayerSaveT pst;
  gst.username = save_.username;
  for (uint32_t i = 0; i < save_.characters.size(); i++) {
    fbs::CharacterSaveT cst;
    auto& character_s = save_.characters[i];
    auto ct = ServerCharacterInstance::LoadCharactert(character_s.character);
    cst.character = std::make_unique<fbs::CharacterT>(ct);
    cst.ap = std::make_unique<fbs::APSaveT>();
    cst.ap->hp_ap = character_s.ap.hp_ap;
    cst.ap->mp_ap = character_s.ap.mp_ap;

    cst.ap->str_ap = character_s.ap.str_ap;
    cst.ap->dex_ap = character_s.ap.dex_ap;
    cst.ap->int_ap = character_s.ap.int_ap;
    cst.ap->luk_ap = character_s.ap.luk_ap;

    cst.remain_ap = character_s.remain_ap;
    cst.remain_sp = character_s.remain_sp;

    cst.map_id = character_s.map_id;
    cst.portal_id = character_s.portal_id;
    cst.return_map_id = character_s.return_map_id;
    cst.meso = character_s.meso;
    cst.house_town = character_s.house_town;
    cst.effect_item_id = character_s.effect_item_id;
    cst.pet_potion_hp = character_s.pet_potion_hp;
    cst.pet_potion_mp = character_s.pet_potion_mp;

    cst.hp = character_s.hp;
    cst.mp = character_s.mp;
    cst.exp = character_s.exp;

    // 宠物（095 CPet）：每只宠物各自的道具 id / 名字 / 等级 / 饱食度 / 是否激活
    for (const auto& state : character_s.pets) {
      if (state.item_id == 0) {
        continue;
      }
      fbs::PetSaveT pet;
      pet.item_id = state.item_id;
      pet.name = {state.name.begin(), state.name.end()};
      pet.level = state.level;
      pet.fullness = state.fullness;
      pet.closeness = state.closeness;
      pet.active = state.active;
      pet.equip_id = state.equip_id;
      pet.skill = state.skill;
      pet.expire = state.expire;
      cst.pets.push_back(std::make_unique<fbs::PetSaveT>(pet));
    }

    for (auto& quest : character_s.quests) {
      fbs::QuestSaveT qt;
      qt.id = {quest.quest_id.begin(), quest.quest_id.end()};
      qt.index = quest.index;
      qt.type = (uint8_t)quest.type;
      qt.time = quest.complete_time;
      for (const auto& [k, v] : quest.mob) {
        fbs::QuestMobSaveT qmt;
        qmt.mob_id = std::stoi(std::string{k.begin(), k.end()});
        qmt.mob_num = v.count;
        qt.mob.push_back(std::make_unique<fbs::QuestMobSaveT>(qmt));
      }
      cst.quest.push_back(std::make_unique<fbs::QuestSaveT>(qt));
    }

    for (auto& ex : character_s.quest_ex) {
      fbs::QuestExSaveT qet;
      qet.qr_id = ex.qr_id;
      qet.key = {ex.key.begin(), ex.key.end()};
      qet.ids = {ex.ids.begin(), ex.ids.end()};
      qet.period = {ex.period.begin(), ex.period.end()};
      cst.quest_ex.push_back(std::make_unique<fbs::QuestExSaveT>(qet));
    }

    for (auto& qa : character_s.quest_alarms) {
      fbs::QuestAlarmSaveT qat;
      qat.id = qa.id;
      cst.quest_alarm.push_back(std::make_unique<fbs::QuestAlarmSaveT>(qat));
    }
    cst.quest_alarm_auto_off = character_s.quest_alarm_auto_off;
    cst.quest_alarm_closed = character_s.quest_alarm_closed;

    for (auto& k : character_s.keys) {
      fbs::KeyConfigSaveT kcs;
      kcs.scan_code = k.scan_code;
      kcs.type = k.type;
      kcs.val = k.val;
      kcs.sub_val = k.sub_val;
      cst.key.push_back(std::make_unique<fbs::KeyConfigSaveT>(kcs));
    }

    for (auto [k, v] : character_s.sp.ski_sp) {
      fbs::SPSaveT spt = {
          .id = k,
          .val = v,
      };
      cst.sp.push_back(std::make_unique<fbs::SPSaveT>(spt));
    }
    // 打造进度
    for (const auto& cr : character_s.craft) {
      fbs::CraftSaveT cst_craft;
      cst_craft.type = cr.type;
      cst_craft.level = cr.level;
      cst_craft.exp = cr.exp;
      cst.craft.push_back(std::make_unique<fbs::CraftSaveT>(cst_craft));
    }
    for (auto& pkg : character_s.package) {
      fbs::PackageSaveT pst;
      uint32_t item_id =
          std::stoi(std::string{pkg.val->id.begin(), pkg.val->id.end()});
      switch (pkg.val->type) {
        case ItemEnum::kEquip: {
          GameEquipItem& equip = static_cast<GameEquipItem&>(*pkg.val);
          fbs::EquipT et;
          et.equip_id = item_id;
          for (auto& scroll : equip.scroll) {
            fbs::EquipScrollT est;
            est.scroll_id =
                std::stoi(std::string{scroll.id.begin(), scroll.id.end()});
            est.success = scroll.success;
            et.scroll.push_back(std::make_unique<fbs::EquipScrollT>(est));
          }
          pst.data.Set(et);
          break;
        }
        case ItemEnum::kConsume: {
          GameConsumeItem& consume = static_cast<GameConsumeItem&>(*pkg.val);
          fbs::ItemT it;
          it.item_id = item_id;
          it.item_num = consume.num;
          pst.data.Set(it);
          break;
        }
        case ItemEnum::kEtc: {
          GameEtcItem& etc = static_cast<GameEtcItem&>(*pkg.val);
          fbs::ItemT it;
          it.item_id = item_id;
          it.item_num = etc.num;
          pst.data.Set(it);
          break;
        }
        case ItemEnum::kInstall: {
          fbs::ItemT it;
          it.item_id = item_id;
          it.item_num = 1;
          pst.data.Set(it);
          break;
        }
        case ItemEnum::kCash: {
          fbs::ItemT it;
          it.item_id = item_id;
          it.item_num = static_cast<uint32_t>(std::max(
              1, ItemGameInstance::LoadItemNum(pkg.val)));
          pst.data.Set(it);
          break;
        }
        case ItemEnum::kDeco: {
          fbs::EquipT et;
          et.equip_id = item_id;
          pst.data.Set(et);
          break;
        }
      }
      pst.expire = pkg.val->expire;
      pst.index = pkg.index;
      cst.package.push_back(std::make_unique<fbs::PackageSaveT>(pst));
    }
    pst.data.push_back(std::make_unique<fbs::CharacterSaveT>(cst));
  }
  // 仓库是账号级数据，只序列化一次
  for (auto& slot : StorageGameInstance::storage_.data) {
    if (slot->id.empty()) {
      continue;
    }
    const uint32_t item_id =
        std::stoi(std::string{slot->id.begin(), slot->id.end()});
    uint32_t item_num = 1;
    fbs::ItemUnionUnion item;
    switch (slot->type) {
      case ItemEnum::kEquip:
      case ItemEnum::kDeco: {
        fbs::EquipT et;
        et.equip_id = item_id;
        if (slot->type == ItemEnum::kEquip) {
          GameEquipItem& equip = static_cast<GameEquipItem&>(*slot);
          for (auto& scroll : equip.scroll) {
            fbs::EquipScrollT est;
            est.scroll_id =
                std::stoi(std::string{scroll.id.begin(), scroll.id.end()});
            est.success = scroll.success;
            et.scroll.push_back(std::make_unique<fbs::EquipScrollT>(est));
          }
        }
        item.Set(et);
        break;
      }
      default: {
        item_num = static_cast<uint32_t>(ItemGameInstance::LoadItemNum(slot));
        fbs::ItemT it;
        it.item_id = item_id;
        it.item_num = item_num;
        item.Set(it);
        break;
      }
    }
    pst.storage.push_back(std::move(item));
  }
  // Effects Settings 的 5 个开关位存进 options（key: effectOptions）。
  save_.options[u"effectOptions"] =
      CharacterGameInstance::self_.effect_options & 0x1F;
  for (const auto& [key, val] : save_.options) {
    fbs::OptionSaveT ost;
    ost.key = std::string{key.begin(), key.end()};
    ost.val = val;
    pst.options.push_back(std::make_unique<fbs::OptionSaveT>(ost));
  }
  gst.data = std::make_unique<fbs::PlayerSaveT>(pst);
  flatbuffers::FlatBufferBuilder builder;
  auto offset = fbs::GameSave::Pack(builder, &gst);
  builder.Finish(offset);
  uint8_t* pointer = builder.GetBufferPointer();
  size_t size = builder.GetSize();
  auto save_path = "./Save/" + save_.username + ".bin";
  SDL_IOStream* io = SDL_IOFromFile(save_path.c_str(), "wb");
  if (io == NULL) {
    return false;
  }
  const size_t written = SDL_WriteIO(io, pointer, size);
  SDL_CloseIO(io);
  if (written != size) {
    // 写盘失败：回滚 save_ 到旧状态（仅在确实修改过 save_ 时）。
    if (!character.name.empty()) {
      if (was_replacing && backup.has_value()) {
        for (auto& save_character : save_.characters) {
          if (save_character.character.name == character.name) {
            save_character = std::move(backup.value());
            break;
          }
        }
      } else if (!was_replacing) {
        save_.characters.pop_back();
      }
    }
    return false;
  }
  // 背包格数旁路文件；扩充券结果和旧档自动扩展都靠它保留。
  {
    std::ofstream slot_out("./Save/" + save_.username + ".slots",
                           std::ios::trunc);
    if (slot_out) {
      for (const auto count : PackageGameInstance::GetSlotCounts()) {
        slot_out << count << '\n';
      }
    }
  }
  return true;
}

}  // namespace sdlms
