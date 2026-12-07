#include "src/client/game_instance/quest_check_instance.h"

#include "src/client/game/game_character.h"
#include "src/client/game/game_quest.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/quest_game_instance.h"
#include "src/client/game_instance/quest_recurring_instance.h"
#include "src/common/wz/wz_resource.h"

#include <wz/Property.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>

namespace sdlms {

namespace {

constexpr uint64_t kDaySeconds = 86400;
constexpr uint64_t kWeekSeconds = 7 * kDaySeconds;
// 1970-01-05 是周一（1970-01-01 周四往后 4 天）。
constexpr uint64_t kFirstMonday = 4 * kDaySeconds;

// 数字 → UTF-16 文本（任务/技能 id 的 095 文本键）。
std::u16string U16(uint32_t value) {
  const std::string text = std::to_string(value);
  return std::u16string(text.begin(), text.end());
}

std::string ToU8(const std::u16string& s) { return {s.begin(), s.end()}; }

// 任务 id 统一成 "<n>.img"（QuestData/<id> 与 progress_quests_ 的键）。
std::u16string NormalizeId(const std::u16string& id) {
  if (id.size() >= 4 && id.ends_with(u".img")) {
    return id;
  }
  return id + u".img";
}

// "1002.img" → 1002；失败返回 0。
uint32_t NumericId(const std::u16string& id) {
  std::string digits;
  for (char16_t c : id) {
    if (c < u'0' || c > u'9') {
      break;
    }
    digits.push_back(static_cast<char>(c));
  }
  if (digits.empty()) {
    return 0;
  }
  try {
    return static_cast<uint32_t>(std::stoul(digits));
  } catch (...) {
    return 0;
  }
}

int32_t ReadInt(wz::Node* node, const char16_t* key, int32_t def) {
  if (node == nullptr) {
    return def;
  }
  auto* child = node->get_child(key);
  if (child == nullptr || child->type != wz::Type::Int) {
    return def;
  }
  return static_cast<wz::Property<int32_t>*>(child)->get();
}

std::u16string ReadStr(wz::Node* node, const char16_t* key) {
  if (node == nullptr) {
    return u"";
  }
  auto* child = node->get_child(key);
  if (child == nullptr || child->type != wz::Type::String) {
    return u"";
  }
  return static_cast<wz::Property<std::u16string>*>(child)->get();
}

wz::Node* QuestNode(const std::u16string& id) {
  return QuestGameInstance::LoadQuestNode(NormalizeId(id));
}

// Check/<index>；开始用 0，完成用任务当前阶段 index。
wz::Node* CheckNode(wz::Node* node, int index) {
  if (node == nullptr) {
    return nullptr;
  }
  const std::string key = std::to_string(index);
  return node->find(u"Check/" + std::u16string(key.begin(), key.end()));
}

// "YYYYMMDDHHmm" 形式的当前墙钟（UTC）。
std::string NowStamp() {
  const std::time_t now =
      static_cast<std::time_t>(QuestRecurringInstance::NowSeconds());
  std::tm* tm = std::gmtime(&now);
  if (tm == nullptr) {
    return "";
  }
  char buf[24] = {};
  std::snprintf(buf, sizeof(buf), "%04d%02d%02d%02d%02d", tm->tm_year + 1900,
                tm->tm_mon + 1, tm->tm_mday, tm->tm_hour, tm->tm_min);
  return buf;
}

// 参考 Maple.GD QuestChecks.get_week：从 1970-01-05（周一）起的周序号。
uint64_t WeekOf(uint64_t time) {
  return time <= kFirstMonday ? 0 : (time - kFirstMonday) / kWeekSeconds;
}

bool SameDate(uint64_t a, uint64_t b) {
  return a != 0 && b != 0 && a / kDaySeconds == b / kDaySeconds;
}

// 任务记录的完成时刻（未完成返回 0）。
uint64_t CompletedAt(const std::u16string& id) {
  auto it = QuestGameInstance::complete_quests_.find(id);
  return it == QuestGameInstance::complete_quests_.end()
             ? 0
             : it->second.complete_time;
}

bool IsStarted(const std::u16string& id) {
  return QuestGameInstance::progress_quests_.contains(id);
}

bool IsCompleted(const std::u16string& id) {
  return QuestGameInstance::complete_quests_.contains(id);
}

// QuestRecord 状态：2 = 已完成，1 = 进行中或已完成，0 = 有记录即可。
bool QuestStateMatches(const std::u16string& id, int32_t state) {
  const bool progress = IsStarted(id);
  const bool complete = IsCompleted(id);
  const bool decline = QuestGameInstance::decline_quests_.contains(id);
  if (state >= 2) {
    return complete;
  }
  if (state == 1) {
    return progress || complete;
  }
  return progress || complete || decline;
}

// Check 下的 item 条目：{id, count}；count<=0 表示"最多持有 -count 个"。
bool HoldsItem(wz::Node* entry) {
  const int32_t item_id = ReadInt(entry, u"id", 0);
  if (item_id == 0) {
    return true;
  }
  const int32_t need = ReadInt(entry, u"count", 0);
  char tmp[16] = {};
  std::snprintf(tmp, sizeof(tmp), "%08d", item_id);
  const std::u16string key(tmp, tmp + std::strlen(tmp));
  const int32_t held =
      static_cast<int32_t>(PackageGameInstance::LoadItemNum(key));
  return need > 0 ? held >= need : held <= -need;
}

bool JobAllowed(wz::Node* list, int32_t job) {
  if (list == nullptr) {
    return true;
  }
  if (list->type == wz::Type::Int) {
    return static_cast<wz::Property<int32_t>*>(list)->get() == job;
  }
  // 空容器 = 不限制。CW 数据里 1001 的 Check/0/job_GL 就是空的占位节点，
  // 以前遍历不到任何职业就返回 false，被判成"职业不符"，完成 1000 后
  // 接 1001 时对话框直接关掉（现象就是"接不到下一个任务"）。
  if (list->children_count() == 0) {
    return true;
  }
  for (const auto& [key, values] : *list->get_children()) {
    (void)key;
    for (auto* value : values) {
      if (value != nullptr && value->type == wz::Type::Int &&
          static_cast<wz::Property<int32_t>*>(value)->get() == job) {
        return true;
      }
    }
  }
  return false;
}

int32_t CharacterJob() {
  const auto& job = CharacterGameInstance::self_.job;
  if (job.empty()) {
    return 0;
  }
  uint32_t num = NumericId(job);
  if (num == 0) {
    try {
      num = static_cast<uint32_t>(std::stoul(ToU8(job)));
    } catch (...) {
      num = 0;
    }
  }
  return static_cast<int32_t>(num);
}

// 参考 Maple.GD QuestChecks._in_time_window：start/end 是 "YYYYMMDDHHmm"，
// 另有 start_t/end_t（Unix 秒）。数据里 7~8 条活动任务用到。
bool InTimeWindow(wz::Node* check) {
  const std::string now = NowStamp();
  const std::u16string start = ReadStr(check, u"start");
  const std::u16string end = ReadStr(check, u"end");
  if (!start.empty() && now < ToU8(start).substr(0, 12)) {
    return false;
  }
  if (!end.empty() && now > ToU8(end).substr(0, 12)) {
    return false;
  }
  const uint64_t now_s = QuestRecurringInstance::NowSeconds();
  const int32_t start_t = ReadInt(check, u"start_t", 0);
  if (start_t > 0 && static_cast<int64_t>(now_s) < start_t) {
    return false;
  }
  const int32_t end_t = ReadInt(check, u"end_t", 0);
  if (end_t > 0 && static_cast<int64_t>(now_s) > end_t) {
    return false;
  }
  return true;
}

}  // namespace

bool QuestCheckInstance::IsExcluded(uint32_t quest_id) {
  return quest_id >= kExcludedFrom && quest_id <= kExcludedTo;
}

int32_t QuestCheckInstance::CheckRepeat(const std::u16string& quest_id) {
  const std::u16string id = NormalizeId(quest_id);
  wz::Node* node = QuestNode(id);
  if (node == nullptr) {
    return kStartOk;
  }
  wz::Node* check = CheckNode(node, 0);
  const uint32_t numeric = NumericId(id);
  const uint64_t now = QuestRecurringInstance::NowSeconds();
  const uint64_t done = CompletedAt(id);

  // 参考 Maple.GD QuestChecks._check_repeat：池内先看 doNotRepeat，
  // 再按 daily（同一天）/ weekly（同一周）判断。
  if (const auto* group = QuestRecurringInstance::LoadGroupOf(numeric);
      group != nullptr) {
    if (group->do_not_repeat.contains(numeric)) {
      return kStartNotRepeatable;
    }
    if (group->type == u"daily") {
      return SameDate(done, now) ? kStartDailyDone : kStartOk;
    }
    if (group->type == u"weekly") {
      return WeekOf(now) > WeekOf(done) ? kStartOk : kStartWeeklyDone;
    }
  }

  const int32_t interval = ReadInt(check, u"interval", 0);
  if (interval > 0) {
    return (done != 0 && now >= done &&
            now - done >= static_cast<uint64_t>(interval) * 60)
               ? kStartOk
               : kStartInterval;
  }
  if (ReadInt(check, u"dayByDay", 0) != 0) {
    return SameDate(done, now) ? kStartInterval : kStartOk;
  }
  if (ReadInt(check, u"weeklyRepeat", 0) != 0) {
    return WeekOf(now) > WeekOf(done) ? kStartOk : kStartInterval;
  }
  return kStartNotRepeatable;
}

int32_t QuestCheckInstance::CheckStart(const std::u16string& quest_id,
                                       int32_t npc_id, bool ignore_pool) {
  const std::u16string id = NormalizeId(quest_id);
  wz::Node* node = QuestNode(id);
  if (node == nullptr) {
    return kStartNoData;
  }
  const uint32_t numeric = NumericId(id);
  // 3：被数据屏蔽（info/blocked）或 1200~1399（客户端一律不出现）。
  if (IsExcluded(numeric) || ReadInt(node->find(u"info"), u"blocked", 0) != 0 ||
      ReadInt(node->find(u"QuestInfo"), u"blocked", 0) != 0) {
    return kStartBlocked;
  }
  // 81：循环任务池里本周期没抽中。
  if (!ignore_pool && !QuestRecurringInstance::IsOffered(numeric)) {
    return kStartNotOffered;
  }
  // 5：已经在进行中。
  if (IsStarted(id)) {
    return kStartAlreadyStarted;
  }
  wz::Node* check = CheckNode(node, 0);
  // 9：接任务的 NPC 不符。
  if (npc_id != kAnyNpc) {
    const int32_t want = ReadInt(check, u"npc", 0);
    if (want != 0 && want != npc_id) {
      return kStartNpc;
    }
  }
  // 已完成：按重复规则判断还能不能再接（19/22/25/26）。
  if (IsCompleted(id)) {
    const int32_t repeat = CheckRepeat(id);
    if (repeat != kStartOk) {
      return repeat;
    }
  }
  const int32_t level = static_cast<int32_t>(CharacterGameInstance::self_.level);
  const int32_t lvmax = ReadInt(check, u"lvmax", 0);
  if (lvmax > 0 && level > lvmax) {
    return kStartLevelHigh;
  }
  const int32_t lvmin = ReadInt(check, u"lvmin", 0);
  if (level < lvmin) {
    return kStartLevelLow;
  }
  // 30：人气（pop）。
  const int32_t pop = ReadInt(check, u"pop", 0);
  if (pop != 0 && CharacterGameInstance::self_.fame < pop) {
    return kStartFame;
  }
  // 41：活动时间窗。
  if (!InTimeWindow(check)) {
    return kStartTimeWindow;
  }
  // 46：职业（job 与 job_GL 是两个职业组）。
  if (check != nullptr) {
    wz::Node* job = check->get_child(u"job");
    wz::Node* job_gl = check->get_child(u"job_GL");
    if (job != nullptr && !JobAllowed(job, CharacterJob())) {
      return kStartJob;
    }
    if (job_gl != nullptr && !JobAllowed(job_gl, CharacterJob())) {
      return kStartJob;
    }
  }
  if (check != nullptr) {
    // 47：任务道具。
    if (auto* items = check->get_child(u"item"); items != nullptr) {
      for (const auto& [key, values] : *items->get_children()) {
        (void)key;
        for (auto* entry : values) {
          if (!HoldsItem(entry)) {
            return kStartItem;
          }
        }
      }
    }
    // 56：技能（acquire + level + levelCondition，与参考项目一致）。
    if (auto* skills = check->get_child(u"skill"); skills != nullptr) {
      for (const auto& [key, values] : *skills->get_children()) {
        (void)key;
        for (auto* entry : values) {
          const int32_t skill_id = ReadInt(entry, u"id", 0);
          if (skill_id == 0) {
            continue;
          }
          const int32_t have = static_cast<int32_t>(
              JobSkillGameInstance::LoadSkiLevel(U16(skill_id)));
          const bool learned = have > 0;
          const bool want_learned = ReadInt(entry, u"acquire", 1) != 0;
          if (learned != want_learned) {
            return kStartSkill;
          }
          const int32_t need = ReadInt(entry, u"level", 0);
          if (learned && need > 0) {
            const bool or_higher =
                ReadStr(entry, u"levelCondition") == u"or higher";
            if (or_higher ? have < need : have != need) {
              return kStartSkill;
            }
          }
        }
      }
    }
    // 62：前置任务状态。
    if (auto* quests = check->get_child(u"quest"); quests != nullptr) {
      for (const auto& [key, values] : *quests->get_children()) {
        (void)key;
        for (auto* entry : values) {
          const int32_t other = ReadInt(entry, u"id", 0);
          const int32_t state = ReadInt(entry, u"state", 2);
          if (other != 0 && !QuestStateMatches(U16(other) + u".img", state)) {
            return kStartQuest;
          }
        }
      }
    }
  }
  // 80：公民资格（citizenshipTown/Grade）。本工程还没有公民系统，
  // 因此数据里 86 条公民任务会正确地被挡住。
  if (check != nullptr && ReadInt(check, u"citizenshipTown", 0) != 0) {
    return kStartCitizenship;
  }
  return kStartOk;
}

int32_t QuestCheckInstance::CheckComplete(const std::u16string& quest_id,
                                          int32_t npc_id) {
  const std::u16string id = NormalizeId(quest_id);
  const uint32_t numeric = NumericId(id);
  wz::Node* node = QuestNode(id);
  if (node == nullptr || IsExcluded(numeric)) {
    return kCompleteNoData;
  }
  auto it = QuestGameInstance::progress_quests_.find(id);
  if (it == QuestGameInstance::progress_quests_.end()) {
    return kCompleteNotStarted;
  }
  const GameQuest& quest = it->second;
  wz::Node* check = CheckNode(node, quest.index);
  if (check == nullptr) {
    return kCompleteOk;
  }
  // 1：交任务的 NPC 不符。
  if (npc_id != kAnyNpc) {
    const int32_t want = ReadInt(check, u"npc", 0);
    if (want != 0 && want != npc_id) {
      return kCompleteNpc;
    }
  }
  if (check != nullptr) {
    // 2：任务道具。
    if (auto* items = check->get_child(u"item"); items != nullptr) {
      for (const auto& [key, values] : *items->get_children()) {
        (void)key;
        for (auto* entry : values) {
          if (!HoldsItem(entry)) {
            return kCompleteItem;
          }
        }
      }
    }
    // 3：前置任务。
    if (auto* quests = check->get_child(u"quest"); quests != nullptr) {
      for (const auto& [key, values] : *quests->get_children()) {
        (void)key;
        for (auto* entry : values) {
          const int32_t other = ReadInt(entry, u"id", 0);
          const int32_t state = ReadInt(entry, u"state", 2);
          if (other != 0 && !QuestStateMatches(U16(other) + u".img", state)) {
            return kCompleteQuest;
          }
        }
      }
    }
    // 6：击杀数（记录在 quest.mob，对应的要求是 quest.check_mob）。
    if (auto* mobs = check->get_child(u"mob"); mobs != nullptr) {
      for (const auto& [key, values] : *mobs->get_children()) {
        (void)key;
        for (auto* entry : values) {
          const int32_t mob_id = ReadInt(entry, u"id", 0);
          if (mob_id == 0) {
            continue;
          }
          const uint32_t need = static_cast<uint32_t>(
              std::max(1, ReadInt(entry, u"count", 1)));
          char tmp[16] = {};
          std::snprintf(tmp, sizeof(tmp), "%07d", mob_id);
          const std::u16string mob_key(tmp, tmp + std::strlen(tmp));
          uint32_t killed = 0;
          if (auto k = quest.mob.find(mob_key); k != quest.mob.end()) {
            killed = k->second.count;
          }
          if (killed < need) {
            return kCompleteMob;
          }
        }
      }
    }
  }
  // 17：等级不足。
  const int32_t lvmin = ReadInt(check, u"lvmin", 0);
  if (static_cast<int32_t>(CharacterGameInstance::self_.level) < lvmin) {
    return kCompleteLevel;
  }
  return kCompleteOk;
}

std::u16string QuestCheckInstance::StartReason(int32_t code) {
  switch (code) {
    case kStartOk:
      return u"";
    case kStartAlreadyStarted:
      return u"already";
    case kStartNpc:
      return u"npc";
    case kStartDailyDone:
    case kStartWeeklyDone:
    case kStartNotRepeatable:
    case kStartInterval:
      return u"repeat";
    case kStartLevelHigh:
    case kStartLevelLow:
      return u"level";
    case kStartFame:
      return u"fame";
    case kStartTimeWindow:
      return u"time";
    case kStartJob:
      return u"job";
    case kStartItem:
      return u"item";
    case kStartSkill:
      return u"skill";
    case kStartQuest:
      return u"quest";
    case kStartCitizenship:
      return u"citizenship";
    case kStartNotOffered:
      return u"notoffered";
    default:
      return u"default";
  }
}

std::u16string QuestCheckInstance::CompleteReason(int32_t code) {
  switch (code) {
    case kCompleteOk:
      return u"";
    case kCompleteNpc:
      return u"npc";
    case kCompleteItem:
      return u"item";
    case kCompleteQuest:
      return u"quest";
    case kCompleteMob:
      return u"mob";
    case kCompleteLevel:
      return u"level";
    default:
      return u"default";
  }
}

}  // namespace sdlms
