#include "src/client/game_instance/quest_recurring_instance.h"

#include "src/client/game_instance/quest_check_instance.h"
#include "src/client/game_instance/quest_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/common/wz/wz_resource.h"

#include <wz/Property.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

namespace sdlms {

namespace {

constexpr uint64_t kFirstMonday = 4 * 86400;
constexpr uint64_t kWeekSeconds = 7 * 86400;

std::string ToU8(const std::u16string& s) { return {s.begin(), s.end()}; }

std::u16string U16(uint32_t value) {
  const std::string text = std::to_string(value);
  return std::u16string(text.begin(), text.end());
}

uint32_t ReadU32(wz::Node* node, const char16_t* key, uint32_t def) {
  if (node == nullptr) {
    return def;
  }
  auto* child = node->get_child(key);
  if (child == nullptr || child->type != wz::Type::Int) {
    return def;
  }
  return static_cast<uint32_t>(
      static_cast<wz::Property<int32_t>*>(child)->get());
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

// list / doNotRepeat：键是 "0","1"…，值是任务 id。
std::vector<uint32_t> ReadIdList(wz::Node* node) {
  std::vector<uint32_t> out;
  if (node == nullptr) {
    return out;
  }
  for (const auto& [key, list] : *node->get_children()) {
    (void)key;
    if (list.empty() || list[0] == nullptr ||
        list[0]->type != wz::Type::Int) {
      continue;
    }
    out.push_back(static_cast<uint32_t>(
        static_cast<wz::Property<int32_t>*>(list[0])->get()));
  }
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

uint32_t ParseId(const std::u16string& text) {
  std::string digits;
  for (char16_t c : text) {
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

// 参考 Maple.GD QuestChecks.get_week。
uint64_t WeekOf(uint64_t time) {
  return time <= kFirstMonday ? 0 : (time - kFirstMonday) / kWeekSeconds;
}

}  // namespace

uint64_t QuestRecurringInstance::NowSeconds() {
  return static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::seconds>(
          std::chrono::system_clock::now().time_since_epoch())
          .count());
}

const std::vector<QuestRecurringGroup>& QuestRecurringInstance::LoadGroups() {
  static const std::vector<QuestRecurringGroup> groups = [] {
    std::vector<QuestRecurringGroup> out;
    auto* root = WzResource::quest_ == nullptr
                     ? nullptr
                     : WzResource::quest_->find(u"RecurringQuestGroup.img");
    if (root == nullptr) {
      return out;
    }
    for (const auto& [key, list] : *root->get_children()) {
      if (list.empty() || list[0] == nullptr) {
        continue;
      }
      uint32_t index = 0;
      try {
        index = static_cast<uint32_t>(std::stoul(ToU8(key)));
      } catch (...) {
        continue;
      }
      auto* node = list[0];
      QuestRecurringGroup group;
      group.index = index;
      group.info = ReadStr(node, u"info");
      group.type = ReadStr(node, u"type");
      group.qr_id = ReadU32(node, u"qrID", 0);
      group.qr_key = ReadStr(node, u"qrKey");
      group.select_count = ReadU32(node, u"selectCount", 1);
      group.list = ReadIdList(node->get_child(u"list"));
      for (uint32_t id : ReadIdList(node->get_child(u"doNotRepeat"))) {
        group.do_not_repeat.insert(id);
      }
      if (group.list.empty() || group.qr_key.empty()) {
        continue;
      }
      out.push_back(std::move(group));
    }
    return out;
  }();
  return groups;
}

const QuestRecurringGroup* QuestRecurringInstance::LoadGroupOf(
    uint32_t quest_id) {
  static const std::flat_map<uint32_t, const QuestRecurringGroup*> index = [] {
    std::flat_map<uint32_t, const QuestRecurringGroup*> map;
    for (const auto& group : LoadGroups()) {
      for (uint32_t id : group.list) {
        map.emplace(id, &group);
      }
    }
    return map;
  }();
  auto it = index.find(quest_id);
  return it == index.end() ? nullptr : it->second;
}

bool QuestRecurringInstance::IsPooled(uint32_t quest_id) {
  return LoadGroupOf(quest_id) != nullptr;
}

bool QuestRecurringInstance::IsDoNotRepeat(uint32_t quest_id) {
  const auto* group = LoadGroupOf(quest_id);
  return group != nullptr && group->do_not_repeat.contains(quest_id);
}

std::u16string QuestRecurringInstance::LoadPeriod(const std::u16string& type) {
  const uint64_t now = NowSeconds();
  char buf[32] = {};
  if (type == u"weekly") {
    std::snprintf(buf, sizeof(buf), "W%llu",
                  static_cast<unsigned long long>(WeekOf(now)));
    return std::u16string(buf, buf + std::strlen(buf));
  }
  const std::time_t stamp = static_cast<std::time_t>(now);
  std::tm* tm = std::gmtime(&stamp);
  if (tm == nullptr) {
    return u"";
  }
  std::snprintf(buf, sizeof(buf), "%04d%02d%02d", tm->tm_year + 1900,
                tm->tm_mon + 1, tm->tm_mday);
  return std::u16string(buf, buf + std::strlen(buf));
}

void QuestRecurringInstance::Reset() { ex_.clear(); }

void QuestRecurringInstance::Load(const std::vector<QuestExSaveData>& entries) {
  ex_.clear();
  for (const auto& entry : entries) {
    ex_[entry.qr_id][entry.key] = entry;
  }
}

std::vector<QuestExSaveData> QuestRecurringInstance::Save() {
  std::vector<QuestExSaveData> out;
  for (const auto& [qr_id, by_key] : ex_) {
    (void)qr_id;
    for (const auto& [key, entry] : by_key) {
      (void)key;
      out.push_back(entry);
    }
  }
  return out;
}

bool QuestRecurringInstance::IsCompleted(uint32_t quest_id) {
  return QuestGameInstance::complete_quests_.contains(U16(quest_id) + u".img");
}

uint32_t QuestRecurringInstance::LoadPick(
    const QuestRecurringGroup& group) {
  auto it = ex_.find(group.qr_id);
  if (it == ex_.end()) {
    return 0;
  }
  auto rec = it->second.find(group.qr_key);
  if (rec == it->second.end()) {
    return 0;
  }
  return ParseId(rec->second.ids);
}

bool QuestRecurringInstance::IsTakenUp(uint32_t quest_id) {
  const std::u16string id = U16(quest_id) + u".img";
  // 已经接下（进行中/已完成）的 pick 保持不变。
  if (QuestGameInstance::progress_quests_.contains(id) ||
      QuestGameInstance::complete_quests_.contains(id)) {
    return true;
  }
  // 现在就能接的也算"已被接下"（参考项目 _is_taken_up）。
  return QuestCheckInstance::CheckStart(id, QuestCheckInstance::kAnyNpc, true) ==
         QuestCheckInstance::kStartOk;
}

uint32_t QuestRecurringInstance::Pick(const QuestRecurringGroup& group,
                                      bool startable_only) {
  std::vector<uint32_t> candidates;
  for (size_t i = 0; i < group.list.size(); ++i) {
    const uint32_t quest_id = group.list[i];
    if (group.do_not_repeat.contains(quest_id)) {
      // 参考项目：一次性问候没做完就用它，做完了改用配对的下一项
      // （"Asking After"）。
      if (!IsCompleted(quest_id)) {
        candidates.push_back(quest_id);
      } else if (i + 1 < group.list.size()) {
        candidates.push_back(group.list[i + 1]);
      }
    } else if (group.do_not_repeat.empty()) {
      candidates.push_back(quest_id);
    }
  }
  if (candidates.empty()) {
    return 0;
  }
  std::vector<uint32_t> startable;
  for (uint32_t quest_id : candidates) {
    const std::u16string id = U16(quest_id) + u".img";
    if (QuestCheckInstance::CheckStart(id, QuestCheckInstance::kAnyNpc, true) ==
        QuestCheckInstance::kStartOk) {
      startable.push_back(quest_id);
    }
  }
  if (startable.empty() && startable_only) {
    return 0;
  }
  const auto& from = startable.empty() ? candidates : startable;
  std::uniform_int_distribution<size_t> dist(0, from.size() - 1);
  return from[dist(RandomGameInstance::gen_)];
}

void QuestRecurringInstance::Refresh() {
  if (refreshing_) {
    return;
  }
  refreshing_ = true;
  for (const auto& group : LoadGroups()) {
    const std::u16string period = LoadPeriod(group.type);
    auto& by_key = ex_[group.qr_id];
    auto it = by_key.find(group.qr_key);
    const bool same_period =
        it != by_key.end() && it->second.period == period;
    uint32_t current = same_period ? ParseId(it->second.ids) : 0;

    if (same_period && current != 0) {
      if (IsTakenUp(current)) {
        continue;  // 这一周期的 pick 已被接下：保持不动
      }
      // 没被接下：只在"现在能接"的范围里重挑；挑不出来就保留旧 pick。
      const uint32_t picked = Pick(group, true);
      if (picked == 0) {
        continue;
      }
      current = picked;
    } else {
      current = Pick(group, false);
    }

    QuestExSaveData entry;
    entry.qr_id = group.qr_id;
    entry.key = group.qr_key;
    entry.ids = U16(current);
    entry.period = period;
    by_key[group.qr_key] = entry;
  }
  refreshing_ = false;
}

bool QuestRecurringInstance::IsOffered(uint32_t quest_id) {
  const auto* group = LoadGroupOf(quest_id);
  if (group == nullptr) {
    return true;
  }
  // 读档后还没刷新过（例如老存档没有 quest-ex）：先补一次。
  if (ex_.find(group->qr_id) == ex_.end()) {
    Refresh();
  }
  return LoadPick(*group) == quest_id;
}

}  // namespace sdlms
