#include "src/client/game_instance/pet_game_instance.h"

#include "src/client/game/game_chat.h"
#include "src/client/game/game_item.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/chat_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/gain_log_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/map_info_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system/ui/npc_dlg_ui_system.h"
#include "src/client/system/ui/pet_name_dlg_ui_system.h"
#include "src/client/system/ui/pet_pick_dlg_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/request/client_request.h"
#include "src/common/wz/wz_resource.h"

#include <wz/Node.h>
#include <wz/Property.h>

#include <algorithm>
#include <flat_map>
#include <flat_set>
#include <format>
#include <memory>
#include <optional>
#include <random>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

namespace sdlms {

namespace {

  // 道具 id 是 8 位（05000000），而 Item.wz 里的宠物图片是 7 位（5000000.img）。
std::u16string PetImageKey(const std::u16string& id) {
  auto view = id | std::views::drop_while([](char16_t c) { return c == u'0'; });
  return std::u16string(view.begin(), view.end());
}

// 宠物状态挂在宠物道具自己身上（GameCashItem::pet，见 game_item.h）——照
// maplegd 把 state 放在库存条目的第三元里，所以这里**没有**任何"宠物记录表"
// 或"身份键"：拿到那件道具就读得到它的宠物状态。

std::u16string PetIdText(uint32_t item_id) {
  auto text = std::format("{:08d}", item_id);
  return {text.begin(), text.end()};
}

// 道具 id 文本（8 位十进制）→ 数值。非数字/空/超长返回 false。
bool ItemIdFromText(const std::u16string& id, uint32_t* out) {
  if (id.empty() || id.size() > 8) {
    return false;
  }
  uint32_t value = 0;
  for (const char16_t c : id) {
    if (c < u'0' || c > u'9') {
      return false;
    }
    value = value * 10 + static_cast<uint32_t>(c - u'0');
  }
  if (out != nullptr) {
    *out = value;
  }
  return true;
}

// HeavenMS ExpTable.pet：升到 level+1 级所需的亲密度（等级上限 30）。
constexpr int32_t kPetClosenessNeed[] = {
    1,    1,    3,    6,    14,   31,   60,   108,  181,  287,
    434,  632,  891,  1224, 1642, 2161, 2793, 3557, 4467, 5542,
    6801, 8263, 9950, 11882, 14084, 16578, 19391, 22547, 26074, 30000};

// 095 CPet::OnValidateStat：亲密度变化后重算等级。
int32_t PetLevelByCloseness(int32_t closeness) {
  int32_t level = 1;
  while (level < 30 && closeness >= kPetClosenessNeed[level]) {
    ++level;
  }
  return level;
}

// 095 / maplegd pet_client.gd 的 Pets.Event.LEVEL_UP：宠物升级时在它身上播
// Effect/PetEff.img/Basic/LevelUp（所有宠物共用这一段，不按宠物 id 分），
// 并播 Sound/Pet.img/<宠物 id>/levelup（数据里有的宠物才有）。
void PlayLevelUpEffect(GamePet& pet) {
  constexpr const char16_t* kPath = u"PetEff.img/Basic/LevelUp";
  if (WzResource::effect_ != nullptr &&
      WzResource::effect_->find(kPath) != nullptr) {
    GameEffect e{};
    e.id = kPath;
    e.type = GameEffect::EffectType::kEffect;
    e.lv = static_cast<uint8_t>(GameEffect::EffectSubType::kEffect);
    // EffectRenderSystem::Render(pet.pos, e, …) 以宠物脚底为基准，特效贴脚底。
    e.pos = SDL_FPoint{0.0f, 0.0f};
    e.z = false;
    e.flip = pet.flip;
    e.delay = 0;
    pet.effect.push_back(std::move(e));
  }
  if (auto key = PetImageKey(pet.id); !key.empty()) {
    AudioGameInstance::PlayNow(u"Pet.img/" + key + u"/levelup", pet.pos);
  }
}

// String.wz/Pet.img 的子节点就是数据里实际存在的宠物模板 id；用它来判断
// 一个道�?id 是不是宠物，避免对不存在的宠物图片调�?wz::Files::find（会
// assert）�?
const std::flat_set<std::u16string>& PetTemplateKeys() {
  static const std::flat_set<std::u16string> keys = [] {
    std::flat_set<std::u16string> r;
    auto* image = WzResource::LoadStringNode(u"Pet.img");
    if (image != nullptr && image->get_children() != nullptr) {
      for (const auto& [key, value] : *image->get_children()) {
        r.insert(key);
      }
    }
    return r;
  }();
  return keys;
}

// info 里的整型字段（缺字段或类型不对都按 0）。
int32_t InfoInt(wz::Node* info, const char16_t* key) {
  if (info == nullptr) {
    return 0;
  }
  auto* node = info->get_child(key);
  if (node == nullptr || node->type != wz::Type::Int) {
    return 0;
  }
  return static_cast<wz::Property<int32_t>*>(node)->get();
}

// 宠物技能道具用不了的通用提示（SP 2515 / pet2/t5）。
void NoticeNoPet() {
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
  NoticeUiSystem::notice_text_ = WzResource::LoadMSString(
      u"pet2/t5", u"You do not have a pet that can use this skill.");
  NoticeUiSystem::Open();
}

}  // namespace

bool PetGameInstance::IsPetItem(const std::u16string& id) {
  auto str = id;
  if (str.size() < 8) {
    str.insert(0, 8 - str.size(), u'0');
  }
  // 宠物道具是 05000000 起的现金道具，对应 Item.wz/Pet/<7 位 id>.img。
  if (!str.starts_with(u"0500")) {
    return false;
  }
  return PetTemplateKeys().contains(PetImageKey(str));
}

wz::Node* PetGameInstance::LoadPetNode(const std::u16string& id) {
  static std::flat_map<std::u16string, wz::Node*> cache;
  if (auto it = cache.find(id); it != cache.end()) {
    return it->second;
  }
  wz::Node* node = nullptr;
  if (IsPetItem(id)) {
    node = WzResource::item_->find(u"Pet/" + PetImageKey(id) + u".img");
  }
  cache.emplace(id, node);
  return node;
}

std::u16string PetGameInstance::LoadPetImageKey(const std::u16string& id) {
  auto str = id;
  if (str.size() < 8) {
    str.insert(0, 8 - str.size(), u'0');
  }
  if (!str.starts_with(u"0500")) {
    return u"";
  }
  return PetImageKey(str);
}

std::u16string PetGameInstance::LoadPetName(const std::u16string& id) {
  auto key = PetImageKey(id);
  if (key.empty()) {
    return u"";
  }
  auto* image = WzResource::LoadStringNode(u"Pet.img");
  if (image == nullptr) {
    return u"";
  }
  auto* entry = image->get_child(key);
  if (entry == nullptr) {
    return u"";
  }
  auto* name_node = entry->get_child(u"name");
  if (name_node == nullptr || name_node->type != wz::Type::String) {
    return u"";
  }
  return static_cast<wz::Property<std::u16string>*>(name_node)->get();
}

GamePet* PetGameInstance::FindPet(int32_t index) {
  for (auto& pet : data_) {
    if (pet.index == index) {
      return &pet;
    }
  }
  return nullptr;
}

int32_t PetGameInstance::LoadPetNameTagIndex(const std::u16string& id) {
  auto* node = LoadPetNode(id);
  if (node == nullptr) {
    return -1;
  }
  auto* info = node->get_child(u"info");
  if (info == nullptr) {
    return -1;
  }
  // 095 CPetTemplate::Load 读的是 info 的 nameTag/nametag 整型值；
  // 数据里两种拼写都出现过，先读 nameTag 再退回 nametag。
  for (auto key : {u"nameTag", u"nametag"}) {
    auto* tag = info->get_child(key);
    if (tag != nullptr && tag->type == wz::Type::Int) {
      return static_cast<wz::Property<int32_t>*>(tag)->get();
    }
  }
  return -1;
}

bool PetGameInstance::LoadPetCanPickItem(const std::u16string& id) {
  auto* node = LoadPetNode(id);
  if (node == nullptr) {
    return false;
  }
  auto* info = node->get_child(u"info");
  if (info == nullptr) {
    // 没有 info 的宠物按 095 的默认值处理（能捡）。
    return true;
  }
  auto* pick = info->get_child(u"pickupItem");
  if (pick == nullptr || pick->type != wz::Type::Int) {
    return true;
  }
  return static_cast<wz::Property<int32_t>*>(pick)->get() != 0;
}

// 095 CPetTemplate::Load 的 info/life（天）。0 表示这只宠物不会变娃娃。
int32_t PetGameInstance::LoadPetLifeDays(const std::u16string& id) {
  auto* node = LoadPetNode(id);
  auto* info = node == nullptr ? nullptr : node->get_child(u"info");
  return std::max<int32_t>(0, InfoInt(info, u"life"));
}

// 095 CItemInfo::IsNoRevive 的模板侧：info/noRevive（本地数据里 5000011 是 1）。
bool PetGameInstance::LoadPetNoRevive(const std::u16string& id) {
  auto* node = LoadPetNode(id);
  auto* info = node == nullptr ? nullptr : node->get_child(u"info");
  return InfoInt(info, u"noRevive") != 0;
}

// 生命之水（5180000）道具自己的 info/life（本地数据实测 30 天）。
int32_t PetGameInstance::LoadLifeWaterDays(const std::u16string& id) {
  auto* info = ItemGameInstance::LoadItemInfo(id, 0);
  return std::max<int32_t>(0, InfoInt(info, u"life"));
}

// 095 CPetTemplate::Load 的 info/hungry：每次饥饿检查掉多少饱食度（至少 1）。
int32_t PetGameInstance::LoadPetHunger(const std::u16string& id) {
  auto* node = LoadPetNode(id);
  auto* info = node == nullptr ? nullptr : node->get_child(u"info");
  return std::max<int32_t>(1, InfoInt(info, u"hungry"));
}

// maplegd ServerPets.tick（HUNGER_MS = 60s、HUNGRY_FULLNESS = 5、
// HOME_FULLNESS = 15）：饱食度按模板 info/hungry 递减；降到回家阈值就不再
// 待在场上，回满到 15 并回家（SP 431）。
void PetGameInstance::DecayHungerOnce(bool sync) {
  if (data_.empty()) {
    return;
  }
  bool changed = false;
  for (auto& pet : data_) {
    // 已经 0 的也照样走一遍：maplegd 是 0 - hungry 直接落进 <= HUNGRY_FULLNESS
    // 那一支收回宠物，这里的 0 夹到 0 后同样会落进下面的回家分支（旧存档里
    // 手改出来的 0 才走得到，正常流程掉到 <= 5 就回家并重置成 15 了）。
    pet.fullness = static_cast<uint8_t>(std::max<int32_t>(
        0, static_cast<int32_t>(pet.fullness) - LoadPetHunger(pet.id)));
    SetFullness(pet.fullness);
    changed = true;
  }
  auto* state = ActivePet();
  if (state == nullptr) {
    return;
  }
  if (state->fullness > 5) {
    // 饱食度是宠物状态的一部分：变化后同步给服务器，其他玩家的宠物面板
    // 才能看到新的 fullness（maplegd 由服务器持有记录并随状态包下发）。
    if (changed && sync) {
      SendToServer();
    }
    return;
  }
  auto name = state->name.empty() ? LoadPetName(pet_id_) : state->name;
  state->fullness = 15;
  data_.front().fullness = 15;
  // 回家：收回宠物（Toggle 会同步状态并广播 active=false）。
  Toggle(pet_id_, static_cast<uint32_t>(pet_slot_));
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
  NoticeUiSystem::notice_text_ =
      name +
      WzResource::LoadMSString(
          u"pet2/t0",
          u" returned home due to hunger. Use the 'Pet Snack' sold from the "
          u"nearest General Store to increase its Fullness.");
  NoticeUiSystem::Open();
}

// maplegd Pets.is_dead：expire 已过的宠物是娃娃（095 用 iconD/descD 表示）。
bool PetGameInstance::IsPetDead(const PetSaveData& state) {
  if (state.expire == 0) {
    return false;
  }
  return Window::dt_time_ >= state.expire;
}

bool PetGameInstance::ActivePetDead() {
  const auto* state = ActivePet();
  return state != nullptr && IsPetDead(*state);
}

// 095：宠物在场时寿命到期（服务端 CPet 的 OnValidateStat 同款判定）→
// 收回并把名字提示为"变回娃娃"（SP 432 / maplegd TURNED_DOLL）。
bool PetGameInstance::ValidateExpire() {
  if (!active_ || pet_id_.empty()) {
    return false;
  }
  auto* state = ActivePet();
  if (state == nullptr || !IsPetDead(*state)) {
    return false;
  }
  auto name = state->name;
  if (name.empty()) {
    name = LoadPetName(pet_id_);
  }
  Toggle(pet_id_, static_cast<uint32_t>(pet_slot_));  // 收回（SendToServer 会广播 active=false）
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
  NoticeUiSystem::notice_text_ =
      name +
      WzResource::LoadMSString(
          u"pet2/t1",
          u" turned into a doll because their magic duration has ended.\r\n"
          u"Use Water of Life items to revive them.");
  NoticeUiSystem::Open();
  return true;
}

void PetGameInstance::Clear() {
  data_.clear();
  others_.clear();
}

void PetGameInstance::SendToServer(uint32_t map_id) {
  SyncActiveState();
  // 宠物装备 id 从角色装备槽带上（穿上/脱下后随宠物消息同步，095 同款：
  // MiniRoom 之外的宠物外观并不走角色帧）。
  uint32_t equip_id = 0;
  if (const auto& self = CharacterGameInstance::self_;
      self.pet_equip.has_value()) {
    try {
      equip_id = static_cast<uint32_t>(
          std::stoi(std::string{self.pet_equip->id.begin(),
                                self.pet_equip->id.end()}));
    } catch (...) {
      equip_id = 0;
    }
  }
  fbs::ClientCharacterPetT packet;
  packet.map_id = map_id != 0 ? map_id : SceneSystemInstance::map_id_;
  packet.pet = std::make_unique<fbs::PetSaveT>();
  if (active_ && !pet_id_.empty()) {
    if (auto* state = ActivePet(); state != nullptr) {
      uint32_t item_id = 0;
      if (ItemIdFromText(pet_id_, &item_id)) {
        packet.pet->item_id = item_id;
      }
      packet.pet->name = {state->name.begin(), state->name.end()};
      packet.pet->level = state->level;
      packet.pet->fullness = state->fullness;
      packet.pet->closeness = state->closeness;
      packet.pet->active = true;
      packet.pet->equip_id = equip_id;
      packet.pet->skill = state->skill;
      state->equip_id = equip_id;
      if (auto* pet = FindPet(0); pet != nullptr) {
        pet->equip_id = equip_id;
        pet->skill = state->skill;
      }
    }
  } else {
    packet.pet->item_id = 0;
    packet.pet->active = false;
  }
  ClientRequest::SendToHost(packet);
}

void PetGameInstance::SendActionToServer(const std::u16string& action,
                                        const std::u16string& chat) {
  fbs::ClientCharacterPetActionT packet;
  packet.map_id = SceneSystemInstance::map_id_;
  packet.action = {action.begin(), action.end()};
  packet.chat = {chat.begin(), chat.end()};
  ClientRequest::SendToHost(packet);
}

void PetGameInstance::SendMovePathToServer(
    std::vector<PetMoveSegment> elements, uint64_t seq, bool snapshot) {
  if (!active_ || data_.empty() || elements.empty()) {
    return;
  }
  fbs::MovePathT path;
  path.seq = seq;
  path.snapshot = snapshot;
  path.elements.reserve(elements.size());
  for (const auto& element : elements) {
    auto mv = std::make_unique<fbs::MovementT>();
    mv->x1 = element.x1;
    mv->y1 = element.y1;
    mv->x2 = element.x2;
    mv->y2 = element.y2;
    mv->time = element.time;
    mv->page = element.page;
    mv->action = std::string{element.action.begin(), element.action.end()};
    mv->action_index = element.action_index;
    mv->action_animate = true;
    mv->flip = element.flip;
    mv->vx = element.vx;
    mv->vy = element.vy;
    path.elements.push_back(std::move(mv));
  }
  fbs::ClientCharacterPetMoveT move;
  move.map_id = SceneSystemInstance::map_id_;
  move.payload = std::make_unique<fbs::MovePathT>(std::move(path));
  ClientRequest::SendToHost(move);
}

uint32_t PetGameInstance::ParsePetAbility(wz::Node* info) {
  if (info == nullptr) {
    return 0;
  }
  auto flag = [info](const char16_t* key) -> bool {
    auto* node = info->get_child(key);
    return node != nullptr && node->type == wz::Type::Int &&
           static_cast<wz::Property<int32_t>*>(node)->get() != 0;
  };
  uint32_t flags = 0;
  if (flag(u"pickupMeso")) {
    flags |= kAbilityPickupMeso;
  }
  if (flag(u"pickupItem")) {
    flags |= kAbilityPickupItem;
  }
  if (flag(u"pickupOthers")) {
    flags |= kAbilityPickupOthers;
  }
  if (flag(u"longRange")) {
    flags |= kAbilityLongRange;
  }
  if (flag(u"sweepForDrop")) {
    flags |= kAbilitySweepForDrop;
  }
  if (flag(u"consumeHP")) {
    flags |= kAbilityConsumeHP;
  }
  if (flag(u"consumeMP")) {
    flags |= kAbilityConsumeMP;
  }
  if (flag(u"ignoreItems")) {
    flags |= kAbilityIgnoreItems;
  }
  return flags;
}

uint32_t PetGameInstance::LoadPetAbility(const GamePet& pet) {
  // maplegd pets.gd：宠物的能力来自它的技能位（Pets.SKILL_*），技能位来自
  // 模板 info 的默认位 + 宠物技能道具（Cash/0519.img）叠加。
  uint32_t flags = 0;
  const uint32_t skill =
      pet.skill != 0 ? pet.skill : LoadTemplateSkill(pet.id);
  if ((skill & kSkillPickupItem) != 0) {
    flags |= kAbilityPickupItem;
  }
  if ((skill & kSkillLongRange) != 0) {
    flags |= kAbilityLongRange;
  }
  if ((skill & kSkillDropSweep) != 0) {
    flags |= kAbilitySweepForDrop;
  }
  if ((skill & kSkillIgnoreItem) != 0) {
    flags |= kAbilityIgnoreItems;
  }
  if ((skill & kSkillPickupAll) != 0) {
    flags |= kAbilityPickupItem | kAbilityPickupMeso;
  }
  if ((skill & kSkillConsumeHP) != 0) {
    flags |= kAbilityConsumeHP;
  }
  if ((skill & kSkillConsumeMP) != 0) {
    flags |= kAbilityConsumeMP;
  }
  // 095 CItemInfo::dwPetAbilityFlag：宠物装备 info 里的能力位。本数据集的
  // Character/PetEquip 没有这些字段，留着是为了别的数据集能直接吃。
  if (flags == 0) {
    uint32_t equip_id = pet.equip_id;
    if (equip_id == 0) {
      if (const auto* state = ActivePet(); state != nullptr) {
        equip_id = state->equip_id;
      }
    }
    if (equip_id != 0) {
      auto equip_text = std::format("{:08d}", equip_id);
      flags = ParsePetAbility(EquipGameInstance::LoadEquipInfo(
          std::u16string{equip_text.begin(), equip_text.end()}));
    }
  }
  // 没有技能位也没有装备能力时退回模板 info/pickupItem 的默认（捡道具）。
  if ((flags & (kAbilityPickupItem | kAbilityPickupMeso)) == 0 &&
      LoadPetCanPickItem(pet.id)) {
    flags |= kAbilityPickupItem;
  }
  // maplegd 里宠物总是捡金币（没有单独开关）。
  flags |= kAbilityPickupMeso;
  return flags;
}

uint32_t PetGameInstance::LoadTemplateSkill(const std::u16string& pet_id) {
  // maplegd ServerPets.make_pet：新宠物记录只从模板 info 取两个默认位。
  // 模板里的 consumeHP/consumeMP 等键只在 tooltip 的 "Skill:" 行显示，
  // 真正生效要等宠物技能道具（0519xxxx）加上。
  auto* node = LoadPetNode(pet_id);
  auto* info = node == nullptr ? nullptr : node->get_child(u"info");
  if (info == nullptr) {
    return 0;
  }
  uint32_t flags = 0;
  if (InfoInt(info, u"pickupItem") != 0) {
    flags |= kSkillPickupItem;
  }
  if (InfoInt(info, u"sweepForDrop") != 0) {
    flags |= kSkillDropSweep;
  }
  return flags;
}

void PetGameInstance::SetItemPouch(bool on) {
  if (item_pouch_ == on) {
    return;
  }
  item_pouch_ = on;
  // maplegd pet_client.gd:399-402：玩家自己切的时候在聊天栏打一行系统提示
  //（POUCH_ON / POUCH_OFF）；sync 那种（进游戏同步）不打。
  GameChat chat{};
  chat.type = GameChatEnum::kSystem;
  chat.text = WzResource::LoadMSString(
      on ? u"pet2/t15" : u"pet2/t16",
      on ? u"The Item Pouch skill will be enabled for all pets."
         : u"The Item Pouch skill will be disabled for all pets.");
  chat.time = Window::dt_time_;
  ChatGameInstance::chats_.push_back(std::move(chat));
}

void PetGameInstance::EnsurePetSkill(PetSaveData& state,
                                     const std::u16string& pet_id) {
  // 模板位是"天生就有"的（maplegd make_pet 建档时直接写进去），所以这里并
  // 一次就是对的，重复调用也无副作用：
  //   · 技能位是后加的字段，老存档读回来是 0 —— 自动拾取靠 LoadPetAbility
  //     的模板兜底还能用，但 CanTakeSkill 判「Auto Move 要先有 Item Pouch」
  //     不成立，技能道具 05190002/05190003 直接吃不上；
  //   · 只有道具位没有模板位（例如 0x4 缺 0x1）也会让能力判定少掉
  //     pickupItem。
  state.skill |= LoadTemplateSkill(pet_id);
}

uint32_t PetGameInstance::LoadTemplateDefaultSkills(
    const std::u16string& pet_id) {
  // maplegd Pets.get_template_skills：模板 info 的全部技能键，只用于 tooltip
  // 的 "Skill:" 行（和宠物记录里的 skill 是两套东西）。
  auto* node = LoadPetNode(pet_id);
  auto* info = node == nullptr ? nullptr : node->get_child(u"info");
  if (info == nullptr) {
    return 0;
  }
  auto on = [info](const char16_t* key) { return InfoInt(info, key) != 0; };
  uint32_t flags = 0;
  if (on(u"pickupItem")) {
    flags |= kSkillPickupItem;
  }
  if (on(u"longRange")) {
    flags |= kSkillLongRange;
  }
  // maplegd 两个拼写都认（TEMPLATE_SKILL_KEYS 里 sweepForDrop / dropSweep）。
  if (on(u"sweepForDrop") || on(u"dropSweep")) {
    flags |= kSkillDropSweep;
  }
  if (on(u"ignorePickup")) {
    flags |= kSkillIgnoreItem;
  }
  if (on(u"pickupAll")) {
    flags |= kSkillPickupAll;
  }
  if (on(u"consumeHP")) {
    flags |= kSkillConsumeHP;
  }
  if (on(u"consumeMP")) {
    flags |= kSkillConsumeMP;
  }
  if (on(u"autoBuff")) {
    flags |= kSkillAutoBuff;
  }
  if (on(u"smartPet")) {
    flags |= kSkillSmart;
  }
  if (on(u"giantPet")) {
    flags |= kSkillGiant;
  }
  if (on(u"shop")) {
    flags |= kSkillShop;
  }
  return flags;
}

int32_t PetGameInstance::PetSlotOfItem(
    const std::polymorphic<GameItem>& itm) {
  const auto& cash =
      PackageGameInstance::data_[static_cast<int>(ItemEnum::kCash)];
  for (size_t i = 0; i < cash.size(); ++i) {
    if (&cash[i] == &itm) {
      return static_cast<int32_t>(i);
    }
  }
  return -1;
}

GameCashItem* PetGameInstance::PetItemAtSlot(size_t slot) {
  auto& cash = PackageGameInstance::data_[static_cast<int>(ItemEnum::kCash)];
  if (slot >= cash.size() || cash[slot]->id.empty() ||
      !IsPetItem(cash[slot]->id)) {
    return nullptr;
  }
  return &static_cast<GameCashItem&>(*cash[slot]);
}

const PetSaveData* PetGameInstance::LoadPetSlotRecord(size_t slot) {
  const GameCashItem* item = PetItemAtSlot(slot);
  if (item == nullptr || !item->pet.has_value()) {
    return nullptr;  // 不是宠物 / 还没建档（同 maplegd entry.size() <= 2）
  }
  return &item->pet.value();
}

// maplegd _add_skill 的找法：扫现金页，比每只宠物状态里的流水号。
PetSaveData* PetGameInstance::LoadPetRecordBySerial(uint32_t serial) {
  if (serial == 0) {
    return nullptr;
  }
  auto& cash = PackageGameInstance::data_[static_cast<int>(ItemEnum::kCash)];
  for (auto& slot_item : cash) {
    if (slot_item->id.empty() || !IsPetItem(slot_item->id)) {
      continue;
    }
    auto& item = static_cast<GameCashItem&>(*slot_item);
    if (item.pet.has_value() && item.pet->serial == serial) {
      return &item.pet.value();
    }
  }
  return nullptr;
}

// 在场宠物那一件道具还在不在现金栏里（格子还在、还是那件宠物道具）。
bool PetGameInstance::ActivePetItemPresent() {
  if (!active_ || pet_id_.empty() || pet_slot_ < 0) {
    return false;
  }
  const auto& cash =
      PackageGameInstance::data_[static_cast<int>(ItemEnum::kCash)];
  const size_t slot = static_cast<size_t>(pet_slot_);
  return slot < cash.size() && cash[slot]->id == pet_id_;
}

void PetGameInstance::OnCashSlotsSwapped(size_t a, size_t b) {
  // maplegd server_field.gd:696-697：现金页交换/移动动到在场宠物的那一格时，
  // 格子号跟着换（宠物状态在道具上，已经跟着道具走了，这里只是"在哪一格"）。
  if (!active_ || pet_slot_ < 0) {
    return;
  }
  if (static_cast<size_t>(pet_slot_) == a) {
    pet_slot_ = static_cast<int32_t>(b);
  } else if (static_cast<size_t>(pet_slot_) == b) {
    pet_slot_ = static_cast<int32_t>(a);
  }
}

std::u16string PetGameInstance::LoadPetSkillName(uint32_t flag) {
  // maplegd Pets.SKILL_NAMES（SP 2499-2509）的中文名，和游戏内宠物技能
  // 道具/说明里的叫法保持一致（道具袋、金币磁铁、自动HP药水…）。
  // 文案在 sdlMS.wz 的 String_cn/String_en.img（petSkill/*）。
  switch (flag) {
    case kSkillPickupItem:
      return WzResource::LoadMSString(u"petSkill/pickupItem", u"道具袋");
    case kSkillLongRange:
      return WzResource::LoadMSString(u"petSkill/longRange", u"扩展自动移动");
    case kSkillDropSweep:
      return WzResource::LoadMSString(u"petSkill/dropSweep", u"自动移动");
    case kSkillIgnoreItem:
      return WzResource::LoadMSString(u"petSkill/ignoreItem", u"忽略物品");
    case kSkillPickupAll:
      return WzResource::LoadMSString(u"petSkill/pickupAll",
                                      u"强制金币磁铁和道具袋");
    case kSkillConsumeHP:
      return WzResource::LoadMSString(u"petSkill/consumeHP", u"自动HP药水");
    case kSkillConsumeMP:
      return WzResource::LoadMSString(u"petSkill/consumeMP", u"自动MP药水");
    case kSkillAutoBuff:
      return WzResource::LoadMSString(u"petSkill/autoBuff", u"自动增益");
    case kSkillSmart:
      return WzResource::LoadMSString(u"petSkill/smart", u"自动喂食与移动");
    case kSkillGiant:
      return WzResource::LoadMSString(u"petSkill/giant", u"巨大化");
    case kSkillShop:
      return WzResource::LoadMSString(u"petSkill/shop", u"宠物商店");
    default:
      return u"";
  }
}

uint32_t PetGameInstance::LoadSkillItemFlag(const std::u16string& item_id) {
  auto id = item_id;
  if (id.size() < 8) {
    id.insert(0, 8 - id.size(), u'0');
  }
  // 宠物技能道具是现金道具（Item.wz/Cash/0519.img/0519000x），能力键在
  // info 里（实测 0519 0000..0003 = consumeHP/consumeMP/dropSweep/longRange）。
  auto* image = WzResource::item_->find(u"Cash/" + id.substr(0, 4) + u".img");
  if (image == nullptr) {
    return 0;
  }
  auto* node = image->get_child(id);
  auto* info = node == nullptr ? nullptr : node->get_child(u"info");
  if (info == nullptr) {
    return 0;
  }
  auto on = [info](const char16_t* key) { return InfoInt(info, key) != 0; };
  if (on(u"pickupItem")) {
    return kSkillPickupItem;
  }
  if (on(u"longRange")) {
    return kSkillLongRange;
  }
  if (on(u"dropSweep")) {
    return kSkillDropSweep;
  }
  if (on(u"consumeHP")) {
    return kSkillConsumeHP;
  }
  if (on(u"consumeMP")) {
    return kSkillConsumeMP;
  }
  return 0;
}

bool PetGameInstance::CanTakeSkill(const std::u16string& pet_id,
                                   const PetSaveData& state, uint32_t flag) {
  // maplegd Pets.can_take_skill(pet_item_id, pet, flag)：已有该位、flag 为 0、
  // 娃娃状态、模板 info/noScroll 都会拒绝；Auto Move 必须先有 Item Pouch，
  // Expanded Auto Move 必须先有 Auto Move。
  if (flag == 0 || (state.skill & flag) != 0) {
    return false;
  }
  // 娃娃（寿命到期）不能用技能道具（maplegd 的 is_dead(pet) 条件）。
  if (IsPetDead(state)) {
    return false;
  }
  auto* node = LoadPetNode(pet_id);
  auto* info = node == nullptr ? nullptr : node->get_child(u"info");
  if (info != nullptr && InfoInt(info, u"noScroll") != 0) {
    return false;
  }
  const uint32_t after = state.skill | flag;
  if ((after & kSkillDropSweep) != 0 && (after & kSkillPickupItem) == 0) {
    return false;
  }
  if ((after & kSkillLongRange) != 0 && (after & kSkillDropSweep) == 0) {
    return false;
  }
  return true;
}

uint32_t PetGameInstance::ActivePetSkill() {
  const auto* state = ActivePet();
  return state == nullptr ? 0 : state->skill;
}

bool PetGameInstance::UseAutoPotion(bool need_hp, bool need_mp) {
  if (!active_ || data_.empty()) {
    return false;
  }
  // maplegd PetClient._check_potion：只用手动设在装备窗口 pethp / petmp 槽里的
  // 那一种药（从消耗栏取第一格同 id 的堆叠），不是"背包里随便一瓶"。
  auto& items = PackageGameInstance::data_[static_cast<int>(ItemEnum::kConsume)];
  auto try_use = [&items](const std::u16string& id) -> bool {
    if (id.empty()) {
      return false;
    }
    for (auto& itm : items) {
      if (itm->id != id) {
        continue;
      }
      if (!ItemGameInstance::UseConsumeItem(itm)) {
        return false;
      }
      ItemGameInstance::DecItemNum(itm, 1);
      return true;
    }
    return false;
  };
  if (need_hp && try_use(pet_potion_[0])) {
    return true;
  }
  if (need_mp && try_use(pet_potion_[1])) {
    return true;
  }
  return false;
}

// maplegd ItemData.fits_pet_potion：消耗栏道具、回复该种数值（flat 或百分比
// > 0，且都不为负），变身药不行。
bool PetGameInstance::IsPetPotionItem(const std::u16string& item_id, bool mp) {
  auto id = item_id;
  if (id.size() < 8) {
    id.insert(0, 8 - id.size(), u'0');
  }
  if (!id.starts_with(u"02") || id.starts_with(u"0221")) {
    return false;
  }
  auto* info = ItemGameInstance::LoadItemInfo(id, 0);
  auto* spec = info == nullptr ? nullptr : info->find(u"../spec");
  if (spec == nullptr) {
    return false;
  }
  const auto flat = InfoInt(spec, mp ? u"mp" : u"hp");
  const auto rate = InfoInt(spec, mp ? u"mpR" : u"hpR");
  return (flat > 0 || rate > 0) && flat >= 0 && rate >= 0;
}

bool PetGameInstance::SetPetPotion(int kind, const std::u16string& item_id) {
  if (kind < 0 || kind > 1) {
    return false;
  }
  if (item_id.empty()) {
    pet_potion_[kind].clear();
    return true;
  }
  auto id = item_id;
  if (id.size() < 8) {
    id.insert(0, 8 - id.size(), u'0');
  }
  if (!IsPetPotionItem(id, kind == 1)) {
    return false;
  }
  pet_potion_[kind] = id;
  return true;
}

int PetGameInstance::CountConsumeItem(const std::u16string& item_id) {
  if (item_id.empty()) {
    return 0;
  }
  int total = 0;
  for (const auto& itm :
       PackageGameInstance::data_[static_cast<int>(ItemEnum::kConsume)]) {
    if (itm->id == item_id) {
      total += static_cast<int>(
          static_cast<const GameConsumeItem&>(*itm).num);
    }
  }
  return total;
}


void PetGameInstance::HandleRemote(uint64_t client_id, uint32_t item_id,
                                    const PetSaveData& state) {
  if (item_id == 0) {
    RemoveRemote(client_id);
    return;
  }
  auto id_text = std::format("{:08d}", item_id);
  GamePet pet;
  pet.id = {id_text.begin(), id_text.end()};
  pet.name = state.name;
  pet.level = state.level == 0 ? 1 : state.level;
  pet.fullness = state.fullness;
  pet.closeness = state.closeness;
  // 宠物装备 id：远端渲染装备层/能力判定用（随宠物消息同步，不走角色帧）。
  pet.equip_id = state.equip_id;
  pet.skill = state.skill;
  pet.index = -1;
  if (auto old = others_.find(client_id);
      old != others_.end() && old->second.id == pet.id) {
    // 同一只宠物：保留移动/动画状态，只更新状态值。
    pet = old->second;
    pet.name = state.name;
    const uint8_t old_level = pet.level;
    pet.level = state.level == 0 ? 1 : state.level;
    pet.fullness = state.fullness;
    pet.closeness = state.closeness;
    pet.equip_id = state.equip_id;
    pet.skill = state.skill;
    // 别人家的宠物升级了 —— 同样播 Effect/PetEff.img/Basic/LevelUp
    // （maplegd pet_client.gd 的 Pets.Event.LEVEL_UP 对本地/远端一视同仁）。
    if (pet.level > old_level) {
      PlayLevelUpEffect(pet);
    }
  } else {
    if (auto it = CharacterGameInstance::others_.find(client_id);
        it != CharacterGameInstance::others_.end()) {
      pet.pos = it->second.g_character.pos;
      pet.page = it->second.g_character.page;
      pet.flip = it->second.g_character.flip == 1;
    } else {
      pet.pos = CharacterGameInstance::self_.pos;
      pet.page = CharacterGameInstance::self_.page;
    }
    pet.fh = 0;
    pet.fall = true;
  }
  others_[client_id] = pet;
}

void PetGameInstance::RemoveRemote(uint64_t client_id) {
  others_.erase(client_id);
}

void PetGameInstance::SyncActiveState() {
  if (!active_ || pet_id_.empty()) {
    return;
  }
  // 在场宠物的名字/等级/饱食度以活体（data_[0]）为准，写回**那件道具上的**
  // 宠物状态（状态在道具上，所以不用按键去找）。
  auto* state = ActivePet();
  if (state == nullptr) {
    return;
  }
  if (auto* pet = FindPet(0); pet != nullptr) {
    if (!pet->name.empty()) {
      state->name = pet->name;
    }
    state->level = pet->level == 0 ? 1 : pet->level;
    state->fullness = pet->fullness;
    state->closeness = pet->closeness;
    state->equip_id = pet->equip_id;
    state->skill = pet->skill;
  }
}

void PetGameInstance::Load(const CharacterSaveData& cs) {
  // 宠物状态本身跟着道具在背包里（存档系统已经把道具连同状态读回来了），
  // 这里只恢复"哪一格的那只在外面"（maplegd ServerCharacter.pet_slot）。
  pet_id_.clear();
  pet_slot_ = -1;
  active_ = false;
  data_.clear();
  // 宠物药剂槽（HP / MP 药的道具 id）。
  auto potion_text = [](uint32_t id) {
    if (id == 0) {
      return std::u16string{};
    }
    auto text = std::format("{:08d}", id);
    return std::u16string{text.begin(), text.end()};
  };
  pet_potion_[0] = potion_text(cs.pet_potion_hp);
  pet_potion_[1] = potion_text(cs.pet_potion_mp);
  // Item Pouch 总开关随角色存档走（maplegd character.item_pouch）。
  item_pouch_ = cs.item_pouch;
  if (cs.pet_slot >= 0) {
    const auto& cash =
        PackageGameInstance::data_[static_cast<int>(ItemEnum::kCash)];
    const size_t slot = static_cast<size_t>(cs.pet_slot);
    if (slot < cash.size() && !cash[slot]->id.empty() &&
        IsPetItem(cash[slot]->id)) {
      pet_slot_ = cs.pet_slot;
      pet_id_ = cash[slot]->id;
      active_ = true;
      // 兜底：在场这件道具万一没有宠物状态（坏档 / 老数据），现建一份 ——
      // 同 maplegd _toggle 里的 entry.size() < 3 → make_pet，否则
      // ActivePet() 会一直是 nullptr，名字/等级回落到模板值。
      EnsurePetState(slot, pet_id_);
    }
  }
  Refresh();
}

void PetGameInstance::Save(CharacterSaveData& cs) {
  SyncActiveState();
  // 宠物药剂槽。
  auto potion_id = [](const std::u16string& id) -> uint32_t {
    if (id.empty()) {
      return 0;
    }
    try {
      return static_cast<uint32_t>(std::stoi(std::string{id.begin(), id.end()}));
    } catch (...) {
      return 0;
    }
  };
  cs.pet_potion_hp = potion_id(pet_potion_[0]);
  cs.pet_potion_mp = potion_id(pet_potion_[1]);
  // Item Pouch 总开关。
  cs.item_pouch = item_pouch_;
  // 在场宠物只记格子号（maplegd ServerCharacter.pet_slot）；宠物状态已经随
  // 道具（PackageSave.data.pet）落盘了。
  cs.pet_slot = active_ && pet_slot_ >= 0 ? pet_slot_ : -1;
}

// maplegd ServerPets.make_pet：造一份新宠物的状态。
PetSaveData PetGameInstance::MakePetState(const std::u16string& item_id) {
  PetSaveData state;
  state.name = LoadPetName(item_id);
  state.level = 1;
  state.fullness = 100;
  state.closeness = 0;
  const auto days = LoadPetLifeDays(item_id);
  if (days > 0) {
    constexpr uint64_t kDayMs = 86400000;
    state.expire = Window::dt_time_ + static_cast<uint64_t>(days) * kDayMs;
  }
  state.skill = LoadTemplateSkill(item_id);
  // 流水号（maplegd make_pet 的 state["serial"]）：选宠框靠它认"哪一只"。
  // 撞号就再摇一次（32 位随机，实际不会进第二圈）。
  std::uniform_int_distribution<uint32_t> serial_dist(1, 0xFFFFFFFFu);
  state.serial = serial_dist(RandomGameInstance::gen_);
  while (LoadPetRecordBySerial(state.serial) != nullptr) {
    state.serial = serial_dist(RandomGameInstance::gen_);
  }
  return state;
}

PetSaveData& PetGameInstance::EnsurePetState(size_t slot,
                                             const std::u16string& item_id) {
  auto& cash = PackageGameInstance::data_[static_cast<int>(ItemEnum::kCash)];
  auto& item = static_cast<GameCashItem&>(*cash[slot]);
  if (!item.pet.has_value()) {
    item.pet = MakePetState(item_id);
  }
  return item.pet.value();
}

void PetGameInstance::Toggle(const std::u16string& item_id, uint32_t slot) {
  if (!IsPetItem(item_id)) {
    return;
  }
  const auto& cash =
      PackageGameInstance::data_[static_cast<int>(ItemEnum::kCash)];
  if (slot >= cash.size() || cash[slot]->id != item_id) {
    return;  // 那一格已经不是这件宠物道具了
  }
  SyncActiveState();
  if (active_ && pet_slot_ == static_cast<int32_t>(slot)) {
    // 再点一次收回宠物（状态留在道具上）。
    active_ = false;
    pet_id_.clear();
    pet_slot_ = -1;
    data_.clear();
    SendToServer();
    // 宠物装备的加成随宠物离场失效（maplegd CharacterStats.pet_out）。
    CharacterStatGameInstance::Update();
    return;
  }
  // 拒绝判定先做（地图禁宠 / 娃娃），避免失败时先把上一只宠物的状态改掉。
  // maplegd ServerPets._toggle：地图 fieldLimit bit15 禁止带宠物；
  // 娃娃（寿命到期的宠物）不能召唤。
  if (MapInfoGameInstance::IsPetDisabled(SceneSystemInstance::map_id_)) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ = WzResource::LoadMSString(
        u"pet2/t2", u"You cannot use a pet in this location.");
    NoticeUiSystem::Open();
    return;
  }
  // maplegd：entry.size() < 3 就 make_pet（第一次召唤建档）。
  auto& state = EnsurePetState(slot, item_id);
  if (IsPetDead(state)) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    // 095 SendActivatePetRequest：到期且 CItemInfo::IsNoRevive（5000011 这类）
    // 时单独提示「该宠物无法复活」，不能叫玩家去用生命之水（用了也没用）。
    NoticeUiSystem::notice_text_ =
        LoadPetNoRevive(item_id)
            ? WzResource::LoadMSString(
                  u"pet2/t12",
                  u"This pet cannot be revived.\r\n"
                  u"You can buy a new pet in the Cash Shop.")
            : WzResource::LoadMSString(
                  u"pet2/t3",
                  u"Cannot move because the magic duration has ended.\r\n"
                  u"Use the Water of Life to revive them.");
    NoticeUiSystem::Open();
    return;
  }
  pet_id_ = item_id;
  pet_slot_ = static_cast<int32_t>(slot);
  active_ = true;
  Refresh();
  SendToServer();
  // 宠物装备的加成从这一刻开始生效（maplegd CharacterStats.pet_out）。
  CharacterStatGameInstance::Update();
}

