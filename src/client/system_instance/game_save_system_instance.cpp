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
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system/ui/option_ui_system.h"
#include "src/client/system/ui/quest_alarm_ui_system.h"
#include "src/client/system/ui/trade_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_instance/server_character_instance.h"

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_log.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <flat_map>
#include <format>
#include <memory>
#include <ranges>
#include <string>

namespace sdlms {

namespace {

// 存档目录。以前用相对路径 "./Save/"，跟着进程的当前工作目录走：从快捷方式
// 或者调试器用另一个 CWD 启动就读不到旧档，还会在那边新建一份空档。改成可执行
// 文件目录下的 Save/，和 exe 的相对位置固定。
const std::string& SaveDir() {
  static const std::string dir = [] {
    std::string r;
    if (const char* base = SDL_GetBasePath()) {
      r = base;
    }
    if (r.empty()) {
      r = "./";
    }
    r += "Save/";
    // 目录已存在时 SDL_CreateDirectory 会返回 false，不算致命错误。
    SDL_CreateDirectory(r.c_str());
    return r;
  }();
  return dir;
}

// 存档格式版本。字段布局改过（PlayerSave.storage 曾经是 ItemUnion、CharacterSave
// 还有单宠物字段），旧档能过 flatbuffers 的校验但读出来是串味的，必须按版本拒收。
constexpr uint32_t kSaveVersion = 3;

// 空格子占位物（和 StorageGameInstance::EnsureSlots 用的同一个哨兵）。
std::polymorphic<GameItem> EmptySaveItem() {
  return std::polymorphic<GameItem>(std::in_place_type<GameEtcItem>);
}

std::u16string FormatItemId(uint32_t id) {
  auto text = std::format("{:08d}", id);
  return {text.begin(), text.end()};
}

// 原子写盘：先写 <path>.tmp，成功后再把旧档挪成 <path>.bak、把 tmp 改名成正式档。
// 以前是直接 "wb" 截断覆盖，写到一半进程没了/磁盘满了存档就报废，而且
// SDL_CloseIO 的 flush 结果没人看。
bool WriteFileAtomic(const std::string& path, const void* data, size_t size) {
  const std::string tmp = path + ".tmp";
  const std::string bak = path + ".bak";
  SDL_IOStream* io = SDL_IOFromFile(tmp.c_str(), "wb");
  if (io == nullptr) {
    return false;
  }
  const size_t written = SDL_WriteIO(io, data, size);
  const bool flushed = SDL_CloseIO(io);
  if (written != size || !flushed) {
    SDL_RemovePath(tmp.c_str());
    return false;
  }
  // 旧档留一份 .bak：新档万一写坏/读不出来还有得救。
  SDL_PathInfo info;
  const bool had_old = SDL_GetPathInfo(path.c_str(), &info);
  if (had_old) {
    SDL_RenamePath(path.c_str(), bak.c_str());
  }
  if (!SDL_RenamePath(tmp.c_str(), path.c_str())) {
    SDL_RemovePath(tmp.c_str());
    if (had_old) {
      SDL_RenamePath(bak.c_str(), path.c_str());  // 尽量把旧档还回去
    }
    return false;
  }
  return true;
}

// 存档里的道具（Equip / Item 两个分片）→ 内存里的 GameItem。
// 认不出来的类型返回 id 为空的占位对象，调用方据此跳过。
std::polymorphic<GameItem> LoadSaveItem(const fbs::ItemUnionUnion& data,
                                        uint64_t expire) {
  switch (data.type) {
    case fbs::ItemUnion_Equip: {
      const auto* eqp = data.AsEquip();
      if (eqp == nullptr) {
        break;
      }
      auto equip_id = FormatItemId(eqp->equip_id);
      // 点装也是按 EquipT 存的，读回来要按 id 前缀区分真实装备和点装，
      // 否则会恢复成普通装备、落到错误的页签里。
      if (ItemGameInstance::LoadItemType(equip_id) == u"Deco") {
        GameDecoItem deco;
        deco.id = equip_id;
        deco.expire = expire;
        return std::polymorphic<GameItem>(deco);
      }
      GameEquipItem equip;
      equip.id = equip_id;
      equip.expire = expire;
      for (const auto& scroll : eqp->scroll) {
        if (scroll == nullptr) {
          continue;
        }
        equip.scroll.push_back(
            {FormatItemId(scroll->scroll_id), scroll->success});
      }
      return std::polymorphic<GameItem>(std::in_place_type<GameEquipItem>,
                                        equip);
    }
    case fbs::ItemUnion_Item: {
      const auto* itm = data.AsItem();
      if (itm == nullptr) {
        break;
      }
      auto item =
          ItemGameInstance::LoadItem(FormatItemId(itm->item_id), itm->item_num);
      item->expire = expire;
      // 宠物状态（Item.pet）：和道具一起落盘、一起读回，道具换格子/进出仓库
      // 状态都跟着它走。
      if (item->type == ItemEnum::kCash && itm->pet != nullptr) {
        PetSaveData pet;
        pet.name = {itm->pet->name.begin(), itm->pet->name.end()};
        pet.level = itm->pet->level;
        pet.fullness = itm->pet->fullness;
        pet.closeness = itm->pet->closeness;
        pet.equip_id = itm->pet->equip_id;
        pet.skill = itm->pet->skill;
        pet.expire = itm->pet->expire;
        pet.serial = itm->pet->serial;
        // 技能位（Item Pouch / Auto Move 等）是后加进 PetSave 的字段：老存档
        // 读回来是 0，补上模板默认位，否则宠物技能道具会因"先要有 Item Pouch"
        // 的前置判不过而吃不上。
        PetGameInstance::EnsurePetSkill(pet, item->id);
        static_cast<GameCashItem&>(*item).pet = std::move(pet);
      }
      return item;
    }
    default: {
      break;
    }
  }
  return EmptySaveItem();
}

// 内存里的 GameItem → 存档的 ItemUnion。
fbs::ItemUnionUnion SaveItemUnion(std::polymorphic<GameItem>& item) {
  fbs::ItemUnionUnion out;
  uint32_t item_id =
      std::stoi(std::string{item->id.begin(), item->id.end()});
  switch (item->type) {
    case ItemEnum::kEquip: {
      auto& equip = static_cast<GameEquipItem&>(*item);
      fbs::EquipT et;
      et.equip_id = item_id;
      for (auto& scroll : equip.scroll) {
        fbs::EquipScrollT est;
        est.scroll_id =
            std::stoi(std::string{scroll.id.begin(), scroll.id.end()});
        est.success = scroll.success;
        et.scroll.push_back(std::make_unique<fbs::EquipScrollT>(est));
      }
      out.Set(et);
      break;
    }
    case ItemEnum::kConsume: {
      auto& consume = static_cast<GameConsumeItem&>(*item);
      fbs::ItemT it;
      it.item_id = item_id;
      it.item_num = consume.num;
      out.Set(it);
      break;
    }
    case ItemEnum::kEtc: {
      auto& etc = static_cast<GameEtcItem&>(*item);
      fbs::ItemT it;
      it.item_id = item_id;
      it.item_num = etc.num;
      out.Set(it);
      break;
    }
    case ItemEnum::kInstall: {
      fbs::ItemT it;
      it.item_id = item_id;
      it.item_num = 1;
      out.Set(it);
      break;
    }
    case ItemEnum::kCash: {
      fbs::ItemT it;
      it.item_id = item_id;
      it.item_num =
          static_cast<uint32_t>(std::max(1, ItemGameInstance::LoadItemNum(item)));
      auto& cash = static_cast<GameCashItem&>(*item);
      if (cash.pet.has_value()) {
        const auto& pet = cash.pet.value();
        fbs::PetSaveT pet_t;
        pet_t.item_id = item_id;
        pet_t.name = {pet.name.begin(), pet.name.end()};
        pet_t.level = pet.level;
        pet_t.fullness = pet.fullness;
        pet_t.closeness = pet.closeness;
        pet_t.active = false;
        pet_t.equip_id = pet.equip_id;
        pet_t.skill = pet.skill;
        pet_t.expire = pet.expire;
        pet_t.serial = pet.serial;
        it.pet = std::make_unique<fbs::PetSaveT>(pet_t);
      }
      out.Set(it);
      break;
    }
    case ItemEnum::kDeco: {
      fbs::EquipT et;
      et.equip_id = item_id;
      out.Set(et);
      break;
    }
  }
  return out;
}

}  // namespace

GameSaveSystemInstance::LoadResult GameSaveSystemInstance::LoadSave(
    const std::string& login) {
  save_ = {};
  if (login.empty()) {
    return LoadResult::kNoSave;
  }
  const std::string path = SaveDir() + login + ".bin";

  // 只有文件确实不存在才算新账号；文件在但读不出来按不兼容拒收，不能当成新档
  // 去覆盖原文件。
  SDL_PathInfo path_info;
  if (!SDL_GetPathInfo(path.c_str(), &path_info)) {
    // 没有存档 = 新账号，可以写。
    save_.username = login;
    return LoadResult::kNoSave;
  }
  size_t file_size = 0;
  void* data = SDL_LoadFile(path.c_str(), &file_size);
  if (data == nullptr) {
    SDL_Log("sdlMS: 存档 %s 读取失败，保留原文件", path.c_str());
    return LoadResult::kIncompatible;
  }
  // 文件在但不兼容：原文件原样保留（不改名、不删除、不覆盖），并且**不填**
  // save_.username —— 于是这次登录期间 SaveGame() 一律直接返回 false，谁也
  // 没法拿一份空存档把它覆盖掉。下次登录还会读到这份文件，继续弹不兼容提示。
  auto corrupt = [&] {
    SDL_free(data);
    SDL_Log("sdlMS: 存档 %s 解析失败或版本不兼容，保留原文件", path.c_str());
    return LoadResult::kIncompatible;
  };

  flatbuffers::Verifier verifier(static_cast<const uint8_t*>(data), file_size);
  if (!verifier.VerifyBuffer<fbs::GameSave>()) {
    return corrupt();
  }
  auto root = flatbuffers::GetRoot<fbs::GameSave>(data);
  fbs::GameSaveT gst;
  root->UnPackTo(&gst);
  if (gst.data == nullptr) {
    return corrupt();
  }
  // 旧格式（这个字段不存在 = 0）的字段布局已经变了：它能通过上面的校验，但读出来
  // 是串味的（仓库金币变成几亿、房屋归属/宠物/选项全错）。宁可拒收，也不能让玩家
  // 带着一份错乱的数据继续玩。
  if (gst.version != kSaveVersion) {
    SDL_Log("sdlMS: 存档版本 %u != %u", gst.version, kSaveVersion);
    return corrupt();
  }
  // 到这里才算读档成功：只有现在才填用户名（下面的存盘路径要用它）。
  save_.username = login;
  for (const auto& c : gst.data->data) {
    if (c == nullptr || c->character == nullptr) {
      continue;
    }
    CharacterSaveData cs{};
    cs.map_id = c->map_id;
    // 背包格数（Equip/Use/Set-up/Etc/Cash/Deco 六页）：扩充券加的就是它，
    // 按角色存在 CharacterSave.slot_counts 里；没有这一项就是默认值。
    if (c->slot_counts.size() >= 6) {
      for (size_t i = 0; i < cs.slot_counts.size(); ++i) {
        cs.slot_counts[i] = c->slot_counts[i];
      }
    }
    cs.character = ServerCharacterInstance::LoadGCharacter(c->character);
    // Item Pouch 总开关：老存档没有这个字段时 flatbuffers 的 schema 默认值就是
    // true（按开处理），和 maplegd 的 data.get("item_pouch", true) 一致。
    cs.item_pouch = c->character->item_pouch;
    // 存档/读档都从默认表情开始显示。
    cs.character.face.action = u"default";
    cs.character.face.index = 0;
    cs.character.face.time = 0;
    cs.character.face.destroy = Window::dt_now_ + 4000;
    // 旧存档里可能已经写进了带 Booster 的攻速（见 SaveGame 里的说明）：读档
    // 一律清零，否则那股加成会永久留在角色身上。
    cs.character.attack_speed = 0;
    std::u16string name{c->character->name.begin(), c->character->name.end()};
    cs.character.name = name;
    for (auto& item : c->package) {
      if (item == nullptr) {
        continue;
      }
      auto g_item = LoadSaveItem(item->data, item->expire);
      if (g_item->id.empty()) {
        continue;
      }
      cs.package.emplace_back(item->index, std::move(g_item));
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
    // 角色数据里的 effect_item_id 统一以 CharacterSave.effect_item_id 为准
    //（角色选择界面的预览也据此显示）。
    cs.character.effect_item_id = cs.effect_item_id;
    cs.pet_potion_hp = c->pet_potion_hp;
    cs.pet_potion_mp = c->pet_potion_mp;
    // 在场宠物：只记"现金栏哪一格"（maplegd ServerCharacter.pet_slot；存档里
    // 存成 格子号+1，0 = 没有）。宠物状态在道具条目上，随背包一起读回。
    cs.pet_slot = c->pet_slot == 0 ? -1 : static_cast<int32_t>(c->pet_slot) - 1;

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
      if (quest == nullptr) {
        continue;
      }
      GameQuest g_quest;
      g_quest.quest_id = {quest->id.begin(), quest->id.end()};
      g_quest.index = quest->index;
      g_quest.type =
          static_cast<QuestEnum>(std::clamp<uint8_t>(quest->type, 0, 2));
      g_quest.complete_time = quest->time;
      for (const auto& v : quest->mob) {
        if (v == nullptr) {
          continue;
        }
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
      if (k == nullptr) {
        continue;
      }
      KeySave ks;
      ks.scan_code = k->scan_code;
      ks.type = k->type;
      ks.val = k->val;
      ks.sub_val = k->sub_val;
      cs.keys.push_back(ks);
    }

    for (auto& i : c->sp) {
      if (i == nullptr) {
        continue;
      }
      cs.sp.ski_sp[i->id] =
          static_cast<uint8_t>(std::min<uint32_t>(i->val, 255));
    }
    save_.characters.push_back(std::move(cs));
  }
  for (const auto& option : gst.data->options) {
    if (option == nullptr) {
      continue;
    }
    std::u16string key{option->key.begin(), option->key.end()};
    save_.options[key] = option->val;
  }
  // 仓库是账号级数据：道具按格子下标放回去（以前只有 ItemUnion，位置压缩了），
  // 过期时间也一起读回（以前整条丢了，有时限的点装进一趟仓库就变永久）。
  save_.storage.meso = std::min<uint64_t>(gst.data->storage_meso, kMesoMax);
  save_.storage.slots = std::clamp<uint16_t>(
      gst.data->storage_slots, GameStorage::kDefaultSlotCount,
      GameStorage::kMaxSlotCount);
  for (const auto& slot : gst.data->storage) {
    if (slot == nullptr || slot->index >= GameStorage::kMaxSlotCount) {
      continue;
    }
    auto item = LoadSaveItem(slot->data, slot->expire);
    if (item->id.empty()) {
      continue;
    }
    if (save_.storage.data.size() <= slot->index) {
      save_.storage.data.resize(slot->index + 1, EmptySaveItem());
    }
    save_.storage.data[slot->index] = std::move(item);
  }

  // 现金仓库（Cash Shop 的 Cash Locker）是账号级数据，和仓库一起读回。
  for (const auto& slot : gst.data->cash_locker) {
    if (slot == nullptr || slot->item_id == 0 || slot->count == 0) {
      continue;
    }
    CashLockerItem item;
    item.id = FormatItemId(slot->item_id);
    item.expire = slot->expire;
    item.count = static_cast<int>(slot->count);
    item.serial = slot->serial;
    if (slot->pet != nullptr) {
      // 宠物状态（随暂存区条目整份走，换角色取出来还是同一只宠物）。
      PetSaveData pet;
      pet.name = {slot->pet->name.begin(), slot->pet->name.end()};
      pet.level = slot->pet->level;
      pet.fullness = slot->pet->fullness;
      pet.closeness = slot->pet->closeness;
      pet.equip_id = slot->pet->equip_id;
      pet.skill = slot->pet->skill;
      pet.expire = slot->pet->expire;
      pet.serial = slot->pet->serial;
      // 同上：老存档的现金仓库宠物记录技能位是 0，补上模板默认位。
      PetGameInstance::EnsurePetSkill(pet, item.id);
      item.pet = std::move(pet);
    }
    save_.cash_locker.push_back(std::move(item));
  }

  SDL_free(data);
  return LoadResult::kOk;
}

bool GameSaveSystemInstance::SaveGame(bool logging_out) {
  // 没有可写的账号 = 还没登录，或者这次登录的存档不兼容（原文件保持不动，
  // 这里绝不能拿一份空存档把它覆盖掉）。
  if (save_.username.empty()) {
    return false;
  }
  // 商城开着（正在试穿）时存盘会把试用外观当成真的装备写进去——商城里 Alt+F4
  // 就走这条路。先把点装/装备还原回进店前再快照。商城没开时是空操作。
  CashShopUiSystem::RestoreTrialLook();
  // 备份旧角色数据，写盘失败时回滚，避免内存/磁盘不一致。
  std::optional<CharacterSaveData> backup;
  bool was_replacing = false;
  // 只保存"这个账号现在确实还存在的角色"：删号之后 CharacterGameInstance::self_
  // 里还留着被删角色的数据，不挡住就会在存盘时把它写回去（删号被撤销）。
  const auto character = CharacterGameInstance::self_;
  const bool save_self =
      !character.name.empty() &&
      std::ranges::any_of(CharacterChooseUiSystem::characters_,
                          [&](const GameCharacter& c) {
                            return c.name == character.name;
                          });
  if (logging_out && save_self) {
    QuestAlarmUiSystem::PruneUnfinishedAutoForLogout();
  }
  // save
  if (save_self) {
    CharacterSaveData cs{};
    cs.character = character;
    // 保存时也把表情固定为 default。
    cs.character.face.action = u"default";
    cs.character.face.index = 0;
    cs.character.face.time = 0;
    cs.character.face.destroy = 0;
    // 攻速是运行期派生值（基础 0 + Weapon Booster 的档位），不能落盘：带着
    // Booster 退出时会把「-2 档」写进存档，重新登录 buff 没了但
    // LoadAttackSpeed 在没有 booster 生效时直接读这个字段（CharacterLogicSystem
    // 的 *_BoosterAttackSpeed 全返回 g_character.attack_speed），于是白送两档
    // 攻速，而且把「基准」带偏、再上 buff 还会叠加。存档一律写 0，进图按武器
    // WZ 的 attackSpeed 重算。
    cs.character.attack_speed = 0;
    cs.ap.hp_ap = CharacterStatGameInstance::GetHpAp();
    cs.ap.mp_ap = CharacterStatGameInstance::GetMpAp();
    cs.ap.str_ap = CharacterStatGameInstance::GetStrAp();
    cs.ap.dex_ap = CharacterStatGameInstance::GetDexAp();
    cs.ap.int_ap = CharacterStatGameInstance::GetIntAp();
    cs.ap.luk_ap = CharacterStatGameInstance::GetLukAp();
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

    cs.meso = std::min<uint64_t>(
        PackageGameInstance::meso_ + TradeUiSystem::my_meso_, kMesoMax);
    cs.house_town = HousingGameInstance::house_town_;
    cs.effect_item_id = ItemGameInstance::GetActiveEffectItem();

    cs.hp = CharacterStatGameInstance::GetHp();
    cs.mp = CharacterStatGameInstance::GetMp();
    cs.exp = CharacterStatGameInstance::GetExp();

    // 背包格数是**按角色**存的：这里取当前角色的格数写给自己，
    // 别的角色写它们各自读进来的那一份（以前一律写全局值，会把别人的格数覆盖掉）。
    cs.slot_counts = PackageGameInstance::GetSlotCounts();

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
    // 空键位表等于"一个键都按不了"，而且 preset_ 会跟着落盘 → 下次登录直接锁死，
    // 所以存盘前兜底回默认键位。
    KeyboardGameInstance::EnsureUsableKeys();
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
  gst.version = kSaveVersion;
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
    // 在场宠物在哪一格（maplegd ServerCharacter.pet_slot）：存成 格子号+1，
    // 0 = 没有宠物在场。宠物状态本身随背包里的道具条目（Item.pet）落盘。
    cst.pet_slot = character_s.pet_slot < 0
                       ? 0
                       : static_cast<uint8_t>(character_s.pet_slot + 1);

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
      fbs::PackageSaveT pst_slot;
      pst_slot.data = SaveItemUnion(pkg.val);
      pst_slot.expire = pkg.val->expire;
      pst_slot.index = pkg.index;
      cst.package.push_back(std::make_unique<fbs::PackageSaveT>(pst_slot));
    }
    // 背包格数（扩充券的结果）按角色存：写这个角色自己的那一份。
    for (const auto count : character_s.slot_counts) {
      cst.slot_counts.push_back(count);
    }
    pst.data.push_back(std::make_unique<fbs::CharacterSaveT>(cst));
  }
  // 仓库是账号级数据，只序列化一次：道具带格子下标和过期时间，金币单独一条。
  for (uint32_t i = 0; i < StorageGameInstance::storage_.data.size(); ++i) {
    auto& slot = StorageGameInstance::storage_.data[i];
    if (slot->id.empty()) {
      continue;
    }
    fbs::PackageSaveT pst_slot;
    pst_slot.index = i;
    pst_slot.expire = slot->expire;
    pst_slot.data = SaveItemUnion(slot);
    pst.storage.push_back(std::make_unique<fbs::PackageSaveT>(pst_slot));
  }
  pst.storage_meso =
      std::min<uint64_t>(StorageGameInstance::storage_.meso, kMesoMax);
  pst.storage_slots = StorageGameInstance::storage_.slots;
  // 现金仓库（Cash Shop 的 Cash Locker）是账号级数据：把当前内存内容同步回
  // save_ 再写进账号档，和普通仓库只序列化一次。
  CashShopUiSystem::SaveCashLocker(save_);
  for (const auto& locker_item : save_.cash_locker) {
    if (locker_item.id.empty()) {
      continue;
    }
    fbs::CashLockerSaveT lsi;
    lsi.item_id = static_cast<uint32_t>(
        std::stoul(std::string{locker_item.id.begin(), locker_item.id.end()}));
    lsi.expire = locker_item.expire;
    lsi.count = static_cast<uint32_t>(std::max(1, locker_item.count));
    lsi.serial = locker_item.serial;
    if (locker_item.pet.has_value()) {
      // 宠物状态（随暂存区条目走：暂存区是账号共享的，换个角色取出来还是
      // 同一只宠物）。
      const auto& pet = locker_item.pet.value();
      fbs::PetSaveT pet_t;
      pet_t.item_id = lsi.item_id;
      pet_t.name = {pet.name.begin(), pet.name.end()};
      pet_t.level = pet.level;
      pet_t.fullness = pet.fullness;
      pet_t.closeness = pet.closeness;
      pet_t.active = false;
      pet_t.equip_id = pet.equip_id;
      pet_t.skill = pet.skill;
      pet_t.expire = pet.expire;
      pet_t.serial = pet.serial;
      lsi.pet = std::make_unique<fbs::PetSaveT>(pet_t);
    }
    pst.cash_locker.push_back(std::make_unique<fbs::CashLockerSaveT>(lsi));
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
  const std::string path = SaveDir() + save_.username + ".bin";
  if (!WriteFileAtomic(path, pointer, size)) {
    SDL_Log("sdlMS: 写存档失败 %s", path.c_str());
    // 写盘失败：回滚 save_ 到旧状态（仅在确实修改过 save_ 时）。
    if (save_self) {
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
  return true;
}

bool GameSaveSystemInstance::SaveGameAndNotify() {
  if (SaveGame()) {
    return true;
  }
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
  NoticeUiSystem::notice_text_ = WzResource::LoadMSString(
      u"saveFailed", u"存档写入失败，本次进度可能没有保存。");
  NoticeUiSystem::Open();
  return false;
}

}  // namespace sdlms
