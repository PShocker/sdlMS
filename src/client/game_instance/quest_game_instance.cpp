#include "src/client/game_instance/quest_game_instance.h"
#include "src/client/game_instance/quest_check_instance.h"
#include "src/client/game_instance/quest_recurring_instance.h"

#include "src/client/game/game_quest.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/popup_tip_game_instance.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system/ui/npc_dlg_ui_system.h"
#include "src/client/system/ui/quest_alarm_ui_system.h"
#include "src/client/system/ui/quest_progress_notice_ui_system.h"
#include "src/client/system/ui/quest_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/common/script/script.h"
#include "src/common/wz/wz_resource.h"

#include <wz/Property.h>

#include <algorithm>
#include <cstdint>
#include <flat_map>
#include <flat_set>
#include <format>
#include <optional>
#include <string>

namespace sdlms {

namespace {

// wzlib 的三参构造在 -Werror=reorder 下会报警，这里改用 set() 构造属性。
template <typename T>
wz::Property<T>* MakeProp(wz::Type type, T value) {
  auto* prop = new wz::Property<T>(type, nullptr);
  prop->set(std::move(value));
  return prop;
}

// 本数据包没有一转任务数据：在 QuestData 里补一份虚拟任务，
// 让一转教官出现在 QuestInfo 面板（含 NPC 头像与任务说明），
// 仅对初心者（job=0）且等级达标时可见。
void EnsureJobIntroQuests() {
  static bool done = false;
  if (done) {
    return;
  }
  done = true;

  auto* data = WzResource::LoadQuestNode(u"QuestData");
  if (data == nullptr) {
    return;
  }

  // 文案读 sdlMS.wz（quest2/*）。
  struct JobQuest {
    const char16_t* id;
    std::u16string name;
    std::u16string desc;
    int category;
    int level;
    int npc;
  };
  const JobQuest quests[] = {
      {u"job100", WzResource::LoadMSString(u"quest2/t0", u"Warrior's Path"),
       WzResource::LoadMSString(u"quest2/t1",
                                u"Dances with Balrog in Perion can grant you "
                                u"the power of a Warrior."),
       100, 10, 511},
      {u"job200", WzResource::LoadMSString(u"quest2/t2", u"Magician's Path"),
       WzResource::LoadMSString(
           u"quest2/t3",
           u"Grendel in Ellinia can grant you the power of a Magician."),
       101, 10, 313},
      {u"job300", WzResource::LoadMSString(u"quest2/t4", u"Bowman's Path"),
       WzResource::LoadMSString(
           u"quest2/t5",
           u"Athena Pierce in Henesys can grant you the power of a Bowman."),
       102, 10, 221},
      {u"job400", WzResource::LoadMSString(u"quest2/t6", u"Thief's Path"),
       WzResource::LoadMSString(u"quest2/t7",
                                u"The Dark Lord in Kerning City can grant you "
                                u"the power of a Thief."),
       103, 10, 411},
  };

  for (const auto& quest : quests) {
    if (data->find(quest.id) != nullptr) {
      continue;
    }
    auto* node = new wz::Node(wz::Type::SubProperty, nullptr);

    auto* info = new wz::Node(wz::Type::SubProperty, nullptr);
    info->appendChild(u"name", MakeProp<std::u16string>(wz::Type::String,
                                                       quest.name));
    info->appendChild(u"area",
                      MakeProp<int32_t>(wz::Type::Int, quest.category));
    info->appendChild(u"0", MakeProp<std::u16string>(wz::Type::String,
                                                    quest.desc));
    node->appendChild(u"QuestInfo", info);

    auto* check = new wz::Node(wz::Type::SubProperty, nullptr);
    auto* check0 = new wz::Node(wz::Type::SubProperty, nullptr);
    check0->appendChild(u"lvmin",
                        MakeProp<int32_t>(wz::Type::Int, quest.level));
    check0->appendChild(u"npc", MakeProp<int32_t>(wz::Type::Int, quest.npc));
    auto* job = new wz::Node(wz::Type::SubProperty, nullptr);
    job->appendChild(u"0", MakeProp<int32_t>(wz::Type::Int, 0));
    check0->appendChild(u"job", job);
    check->appendChild(u"0", check0);
    node->appendChild(u"Check", check);
    node->appendChild(u"Act", new wz::Node(wz::Type::SubProperty, nullptr));

    data->appendChild(quest.id, node);
  }
}

}  // namespace

std::vector<GameQuest> QuestGameInstance::LoadNpc(const std::u16string& id) {
  EnsureJobIntroQuests();
  std::vector<GameQuest> q;
  auto node = WzResource::LoadQuestNode(u"QuestData");
  for (auto [k, v] : *node) {
    auto npc = node->find(k + u"/Check/0/npc");
    if (npc != nullptr) {
      auto npc_i = static_cast<wz::Property<int>*>(npc)->get();
      auto tmp = std::format("{:07d}", npc_i);
      std::u16string npc_id{tmp.begin(), tmp.end()};
      if (npc_id == id) {
        GameQuest quest{
            .quest_id = k,
        };
        q.push_back(quest);
      }
    }
  }
  return q;
}

std::vector<GameQuest> QuestGameInstance::LoadNpcQuest(
    const std::u16string& id) {
  static std::flat_map<std::u16string, std::vector<GameQuest>> cache;
  if (!cache.contains(id)) {
    cache[id] = LoadNpc(id);
  }
  return cache.at(id);
}

std::optional<GameQuest> QuestGameInstance::LoadAvaliableQuest(
    const std::u16string& id) {
  // 095 CQuestMan::CheckStartDemand：等级/职业/前置任务/技能/道具/人气/
  // 时间窗/循环任务池/Citizenship 等维度统一交给 QuestCheckInstance 判定。
  if (QuestCheckInstance::CheckStart(id, QuestCheckInstance::kAnyNpc) !=
      QuestCheckInstance::kStartOk) {
    return std::nullopt;
  }
  GameQuest quest;
  quest.quest_id = id;
  if (decline_quests_.contains(id)) {
    quest.index = decline_quests_[id].index;
  }
  return quest;
}

std::vector<GameQuest> QuestGameInstance::LoadAvaliableQuest() {
  EnsureJobIntroQuests();
  // 换图/开任务窗时同样刷新一次池（参考项目在进图时刷新）。
  QuestRecurringInstance::Refresh();
  static auto node = WzResource::LoadQuestNode(u"QuestData");
  std::vector<GameQuest> q;
  for (auto k : *node->get_children() | std::views::keys) {
    auto qs = LoadAvaliableQuest(k);
    if (qs.has_value()) {
      q.push_back(qs.value());
    }
  }
  return q;
}

int QuestGameInstance::LoadQuestArea(const std::u16string& id) {
  auto node = LoadQuestNode(id);
  auto ar = node->find(u"QuestInfo/area");
  auto area = static_cast<wz::Property<int>*>(ar)->get();
  return area;
}

std::flat_map<int8_t, std::vector<GameQuest>>
QuestGameInstance::LoadUiAvaliableQuest() {
  std::flat_map<int8_t, std::vector<GameQuest>> r;
  auto quests = LoadAvaliableQuest();
  std::vector<GameQuest> q;
  for (auto& quest : quests) {
    auto area = LoadQuestArea(quest.quest_id);
    r[area].push_back(quest);
  }
  return r;
}

std::vector<GameQuest> QuestGameInstance::LoadProgressQuest() {
  return progress_quests_ | std::views::values | std::ranges::to<std::vector>();
}

std::flat_map<int8_t, std::vector<GameQuest>>
QuestGameInstance::LoadUiProgressQuest() {
  std::flat_map<int8_t, std::vector<GameQuest>> r;
  auto quests = LoadProgressQuest();
  std::vector<GameQuest> q;
  for (auto& quest : quests) {
    auto area = LoadQuestArea(quest.quest_id);
    r[area].push_back(quest);
  }
  return r;
}

std::vector<GameQuest> QuestGameInstance::LoadCompleteQuest() {
  return complete_quests_ | std::views::values | std::ranges::to<std::vector>();
}

std::flat_map<int8_t, std::vector<GameQuest>>
QuestGameInstance::LoadUiCompleteQuest() {
  std::flat_map<int8_t, std::vector<GameQuest>> r;
  auto quests = LoadCompleteQuest();
  std::vector<GameQuest> q;
  for (auto& quest : quests) {
    auto area = LoadQuestArea(quest.quest_id);
    r[area].push_back(quest);
  }
  return r;
}

int QuestGameInstance::LoadQuestIndex(const std::u16string& id) {
  auto node = WzResource::LoadQuestNode(u"QuestData/" + id + u"/Act");
  return node->children_count() - 1;
}

int QuestGameInstance::LoadQuestProgress(const std::u16string& id) {
  if (progress_quests_.contains(id)) {
    return progress_quests_[id].index;
  }
  return 0;
}

std::u16string QuestGameInstance::LoadAreaName(int area) {
  const auto area_id = std::format("{}", area);
  const std::u16string key =
      u"questui/area/" + std::u16string(area_id.begin(), area_id.end());
  const std::u16string localized = WzResource::LoadMSString(key, u"");
  if (!localized.empty()) {
    return localized;
  }

  static std::flat_map<int, std::u16string> cache;
  if (!cache.contains(area)) {
    auto node = WzResource::LoadQuestNode(u"QuestCategory.img");
    for (int i = 0;; i++) {
      auto n = node->find(std::to_string(i));
      if (n == nullptr) {
        break;
      }
      auto category =
          static_cast<wz::Property<int>*>(n->get_child(u"category"))->get();
      auto name =
          static_cast<wz::Property<std::u16string>*>(n->get_child(u"title"))
              ->get();
      cache[category] = name;
    }
  }
  return cache.at(area);
}

wz::Node* QuestGameInstance::LoadQuestNode(const std::u16string& id) {
  EnsureJobIntroQuests();
  auto node = WzResource::LoadQuestNode(u"QuestData/" + id);
  return node;
}

// 旧存档修复：制作入门任务奖励的副职业技能（9200xxxx）在 Skill.wz 里只有
// common/invisible，没有 level 表，旧代码会把奖励等级按 maxLevel=0 夹成 0，
// 交完任务副职业一直没解锁。已完成对应任务但技能还缺的存档这里补 1 级。
// 只补 1 级、只补缺失的，幂等。
void QuestGameInstance::RepairCraftProfessionSkills() {
  struct CraftQuestSkill {
    const char16_t* quest_id;
    uint32_t skill_id;
  };
  static const CraftQuestSkill kCraftQuests[] = {
      {u"80008", 92000000u},  // Smithing
      {u"80011", 92010000u},  // Weaponcrafting
      {u"80014", 92020000u},  // Tailoring
      {u"80017", 92030000u},  // Woodcrafting
      {u"80020", 92040000u},  // Leatherworking
      {u"80023", 92050000u},  // Arcforge
  };
  for (const auto& [quest_id, skill_id] : kCraftQuests) {
    if (!complete_quests_.contains(quest_id)) {
      continue;
    }
    auto tmp = std::to_string(skill_id);
    std::u16string ski_str{tmp.begin(), tmp.end()};
    if (JobSkillGameInstance::LoadSkiLevel(ski_str) == 0) {
      JobSkillGameInstance::skill_point_[skill_id] = 1;
    }
  }
}

void QuestGameInstance::Load(CharacterSaveData& cs) {
  QuestProgressNoticeUiSystem::Clear();
  progress_quests_.clear();
  complete_quests_.clear();
  decline_quests_.clear();
  // 循环任务池：读回本周期被抽中的任务列表（095 QuestRecord qrID/qrKey）。
  QuestRecurringInstance::Reset();
  QuestRecurringInstance::Load(cs.quest_ex);
  // 参考 Maple.GD ServerRecurringQuests.refresh：进游戏时按周期刷新每个池。
  QuestRecurringInstance::Refresh();
  // 读档期间的任务记录变化不能触发提醒自动登记（maplegd 恢复的是存档里的
  // 那份列表，只有它自己会重新变成手工项）。
  QuestAlarmUiSystem::restoring_ = true;
  for (auto& q : cs.quests) {
    switch (q.type) {
      case QuestEnum::kProgress: { 
        // 旧存档里已完成的任务可能仍标记为进行中，且对应 Check 阶段已不存在。
        bool has_step = false;
        if (auto node = LoadQuestNode(q.quest_id); node != nullptr) {
          if (auto check = node->get_child(u"Check"); check != nullptr) {
            if (check->get_child(std::to_string(q.index)) != nullptr) {
              has_step = true;
            }
          }
        }
        if (!has_step && q.index > 1) {
          q.type = QuestEnum::kComplete;
          complete_quests_[q.quest_id] = q;
          break;
        }
        // 读档恢复进行中的任务：只重建状态，不再补发 Act/0 起始道具，
        // 否则每次登录都会多发一次（任务 1007 的 4031001 就是这么 +1 的）。
        AcceptQuest(q, false);
        // 读档后重新计算任务目标，恢复 mob_bool / item_bool。
        UpdateCheckMob(u"", 0);
        UpdateCheckItem(q.quest_id, false);
        break;
      }
      case QuestEnum::kComplete: {
        // 存档中的 index 已经是完成后的任务阶段，不能再次 CompleteQuest 自增。
        complete_quests_[q.quest_id] = q;
        break;
      }
      case QuestEnum::kDecline: {
        decline_quests_[q.quest_id] = q;
        break;
      }
    }
  }

  // 读档末尾补发旧存档漏掉的副职业技能（制作入门任务）。
  RepairCraftProfessionSkills();

  // 任务提醒：列表顺序按存档保存（vector），只保留仍在进行中的任务，并恢复
  // AUTO / X 关闭状态（maplegd QuestAlarm_*）。读档后默认打开并保留展开标记，
  // 即使列表为空也如此（空列表按收起的样子绘制，有任务时就直接展开）。
  QuestAlarmUiSystem::Reset();
  for (const auto& qa : cs.quest_alarms) {
    std::u16string id{qa.id.begin(), qa.id.end()};
    if (id.empty() || QuestAlarmUiSystem::quests_.size() >= 5 ||
        !progress_quests_.contains(id)) {
      continue;
    }
    QuestAlarmUiSystem::quests_.push_back(id);
  }
  QuestAlarmUiSystem::auto_ = !cs.quest_alarm_auto_off;
  QuestAlarmUiSystem::closed_ = cs.quest_alarm_closed;
  QuestAlarmUiSystem::visible_ = !cs.quest_alarm_closed;
  QuestAlarmUiSystem::restoring_ = false;

  QuestUiSystem::detail_ = false;
  QuestUiSystem::active_tab_ = 0;
  QuestUiSystem::disable_fold_.clear();
  QuestUiSystem::pages_ = {};
  QuestUiSystem::detail_quest_ = u"";
  QuestUiSystem::InvalidateRows();
}

namespace {

// Act/0 是接任务时立刻发放的奖励（例如二转 20003 的资格证明 4031018）。
// 交任务走 FinishQuest/SettleAct，只结算 Act/<当前 index>，这里补上接取时
// 的 Act/0 道具。
// 返回 false 表示背包放不下、已把本次发出的道具全部回滚（并且已经弹了
// 「格子空间不足」提示）。调用方必须放弃这次接取，否则会变成
// "任务已接、起始道具没发、也没有任何提示"的卡流程。
bool GrantAcceptActItems(const std::u16string& quest_id) {
  auto* node = QuestGameInstance::LoadQuestNode(quest_id);
  if (node == nullptr) {
    return true;
  }
  auto* act = node->find("Act/0/item");
  if (act == nullptr || act->get_children() == nullptr) {
    return true;
  }
  auto back_data = PackageGameInstance::data_;
  for (const auto& [k, v] : *act->get_children()) {
    if (v.empty() || v[0] == nullptr) {
      continue;
    }
    // prop 条目是"按概率给一件"，接取时先跳过（与 SettleAct 一致）。
    if (v[0]->get_child(u"prop") != nullptr) {
      continue;
    }
    auto* id_node = v[0]->get_child(u"id");
    if (id_node == nullptr || id_node->type != wz::Type::Int) {
      continue;
    }
    auto* count_node = v[0]->get_child(u"count");
    const int count =
        count_node != nullptr && count_node->type == wz::Type::Int
            ? static_cast<wz::Property<int>*>(count_node)->get()
            : 1;
    if (count <= 0) {
      continue;
    }
    auto tmp = std::format(
        "{:08d}", static_cast<wz::Property<int>*>(id_node)->get());
    const std::u16string id{tmp.begin(), tmp.end()};
    std::polymorphic<GameItem> item;
    if (ItemGameInstance::CheckItem(id)) {
      item = ItemGameInstance::LoadItem(id, count);
    } else {
      item = EquipGameInstance::LoadItem(id);
    }
    if (!PackageGameInstance::AddNewItem(item)) {
      // 背包放不下：回滚本次已发放的起始道具，避免只发一半，并告诉玩家原因。
      NoticeUiSystem::OpenNoSpace(item->type);
      PackageGameInstance::data_ = back_data;
      return false;
    }
  }
  return true;
}

}  // namespace

bool QuestGameInstance::AcceptQuest(GameQuest& q, bool grant_accept_items) {
  const bool was_new = !progress_quests_.contains(q.quest_id) &&
                       !complete_quests_.contains(q.quest_id);
  // 发放 Act/0 起始道具失败（背包放不下）时撤销这次接取：GrantAcceptActItems
  // 已经回滚道具并弹了「格子空间不足」，这里只要把刚写进 progress_quests_ 的
  // 记录删掉，别让玩家带着一个拿不到起始道具的任务卡住流程。
  auto grant = [&]() -> bool {
    if (was_new && grant_accept_items && !GrantAcceptActItems(q.quest_id)) {
      progress_quests_.erase(q.quest_id);
      return false;
    }
    // maplegd QuestHelper.on_record: a started quest with requirements is
    // registered automatically (restoring_ suppresses this during Load).
    QuestAlarmUiSystem::OnRecordChanged(q.quest_id);
    QuestUiSystem::InvalidateRows();
    return true;
  };
  if (q.index == 0) {
    q.index = 1;
  }
  if (decline_quests_.contains(q.quest_id)) {
    q.index = decline_quests_[q.quest_id].index;
  }
  auto node = LoadQuestNode(q.quest_id);
  if (node == nullptr) {
    progress_quests_[q.quest_id] = q;
    return grant();
  }
  auto check = node->get_child(u"Check");
  if (check == nullptr) {
    progress_quests_[q.quest_id] = q;
    return grant();
  }
  auto i = std::to_string(q.index);
  node = check->get_child(i);
  if (node == nullptr) {
    progress_quests_[q.quest_id] = q;
    return grant();
  }
  if (auto n = node->get_child(u"item"); n != nullptr) {
    for (auto [k, v] : *n->get_children()) {
      if (v.empty() || v[0] == nullptr) {
        continue;
      }
      auto id_node = v[0]->get_child(u"id");
      if (id_node == nullptr || id_node->type != wz::Type::Int) {
        continue;
      }
      auto id = static_cast<wz::Property<int>*>(id_node)->get();
      int count = 0;
      if (auto nn = v[0]->get_child(u"count");
          nn != nullptr && nn->type == wz::Type::Int) {
        count = static_cast<wz::Property<int>*>(nn)->get();
      }
      QuestItem qi;
      auto tmp = std::format("{:08d}", id);
      qi.id = {tmp.begin(), tmp.end()};
      qi.count = count;
      q.check_item[qi.id] = qi;
    }
  }
  if (auto n = node->get_child(u"mob"); n != nullptr) {
    for (auto [k, v] : *n->get_children()) {
      if (v.empty() || v[0] == nullptr) {
        continue;
      }
      auto id_node = v[0]->get_child(u"id");
      if (id_node == nullptr || id_node->type != wz::Type::Int) {
        continue;
      }
      auto id = static_cast<wz::Property<int>*>(id_node)->get();
      int count = 0;
      if (auto nn = v[0]->get_child(u"count");
          nn != nullptr && nn->type == wz::Type::Int) {
        count = static_cast<wz::Property<int>*>(nn)->get();
      }
      QuestMob qm;
      auto tmp = std::format("{:07d}", id);
      qm.id = {tmp.begin(), tmp.end()};
      qm.count = count;
      q.check_mob[qm.id] = qm;
    }
  }
  progress_quests_[q.quest_id] = q;
  return grant();
}

void QuestGameInstance::UpdateAcceptQuestTip(const std::u16string& quest_id) {
  const auto& quest = progress_quests_.at(quest_id);
  if (quest.check_item.empty() && quest.item_bool && quest.mob_bool) {
    PopupTipGameInstance::AddQuestTip(quest.quest_id);
  }
}

bool QuestGameInstance::AcceptQuest(const std::u16string& id) {
  GameQuest q;
  q.quest_id = id;
  if (!AcceptQuest(q)) {
    // 起始道具放不下：任务没接成，不要再做后续的 check/tip 更新
    // （那些都用 progress_quests_.at() 拿任务，会直接抛异常）。
    return false;
  }
  UpdateCheckMob(u"", 0);
  UpdateCheckItem(q.quest_id, false);
  UpdateAcceptQuestTip(q.quest_id);
  return true;
}

void QuestGameInstance::CompleteQuest(GameQuest& q) {
  q.index += 1;
  q.type = QuestEnum::kComplete;
  // 完成时刻（Unix 秒）：interval / dayByDay / weeklyRepeat 与每日每周池
  // 都靠它判断今天/本周是否已经做过。
  q.complete_time = QuestRecurringInstance::NowSeconds();
  complete_quests_[q.quest_id] = q;
  progress_quests_.erase(q.quest_id);
  QuestAlarmUiSystem::OnQuestCompleted(q.quest_id);
  QuestUiSystem::InvalidateRows();
  AudioGameInstance::PlayNow(u"Game.img/QuestClear");
}

void QuestGameInstance::CompleteQuest(const std::u16string& id) {
  auto& q = progress_quests_.at(id);
  CompleteQuest(q);
}

void QuestGameInstance::DeclineQuest(GameQuest& q) {
  q.type = QuestEnum::kDecline;
  decline_quests_[q.quest_id] = q;
  progress_quests_.erase(q.quest_id);
  QuestAlarmUiSystem::OnRecordChanged(q.quest_id);
  QuestUiSystem::InvalidateRows();
  return;
}

void QuestGameInstance::DeclineQuest(const std::u16string& id) {
  auto& q = progress_quests_.at(id);
  DeclineQuest(q);
}

// maplegd: 放弃任务（forfeit）——起始道具不回收，从 progress 移到 decline。
void QuestGameInstance::ForfeitQuest(GameQuest& q) {
  q.type = QuestEnum::kDecline;
  decline_quests_[q.quest_id] = q;
  progress_quests_.erase(q.quest_id);
  QuestAlarmUiSystem::OnRecordChanged(q.quest_id);
  QuestUiSystem::InvalidateRows();
}

void QuestGameInstance::UpdateCheckItem(const std::u16string& quest_id,
                                        bool notice) {
  auto& quest = progress_quests_.at(quest_id);
  bool pop_tip = false;
  bool item_changed = false;
  bool item_rose = false;

  for (auto [k, v] : quest.check_item) {
    const bool had_previous = quest.item.contains(k);
    const int32_t back_num = had_previous ? quest.item[k].count : -1;
    auto num = PackageGameInstance::LoadItemNum(k);
    if (had_previous && num != back_num && v.count > 0) {
      item_changed = true;
      if (num > back_num) {
        item_rose = true;
      }
    }
    if (v.count == 0) {
      // count 缺省为 0 表示“使用/消耗该物品”：
      // 持有数量从 >0 变成 0 时才算完成，而不是一开始就满足。
      if (back_num > 0 && num == 0) {
        pop_tip = true;
      }
    } else if (back_num < (int32_t)v.count && num >= v.count) {
      pop_tip = true;
    }
    // 道具数变了、原来还不够、现在到没到都弹一条（maplegd
    // show_item_progress）：接任务/读档那次传 notice=false，不算背包变化。
    const int before = std::max(0, back_num);
    if (notice && v.count > 0 && num != before &&
        before < static_cast<int>(v.count)) {
      QuestProgressNoticeUiSystem::ShowItem(
          quest.quest_id, k, num, static_cast<int>(v.count));
    }
    quest.item[k] = {.id = v.id, .count = num};
  }
  quest.item_bool = true;
  for (auto [k, v] : quest.check_item) {
    uint32_t itm_count = 0;
    if (quest.item.contains(k)) {
      itm_count = quest.item[k].count;
    }
    if (v.count == 0 && itm_count != 0) {
      quest.item_bool = false;
      break;
    } else if (v.count > itm_count) {
      quest.item_bool = false;
      break;
    }
  }
  if (pop_tip && quest.item_bool && quest.mob_bool) {
    PopupTipGameInstance::AddQuestTip(quest.quest_id);
  }
  // maplegd show_item_progress: only a changed, demanded item is progress;
  // an absent quest is added only when the count rose.
  if (item_changed) {
    QuestAlarmUiSystem::OnProgress(quest.quest_id, item_rose);
  }
  QuestUiSystem::InvalidateRows();
  CheckJobTestReturn();
}

void QuestGameInstance::UpdateCheckItem() {
  for (auto [k, v] : progress_quests_) {
    UpdateCheckItem(k);
  }
  CheckJobTestReturn();
}

bool QuestGameInstance::WantsItem(const std::u16string& item_id) {
  const uint32_t held = PackageGameInstance::LoadItemNum(item_id);
  for (const auto& [quest_id, quest] : progress_quests_) {
    (void)quest_id;
    if (auto it = quest.check_item.find(item_id);
        it != quest.check_item.end() && held < it->second.count) {
      return true;
    }
  }
  return false;
}

std::optional<QuestGameInstance::JobTestArea>
QuestGameInstance::LoadJobTestArea(const std::u16string& quest_id) {
  // 二转试炼（Test of Qualification）：每个职业一个试炼场，场里的怪物掉对应的
  // 试炼道具；场地只有一个出生传送门，进出都靠脚本，所以这里记下往返地图。
  struct Row {
    const char16_t* quest_id;
    JobTestArea area;
  };
  constexpr Row kRows[] = {
      {u"20002.img", {80001300, 10004023}},  // 战士：04031017
      {u"20102.img", {80001100, 10002070}},  // 法师：04031019
      {u"20202.img", {80001000, 10001090}},  // 弓手：04031021
      {u"20302.img", {80001200, 10003080}},  // 飞侠：04031023
  };
  for (const auto& row : kRows) {
    if (quest_id == row.quest_id) {
      return row.area;
    }
  }
  return std::nullopt;
}

void QuestGameInstance::CheckJobTestReturn() {
  for (const auto& [quest_id, quest] : progress_quests_) {
    const auto area = LoadJobTestArea(quest_id);
    if (!area.has_value()) {
      continue;
    }
    if (SceneSystemInstance::map_id_ != area->arena_map) {
      continue;
    }
    if (!quest.item_bool || !quest.mob_bool) {
      continue;
    }
    // 试炼道具已凑齐：送玩家回去向教官报告。
    SceneSystemInstance::EnterPrepare(area->instructor_map, u"sp", 0);
    return;
  }
}

bool QuestGameInstance::EnterJobTestArena(const std::u16string& quest_id) {
  const auto area = LoadJobTestArea(quest_id);
  if (!area.has_value()) {
    return false;
  }
  auto it = progress_quests_.find(quest_id);
  if (it == progress_quests_.end()) {
    return false;
  }
  // 条件已达成的交任务流程不在这里处理。
  if (it->second.item_bool && it->second.mob_bool) {
    return false;
  }
  SceneSystemInstance::EnterPrepare(area->arena_map, u"sp", 0);
  return true;
}

bool QuestGameInstance::RunJobTestFailScript() {
  for (const auto& [quest_id, quest] : progress_quests_) {
    const auto area = LoadJobTestArea(quest_id);
    if (!area.has_value()) {
      continue;
    }
    if (SceneSystemInstance::map_id_ != area->arena_map) {
      continue;
    }
    auto* node = LoadQuestNode(quest_id);
    if (node == nullptr) {
      return false;
    }
    auto* n = node->find(u"Check/1/failscript");
    if (n == nullptr || n->type != wz::Type::String) {
      return false;
    }
    const auto name = static_cast<wz::Property<std::u16string>*>(n)->get();
    auto& fns = Script::fns();
    auto it = fns.find(name);
    if (it == fns.end()) {
      return false;
    }
    it->second(nullptr);
    return true;
  }
  return false;
}

void QuestGameInstance::UpdateCheckMob(const std::u16string& mob_id, int num) {
  for (auto&& [k, quest] : progress_quests_) {
    bool pop_tip = false;
    bool mob_changed = false;
    if (quest.check_mob.contains(mob_id)) {
      if (quest.mob[mob_id].count < quest.check_mob[mob_id].count) {
        const uint32_t before = quest.mob[mob_id].count;
        quest.mob[mob_id].count += num;
        pop_tip = true;
        // 打到了就弹屏幕中间的 "蜗牛 1 / 10" 进度提示（maplegd
        // _show_mob_progress）。读档/接任务时的 UpdateCheckMob("", 0)
        // num 是 0，计数没变，不弹。
        if (num > 0 && quest.mob[mob_id].count != before) {
          QuestProgressNoticeUiSystem::ShowMob(
              k, mob_id, static_cast<int>(quest.mob[mob_id].count),
              static_cast<int>(quest.check_mob[mob_id].count));
          mob_changed = true;
        }
      }
    }
    quest.mob_bool = true;
    for (auto [m_id, v] : quest.check_mob) {
      uint32_t mob_count = 0;
      if (quest.mob.contains(m_id)) {
        mob_count = quest.mob[m_id].count;
      }
      if (mob_count < v.count) {
        quest.mob_bool = false;
        break;
      }
    }
    if (pop_tip && quest.item_bool && quest.mob_bool) {
      PopupTipGameInstance::AddQuestTip(quest.quest_id);
    }
    // maplegd only reports progress for the quest whose record changed.
    if (mob_changed) {
      QuestAlarmUiSystem::OnProgress(quest.quest_id, true);
    }
  }
  QuestUiSystem::InvalidateRows();
}

std::flat_map<std::u16string, int> QuestGameInstance::LoadQuestActItem(
    const std::u16string& id) {
  std::flat_map<std::u16string, int> r;
  uint8_t index = 0;
  if (progress_quests_.contains(id)) {
    index = progress_quests_.at(id).index;
  }
  auto quest_node = LoadQuestNode(id);
  quest_node = quest_node->find("Act/" + std::to_string(index) + "/item");
  if (quest_node != nullptr) {
    for (auto [k, v] : *quest_node->get_children()) {
      if (v[0]->get_child(u"prop")) {
        continue;
      }
      auto id = static_cast<wz::Property<int>*>(v[0]->get_child(u"id"))->get();
      auto count =
          static_cast<wz::Property<int>*>(v[0]->get_child(u"count"))->get();
      auto tmp = std::format("{:08d}", id);
      std::u16string id2{tmp.begin(), tmp.end()};
      r[id2] = count;
    }
  }
  return r;
}

std::flat_map<std::u16string, int> QuestGameInstance::LoadQuestStartItem(
    const std::u16string& id) {
  // 起始道具统一由 AcceptQuest -> GrantAcceptActItems 发放（Act/0/item）。
  // 这里不能再返回同样的道具：NPC 对话框在接任务前还会调用旧逻辑发一次，
  // 两处叠加会让玩家一次接到两份/反复领取（例如 20003 的资格证明）。
  // 保留函数是为了不改 NPC 对话框里的调用，直接返回空表即可。
  (void)id;
  return {};
}

std::flat_map<std::u16string, int> QuestGameInstance::LoadQuestActRandomItem(
    const std::u16string& id) {
  std::flat_map<std::u16string, int> r;
  uint8_t index = 0;
  if (progress_quests_.contains(id)) {
    index = progress_quests_.at(id).index;
  }
  auto quest_node = LoadQuestNode(id);
  quest_node = quest_node->find("Act/" + std::to_string(index) + "/item");
  if (quest_node != nullptr) {
    for (auto [k, v] : *quest_node->get_children()) {
      auto* prop_node = v[0]->get_child(u"prop");
      if (!prop_node || prop_node->type != wz::Type::Int ||
          static_cast<wz::Property<int>*>(prop_node)->get() <= 0) {
        continue;
      }
      auto id = static_cast<wz::Property<int>*>(v[0]->get_child(u"id"))->get();
      auto count =
          static_cast<wz::Property<int>*>(v[0]->get_child(u"count"))->get();
      auto tmp = std::format("{:08d}", id);
      std::u16string id2{tmp.begin(), tmp.end()};
      r[id2] = count;
    }
  }
  return r;
}

uint32_t QuestGameInstance::LoadQuestActExp(const std::u16string& id) {
  if (progress_quests_.contains(id)) {
    auto quest_node = LoadQuestNode(id);
    auto index = progress_quests_.at(id).index;
    quest_node = quest_node->find("Act/" + std::to_string(index) + "/exp");
    if (quest_node != nullptr) {
      return static_cast<wz::Property<int>*>(quest_node)->get();
    }
  }
  return 0;
}

int32_t QuestGameInstance::LoadQuestActMeso(const std::u16string& id) {
  if (progress_quests_.contains(id)) {
    auto quest_node = LoadQuestNode(id);
    auto index = progress_quests_.at(id).index;
    quest_node = quest_node->find("Act/" + std::to_string(index) + "/money");
    if (quest_node != nullptr) {
      return static_cast<wz::Property<int>*>(quest_node)->get();
    }
  }
  return 0;
}

// Act/<idx>/pop：095 CQuest::LoadReward 的人气奖励。
int32_t QuestGameInstance::LoadQuestActPop(const std::u16string& id) {
  uint8_t index = 0;
  if (progress_quests_.contains(id)) {
    index = progress_quests_.at(id).index;
  }
  auto* node = LoadQuestNode(id);
  if (node == nullptr) {
    return 0;
  }
  auto* pop = node->find("Act/" + std::to_string(index) + "/pop");
  if (pop == nullptr || pop->type != wz::Type::Int) {
    return 0;
  }
  return static_cast<wz::Property<int>*>(pop)->get();
}

// Act/<idx>/skill：授予技能。数据形如 skill/0/{id, exp}，
// exp 为授予的等级（095 CQuest::LoadReward 的 learnSkill）。
std::flat_map<uint32_t, uint8_t> QuestGameInstance::LoadQuestActSkill(
    const std::u16string& id) {
  std::flat_map<uint32_t, uint8_t> r;
  uint8_t index = 0;
  if (progress_quests_.contains(id)) {
    index = progress_quests_.at(id).index;
  }
  auto* node = LoadQuestNode(id);
  if (node == nullptr) {
    return r;
  }
  auto* skills = node->find("Act/" + std::to_string(index) + "/skill");
  if (skills == nullptr) {
    return r;
  }
  for (auto [k, v] : *skills->get_children()) {
    if (v.empty() || v[0] == nullptr) {
      continue;
    }
    auto* id_node = v[0]->get_child(u"id");
    if (id_node == nullptr || id_node->type != wz::Type::Int) {
      continue;
    }
    auto ski_id = static_cast<wz::Property<int>*>(id_node)->get();
    int level = 1;
    if (auto* lv = v[0]->get_child(u"exp");
        lv != nullptr && lv->type == wz::Type::Int) {
      level = static_cast<wz::Property<int>*>(lv)->get();
    }
    r[static_cast<uint32_t>(ski_id)] =
        static_cast<uint8_t>(std::clamp(level, 0, 255));
  }
  return r;
}

// 095 CQuestMan::CheckCompleteDemand 的客户端等价实现：
// 交任务时按 level → item → mob 的顺序返回第一个不满足的原因。
// 物品"完全丢失"（全部持有量为 0）时由调用方优先改用 Say/<idx>/lost 对白。
std::u16string QuestGameInstance::CheckCompleteDemand(
    const std::u16string& id) {
  // 095 CQuestMan::CheckCompleteDemand：npc / lvmin / item / quest / mob
  // 全部维度；返回值是 Say/<idx>/stop/<reason> 用的短词，空串＝可以交付。
  return QuestCheckInstance::CompleteReason(
      QuestCheckInstance::CheckComplete(id, QuestCheckInstance::kAnyNpc));
}

}  // namespace sdlms