PetSaveData* PetGameInstance::ActivePet() {
  if (!active_ || pet_id_.empty() || pet_slot_ < 0) {
    return nullptr;
  }
  auto& cash = PackageGameInstance::data_[static_cast<int>(ItemEnum::kCash)];
  const size_t slot = static_cast<size_t>(pet_slot_);
  if (slot >= cash.size() || cash[slot]->id != pet_id_) {
    return nullptr;
  }
  auto& item = static_cast<GameCashItem&>(*cash[slot]);
  if (!item.pet.has_value()) {
    return nullptr;
  }
  return &item.pet.value();
}

void PetGameInstance::SetFullness(uint8_t fullness) {
  if (auto* state = ActivePet(); state != nullptr) {
    state->fullness = fullness;
  }
}

// 095 宠物食品（maplegd pets.gd Pets.is_food / ServerPets.food_fits）：
//   普通宠物食品是消耗栏 212xxxx（Item.wz/Consume/0212.img），
//   高级宠物食品是现金道具 5249000（Item.wz/Cash/0524.img），spec 里
//   没有宠物 id 列表，所以任何宠物都能吃。
// spec 里的数字子节点是"能吃的宠物 id"列表；一个都没列 ⇒ 任何宠物都能吃。
bool PetGameInstance::Feed(const std::u16string& food_id) {
  if (!active_ || data_.empty()) {
    return false;
  }
  auto id = food_id;
  if (id.size() < 8) {
    id.insert(0, 8 - id.size(), u'0');
  }
  // Pets.is_food：2120000..2129999（消耗栏）或 5249000（高级宠物食品）。
  const bool normal_food = id.starts_with(u"0212");
  const bool premium = id == u"05249000";
  if (!normal_food && !premium) {
    return false;
  }
  wz::Node* node = nullptr;
  for (const auto* dir : {u"Consume/", u"Cash/"}) {
    auto* image = WzResource::item_->find(std::u16string{dir} +
                                          id.substr(0, 4) + u".img");
    if (image == nullptr) {
      continue;
    }
    node = image->get_child(id);
    if (node != nullptr) {
      break;
    }
  }
  auto* spec = node == nullptr ? nullptr : node->get_child(u"spec");
  if (spec == nullptr || spec->get_children() == nullptr) {
    return false;
  }
  const auto pet_num = static_cast<uint32_t>(
      std::stoi(std::string{pet_id_.begin(), pet_id_.end()}));
  bool listed = false;
  bool fits = false;
  int32_t repleteness = 0;
  int32_t tameness = 0;
  for (auto&& [key, value] : *spec->get_children()) {
    if (key == u"incRepleteness") {
      repleteness = InfoInt(spec, u"incRepleteness");
      continue;
    }
    if (key == u"incTameness") {
      tameness = InfoInt(spec, u"incTameness");
      continue;
    }
    if (value.empty() || value[0] == nullptr ||
        value[0]->type != wz::Type::Int) {
      continue;
    }
    listed = true;
    if (static_cast<uint32_t>(
            static_cast<wz::Property<int32_t>*>(value[0])->get()) == pet_num) {
      fits = true;
    }
  }
  // food_fits：没列 id 的食物任何宠物都能吃。
  if (listed && !fits) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ = WzResource::LoadMSString(
        u"pet2/t4",
        u"Your pet cannot consume this food.\r\nPlease check again.");
    NoticeUiSystem::Open();
    return false;
  }
  auto* state = ActivePet();
  if (state == nullptr) {
    return false;
  }
  auto* pet = FindPet(0);

  // maplegd ServerPets._feed：食物照消耗；吃不下时播 fail 分支并掉 1 点亲密度。
  const bool full = state->fullness >= 100;
  const bool success = !full || premium;
  std::u16string act;
  std::u16string dialog;
  const bool has_reaction =
      pet != nullptr && LoadFoodReaction(*pet, !success, act, dialog);

  if (success) {
    state->fullness = static_cast<uint8_t>(std::min<int32_t>(
        100, static_cast<int32_t>(state->fullness) + repleteness));
  }

  const auto old_closeness = state->closeness;
  const uint8_t old_level = state->level;
  const int32_t delta = success ? tameness : -1;
  state->closeness = std::clamp<int32_t>(state->closeness + delta, 0, 30000);
  state->level = static_cast<uint8_t>(PetLevelByCloseness(state->closeness));
  // 095 CPet::OnValidateStat：亲密度变化时屏幕提示（String[394]）。
  const int gained =
      static_cast<int>(state->closeness) - static_cast<int>(old_closeness);
  if (gained > 0) {
    GainLogGameInstance::Add(u"", gained, GainEnum::kCloseness);
  }
  if (pet != nullptr) {
    pet->fullness = state->fullness;
    pet->closeness = state->closeness;
    pet->level = state->level;
    // 亲密度涨到升级线 —— 播升级特效 + 音效（maplegd Pets.Event.LEVEL_UP）。
    if (state->level > old_level) {
      PlayLevelUpEffect(*pet);
    }
    if (has_reaction && !act.empty() && LoadPetNode(pet_id_) != nullptr &&
        LoadPetNode(pet_id_)->get_child(act) != nullptr) {
      pet->action = act;
      pet->ani_index = 0;
      pet->ani_time = 0;
      pet->action_end = Window::dt_now_ + 2000;
      pet->next_idle = Window::dt_now_ + 4000;
    }
    if (has_reaction && !dialog.empty()) {
      MakeChatBalloon(*pet, dialog);
    }
  }
  SendActionToServer(act, dialog);
  SendToServer();
  // 吃到东西（或吃不下但食物已被吃掉）→ 调用方负责扣道具。
  return true;
}

// 095 CPet::DoAction 的冒泡部分：台词冒在宠物头顶（chatBalloon 样式取
// 模板 info/chatBalloon）。
void PetGameInstance::MakeChatBalloon(GamePet& pet,
                                      const std::u16string& dialog,
                                      uint64_t life) {
  auto idx_text = std::to_string(LoadPetChatBalloonIndex(pet.id));
  auto idx16 = std::u16string{idx_text.begin(), idx_text.end()};
  // maplegd pets.gd BALLOON_STYLE = "pet/%d"：宠物气泡是
  // ChatBalloon.img/pet/<n>，和角色的 ChatBalloon.img/<n> 是两套图。
  // 数据里没有这一档时退回角色气泡 0。
  auto balloon_path = u"pet/" + idx16;
  if (WzResource::ui_->find(u"ChatBalloon.img/" + balloon_path) == nullptr) {
    balloon_path = u"0";
  }
  GameChatballoon balloon;
  balloon.text = dialog;
  balloon.path = balloon_path;
  balloon.w = 120.0f;
  balloon.size = 14;
  balloon.destroy = Window::dt_now_ + life;
  pet.chatballoon = balloon;
}

void PetGameInstance::Say(GamePet& pet, const std::u16string& text,
                          uint64_t life) {
  if (text.empty()) {
    return;
  }
  MakeChatBalloon(pet, text, life);
}

void PetGameInstance::Refresh() {
  std::vector<GamePet> pets;
  if (!active_ || pet_id_.empty() || LoadPetNode(pet_id_) == nullptr) {
    if (!data_.empty()) {
      data_.clear();
    }
    return;
  }
  // 在场宠物认的是**它自己那一格**里还是不是那件宠物道具（单格交换时
  // pet_slot_ 由 OnCashSlotsSwapped 跟着换）。
  if (!ActivePetItemPresent()) {
    // 道具被丢掉/卖掉：先标记 inactive 再上报，确保广播的是 active=false。
    active_ = false;
    if (!data_.empty()) {
      data_.clear();
    }
    SendToServer();
    // 宠物装备的加成随宠物离场失效。
    CharacterStatGameInstance::Update();
    return;
  }

  const auto* state = ActivePet();
  static const PetSaveData kEmptyState{};
  if (state == nullptr) {
    state = &kEmptyState;
  }
  GamePet pet;
  pet.id = pet_id_;
  pet.name = state->name.empty() ? LoadPetName(pet_id_) : state->name;
  pet.level = state->level == 0 ? 1 : state->level;
  pet.fullness = state->fullness;
  pet.closeness = state->closeness;
  pet.skill =
      state->skill != 0 ? state->skill : LoadTemplateSkill(pet_id_);
  // 已经在场的宠物保留移动/动画状态，避免刷新时瞬移。
  if (auto it = std::ranges::find_if(
          data_, [&pet](const GamePet& p) { return p.id == pet.id; });
      it != data_.end()) {
    pet = *it;
    // 名字/等级/饱食度以存档状态为准（喂食、改名等会更新它）。
    pet.name = state->name.empty() ? LoadPetName(pet_id_) : state->name;
    pet.level = state->level == 0 ? 1 : state->level;
    pet.fullness = state->fullness;
    pet.closeness = state->closeness;
    pet.skill = state->skill;
    pet.index = 0;
  } else {
    auto& self = CharacterGameInstance::self_;
    pet.pos = self.pos;
    // 第一次进图/第一次召唤时默认站在主人身后，避免出生在人物脚下正好重叠；
    // 方向与 WarpToOwner / 商城预览台一致（朝右时宠物在左侧 34px）。
    pet.pos.x += self.flip == 1 ? -34.0f : 34.0f;
    pet.fh = CharacterLogicSystem::self_fh_;
    pet.page = self.page;
    pet.flip = self.flip == 1;
  }
  pets.push_back(std::move(pet));

  // 列表没变化时不重建，避免外部持有的 GamePet 引用失效。
  if (pets.size() == data_.size() &&
      std::ranges::equal(pets, data_, [](const GamePet& a, const GamePet& b) {
        return a.id == b.id;
      })) {
    // 仍然把饱食度同步回宠物状态（饱食度会随时间下降）。
    if (auto* p = FindPet(0); p != nullptr) {
      SetFullness(p->fullness);
    }
    return;
  }
  data_ = std::move(pets);
}

void PetGameInstance::OnInventoryChanged() {
  // 没有在场宠物时没东西要同步（Refresh 在这时也只是空跑）。
  if (!active_ && data_.empty()) {
    return;
  }
  Refresh();
}

namespace {

std::u16string TrimCommand(const std::u16string& s) {
  auto begin = s.begin();
  auto end = s.end();
  while (begin != end && (*begin == u' ' || *begin == u'\t')) {
    ++begin;
  }
  while (begin != end && (*(end - 1) == u' ' || *(end - 1) == u'\t')) {
    --end;
  }
  return {begin, end};
}

// 095 ParseCommand 只允许 ! , ~ 前缀；指令词汉化后中文输入法会自然带出全角
// 标点（「坐下！」「拉奇，坐下！」），命名牌道具说明里的示例也是全角逗号，
// 所以匹配前把首尾的 ASCII/全角标点一并剥掉。
bool IsCommandPunct(char16_t c) {
  switch (c) {
    case u'!':
    case u',':
    case u'~':
    case u'.':
    case u'?':
    case u'！':
    case u'，':
    case u'。':
    case u'、':
    case u'：':
    case u'；':
    case u'？':
      return true;
    default:
      return false;
  }
}

// 只剥**尾部**标点（"!坐下！" 里的感叹号）。前缀的 `!` 由 RunCommand 单独判，
// 这样 "!!坐下" 就不会因为把第二个 ! 也剥掉而命中。
std::u16string StripTrailingCommandPunct(std::u16string s) {
  s = TrimCommand(s);
  while (!s.empty() && IsCommandPunct(s.back())) {
    s.pop_back();
    s = TrimCommand(s);
  }
  return s;
}

std::u16string LowerCommand(std::u16string s) {
  for (auto& c : s) {
    if (c >= u'A' && c <= u'Z') {
      c = static_cast<char16_t>(c - u'A' + u'a');
    }
  }
  return s;
}

bool IsAllDigits(const std::u16string& s) {
  return !s.empty() && std::ranges::all_of(s, [](char16_t c) {
    return c >= u'0' && c <= u'9';
  });
}

int32_t ReadNodeInt(wz::Node* node) {
  if (node == nullptr || node->type != wz::Type::Int) {
    return 0;
  }
  return static_cast<wz::Property<int32_t>*>(node)->get();
}

std::u16string ReadNodeString(wz::Node* node) {
  if (node == nullptr || node->type != wz::Type::String) {
    return u"";
  }
  return static_cast<wz::Property<std::u16string>*>(node)->get();
}

// "sit" / "talk|chat|say" -> 拆成别名列表
std::vector<std::u16string> SplitAliases(const std::u16string& text) {
  std::vector<std::u16string> r;
  size_t start = 0;
  while (true) {
    auto pos = text.find(u'|', start);
    r.push_back(text.substr(start, pos == std::u16string::npos
                                      ? std::u16string::npos
                                      : pos - start));
    if (pos == std::u16string::npos) {
      break;
    }
    start = pos + 1;
  }
  return r;
}

// 一次性动作该保持多久（ms）：和 PetLogicSystem 的 EnterAction 同一套算法 ——
// 把动作下所有帧（键名是数字）的 delay 累加起来，缺 delay 的帧按 100ms；
// UOL 帧跟到实际画布上取 delay。
// 用在饥饿台词的 hungry 动作上（调用方还会夹到 [1500, 3000]）。
uint32_t PetActionCycleMs(wz::Node* action) {
  if (action == nullptr || action->get_children() == nullptr) {
    return 100;
  }
  uint32_t cycle = 0;
  for (const auto& [key, value] : *action->get_children()) {
    if (!IsAllDigits(key) || value.empty() || value[0] == nullptr) {
      continue;
    }
    wz::Node* frame = value[0];
    if (frame->type == wz::Type::UOL) {
      frame = static_cast<wz::Property<wz::WzUOL>*>(frame)->get_uol();
    }
    const int32_t delay = ReadNodeInt(
        frame == nullptr ? nullptr : frame->get_child(u"delay"));
    cycle += delay > 0 ? static_cast<uint32_t>(delay) : 100u;
  }
  return std::max<uint32_t>(cycle, 100);
}

}  // namespace

std::vector<std::u16string> PetGameInstance::LoadPetCommandLines(
    const std::u16string& pet_id) {
  // maplegd ItemToolTip.get_pet_command_lines：PetCommand.img/<id>/<command>
  // 的 "|" 别名表按最低 l0 归档；同档按字节序排序。这里缓存结果，避免
  // tooltip 每帧重查 WZ。
  static std::flat_map<std::u16string, std::vector<std::u16string>> cache;
  if (auto it = cache.find(pet_id); it != cache.end()) {
    return it->second;
  }
  std::vector<std::u16string> lines;
  auto* node = LoadPetNode(pet_id);
  auto* interact = node == nullptr ? nullptr : node->get_child(u"interact");
  const auto pet_key = LoadPetImageKey(pet_id);
  if (interact != nullptr && interact->get_children() != nullptr &&
      !pet_key.empty()) {
    // 直接用 PetCommand.img 的子节点查命令，避免对没有别名数据的宠物
    // （如 Jr. Reaper / Golden Pig）逐条调用 find 刷 "missing" 日志。
    auto* command_root = WzResource::LoadStringNode(u"PetCommand.img");
    auto* commands =
        command_root == nullptr ? nullptr : command_root->get_child(pet_key);
    std::flat_map<std::u16string, int> first_level;
    if (commands != nullptr) {
      for (const auto& [key, list] : *interact->get_children()) {
        if (!IsAllDigits(key) || list.empty() || list[0] == nullptr) {
          continue;
        }
        auto* entry = list[0];
        const auto command = ReadNodeString(entry->get_child(u"command"));
        if (command.empty()) {
          continue;
        }
        const auto aliases =
            ReadNodeString(commands->get_child(command));
        if (aliases.empty()) {
          continue;
        }
        const int l0 = ReadNodeInt(entry->get_child(u"l0"));
        for (const auto& alias : SplitAliases(aliases)) {
          if (alias.empty()) {
            continue;
          }
          if (auto it = first_level.find(alias); it == first_level.end()) {
            first_level.emplace(alias, l0);
          } else if (l0 < it->second) {
            it->second = l0;
          }
        }
      }
    }
    std::vector<int> levels;
    for (const auto& [word, level] : first_level) {
      (void)word;
      if (std::ranges::find(levels, level) == levels.end()) {
        levels.push_back(level);
      }
    }
    std::ranges::sort(levels);
    for (const int level : levels) {
      std::vector<std::u16string> words;
      for (const auto& [word, lv] : first_level) {
        if (lv == level) {
          words.push_back(word);
        }
      }
      std::ranges::sort(words);
      auto level_text = std::to_string(level);
      // 档位前缀/后缀与词分隔符都在 sdlMS.wz（petCommand/level*、petListSep），
      // 中文是「等级 1 以上：坐下、便便」，英文是「Lv. 1+: sit, poop」。
      std::u16string line =
          WzResource::LoadMSString(u"petCommand/levelPrefix", u"等级 ") +
          std::u16string(level_text.begin(), level_text.end()) +
          WzResource::LoadMSString(u"petCommand/levelSuffix", u" 以上：");
      const auto sep = WzResource::LoadMSString(u"petListSep", u"、");
      for (size_t i = 0; i < words.size(); ++i) {
        if (i != 0) {
          line += sep;
        }
        line += words[i];
      }
      lines.push_back(std::move(line));
    }
  }
  cache.emplace(pet_id, lines);
  return lines;
}

int32_t PetGameInstance::LoadPetChatBalloonIndex(const std::u16string& id) {
  auto* node = LoadPetNode(id);
  if (node == nullptr) {
    return 0;
  }
  auto* info = node->get_child(u"info");
  if (info == nullptr) {
    return 0;
  }
  return ReadNodeInt(info->get_child(u"chatBalloon"));
}

// "/pet <台词>"——宠物把台词复述一遍（本地气泡 + 广播给同图其他玩家）。
// 没有宠物在场时只吞掉聊天，不做别的。
//
// 注意：095 CPet::ChatCommand（0x6A4020）和 maplegd PetClient.run_command 都有
// 「宠物等级 >= 15（SPEAK_LEVEL）」这个门槛，**本工程按需求去掉了**
// —— 任何等级都能用 /pet。不要按参考实现把它"修"回去。
bool PetGameInstance::RunSpeakCommand(const std::u16string& raw) {
  auto text = TrimCommand(raw);
  if (text.size() < 5 || LowerCommand(text.substr(0, 5)) != u"/pet ") {
    return false;
  }
  if (!active_ || data_.empty()) {
    return true;
  }
  auto* pet = FindPet(0);
  if (pet == nullptr) {
    return true;
  }
  auto line = TrimCommand(text.substr(5));
  if (line.empty()) {
    return true;
  }
  MakeChatBalloon(*pet, line);
  SendActionToServer(u"", line);
  return true;
}

bool PetGameInstance::RunCommand(const std::u16string& raw) {
  if (!active_ || data_.empty() || pet_id_.empty()) {
    return false;
  }
  auto* pet = FindPet(0);
  if (pet == nullptr) {
    return false;
  }
  // 095 ParseCommand：正在播一次性动作时不响应命令。
  if (pet->action_end != 0) {
    return false;
  }
  auto* node = LoadPetNode(pet_id_);
  auto* interact = node == nullptr ? nullptr : node->get_child(u"interact");
  if (interact == nullptr || interact->get_children() == nullptr) {
    return false;
  }
  const auto pet_key = LoadPetImageKey(pet_id_);
  if (pet_key.empty()) {
    return false;
  }
  // 别名汉化成中文常用词（不行/说话/笑/可爱/起来…）后，「裸词即指令」会把
  // 正常的聊天吞掉，所以本工程收紧为：**只有单个 ! 开头才是指令**，其余一律发聊天。
  //   !坐下 / !坐下！                  → 指令
  //   坐下 / !!坐下 / 拉奇，坐下！      → 普通聊天
  // 参考实现（095/maplegd）是裸词即指令，且先喊宠物名也算，这里按需求改掉。
  auto body = TrimCommand(raw);
  if (body.empty() || body.front() != u'!') {
    return false;  // 没有 ! 前缀 → 当普通聊天发出去
  }
  body = TrimCommand(body.substr(1));
  // 连续两个 ! 也不算指令（"!!坐下" 当聊天）：前缀只认一个 !。
  if (body.empty() || body.front() == u'!') {
    return false;
  }
  auto text = StripTrailingCommandPunct(body);
  if (text.empty()) {
    return false;
  }
  auto ltext = LowerCommand(text);

  for (auto&& [key, list] : *interact->get_children()) {
    if (!IsAllDigits(key) || list.empty() || list[0] == nullptr) {
      continue;
    }
    auto* entry = list[0];
    // 等级区间外的条目跳过（095：GetLevel 不在 [l0,l1] 内不算命中）。
    if (pet->level < ReadNodeInt(entry->get_child(u"l0")) ||
        pet->level > ReadNodeInt(entry->get_child(u"l1"))) {
      continue;
    }
    auto command = ReadNodeString(entry->get_child(u"command"));
    if (command.empty()) {
      continue;
    }
    auto* aliases_node = WzResource::LoadStringNode(
        u"PetCommand.img/" + pet_key + u"/" + command);
    if (aliases_node == nullptr) {
      continue;
    }
    bool matched = false;
    for (const auto& alias : SplitAliases(ReadNodeString(aliases_node))) {
      if (LowerCommand(TrimCommand(alias)) == ltext) {
        matched = true;
        break;
      }
    }
    if (!matched) {
      continue;
    }

    // 095：prob 是成功概率，成功/失败播不同的动作和台词。
    const int32_t prob = ReadNodeInt(entry->get_child(u"prob"));
    const int32_t inc = ReadNodeInt(entry->get_child(u"inc"));
    std::uniform_int_distribution<int> roll(0, 99);
    const bool success = roll(RandomGameInstance::gen_) < prob;
    auto* branch = entry->get_child(success ? u"success" : u"fail");
    auto* lines = branch == nullptr ? nullptr : branch->get_child(u"0");
    if (lines != nullptr && lines->get_children() != nullptr) {
      std::u16string act;
      std::vector<std::u16string> dialog_keys;
      for (auto&& [lk, lv] : *lines->get_children()) {
        if (lv.empty() || lv[0] == nullptr) {
          continue;
        }
        if (lk == u"act") {
          act = ReadNodeString(lv[0]);
        } else if (IsAllDigits(lk)) {
          // 子节点是台词键（如 c1_f1），文本在 String.wz/PetDialog.img 下。
          auto key_text = ReadNodeString(lv[0]);
          if (!key_text.empty()) {
            dialog_keys.push_back(std::move(key_text));
          }
        }
      }
      // 随机挑一句 PetDialog 台词。
      std::u16string dialog;
      if (!dialog_keys.empty()) {
        std::uniform_int_distribution<size_t> pick(0, dialog_keys.size() - 1);
        auto* dialog_node = WzResource::LoadStringNode(
            u"PetDialog.img/" + pet_key + u"/" +
            dialog_keys[pick(RandomGameInstance::gen_)]);
        dialog = ReadNodeString(dialog_node);
      }
      if (!act.empty() && LoadPetNode(pet_id_)->get_child(act) != nullptr) {
        pet->action = act;
        pet->ani_index = 0;
        pet->ani_time = 0;
        pet->action_end = Window::dt_now_ + 1500;
        pet->next_idle = Window::dt_now_ + 4000;
      }
      if (!dialog.empty()) {
        MakeChatBalloon(*pet, dialog);
      }
      if (!act.empty() || !dialog.empty()) {
        SendActionToServer(act, dialog);
      }
      // 成功时按 inc 增加亲密度（095 OnValidateStat：变化时屏幕提示）；
      // 上限 30000，等级随亲密度成长。
      if (success && inc > 0) {
        if (auto* state = ActivePet(); state != nullptr) {
          const auto old_closeness = state->closeness;
          const uint8_t old_level = state->level;
          state->closeness = std::min<int32_t>(30000, state->closeness + inc);
          state->level =
              static_cast<uint8_t>(PetLevelByCloseness(state->closeness));
          const int gained =
              static_cast<int>(state->closeness) -
              static_cast<int>(old_closeness);
          if (gained > 0) {
            GainLogGameInstance::Add(u"", gained, GainEnum::kCloseness);
          }
          if (auto* self_pet = FindPet(0); self_pet != nullptr) {
            self_pet->closeness = state->closeness;
            self_pet->level = state->level;
            // 亲密度涨到升级线 —— 播升级特效 + 音效（maplegd Pets.Event.LEVEL_UP）。
            if (state->level > old_level) {
              PlayLevelUpEffect(*self_pet);
            }
          }
        }
      }
    }
    // 命令成功会改亲密度/等级：和其他宠物状态变更一样上报服务器，
    // 让其他玩家的角色信息面板看到同步后的宠物数据。
    SendToServer();
    return true;
  }
  return false;
}

// 095 RegisterPet 的 m_aFoodReaction：food/<i> 按宠物等级 [l0,l1] 匹配，
// 每条带 success/fail 分支（分支下标 0 的节点里有 act + 台词键列表，
// 台词经 String.wz/PetDialog.img/<宠物 id>/<键> 解析）。
bool PetGameInstance::LoadFoodReaction(const GamePet& pet, bool full,
                                        std::u16string& act,
                                        std::u16string& dialog) {
  act.clear();
  dialog.clear();
  auto* pet_node = LoadPetNode(pet.id);
  auto* food = pet_node == nullptr ? nullptr : pet_node->get_child(u"food");
  if (food == nullptr || food->get_children() == nullptr) {
    return false;
  }
  wz::Node* entry = nullptr;
  for (auto&& [key, value] : *food->get_children()) {
    if (value.empty() || value[0] == nullptr) {
      continue;
    }
    auto* l0 = value[0]->get_child(u"l0");
    auto* l1 = value[0]->get_child(u"l1");
    if (l0 == nullptr || l1 == nullptr || l0->type != wz::Type::Int ||
        l1->type != wz::Type::Int) {
      continue;
    }
    const int lo = static_cast<wz::Property<int32_t>*>(l0)->get();
    const int hi = static_cast<wz::Property<int32_t>*>(l1)->get();
    if (pet.level >= lo && pet.level <= hi) {
      entry = value[0];
      break;
    }
  }
  if (entry == nullptr) {
    return false;
  }
  auto* branch = entry->get_child(full ? u"fail" : u"success");
  auto* action = branch == nullptr ? nullptr : branch->get_child(u"0");
  if (action == nullptr || action->get_children() == nullptr) {
    return false;
  }
  std::vector<std::u16string> dialog_keys;
  for (auto&& [key, value] : *action->get_children()) {
    if (value.empty() || value[0] == nullptr) {
      continue;
    }
    if (key == u"act") {
      act = ReadNodeString(value[0]);
    } else if (IsAllDigits(key)) {
      auto dialog_key = ReadNodeString(value[0]);
      if (!dialog_key.empty()) {
        dialog_keys.push_back(std::move(dialog_key));
      }
    }
  }
  if (!dialog_keys.empty()) {
    std::uniform_int_distribution<size_t> pick(0, dialog_keys.size() - 1);
    auto pet_key = LoadPetImageKey(pet.id);
    dialog = ReadNodeString(WzResource::LoadStringNode(
        u"PetDialog.img/" + pet_key + u"/" +
        dialog_keys[pick(RandomGameInstance::gen_)]));
  }
  return !act.empty() || !dialog.empty();
}

// 095 CPet::AutoSpeakingByEvent：事件台词（asAutoSpeaking_21 的 6 个标签）。
// 事件号：0=golevelup(升级) 1=goprelevelup(EXP≥90%催升级) 2=gorest(久玩提醒)
//         3=noHPAlert(自动喝HP药) 4=noNOHPpotion(没HP药) 5=noNOMPpotion(没MP药)
// 095 还需宠物道具 usPetSkill 位 0x100（说话升级卡），本服无宠物技能位，
// 直接允许；数据包没有该事件键时静默（095 客户端同样不显示）。
void PetGameInstance::AutoSpeakEvent(int event) {
  static const char16_t* const kLabels[] = {
      u"golevelup",  u"goprelevelup", u"gorest",
      u"noHPAlert", u"noNOHPpotion", u"noNOMPpotion",
  };
  if (event < 0 || event >= 6 || !active_ || data_.empty() ||
      pet_id_.empty()) {
    return;
  }
  auto* pet = FindPet(0);
  if (pet == nullptr || pet->action_end != 0) {
    // 095：正在播一次性动作时不插嘴。
    return;
  }
  auto key = LoadPetImageKey(pet_id_);
  if (key.empty()) {
    return;
  }
  auto dialog = ReadNodeString(WzResource::LoadStringNode(
      u"PetDialog.img/" + key + u"/" + kLabels[event]));
  if (dialog.empty()) {
    return;
  }
  MakeChatBalloon(*pet, dialog);
  SendActionToServer(u"", dialog);
}

// 饥饿提醒：饱食度低于阈值时由 PetLogicSystem 每 60 秒调一次——冒一句台词
// 提示主人喂食，并广播给同图其他玩家（SendActionToServer 走服务端中转，
// 对面 HandleServerPetAction 的空 action 分支只出气泡、不改动作）。
//
// 本数据集 PetDialog.img 里没有饥饿台词键（实测 36 只宠物只有 c*_s*/c*_f*、
// f*_s/f*_f、s1..s4，以及 5000028 的 autoSpeaking/e_*），所以文案走
// sdlMS.wz 的 pet2/t10，按当前语言取。
// 返回 true 表示这一轮真的说出来了（调用方据此重排下一次 60 秒）。
bool PetGameInstance::AutoSpeakHungry() {
  if (!active_ || data_.empty() || pet_id_.empty()) {
    return false;
  }
  auto* pet = FindPet(0);
  if (pet == nullptr) {
    return false;
  }
  // 饱食度门槛就在这儿判：<= kHungrySpeakFullness（30）才出声
  // （maplegd PetView.HUNGRY_FULLNESS 用的是 <= 30）。
  // DecayHungerOnce 每 60 秒掉 info/hungry，掉到 5 就回家，
  // 没喂食的话这段提醒会一路说到回家前。
  if (pet->fullness > kHungrySpeakFullness) {
    return false;
  }
  if (pet->action_end != 0) {
    // 095：正在播一次性动作时不插嘴（和 AutoSpeakEvent 一致）。
    return false;
  }
  // 表情动作 hungry（实测 36 只宠物全都有这个动作）。
  std::u16string act;
  uint32_t act_ms = 0;
  if (auto* node = LoadPetNode(pet_id_); node != nullptr) {
    if (auto* action = node->get_child(u"hungry"); action != nullptr) {
      // 保持时长 = 动作自己的帧延迟和，但夹到 [1500, 3000]：
      // 实测 hungry 有 8 只宠物只有 1 帧、没写 delay（算出来 100ms，一闪而过
      // 根本看不见），最长的到 8400ms；下限保证看得见，上限别让宠物僵太久
      //（action_end 期间命令/AutoSpeak 都不响应）。
      act = u"hungry";
      act_ms = std::clamp(PetActionCycleMs(action), 1500u, 3000u);
    }
  }
  const auto dialog = WzResource::LoadMSString(
      u"pet2/t10", u"肚子饿了……能给我点吃的吗？");
  if (dialog.empty()) {
    return false;
  }
  if (!act.empty()) {
    // 和 RunCommand / 喂食反应同一套：换了动作就把帧索引和时间归零，
    // action_end 按住这段时长，到点由 RunStateMachine 恢复 stand0/stand1。
    pet->action = act;
    pet->ani_index = 0;
    pet->ani_time = 0;
    pet->action_end = Window::dt_now_ + act_ms;
    pet->next_idle = Window::dt_now_ + 4000;
  }
  MakeChatBalloon(*pet, dialog);
  // 带上动作广播：对面 HandleServerPetAction 的 action 非空分支会一起播 cry。
  SendActionToServer(act, dialog);
  return true;
}

// 095 CPet::AutoSpeakingByRandom：随机台词（PetDialog/<id>/autoSpekaing，
// 键名拼写沿用 095 原始数据）。本数据包没有时静默。
void PetGameInstance::AutoSpeakRandom() {
  if (!active_ || data_.empty() || pet_id_.empty()) {
    return;
  }
  auto* pet = FindPet(0);
  if (pet == nullptr) {
    return;
  }
  auto key = LoadPetImageKey(pet_id_);
  if (key.empty()) {
    return;
  }
  auto* node =
      WzResource::LoadStringNode(u"PetDialog.img/" + key + u"/autoSpekaing");
  if (node == nullptr || node->get_children() == nullptr) {
    return;
  }
  std::vector<std::u16string> lines;
  for (auto&& [k, value] : *node->get_children()) {
    if (value.empty() || value[0] == nullptr) {
      continue;
    }
    auto line = ReadNodeString(value[0]);
    if (!line.empty()) {
      lines.push_back(std::move(line));
    }
  }
  if (lines.empty()) {
    return;
  }
  std::uniform_int_distribution<size_t> pick(0, lines.size() - 1);
  const auto& dialog = lines[pick(RandomGameInstance::gen_)];
  MakeChatBalloon(*pet, dialog);
  SendActionToServer(u"", dialog);
}

// 1~12 字、最多 1 个空格。maplegd 的 TextFilter 只收 ASCII，本客户端按玩家
// 要求允许中文，因此只排除控制字符。
bool PetGameInstance::IsValidPetName(const std::u16string& name) {
  if (name.empty() || name.size() > 12) {
    return false;
  }
  int spaces = 0;
  for (char16_t c : name) {
    if (c == u' ') {
      ++spaces;
      continue;
    }
    // 控制字符不可输入；其余（含中文）可用。
    if (c < 0x20) {
      return false;
    }
  }
  return spaces <= 1;
}

// 095 CPet::OnNameChanged：改当前激活宠物的名字（存档 + 广播给同图玩家）。
bool PetGameInstance::RenameActive(const std::u16string& name) {
  auto trimmed_begin = name.begin();
  auto trimmed_end = name.end();
  while (trimmed_begin != trimmed_end &&
         (*trimmed_begin == u' ' || *trimmed_begin == u'\t')) {
    ++trimmed_begin;
  }
  while (trimmed_begin != trimmed_end &&
         (*(trimmed_end - 1) == u' ' || *(trimmed_end - 1) == u'\t')) {
    --trimmed_end;
  }
  const std::u16string trimmed{trimmed_begin, trimmed_end};
  if (!active_ || pet_id_.empty() || !IsValidPetName(trimmed)) {
    return false;
  }
  auto* state = ActivePet();
  if (state == nullptr) {
    return false;
  }
  state->name = trimmed;
  if (auto* pet = FindPet(0); pet != nullptr) {
    pet->name = trimmed;
  }
  SendToServer();
  return true;
}

// maplegd pets.gd：5170000 命名牌 → 弹出输入框改名当前激活宠物。
void PetGameInstance::UseNameTag(std::polymorphic<GameItem>& itm) {
  if (!active_ || pet_id_.empty()) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ = WzResource::LoadMSString(
        u"pet2/t5", u"You do not have a pet that can use this skill.");
    NoticeUiSystem::Open();
    return;
  }
  PetNameDlgUiSystem::Open(itm->id);
}

// 5180000 生命之水（maplegd water_of_life_script.gd，NPC 317 Mar the Fairy）：
//   · 候选 = **现金栏格子**里带宠物记录（maplegd entry.size() > 2）、有寿命
//     （expire != 0；**永久宠物不列**）且模板 noRevive == 0（5000011 枫叶蜗牛
//     不能复活）的宠物，**按格子顺序**列出（maplegd dolls.sort()）。不看死活
//     —— 活着的宠物也能用，到期日往后推；同一道具 id 有两件时是两只独立宠物
//     （靠序号区分），都各列一次；
//   · 玩家从菜单里挑一只（NPC 317 对话页 #L 列表）。**一只也弹**：maplegd 的
//     ask_menu 无条件先问「要让哪只宠物喝下生命之水？」；
//   · 选完才读生命之水自己的 info/life（30 天）× 86400000，并在动手前再确认
//     一次那瓶水还在现金栏里（maplegd :40-42 的 water 检查，不在就静默返回）；
//   · expire = max(expire, now) + 水天数；水消耗掉；没有候选时不消耗。
void PetGameInstance::UseLifeWater(std::polymorphic<GameItem>& itm) {
  auto notice = [](const std::u16string& text) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ = text;
    NoticeUiSystem::Open();
  };
  struct Candidate {
    uint32_t slot;  // 现金栏格子号（maplegd 的 dolls 就是一堆格子号）
    std::u16string name;
  };
  std::vector<Candidate> cands;
  // maplegd water_of_life_script.gd:18-30：扫现金页的格子，带宠物状态
  // （entry.size() > 2）、有寿命、模板 noRevive == 0 的宠物按格子顺序列出。
  const auto& cash =
      PackageGameInstance::data_[static_cast<int>(ItemEnum::kCash)];
  for (size_t i = 0; i < cash.size(); ++i) {
    const auto& id16 = cash[i]->id;
    if (id16.empty() || !IsPetItem(id16)) {
      continue;
    }
    const auto* state = LoadPetSlotRecord(i);
    if (state == nullptr || state->expire == 0) {
      continue;  // 还没建档 / 永久宠物
    }
    if (LoadPetNoRevive(id16)) {
      continue;  // 095 CItemInfo::IsNoRevive
    }
    auto name = state->name.empty() ? LoadPetName(id16) : state->name;
    if (name.empty()) {
      name = id16;
    }
    cands.push_back({static_cast<uint32_t>(i), std::move(name)});
  }
  if (cands.empty()) {
    notice(WzResource::LoadMSString(
        u"pet2/t13", u"You do not have a pet that can use the Water of Life."));
    return;
  }
  const std::u16string water_id = itm->id;
  if (LoadLifeWaterDays(water_id) <= 0) {
    notice(WzResource::LoadMSString(
        u"pet2/t13", u"You do not have a pet that can use the Water of Life."));
    return;
  }
  auto apply = [water_id](const Candidate& c) {
    auto& cash_now =
        PackageGameInstance::data_[static_cast<int>(ItemEnum::kCash)];
    if (c.slot >= cash_now.size()) {
      return;
    }
    auto& item = static_cast<GameCashItem&>(*cash_now[c.slot]);
    if (!item.pet.has_value() || !IsPetItem(item.id)) {
      return;  // 这一格已经不是那只宠物了
    }
    // maplegd :40-48：动手前再确认那瓶水还在现金栏里（玩家可能已经把那格卖掉/
    // 丢掉），水量也是这一步才读它自己的 info/life。不在就什么都不做。
    if (!std::ranges::any_of(cash_now, [&water_id](const auto& slot_item) {
          return slot_item->id == water_id;
        })) {
      return;
    }
    const uint64_t water_ms =
        static_cast<uint64_t>(LoadLifeWaterDays(water_id)) * 86400000;
    // 活着的往后推、娃娃从"现在"重新算（maplegd：maxi(expire, now) + days）。
    const uint64_t now = Window::dt_time_;
    auto& pet_state = item.pet.value();
    pet_state.expire = std::max<uint64_t>(pet_state.expire, now) + water_ms;
    ItemGameInstance::DecItemById(water_id);
    SendToServer();
    // maplegd water_of_life_script.gd:56「Your pet is full of life again!」
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ =
        WzResource::LoadMSString(u"pet2/t14", u"Your pet is full of life again!");
    NoticeUiSystem::Open();
  };
  // 一只也弹选择页（NPC 317 的头像，同 maplegd 的 Mar the Fairy 脚本）。
  std::u16string text = WzResource::LoadMSString(
      u"pet2/t11", u"Which pet would you like to pour the Water of Life on?");
  for (size_t i = 0; i < cands.size(); ++i) {
    auto idx = std::to_string(i);
    text += u"\n#L" + std::u16string(idx.begin(), idx.end()) + u"#" +
            cands[i].name + u"#l";
  }
  NpcDlgUiSystem::Close();
  NpcDlgUiSystem::npc_id_ = u"0000317";
  NpcDlgUiSystem::type_ = NpcDlgUiSystem::NpcDlgEnum::kSelect;
  NpcDlgUiSystem::index_ = 0;
  NpcDlgUiSystem::max_index_ = 0;
  NpcDlgUiSystem::select_ = 0;
  NpcDlgUiSystem::max_select_ = static_cast<int8_t>(cands.size() - 1);
  NpcDlgUiSystem::buttons_ = NpcDlgUiSystem::NpcDlgButton::kDefault;
  NpcDlgUiSystem::on_ok_ = nullptr;
  NpcDlgUiSystem::on_yes_ = nullptr;
  NpcDlgUiSystem::on_no_ = nullptr;
  NpcDlgUiSystem::time_ = Window::dt_now_;
  NpcDlgUiSystem::text_ = text;
  NpcDlgUiSystem::cb_ = [cands, apply] {
    const int sel = static_cast<int>(NpcDlgUiSystem::LoadSelect());
    if (sel < 0 || sel >= static_cast<int>(cands.size())) {
      NpcDlgUiSystem::Close();
      return;
    }
    NpcDlgUiSystem::Close();
    apply(cands[static_cast<size_t>(sel)]);
  };
  NpcDlgUiSystem::Open();
}

// maplegd Pets.get_skill_candidates：现金页里能接受技能 [param flag] 的宠物。
// 必须已经有宠物状态（maplegd 的 entry.size() > 2；宠物进背包时就建档了，
// 见 MakePetState / 商城 AddPurchasedItem），不是娃娃、模板没有 noScroll、
// CanTakeSkill 通过就算。只读。
std::vector<PetGameInstance::PetSkillCandidate>
PetGameInstance::LoadPetSkillCandidates(uint32_t flag) {
  std::vector<PetSkillCandidate> cands;
  if (flag == 0) {
    return cands;
  }
  // maplegd Pets.get_skill_candidates：扫现金页的宠物格子，按格子顺序列出能
  // 接受该技能的宠物。同一道具 id 有两件时是两只独立宠物，各自的宠物状态里
  // 有各自的流水号（候选带流水号，maplegd _add_skill 靠它认那一只）。
  auto& cash = PackageGameInstance::data_[static_cast<size_t>(ItemEnum::kCash)];
  for (size_t i = 0; i < cash.size(); ++i) {
    auto& item = cash[i];
    if (item->id.empty() || !IsPetItem(item->id)) {
      continue;
    }
    const auto* state = LoadPetSlotRecord(i);
    if (state == nullptr) {
      continue;  // 还没建档（同 maplegd entry.size() <= 2）
    }
    if (!CanTakeSkill(item->id, *state, flag)) {
      continue;
    }
    PetSkillCandidate c;
    c.item_id = item->id;
    c.serial = state->serial;
    c.kind_id = LoadPetImageKey(item->id);
    c.name = !state->name.empty() ? state->name : LoadPetName(item->id);
    if (c.name.empty()) {
      c.name = item->id;
    }
    c.level = state->level != 0 ? state->level : 1;
    c.closeness = state->closeness;
    cands.push_back(std::move(c));
  }
  return cands;
}

// 选宠框确认后：把技能道具用在选中的宠物上（maplegd pet_client._use_skill_item
// 的 answered 回调 → Pets.Action.SKILL）。在场的就是它时同步活体宠物。
// 照 maplegd _add_skill：用手选宠框回传的**流水号**在现金页里找到那一只。
bool PetGameInstance::ApplyPetSkillItem(const std::u16string& pet_item_id,
                                        uint32_t pet_serial,
                                        const std::u16string& skill_item_id) {
  auto notice = [](const std::u16string& text) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ = text;
    NoticeUiSystem::Open();
  };
  const uint32_t flag = LoadSkillItemFlag(skill_item_id);
  if (flag == 0) {
    return false;
  }
  auto* state = LoadPetRecordBySerial(pet_serial);
  if (state == nullptr) {
    notice(WzResource::LoadMSString(
        u"pet2/t8", u"You do not have a pet that can use this skill."));
    return false;
  }
  if (!CanTakeSkill(pet_item_id, *state, flag)) {
    notice(WzResource::LoadMSString(
        u"pet2/t8", u"You do not have a pet that can use this skill."));
    return false;
  }
  state->skill |= flag;
  // 在场的就是它时同步活体宠物。
  if (active_ && pet_id_ == pet_item_id && ActivePet() == state) {
    if (auto* pet = FindPet(0); pet != nullptr) {
      pet->skill = state->skill;
    }
  }
  ItemGameInstance::DecItemById(skill_item_id);
  auto name = state->name.empty() ? LoadPetName(pet_item_id) : state->name;
  notice(name + WzResource::LoadMSString(u"pet2/t9", u"'s skill has been added."));
  SendToServer();
  return true;
}

// maplegd pets.gd Pets.get_skill_flag + can_take_skill：0519000x 宠物技能道具
// 把 info 里的能力键加成到宠物技能位上（Item.wz/Cash/0519.img）。
//   05190000 consumeHP  → 0x20 Auto HP Potion   05190001 consumeMP → 0x40
//   05190002 dropSweep  → 0x4  Auto Move        05190003 longRange → 0x2
// Auto Move 需要先有 Item Pouch（0x1），Expanded Auto Move 需要先有 Auto Move。
// maplegd pet_client.gd:207-228：候选（不止"在场的那只"）先弹选宠框，
// **只有一只也弹**，玩家 Ok 之后才真的用。
void PetGameInstance::UsePetSkillItem(std::polymorphic<GameItem>& itm) {
  const uint32_t flag = LoadSkillItemFlag(itm->id);
  if (flag == 0) {
    // 不是宠物技能道具（info 里没有 pickupItem/longRange/dropSweep/consumeHP/
    // consumeMP 这 5 个键之一）。0519 目前只有 4 件、都能命中，这里是防御性
    // 分支：别当成「没有可用宠物」去提示。
    return;
  }
  auto cands = LoadPetSkillCandidates(flag);
  if (cands.empty()) {
    NoticeNoPet();
    return;
  }
  const std::u16string skill_item_id = itm->id;
  if (!PetPickDlgUiSystem::Open(
          skill_item_id, std::move(cands),
          [skill_item_id](const std::u16string& pet_item_id,
                          uint32_t pet_serial) {
            if (pet_item_id.empty()) {
              return;  // Cancel / ESC
            }
            ApplyPetSkillItem(pet_item_id, pet_serial, skill_item_id);
          })) {
    // 框没能打开（已经开着一个 / 当前场景没有渲染表）：不要静默失败 —— 道具
    // 还在玩家手上，给一句和「没有可用宠物」同款的提示。
    NoticeNoPet();
  }
}

}  // namespace sdlms
