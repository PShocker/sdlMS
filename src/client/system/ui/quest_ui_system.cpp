#include "src/client/system/ui/quest_ui_system.h"

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/npc_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/quest_check_instance.h"
#include "src/client/game_instance/quest_game_instance.h"
#include "src/client/game_instance/quest_recurring_instance.h"
#include "src/client/game/game_npc.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/render/npc_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/component/check_box.h"
#include "src/client/system/ui/component/scroll.h"
#include "src/client/system/ui/component/tab.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/client/system/ui/minimap_ui_system.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system/ui/quest_alarm_ui_system.h"
#include "src/client/system/ui/tooltip_ui_system.h"
#include "src/client/system/ui/window_position_memory.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <wz/Node.h>
#include <wz/Property.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <ctime>
#include <flat_map>
#include <format>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

namespace {

// ---------------------------------------------------------------------------
// Layout constants (maplegd src/ui/quest_window.gd / quest_info_window.gd).
// ---------------------------------------------------------------------------
constexpr int kRowPitch = 20;
constexpr int kRows = 16;
constexpr int kRowTop = 50;
constexpr int kScrollX = 225;
constexpr int kScrollY = 48;
constexpr int kScrollH = 318;
constexpr int kIconX = 10;
constexpr int kCheckX = 10;
constexpr int kNameX = 17;
constexpr int kNameXProgress = 30;
constexpr int kHeaderFillX = 8;
constexpr int kHeaderFillY = 48;
constexpr int kHeaderFillW = 215;
constexpr int kHeaderFillH = 19;
constexpr int kHeaderTextX = 27;
constexpr int kHeaderTextY = 47;
constexpr int kHeaderButtonX = 10;
constexpr int kHeaderButtonY = 50;

constexpr int kPanelX = 245;
constexpr int kPanelW = 305;
constexpr int kPanelH = 396;
constexpr int kDetailClipX = 15;
constexpr int kDetailClipY = 125;
constexpr int kDetailClipW = 270;
constexpr int kDetailClipH = 240;
constexpr int kDetailTextX = 15;
constexpr int kDetailTextW = 265;
constexpr int kDetailScrollX = 287;
constexpr int kDetailScrollY = 122;
constexpr int kDetailScrollH = 244;
constexpr int kSectionGap = 14;
// 进行中任务里，任务简述框与下方正文是同一块内容的两部分，间距收紧一些。
constexpr float kSummaryDescriptionGap = 0.5f;
constexpr int kDetailLine = 18;
// Only whole scroll steps that fit in the 240 px viewport are visible.
constexpr int kDetailPage = kDetailClipH / kDetailLine;

enum class RowState : uint8_t {
  kStartable,
  kInProgress,
  kCompletable,
  kCompleted,
  kTimed,
  kChain,
};

struct Row {
  bool header = false;
  int area = 0;
  int count = 0;
  std::u16string quest_id;
  std::u16string chain;
  RowState state = RowState::kStartable;
};

struct Meta {
  int area = 0;
  int lvmin = 0;
  std::u16string parent;
  bool self_start = false;
  bool has_npc = false;
  bool disable[3] = {false, false, false};
  bool has_interval = false;
  int weekly = 0;
  int monthly = 0;
  int day_by_day = 0;
  bool valid = false;
};

struct Block {
  bool image = false;
  std::u16string value;
  float height = 0;
};

struct Section {
  bool boxed = false;
  int color = 0x333333;
  std::vector<Block> blocks;
  float height = 0;
  // 这一段和下一段之间的间距。默认 kSectionGap；Available 页的
  // "Talk to NPC" 引导行后面紧跟说明，不留空行。
  float gap_after = kSectionGap;
};

std::vector<Row> rows_;
int rows_tab_ = -1;
uint32_t rows_map_ = 0xFFFFFFFF;
// 列表是否需要重建。不再用「500ms 内不重建」的时间缓存：任务状态一变
// （接/交/放弃/进度）或打开面板时显式置脏，下一次 EnsureRows 立即重建。
bool rows_dirty_ = true;

std::flat_map<std::u16string, Meta> metas_;
struct IntCache {
  bool has = false;
  int value = 0;
};
struct StrCache {
  bool has = false;
  std::u16string value;
};
std::flat_map<std::u16string, IntCache> ints_;
std::flat_map<std::u16string, StrCache> strs_;
std::vector<std::u16string> all_quests_;
bool quests_loaded_ = false;

struct Category {
  std::flat_map<int, std::u16string> title;
  std::flat_map<int, uint32_t> color;
  std::vector<int> order;
  uint32_t default_color = 0xFF9CB0C8;
};

std::vector<Section> sections_;
float detail_height_ = 0;
int detail_units_ = 0;
std::u16string detail_header_;
bool detail_kept_ = false;

std::u16string U16(const std::string& s) {
  return {s.begin(), s.end()};
}

std::string Narrow(const std::u16string& s) {
  std::string out;
  out.reserve(s.size());
  for (const char16_t c : s) {
    out.push_back(c < 0x80 ? static_cast<char>(c) : '?');
  }
  return out;
}

std::u16string Num(int value) { return U16(std::to_string(value)); }

uint32_t NumId(const std::u16string& id) {
  std::u16string digits;
  for (const char16_t c : id) {
    if (c >= u'0' && c <= u'9') {
      digits.push_back(c);
    } else if (c == u'.') {
      break;
    }
  }
  if (digits.empty()) {
    return 0;
  }
  try {
    return static_cast<uint32_t>(std::stoul(Narrow(digits)));
  } catch (...) {
    return 0;
  }
}

wz::Node* QuestNode(const std::u16string& id) {
  return QuestGameInstance::LoadQuestNode(id);
}

int ReadI(const std::u16string& id, const std::u16string& path,
          int fallback = 0) {
  const auto key = id + u"/" + path;
  if (auto it = ints_.find(key); it != ints_.end()) {
    return it->second.has ? it->second.value : fallback;
  }
  IntCache cache;
  auto* node = QuestNode(id);
  if (node != nullptr) {
    if (auto* n = node->find(path); n != nullptr && n->type == wz::Type::Int) {
      cache.has = true;
      cache.value = static_cast<wz::Property<int32_t>*>(n)->get();
    }
  }
  const int value = cache.has ? cache.value : fallback;
  ints_.emplace(key, cache);
  return value;
}

std::u16string ReadS(const std::u16string& id, const std::u16string& path) {
  const auto key = id + u"/" + path;
  if (auto it = strs_.find(key); it != strs_.end()) {
    return it->second.value;
  }
  StrCache cache;
  auto* node = QuestNode(id);
  if (node != nullptr) {
    if (auto* n = node->find(path);
        n != nullptr && n->type == wz::Type::String) {
      cache.has = true;
      cache.value = static_cast<wz::Property<std::u16string>*>(n)->get();
    }
  }
  auto value = cache.value;
  strs_.emplace(key, std::move(cache));
  return value;
}

bool HasNode(const std::u16string& id, const std::u16string& path) {
  auto* node = QuestNode(id);
  return node != nullptr && node->find(path) != nullptr;
}

const Meta& MetaOf(const std::u16string& id) {
  if (auto it = metas_.find(id); it != metas_.end()) {
    return it->second;
  }
  Meta m;
  auto* node = QuestNode(id);
  if (node == nullptr) {
    return metas_.emplace(id, m).first->second;
  }
  m.valid = true;
  m.area = ReadI(id, u"QuestInfo/area");
  m.lvmin = ReadI(id, u"Check/0/lvmin");
  m.parent = ReadS(id, u"QuestInfo/parent");
  m.self_start = ReadI(id, u"QuestInfo/selfStart") != 0;
  m.has_npc = HasNode(id, u"Check/0/npc");
  static const char16_t* kDisable[3] = {
      u"QuestInfo/disableAtStartTab",
      u"QuestInfo/disableAtPerformTab",
      u"QuestInfo/disableAtCompleteTab",
  };
  for (int i = 0; i < 3; ++i) {
    m.disable[i] = ReadI(id, kDisable[i]) != 0;
  }
  m.has_interval = HasNode(id, u"Check/0/interval");
  m.weekly = ReadI(id, u"Check/0/weeklyRepeat");
  m.monthly = ReadI(id, u"Check/0/monthlyRepeat");
  m.day_by_day = ReadI(id, u"Check/0/dayByDay");
  return metas_.emplace(id, m).first->second;
}

bool IsExcludedQuest(const std::u16string& id) {
  const uint32_t numeric = NumId(id);
  if (QuestCheckInstance::IsExcluded(numeric)) {
    return true;
  }
  if (ReadI(id, u"info/blocked") != 0) {
    return true;
  }
  return ReadI(id, u"QuestInfo/blocked") != 0;
}

const std::vector<std::u16string>& AllQuests() {
  if (quests_loaded_) {
    return all_quests_;
  }
  quests_loaded_ = true;
  // Trigger the virtual job-intro quests (QuestGameInstance::LoadQuestNode
  // runs EnsureJobIntroQuests); "QuestData" itself only resolves through
  // WzResource, which is what the old LoadAvaliableQuest used.
  QuestGameInstance::LoadQuestNode(u"1000.img");
  auto* root = WzResource::LoadQuestNode(u"QuestData");
  if (root != nullptr) {
    for (const auto& [key, values] : *root->get_children()) {
      all_quests_.push_back(key);
    }
  }
  return all_quests_;
}

const Category& Categories() {
  static const Category category = [] {
    Category c;
    auto* root = WzResource::quest_ != nullptr
                     ? WzResource::quest_->find(u"QuestCategory.img")
                     : nullptr;
    if (root == nullptr) {
      return c;
    }
    for (int i = 0;; ++i) {
      auto* n = root->find(Num(i));
      if (n == nullptr) {
        break;
      }
      auto* cat = n->get_child(u"category");
      auto* title = n->get_child(u"title");
      if (cat != nullptr && cat->type == wz::Type::Int && title != nullptr &&
          title->type == wz::Type::String) {
        c.title[static_cast<wz::Property<int32_t>*>(cat)->get()] =
            static_cast<wz::Property<std::u16string>*>(title)->get();
      }
    }
    auto* groups = root->find(u"group");
    if (groups == nullptr) {
      return c;
    }
    struct Group {
      int key = 0;
      int sort = 0;
      uint32_t color = 0;
      std::vector<int> areas;
    };
    std::vector<Group> list;
    for (const auto& [key, values] : *groups->get_children()) {
      Group g;
      try {
        g.key = std::stoi(Narrow(key));
      } catch (...) {
        g.key = 0;
      }
      auto* node = values.empty() ? nullptr : values[0];
      if (node == nullptr) {
        continue;
      }
      if (auto* sort = node->get_child(u"sort");
          sort != nullptr && sort->type == wz::Type::Int) {
        g.sort = static_cast<wz::Property<int32_t>*>(sort)->get();
      }
      if (auto* color = node->find(u"color/sub");
          color != nullptr && color->type == wz::Type::Int) {
        g.color = static_cast<uint32_t>(
            static_cast<wz::Property<int32_t>*>(color)->get());
      }
      if (auto* sub = node->get_child(u"sub"); sub != nullptr) {
        std::flat_map<int, int> listed;
        for (const auto& [k, v] : *sub->get_children()) {
          (void)k;
          for (auto* area : v) {
            if (area != nullptr && area->type == wz::Type::Int) {
              listed[static_cast<wz::Property<int32_t>*>(area)->get()] = 0;
            }
          }
        }
        for (const auto& [area, _] : listed) {
          g.areas.push_back(area);
          c.color[area] = g.color;
        }
      }
      list.push_back(std::move(g));
    }
    std::ranges::sort(list, [](const Group& a, const Group& b) {
      return a.sort != b.sort ? a.sort < b.sort : a.key < b.key;
    });
    std::flat_set<int> seen;
    for (const auto& g : list) {
      if (g.areas.empty()) {
        continue;
      }
      for (const int area : g.areas) {
        if (!seen.contains(area)) {
          seen.insert(area);
          c.order.push_back(area);
        }
      }
    }
    // The catch-all group (Normal): areas no group lists, by title.
    std::vector<int> rest;
    for (const auto& [area, title] : c.title) {
      (void)title;
      if (!seen.contains(area)) {
        rest.push_back(area);
      }
    }
    std::ranges::sort(rest, [&c](int a, int b) {
      auto ta = c.title.contains(a) ? c.title.at(a) : Num(a);
      auto tb = c.title.contains(b) ? c.title.at(b) : Num(b);
      return ta < tb;
    });
    for (const int area : rest) {
      seen.insert(area);
      c.order.push_back(area);
    }
    for (const Group& g : list) {
      if (g.areas.empty()) {
        c.default_color = g.color;
        break;
      }
    }
    return c;
  }();
  return category;
}

std::u16string AreaTitle(int area) {
  const auto& c = Categories();
  const auto it = c.title.find(area);
  const std::u16string fallback = it != c.title.end() ? it->second : Num(area);
  // 区域标题可被 sdlMS.wz 的 String_cn/String_en.img 覆盖（键：
  // questui/area/<区域 id>），没有翻译时回退到 QuestCategory.img 的 title。
  const std::u16string localized =
      WzResource::LoadMSString(u"questui/area/" + Num(area), u"");
  return localized.empty() ? fallback : localized;
}

uint32_t AreaColor(int area) {
  const auto& c = Categories();
  if (auto it = c.color.find(area); it != c.color.end()) {
    return it->second;
  }
  return c.default_color;
}

std::vector<int> OrderedAreas(const std::flat_map<int, std::vector<Row>>& rows) {
  std::vector<int> out;
  const auto& c = Categories();
  for (const int area : c.order) {
    if (rows.contains(area)) {
      out.push_back(area);
    }
  }
  std::vector<int> rest;
  for (const auto& [area, _] : rows) {
    if (std::ranges::find(out, area) == out.end()) {
      rest.push_back(area);
    }
  }
  std::ranges::sort(rest, [](int a, int b) {
    return AreaTitle(a) < AreaTitle(b);
  });
  out.insert(out.end(), rest.begin(), rest.end());
  return out;
}

bool IsRepeatDone(const std::u16string& id) {
  if (!QuestGameInstance::complete_quests_.contains(id)) {
    return false;
  }
  // maplegd: a pool quest keeps showing (it is picked again each period).
  return QuestRecurringInstance::LoadGroupOf(NumId(id)) == nullptr;
}

bool IsStartable(const std::u16string& id) {
  const Meta& m = MetaOf(id);
  if (!m.self_start && !m.has_npc) {
    return false;
  }
  if (IsRepeatDone(id)) {
    return false;
  }
  return QuestCheckInstance::CheckStart(id, QuestCheckInstance::kAnyNpc) ==
         QuestCheckInstance::kStartOk;
}

// 1 = Available, 2 = Completed, 3 = both (maplegd _completed_tabs).
int CompletedTabs(const std::u16string& id) {
  const Meta& m = MetaOf(id);
  if (QuestRecurringInstance::LoadGroupOf(NumId(id)) != nullptr ||
      m.weekly != 0 || m.monthly != 0 || m.day_by_day == 1) {
    return 1;
  }
  if (!m.has_interval) {
    return 2;
  }
  return 3;
}

bool ShownInTab(const std::u16string& id) {
  const Meta& m = MetaOf(id);
  const int tab = QuestUiSystem::active_tab_;
  if (tab >= 0 && tab < 3 && m.disable[tab]) {
    return false;
  }
  // Maple Island quests leave Available/In Progress off the island.
  if (SceneSystemInstance::map_id_ >= 10000000 && m.area == 1 &&
      (tab == 0 || tab == 1)) {
    return false;
  }
  return true;
}

RowState StartedState(const std::u16string& id) {
  if (QuestCheckInstance::CheckComplete(id, QuestCheckInstance::kAnyNpc) ==
      QuestCheckInstance::kCompleteOk) {
    return RowState::kCompletable;
  }
  if (ReadI(id, u"QuestInfo/timeLimit") > 0) {
    return RowState::kTimed;
  }
  return RowState::kInProgress;
}

std::optional<Row> QuestRow(const std::u16string& id) {
  const int tab = QuestUiSystem::active_tab_;
  Row row;
  row.quest_id = id;
  if (QuestGameInstance::progress_quests_.contains(id)) {
    if (tab != 1) {
      return std::nullopt;
    }
    row.state = StartedState(id);
  } else if (QuestGameInstance::complete_quests_.contains(id)) {
    const bool startable = IsStartable(id);
    const int tabs = startable ? CompletedTabs(id) : 2;
    if (tab == 0 && (tabs & 1) != 0) {
      row.state = RowState::kStartable;
    } else if (tab == 2 && (tabs & 2) != 0) {
      row.state = startable ? RowState::kStartable : RowState::kCompleted;
    } else {
      return std::nullopt;
    }
  } else {
    if (tab != 0 || !IsStartable(id)) {
      return std::nullopt;
    }
    row.state = RowState::kStartable;
  }
  if (!ShownInTab(id)) {
    return std::nullopt;
  }
  return row;
}

std::optional<Row> ChainRow(
    const std::u16string& parent, std::vector<std::u16string> members) {
  std::ranges::sort(members, [](const std::u16string& a,
                                const std::u16string& b) {
    return NumId(a) < NumId(b);
  });
  std::u16string started;
  std::u16string startable;
  int done = 0;
  for (const auto& id : members) {
    if (QuestGameInstance::progress_quests_.contains(id) && started.empty()) {
      started = id;
    } else if (QuestGameInstance::complete_quests_.contains(id)) {
      ++done;
    } else if (startable.empty() && IsStartable(id)) {
      startable = id;
    }
  }
  Row row;
  row.chain = parent;
  switch (QuestUiSystem::active_tab_) {
    case 0:
      if (!started.empty() || startable.empty()) {
        return std::nullopt;
      }
      row.quest_id = startable;
      row.state = RowState::kStartable;
      break;
    case 1:
      if (!started.empty()) {
        row.quest_id = started;
        row.state = StartedState(started) == RowState::kCompletable
                        ? RowState::kCompletable
                        : RowState::kChain;
      } else if (done > 0 && done < static_cast<int>(members.size()) &&
                 startable.empty()) {
        for (const auto& id : members) {
          if (!QuestGameInstance::complete_quests_.contains(id)) {
            row.quest_id = id;
            break;
          }
        }
        row.state = RowState::kChain;
      } else {
        return std::nullopt;
      }
      break;
    case 2:
      if (done < static_cast<int>(members.size())) {
        return std::nullopt;
      }
      row.quest_id = members.back();
      row.state = RowState::kCompleted;
      break;
    default:
      return std::nullopt;
  }
  if (!ShownInTab(row.quest_id)) {
    return std::nullopt;
  }
  return row;
}

void BuildRows() {
  rows_.clear();
  std::flat_map<std::u16string, std::vector<std::u16string>> chains;
  std::vector<std::u16string> singles;
  for (const auto& id : AllQuests()) {
    if (IsExcludedQuest(id)) {
      continue;
    }
    const Meta& m = MetaOf(id);
    if (!m.parent.empty()) {
      chains[m.parent].push_back(id);
    } else {
      singles.push_back(id);
    }
  }
  for (const auto& id : singles) {
    if (auto row = QuestRow(id)) {
      rows_.push_back(*row);
    }
  }
    for (const auto& entry : chains) {
      if (QuestUiSystem::active_tab_ == 2) {
        // Completed 页签：任务链成员按条列出（各自显示 QuestInfo/name），
        // 不再合并成 parent 名称的链行；Available / In Progress 仍保留
        // maplegd 的链行（一行代表当前成员）。
        for (const auto& member : entry.second) {
          if (!QuestGameInstance::complete_quests_.contains(member)) {
            continue;
          }
          if (auto row = QuestRow(member)) {
            rows_.push_back(*row);
          }
        }
      } else if (auto row = ChainRow(entry.first, entry.second)) {
        rows_.push_back(*row);
      }
    }
  std::flat_map<int, std::vector<Row>> by_area;
  for (const auto& row : rows_) {
    by_area[MetaOf(row.quest_id).area].push_back(row);
  }
  // 折叠区域只是把行藏起来，detail 仍应保留；只有任务真的不在本页签的列表
  // 里时才关闭 detail。
  bool detail_listed = false;
  if (QuestUiSystem::detail_ && !QuestUiSystem::detail_quest_.empty()) {
    for (const auto& row : rows_) {
      if (!row.header && row.quest_id == QuestUiSystem::detail_quest_) {
        detail_listed = true;
        break;
      }
    }
  }
  const int tab = QuestUiSystem::active_tab_;
  const auto compare = [tab](const Row& a, const Row& b) {
    if (tab == 2) {
      const auto at = QuestGameInstance::complete_quests_.contains(a.quest_id)
                          ? QuestGameInstance::complete_quests_.at(a.quest_id)
                                .complete_time
                          : 0;
      const auto bt = QuestGameInstance::complete_quests_.contains(b.quest_id)
                          ? QuestGameInstance::complete_quests_.at(b.quest_id)
                                .complete_time
                          : 0;
      if (at != bt) {
        return at < bt;
      }
    }
    const int la = MetaOf(a.quest_id).lvmin;
    const int lb = MetaOf(b.quest_id).lvmin;
    if (la != lb) {
      return la > lb;
    }
    return NumId(a.quest_id) < NumId(b.quest_id);
  };
  rows_.clear();
  for (const int area : OrderedAreas(by_area)) {
    auto& area_rows = by_area[area];
    std::ranges::sort(area_rows, compare);
    Row header;
    header.header = true;
    header.area = area;
    header.count = static_cast<int>(area_rows.size());
    rows_.push_back(header);
    if (QuestUiSystem::disable_fold_.contains(area)) {
      continue;
    }
    for (const auto& row : area_rows) {
      rows_.push_back(row);
    }
  }
  rows_tab_ = QuestUiSystem::active_tab_;
  rows_map_ = SceneSystemInstance::map_id_;
  rows_dirty_ = false;
  QuestUiSystem::pages_[0] =
      std::clamp(QuestUiSystem::pages_[0], 0,
                 std::max(0, static_cast<int>(rows_.size()) - kRows));
  // The detail closes only when its quest is no longer listed in this tab.
  if (QuestUiSystem::detail_ && !QuestUiSystem::detail_quest_.empty() &&
      !detail_listed) {
    QuestUiSystem::detail_ = false;
  }
}

void EnsureRows() {
  if (!rows_dirty_ && rows_tab_ == QuestUiSystem::active_tab_ &&
      rows_map_ == SceneSystemInstance::map_id_) {
    return;
  }
  BuildRows();
}

// --- icons ---------------------------------------------------------------

struct IconFrames {
  SDL_Texture* single = nullptr;
  std::vector<SDL_Texture*> frames;
  std::vector<int> delays;
};

int ReadFrameDelay(wz::Node* frame) {
  auto* delay = frame->get_child(u"delay");
  if (delay != nullptr && delay->type == wz::Type::Int) {
    return static_cast<wz::Property<int32_t>*>(delay)->get();
  }
  return 100;
}

SDL_Texture* RealTexture(wz::Node* node) {
  auto* texture = node == nullptr ? nullptr : WzResource::LoadTexture(node);
  if (texture == nullptr || (texture->w <= 1 && texture->h <= 1)) {
    return nullptr;
  }
  return texture;
}

const IconFrames& Icon(const std::u16string& name) {
  static std::flat_map<std::u16string, IconFrames> cache;
  if (auto it = cache.find(name); it != cache.end()) {
    return it->second;
  }
  IconFrames data;
  auto* node = WzResource::ui_->find(u"Quest.img/Quest/icon/" + name);
  if (node != nullptr) {
    if (node->type == wz::Type::Canvas) {
      data.single = RealTexture(node);
    } else {
      for (int i = 0;; ++i) {
        auto* frame = node->find(Num(i));
        if (frame == nullptr) {
          break;
        }
        auto* texture = RealTexture(frame);
        if (texture == nullptr && data.frames.empty()) {
          break;
        }
        data.frames.push_back(texture);
        data.delays.push_back(ReadFrameDelay(frame));
      }
    }
  }
  return cache.emplace(name, std::move(data)).first->second;
}

SDL_Texture* FrameTexture(const IconFrames& frames) {
  if (frames.frames.empty()) {
    return nullptr;
  }
  int total = 0;
  for (const int delay : frames.delays) {
    total += std::max(delay, 1);
  }
  if (total <= 0) {
    return frames.frames[0];
  }
  int at = static_cast<int>(Window::dt_now_ % total);
  for (size_t i = 0; i < frames.frames.size(); ++i) {
    at -= std::max(frames.delays[i], 1);
    if (at < 0) {
      return frames.frames[i];
    }
  }
  return frames.frames.back();
}

const IconFrames& StateIcon(RowState state, const std::u16string& id,
                            bool& animated, int& drop) {
  static const IconFrames kEmpty;
  animated = false;
  drop = 0;
  switch (state) {
    case RowState::kStartable:
      if (QuestUiSystem::read_quests_.contains(id)) {
        return Icon(u"icon0");
      }
      animated = true;
      drop = 2;
      return Icon(u"icon5");
    case RowState::kInProgress:
      animated = true;
      drop = 4;
      return Icon(u"icon2");
    case RowState::kCompletable:
      animated = true;
      drop = 2;
      return Icon(u"icon3");
    case RowState::kCompleted: {
      static const std::u16string kIcon4 = u"icon4";
      const auto& icon4 = Icon(kIcon4);
      if (icon4.single != nullptr || !icon4.frames.empty()) {
        return icon4;
      }
      // The 095 UI pack has no icon4: fall back to the completion sparkle.
      animated = true;
      drop = 4;
      return Icon(u"icon6");
    }
    case RowState::kTimed:
      animated = true;
      drop = 4;
      return Icon(u"icon7");
    case RowState::kChain:
      animated = true;
      drop = 4;
      return Icon(u"icon8");
  }
  return kEmpty;
}

// --- text helpers --------------------------------------------------------

std::u16string CutToWidth(std::u16string text, float width) {
  if (Freetype::LoadW(text) <= width) {
    return text;
  }
  static const std::u16string kDots = u"...";
  const float dots = Freetype::LoadW(kDots);
  std::u16string out;
  float used = dots;
  for (const char16_t c : text) {
    const float w = Freetype::LoadW(std::u16string(1, c));
    if (used + w > width) {
      break;
    }
    out.push_back(c);
    used += w;
  }
  return out + kDots;
}

float DetailScale() {
  return 1.3f;
}

float TextHeight(const std::u16string& text) {
  Freetype::LoadSize(12);
  return Freetype::LoadRh(text, kDetailTextW, DetailScale(), std::nullopt);
}

std::u16string Pad(int width, uint32_t value) {
  return U16(std::format("{:0{}d}", value, width));
}

std::u16string QuestProgressText(uint64_t token) {
  const uint32_t quest_id = static_cast<uint32_t>(token / 10);
  const int index = static_cast<int>(token % 10) - 1;
  const std::u16string key = Num(quest_id) + u".img";
  auto* node = QuestGameInstance::LoadQuestNode(key);
  if (node == nullptr || index < 0) {
    return u"";
  }
  auto* mob = node->find(u"Check/1/mob/" + Num(index));
  if (mob == nullptr) {
    return u"";
  }
  int mob_id = 0;
  int need = 0;
  if (auto* id = mob->get_child(u"id");
      id != nullptr && id->type == wz::Type::Int) {
    mob_id = static_cast<wz::Property<int32_t>*>(id)->get();
  }
  if (auto* count = mob->get_child(u"count");
      count != nullptr && count->type == wz::Type::Int) {
    need = static_cast<wz::Property<int32_t>*>(count)->get();
  }
  uint32_t killed = 0;
  if (auto it = QuestGameInstance::progress_quests_.find(key);
      it != QuestGameInstance::progress_quests_.end()) {
    if (auto m = it->second.mob.find(Pad(7, mob_id)); m != it->second.mob.end()) {
      killed = m->second.count;
    }
  }
  return Num(killed) + u" / " + Num(need);
}

bool IsDigit(char16_t c) { return c >= u'0' && c <= u'9'; }

std::u16string Substitute(const std::u16string& text) {
  // QuestInfo 的 summary 文本把换行写成字面 "\n"（反斜杠 + n），先归一化。
  // 字面 "\r\n" 也只算一次换行，避免两个物品之间多出空行。
  std::u16string src;
  src.reserve(text.size());
  for (size_t i = 0; i < text.size(); ++i) {
    const char16_t c = text[i];
    if (c == u'\r') {
      src.push_back(u'\n');
      if (i + 1 < text.size() && text[i + 1] == u'\n') {
        ++i;
      }
      continue;
    }
    if (c == u'\n') {
      src.push_back(u'\n');
      continue;
    }
    if (c == u'\\' && i + 1 < text.size() &&
        (text[i + 1] == u'n' || text[i + 1] == u'r')) {
      if (text[i + 1] == u'r' && i + 3 < text.size() &&
          text[i + 2] == u'\\' && text[i + 3] == u'n') {
        src.push_back(u'\n');
        i += 3;
      } else {
        src.push_back(u'\n');
        ++i;
      }
      continue;
    }
    src.push_back(text[i]);
  }

  std::u16string out;
  for (size_t i = 0; i < src.size();) {
    if (src[i] != u'#') {
      out.push_back(src[i++]);
      continue;
    }
    if (i + 1 >= src.size()) {
      out.push_back(u'#');
      break;
    }
    const char16_t code = src[i + 1];
    if (code == u'#') {
      out.push_back(u'#');
      i += 2;
      continue;
    }
    if (code == u'q' && src.compare(i, 12, u"#questorder") == 0) {
      const size_t end = src.find(u'#', i + 1);
      i = end == std::u16string::npos ? src.size() : end + 1;
      continue;
    }
    // 只有这几个码才是 "#<code><digits>[:]#" 引用；别的码后面跟数字时数字是正文，
    // 例如 "#b10级#k"：'#b' 是蓝色、'10级' 要原样留给下文字（maplegd 的
    // DialogText 也是把颜色码当成两个字符的 token）。
    const bool ref_code = code == u'o' || code == u'p' || code == u'm' ||
                          code == u't' || code == u'z' || code == u'c' ||
                          code == u'a' || code == u'i';
    // #<code><digits>[:]#
    size_t digits_end = i + 2;
    while (digits_end < src.size() && IsDigit(src[digits_end])) {
      ++digits_end;
    }
    if (ref_code && digits_end > i + 2) {
      size_t next = digits_end;
      if (next < src.size() && src[next] == u':') {
        ++next;
      }
      if (next < src.size() && src[next] == u'#') {
        ++next;
      }
      uint64_t value = 0;
      try {
        value = std::stoull(Narrow(src.substr(i + 2, digits_end - i - 2)));
      } catch (...) {
        value = 0;
      }
      switch (code) {
        case u'o':
          out += MobGameInstance::LoadMobName(Pad(7, value));
          break;
        case u'p':
          out += NpcGameInstance::LoadNpcText(U16(std::to_string(value)),
                                              u"name");
          break;
        case u'm':
          out += MinimapUiSystem::LoadMapName(value).map_name;
          break;
        case u't':
        case u'z':
          out += ItemGameInstance::LoadItemText(Pad(8, value), u"name");
          break;
        case u'c':
          out += Num(static_cast<int>(PackageGameInstance::LoadItemNum(
              Pad(8, value))));
          break;
        case u'a':
          out += QuestProgressText(value);
          break;
        case u'i':
          out += u"#i" + Pad(7, value) + u"#";
          break;
        default:
          break;
      }
      i = next;
      continue;
    }
    // 颜色 / 加粗等单字符控制码原样保留给 DrawRstr。
    if (code == u'b' || code == u'k' || code == u'r' || code == u'e' ||
        code == u'n' || code == u'l' || code == u'c') {
      out.append(src, i, 2);
      i += 2;
      continue;
    }
    // 其余未知的 #xx 码：连同后面的 token 一起丢掉。
    const size_t end = src.find(u'#', i + 1);
    if (end == std::u16string::npos) {
      break;
    }
    i = end + 1;
  }
  return out;
}

// WZ 里部分 QuestInfo 文本（例如 10303 的 demandSummary）以换行结尾。
// DrawRstr 会把末尾换行后的空行也计入高度，导致摘要框底部多出一整行空白；
// 这里只去掉结尾的排版换行，正文中间的换行保持不变。
std::u16string TrimTrailingLineBreaks(std::u16string text) {
  while (!text.empty() &&
         (text.back() == u'\n' || text.back() == u'\r')) {
    text.pop_back();
  }
  return text;
}

SDL_Texture* SummaryIcon(const std::u16string& name) {
  auto* node =
      WzResource::ui_->find(u"Quest.img/Quest/quest_info/summary_icon/" + name);
  return RealTexture(node);
}

std::u16string ChainTip(const std::u16string& id) {
  const auto parent = ReadS(id, u"QuestInfo/parent");
  if (parent.empty()) {
    return u"";
  }
  int total = 0;
  int done = 0;
  for (const auto& member : AllQuests()) {
    if (ReadS(member, u"QuestInfo/parent") != parent) {
      continue;
    }
    ++total;
    if (QuestGameInstance::complete_quests_.contains(member)) {
      ++done;
    }
  }
  return WzResource::LoadMSString(u"questui/t0", u"Chain Quest ( ") +
         Num(done) + WzResource::LoadMSString(u"questui/sep", u" / ") +
         Num(total) + WzResource::LoadMSString(u"questui/end", u" )");
}

void AddTextSection(std::vector<Block> blocks, int color, bool boxed) {
  Section section;
  section.boxed = boxed;
  section.color = color;
  for (auto& block : blocks) {
    if (!block.image) {
      block.height = TextHeight(block.value);
    }
    section.height += block.height + 2.0f;
  }
  if (boxed) {
    section.height += 4.0f + 6.0f;
  }
  section.blocks = std::move(blocks);
  sections_.push_back(std::move(section));
}

Block TextBlock(std::u16string text) {
  Block b;
  b.value = std::move(text);
  return b;
}

Block ImageBlock(std::u16string name) {
  Block b;
  b.image = true;
  b.value = std::move(name);
  auto* texture = SummaryIcon(b.value);
  b.height = texture == nullptr ? 0.0f : static_cast<float>(texture->h);
  return b;
}

}  // namespace

void QuestUiSystem::InvalidateRows() { rows_dirty_ = true; }

// ---------------------------------------------------------------------------
// Rows
// ---------------------------------------------------------------------------

UIComponents& QuestUiSystem::GetComponent() {
  components_.clear();
  EnsureRows();
  std::vector<wz::Node*> buttons_nodes = {
      WzResource::ui_->find(u"Basic.img/BtClose"),
      WzResource::ui_->find(u"Quest.img/Quest/list/BtDetail"),
  };
  std::vector<SDL_FRect> buttons_rect = {
      SDL_FRect{227, 6, 12, 12},
      SDL_FRect{183, 374, 57, 17},
  };
  std::vector<Button::Callback> callbacks = {
      EventButtonClose,
      EventButtonDetail,
  };
  std::vector<bool> enabled = {true, detail_};
    if (detail_ && active_tab_ != 0) {
      buttons_nodes.push_back(WzResource::ui_->find(u"Basic.img/BtHide"));
      buttons_rect.push_back(SDL_FRect{530, 6, 13, 12});
    callbacks.push_back(EventButtonHide);
    enabled.push_back(active_tab_ != 0);
  }
  if (detail_ && !detail_quest_.empty() && active_tab_ == 1) {
    // 任务帮助按钮始终可用：任务已经在助手里（原本会禁用）或助手已满
    // （原本不显示）时，也要能强制打开任务助手。
    buttons_nodes.push_back(
        WzResource::ui_->find(u"Quest.img/Quest/quest_info/BtArlim"));
    buttons_rect.push_back(SDL_FRect{406, 374, 77, 17});
    callbacks.push_back(EventButtonAlarm);
    enabled.push_back(true);
    buttons_nodes.push_back(
        WzResource::ui_->find(u"Quest.img/Quest/quest_info/BtGiveup"));
    buttons_rect.push_back(SDL_FRect{488, 374, 57, 17});
    callbacks.push_back(EventButtonGiveup);
    enabled.push_back(true);
  }
  for (size_t i = 0; i < buttons_nodes.size(); ++i) {
    SDL_FRect rect = buttons_rect[i];
    rect.x += pos_.x;
    rect.y += pos_.y;
    rect.x = static_cast<int>(rect.x);
    rect.y = static_cast<int>(rect.y);
    components_.push_back(Button{
        .node = buttons_nodes[i],
        .rect = rect,
        .callback = callbacks[i],
        .enable = enabled[i],
        .focused = CursorGameInstance::cursor_ui_ == Render &&
                   !CursorGameInstance::modal_overlay_,
    });
  }

  const static auto tab_node = WzResource::ui_->find(u"Quest.img/Quest/list/Tab");
  std::vector<SDL_FRect> tab_rects;
  for (uint8_t i = 0; i < 3; i++) {
    tab_rects.push_back(SDL_FRect{static_cast<float>(int(pos_.x + 6 + i * 72)),
                                  static_cast<float>(int(pos_.y + 24)), 72,
                                  19});
  }
  components_.push_back(
      Tab{tab_node, u"enabled", u"disabled", tab_rects, active_tab_});

  const auto cursor_in = CursorGameInstance::cursor_ui_;
  const bool top =
      cursor_in == Render && CursorGameInstance::modal_overlay_ == nullptr;
  int scroll_ord = 0;
  list_scroll_ord_ = -1;
  detail_scroll_ord_ = -1;

  const SDL_FPoint list_lt{static_cast<float>(kScrollX),
                           static_cast<float>(kScrollY)};
  if (!rows_.empty()) {
    Scroll vscr(static_cast<uint32_t>(std::max(pages_[0], 0)),
                static_cast<uint32_t>(rows_.size()), kScrollH, kRows);
    vscr.pos = {static_cast<float>(int(pos_.x + list_lt.x)),
                static_cast<float>(int(pos_.y + list_lt.y))};
    vscr.top = top;
    components_.push_back(vscr);
    list_scroll_ord_ = scroll_ord++;
  }

  if (detail_ && !detail_quest_.empty()) {
    Scroll detail_vscr(
        static_cast<uint32_t>(std::max(pages_[1], 0)),
        static_cast<uint32_t>(std::max(detail_units_, kDetailPage)),
        kDetailScrollH, kDetailPage);
    detail_vscr.pos = {static_cast<float>(int(pos_.x + kPanelX + kDetailScrollX)),
                       static_cast<float>(int(pos_.y + kDetailScrollY))};
    detail_vscr.top = top;
    components_.push_back(detail_vscr);
    detail_scroll_ord_ = scroll_ord++;
  }
  return components_;
}

void QuestUiSystem::RenderHeader(int area, int count, int y) {
  const uint32_t color = 0x9AB0CB;
  SDL_FRect fill{static_cast<float>(pos_.x + kHeaderFillX),
                 static_cast<float>(pos_.y + kHeaderFillY + y),
                 static_cast<float>(kHeaderFillW),
                 static_cast<float>(kHeaderFillH)};
  SDL_SetRenderDrawColor(Window::renderer_, (color >> 16) & 0xFF,
                         (color >> 8) & 0xFF, color & 0xFF, 255);
  Window::FillRect(&fill);

  const bool collapsed = disable_fold_.contains(area);
  auto* node = WzResource::ui_->find(collapsed ? u"Basic.img/BtMax"
                                               : u"Basic.img/BtMin");
  auto* texture =
      node == nullptr ? nullptr : WzResource::LoadTexture(node->find(u"normal/0"));
  auto* icon0 =
      WzResource::LoadTexture(WzResource::ui_->find(u"Quest.img/Quest/icon/icon0"));
  const float button_w = icon0 == nullptr ? 13.0f : icon0->w;
  const float button_h = icon0 == nullptr ? 14.0f : icon0->h;
  if (texture != nullptr) {
    SDL_FRect button{static_cast<float>(pos_.x + kHeaderButtonX),
                     static_cast<float>(pos_.y + kHeaderButtonY + y),
                     button_w, button_h};
    Window::Render(texture, nullptr, &button);
  }

  std::u16string text = AreaTitle(area) + u" (" + Num(count) + u")";
  Freetype::LoadSize(12);
  Freetype::LoadBold(false);
  Freetype::LoadColor(255, 255, 255, 255);
  Freetype::DrawLine(text, pos_.x + kHeaderTextX, pos_.y + kHeaderTextY + y);
}

void QuestUiSystem::RenderQuestRow(int row_index, int y) {
  const Row& row = rows_[row_index];
  const std::u16string& id = row.quest_id;
  const float px = pos_.x + kIconX;
  const float py = pos_.y + 50.0f + y;
  const bool progress = active_tab_ == 1;
  const int str_left = progress ? kNameXProgress : kNameX;
  const bool selected = !detail_quest_.empty() && row.quest_id == detail_quest_;

  if (selected) {
    SDL_FRect select{px + str_left - 2, py - 2,
                     static_cast<float>(215 - str_left), 18};
    SDL_SetRenderDrawColor(Window::renderer_, 51, 100, 148, 255);
    Window::FillRect(&select);
  }

  if (progress) {
    const bool on = QuestAlarmUiSystem::Contains(id);
    const bool enabled = on || QuestAlarmUiSystem::CanAdd(id);
    const int frame = (on ? 1 : 0) + (enabled ? 0 : 2);
    auto* box = WzResource::ui_->find(u"Basic.img/CheckBox/0/" + Num(frame));
    auto* texture = box == nullptr ? nullptr : WzResource::LoadTexture(box);
    if (texture != nullptr) {
      SDL_FRect check{px, py, static_cast<float>(texture->w),
                      static_cast<float>(texture->h)};
      Window::Render(texture, nullptr, &check);
    }
  }

  bool animated = false;
  int drop = 0;
  const auto& icon = StateIcon(row.state, id, animated, drop);
  SDL_Texture* texture = animated ? FrameTexture(icon) : icon.single;
  if (texture != nullptr) {
    const float icon_x = progress ? px + 12.0f : px;
    SDL_FRect icon_rect{icon_x, py, static_cast<float>(texture->w),
                        static_cast<float>(texture->h)};
    Window::Render(texture, nullptr, &icon_rect);
  }

  Freetype::LoadSize(12);
  const std::u16string prefix = ReadS(id, u"QuestInfo/type");
  float x = px + str_left;
  if (!prefix.empty()) {
    Freetype::LoadBold(true);
    Freetype::LoadColor(0xFF, 0x20, 0x20, 255);
    Freetype::DrawLine(prefix, x, py - 3);
    x += Freetype::LoadW(prefix) + 3.0f;
  }
  std::u16string name = row.chain.empty() ? ReadS(id, u"QuestInfo/name")
                                          : row.chain;
  Freetype::LoadBold(false);
  if (name.size() > 26) {
    name = name.substr(0, 26) + u"...";
  }
  Freetype::LoadColor(selected ? 255 : 0, selected ? 255 : 0,
                      selected ? 255 : 0, 255);
  Freetype::DrawLine(name, x, py - 3);
}

void QuestUiSystem::RenderRows() {
  if (rows_.empty()) {
    const char16_t* notice_path = u"Quest.img/Quest/list/notice0";
    if (active_tab_ == 1) {
      notice_path = u"Quest.img/Quest/list/notice1";
    } else if (active_tab_ == 2) {
      notice_path = u"Quest.img/Quest/list/notice2";
    }
    auto* notice_node = WzResource::ui_->find(notice_path);
    if (notice_node == nullptr) {
      return;
    }
    auto* texture = WzResource::LoadTexture(notice_node);
    if (texture == nullptr) {
      return;
    }
    const auto origin = WzResource::LoadFpoint(notice_node->get_child(u"origin"));
    SDL_FRect rect{pos_.x - origin.x, pos_.y - origin.y,
                   static_cast<float>(texture->w),
                   static_cast<float>(texture->h)};
    Window::Render(texture, nullptr, &rect);
    return;
  }
  const int first = std::clamp(pages_[0], 0,
                               std::max(0, static_cast<int>(rows_.size()) -
                                              kRows));
  for (int line = 0; line < kRows; ++line) {
    const int index = first + line;
    if (index >= static_cast<int>(rows_.size())) {
      break;
    }
    if (rows_[index].header) {
      RenderHeader(rows_[index].area, rows_[index].count, line * kRowPitch);
    } else {
      RenderQuestRow(index, line * kRowPitch);
    }
  }
}

// ---------------------------------------------------------------------------
// Detail
// ---------------------------------------------------------------------------

void QuestUiSystem::BuildDetail() {
  sections_.clear();
  detail_height_ = 0;
  detail_units_ = 0;
  detail_header_ = u"";
  if (!detail_ || detail_quest_.empty()) {
    return;
  }
  const std::u16string& id = detail_quest_;
  const int tab = active_tab_;
  const Meta& meta = MetaOf(id);
  const bool completed = QuestGameInstance::complete_quests_.contains(id);
  if (tab == 2 && completed) {
    const uint64_t when =
        QuestGameInstance::complete_quests_.at(id).complete_time;
    const std::time_t t = static_cast<std::time_t>(when);
    std::tm tm{};
    if (const std::tm* local = std::localtime(&t); local != nullptr) {
      tm = *local;
    }
    char buf[32] = {};
    std::snprintf(buf, sizeof buf, "Completed on %04d/%02d/%02d",
                  tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
    detail_header_ = U16(buf);
  } else if (meta.lvmin > 0) {
    detail_header_ = WzResource::LoadMSString(u"questui/t1", u"Level ") +
                     Num(meta.lvmin) + u"+";
  } else {
    detail_header_ = WzResource::LoadMSString(u"questui/t2", u"No limit");
  }
  // Match the earlier quest UI: show the quest id after the level line.
  detail_header_ += u" (" + id + u")";

  const int text_color = tab == 1 ? 0x333333 : 0x666666;
  if (tab == 0 && !meta.self_start && meta.has_npc) {
    const int npc = ReadI(id, u"Check/0/npc");
    if (npc != 0) {
      const auto name = NpcGameInstance::LoadNpcText(Pad(7, npc), u"name");
      AddTextSection({TextBlock(WzResource::LoadMSString(
                                    u"questui/t3", u"#e#b! Talk to NPC ") +
                                name + u"#k#n")},
                     0x0000C1, false);
      // 引导行和下面的任务说明是同一块正文，去掉中间的 section 空行。
      sections_.back().gap_after = 0.0f;
    }
  }

  if (tab == 1) {
    std::vector<Block> blocks;
    const auto summary =
        TrimTrailingLineBreaks(Substitute(ReadS(id, u"QuestInfo/summary")));
    const auto demand = TrimTrailingLineBreaks(
        Substitute(ReadS(id, u"QuestInfo/demandSummary")));
    const auto place = TrimTrailingLineBreaks(
        Substitute(ReadS(id, u"QuestInfo/placeSummary")));
    const auto reward = TrimTrailingLineBreaks(
        Substitute(ReadS(id, u"QuestInfo/rewardSummary")));
    if (!summary.empty() || !demand.empty()) {
      blocks.push_back(ImageBlock(u"summary"));
      if (!summary.empty()) {
        blocks.push_back(TextBlock(summary));
      }
      if (!demand.empty()) {
        blocks.push_back(TextBlock(demand));
      }
    }
    if (!place.empty()) {
      blocks.push_back(TextBlock(u" "));
      blocks.push_back(ImageBlock(u"map"));
      blocks.push_back(TextBlock(place));
    }
    if (!reward.empty()) {
      blocks.push_back(TextBlock(u" "));
      blocks.push_back(ImageBlock(u"reward"));
      blocks.push_back(TextBlock(reward));
    }
    if (!blocks.empty()) {
      AddTextSection(std::move(blocks), 0x333333, true);
      sections_.back().gap_after = kSummaryDescriptionGap;
    }
  }

  const auto description = TrimTrailingLineBreaks(
      Substitute(ReadS(id, u"QuestInfo/" + Num(tab))));
  if (!description.empty()) {
    AddTextSection({TextBlock(description)}, text_color, false);
  }

  if (tab == 2) {
    const auto reward = TrimTrailingLineBreaks(
        Substitute(ReadS(id, u"QuestInfo/rewardSummary")));
    if (!reward.empty()) {
      AddTextSection({TextBlock(reward)}, 0x333333, true);
    }
  }

  for (size_t i = 0; i < sections_.size(); ++i) {
    detail_height_ += sections_[i].height;
    if (i > 0) {
      detail_height_ += sections_[i - 1].gap_after;
    }
  }
  // 滚动条只在内容真正超过视口时启用；kDetailPage 是可见的行步数，
  // 不是总行数，否则 240 px 视口里只有 13 步却按 16 步判断，会灰掉。
  const float overflow =
      std::max(0.0f, detail_height_ - static_cast<float>(kDetailClipH));
  detail_units_ =
      kDetailPage + static_cast<int>(std::ceil(overflow / kDetailLine));
  (void)id;
  (void)tab;
}

void QuestUiSystem::RenderQuestDetail() {
  if (!detail_ || detail_quest_.empty()) {
    return;
  }
  const std::u16string& id = detail_quest_;

  // Quest name (31, 36) white bold, cut to 19 characters.
  Freetype::LoadSize(12);
  Freetype::LoadBold(true);
  Freetype::LoadColor(255, 255, 255, 255);
  std::u16string name = ReadS(id, u"QuestInfo/name");
  if (name.size() > 19) {
    name = name.substr(0, 19) + u"...";
  }
  Freetype::DrawLine(name, pos_.x + kPanelX + 31, pos_.y + 36);

  // Level / completion line at (24, 70).
  Freetype::LoadBold(false);
  Freetype::DrawLine(detail_header_, pos_.x + kPanelX + 24, pos_.y + 70);

  const int scroll = std::clamp(pages_[1], 0,
                                std::max(0, detail_units_ - kDetailPage));
  SDL_Rect clip{static_cast<int>(pos_.x) + kPanelX + kDetailClipX,
                static_cast<int>(pos_.y) + kDetailClipY, kDetailClipW,
                kDetailClipH};
  SDL_SetRenderClipRect(Window::renderer_, &clip);
  const float scale = DetailScale();
  float y = static_cast<float>(pos_.y + kDetailClipY) -
            static_cast<float>(scroll * kDetailLine);
  for (const auto& section : sections_) {
    float text_y = y;
    if (section.boxed) {
      auto* top =
          WzResource::ui_->find(u"Quest.img/Quest/quest_info/summary_pattern/t");
      auto* middle =
          WzResource::ui_->find(u"Quest.img/Quest/quest_info/summary_pattern/c");
      auto* bottom =
          WzResource::ui_->find(u"Quest.img/Quest/quest_info/summary_pattern/b");
      auto* top_t = top == nullptr ? nullptr : WzResource::LoadTexture(top);
      auto* mid_t = middle == nullptr ? nullptr : WzResource::LoadTexture(middle);
      auto* bot_t = bottom == nullptr ? nullptr : WzResource::LoadTexture(bottom);
      if (top_t != nullptr && mid_t != nullptr && bot_t != nullptr) {
        const float bottom_y = y + section.height - bot_t->h;
        SDL_FRect t_rect{pos_.x + kPanelX + kDetailClipX, y,
                         static_cast<float>(top_t->w),
                         static_cast<float>(top_t->h)};
        Window::Render(top_t, nullptr, &t_rect);
        SDL_FRect c_rect{pos_.x + kPanelX + kDetailClipX, y + 4,
                         static_cast<float>(mid_t->w),
                         std::max(0.0f, bottom_y - y - 4)};
        Window::RenderTiled(mid_t, nullptr, 1.0f, &c_rect);
        SDL_FRect b_rect{pos_.x + kPanelX + kDetailClipX, bottom_y,
                         static_cast<float>(bot_t->w),
                         static_cast<float>(bot_t->h)};
        Window::Render(bot_t, nullptr, &b_rect);
      }
      text_y = y + 4;
    }
    int color = section.color;
    for (const auto& block : section.blocks) {
      if (block.image) {
        auto* texture = SummaryIcon(block.value);
        if (texture != nullptr) {
          SDL_FRect image_rect{pos_.x + kPanelX + kDetailTextX + 1,
                               text_y + 1,
                               static_cast<float>(texture->w),
                               static_cast<float>(texture->h)};
          Window::Render(texture, nullptr, &image_rect);
        }
      } else {
        Freetype::LoadSize(12);
        Freetype::LoadColor((color >> 16) & 0xFF, (color >> 8) & 0xFF,
                            color & 0xFF, 255);
        Freetype::DrawRstr(block.value, pos_.x + kPanelX + kDetailTextX + 1,
                           text_y + 1, kDetailTextW, scale, std::nullopt);
      }
      text_y += block.height + 2.0f;
    }
    y += section.height + section.gap_after;
  }
  SDL_SetRenderClipRect(Window::renderer_, nullptr);

  // Portrait: start NPC, else the completing NPC, else 9010000.
  int npc = ReadI(id, u"Check/0/npc");
  if (active_tab_ != 0) {
    const int complete_npc = ReadI(id, u"Check/1/npc");
    if (complete_npc != 0) {
      npc = complete_npc;
    }
  }
  if (npc == 0) {
    npc = 9010000;
  }
  GameNpc game_npc;
  game_npc.id = Pad(7, npc);
  game_npc.action = u"stand";
  game_npc.ani_index = 0;
  const auto& camera = CameraGameInstance::camera_;
  game_npc.pos.x = camera.x + pos_.x + kPanelX + 243;
  game_npc.pos.y = camera.y + pos_.y + 115;
  NpcRenderSystem::RenderNpc(game_npc);

  if (CursorGameInstance::cursor_ui_ != Render ||
      CursorGameInstance::modal_overlay_) {
    return;
  }
  const auto& mouse = Window::mouse_pos_;
  const SDL_FRect portrait{pos_.x + kPanelX + 243 - 40, pos_.y + 115 - 90, 80,
                           90};
  if (SDL_PointInRectFloat(&mouse, &portrait)) {
    const auto npc_name = NpcGameInstance::LoadNpcText(Pad(7, npc), u"name");
    if (!npc_name.empty()) {
      TooltipUiSystem::RenderStr(npc_name, mouse.x + 20, mouse.y + 20);
      return;
    }
  }
  if (active_tab_ == 1) {
    const SDL_FRect text_area{pos_.x + kPanelX + kDetailClipX,
                              pos_.y + kDetailClipY,
                              static_cast<float>(kDetailClipW),
                              static_cast<float>(kDetailClipH)};
    if (SDL_PointInRectFloat(&mouse, &text_area)) {
      const auto chain = ChainTip(id);
      if (!chain.empty()) {
        TooltipUiSystem::RenderStr(chain, mouse.x + 20, mouse.y + 20);
        return;
      }
    }
    const SDL_FRect alarm_button{pos_.x + 406, pos_.y + 374, 77, 17};
    if (SDL_PointInRectFloat(&mouse, &alarm_button)) {
      auto tip = WzResource::LoadStringNode(
          u"ToolTipHelp.img/Game/Button/QuestAlarm/Desc");
      std::u16string text = WzResource::LoadMSString(
          u"questui/t4",
          u"Click the Quest Helper button to track the currently selected "
          u"quest. Up to 5 quests can be tracked at once.");
      if (tip != nullptr && tip->type == wz::Type::String) {
        text = static_cast<wz::Property<std::u16string>*>(tip)->get();
      }
      TooltipUiSystem::RenderStr(text, mouse.x + 20, mouse.y + 20);
    }
  }
}

// ---------------------------------------------------------------------------
// Window state
// ---------------------------------------------------------------------------

SDL_FPoint QuestUiSystem::LoadWh() {
  if (detail_) {
    return {553, 398};
  }
  return {247, 398};
}

void QuestUiSystem::RenderBackgrnd() {
  static auto backgrnd =
      WzResource::LoadTexture(WzResource::ui_->find(u"Quest.img/Quest/list/backgrnd"));
  if (backgrnd == nullptr) {
    return;
  }
  SDL_FRect rect{pos_.x, pos_.y, static_cast<float>(backgrnd->w),
                 static_cast<float>(backgrnd->h)};
  Window::Render(backgrnd, nullptr, &rect);
  if (detail_) {
    static auto panel = WzResource::LoadTexture(
        WzResource::ui_->find(u"UIWindow.img/Quest/backgrnd2"));
    if (panel != nullptr) {
      SDL_FRect panel_rect{pos_.x + kPanelX, pos_.y,
                           static_cast<float>(panel->w),
                           static_cast<float>(panel->h)};
      Window::Render(panel, nullptr, &panel_rect);
    }
  }
}

bool QuestUiSystem::Render() {
  EnsureRows();
  BuildDetail();
  RenderBackgrnd();
  RenderUI();
  RenderRows();
  RenderQuestDetail();
  return true;
}

void QuestUiSystem::Open() {
  // 每次打开都按最新状态重建列表（不再有 500ms 的“缓存时间”）。
  rows_dirty_ = true;
  // 关闭期间任务状态可能变了（比如刚在 NPC 处接下任务，它已经从 Available
  // 挪到了 In Progress）：detail_kept_ 里保存的选中项要按它当前的状态切到
  // 对应的页签，并滚到它所在的行（和 ShowQuestDetail 的规则一致）。
  // 以前这里只是把 detail_ 直接置回 true：新开的页签里已经没有这个任务，
  // 下一次 EnsureRows→BuildRows 判断「detail 不在本页签的列表里」又把它
  // 关掉，表现就是面板闪一下、约 0.5 秒后消失。
  if (detail_kept_ && !detail_quest_.empty()) {
    const std::u16string id = detail_quest_;
    if (QuestGameInstance::progress_quests_.contains(id)) {
      active_tab_ = 1;
    } else if (QuestGameInstance::complete_quests_.contains(id)) {
      active_tab_ = 2;
    } else {
      active_tab_ = 0;
    }
    detail_ = true;
    EnsureRows();
    if (detail_) {
      for (int i = 0; i < static_cast<int>(rows_.size()); ++i) {
        if (!rows_[i].header && rows_[i].quest_id == id) {
          pages_[0] = std::clamp(
              i - kRows / 2, 0,
              std::max(0, static_cast<int>(rows_.size()) - kRows));
          break;
        }
      }
    }
  } else {
    detail_ = false;
    EnsureRows();
  }
  detail_ = detail_ && detail_kept_ && !detail_quest_.empty();
  if (!detail_) {
    // 任务已经不在任何页签里（或状态不再对应）：收起 detail，别在下次
    // 重开时又把过期的选中项复活。
    detail_quest_.clear();
    detail_kept_ = false;
    pages_[1] = 0;
  }
  const bool was_open =
      std::ranges::contains(System::render_systems_, &Render);
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    const auto& camera = CameraGameInstance::camera_;
    const auto wh = LoadWh();
    if (auto last = WindowPositionMemory::Load(&Render, wh.x, wh.y)) {
      pos_ = *last;
    } else {
      pos_.x = (camera.w - wh.x) / 2;
      pos_.y = (camera.h - wh.y) / 2;
    }
    if (!was_open) {
      System::render_systems_.insert(it, Render);
    }
  }
  std::erase(System::event_systems_, Event);
  System::event_systems_.insert(System::event_systems_.begin(), Event);
  if (!was_open) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
  }
}

void QuestUiSystem::Close() {
  const bool was_open =
      std::ranges::contains(System::render_systems_, &Render);
  detail_kept_ = detail_;
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  EventDragEnd();
  if (was_open) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
  }
}

void QuestUiSystem::Reset() {
  Close();
  pos_ = {0, 0};
  detail_ = false;
  active_tab_ = 0;
  disable_fold_.clear();
  pages_ = {0, 0};
  detail_quest_.clear();
  read_quests_.clear();
  drag_.reset();
  rows_.clear();
  rows_tab_ = -1;
  rows_dirty_ = true;
  detail_units_ = 0;
  sections_.clear();
  detail_kept_ = false;
}

void QuestUiSystem::ShowQuestDetail(const std::u16string& id) {
  if (QuestGameInstance::progress_quests_.contains(id)) {
    active_tab_ = 1;
  } else if (QuestGameInstance::complete_quests_.contains(id)) {
    active_tab_ = 2;
  } else {
    active_tab_ = 0;
  }
  detail_quest_ = id;
  read_quests_.insert(id);
  detail_ = true;
  detail_kept_ = true;
  pages_[1] = 0;
  BuildRows();
  for (int i = 0; i < static_cast<int>(rows_.size()); ++i) {
    if (!rows_[i].header && rows_[i].quest_id == id) {
      pages_[0] = std::clamp(i - kRows / 2, 0,
                             std::max(0, static_cast<int>(rows_.size()) - kRows));
      break;
    }
  }
  Open();
}

void QuestUiSystem::EventTop() {
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
  }
}

void QuestUiSystem::EventFold(int area) {
  AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
  if (disable_fold_.contains(area)) {
    disable_fold_.erase(area);
  } else {
    disable_fold_.insert(area);
  }
  BuildRows();
  const int max_page =
      std::max(0, static_cast<int>(rows_.size()) - kRows);
  pages_[0] = std::clamp(pages_[0], 0, max_page);
}

void QuestUiSystem::EventButtonClose() { Close(); }

void QuestUiSystem::EventButtonDetail() {
  detail_ = false;
  detail_quest_.clear();
  pages_[1] = 0;
}

void QuestUiSystem::EventButtonHide() {
  detail_ = false;
  pages_[1] = 0;
}

void QuestUiSystem::EventButtonGiveup() {
  if (!QuestGameInstance::progress_quests_.contains(detail_quest_)) {
    return;
  }
  auto id = detail_quest_;
  NoticeUiSystem::Close();
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kQuestGiveup;
  NoticeUiSystem::on_confirm_ = [id]() {
    QuestGameInstance::DeclineQuest(id);
    QuestAlarmUiSystem::CompleteQuest(id);
    QuestUiSystem::detail_quest_ = u"";
    QuestUiSystem::detail_ = false;
    QuestUiSystem::pages_[1] = 0;
    AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
  };
  NoticeUiSystem::Open();
  AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
}

void QuestUiSystem::EventButtonAlarm() {
  if (detail_quest_.empty()) {
    return;
  }
  if (QuestAlarmUiSystem::Contains(detail_quest_)) {
    // 任务已在助手里：再点一次“任务帮助”把它从助手里移除。
    QuestAlarmUiSystem::RemoveQuest(detail_quest_);
  } else if (QuestAlarmUiSystem::CanAdd(detail_quest_)) {
    // 任务尚未在助手里且可以加入时把它加进去。
    QuestAlarmUiSystem::AddQuest(detail_quest_, false);
  }
  // 无论任务是否已在助手里，都强制显示并展开任务助手。
  QuestAlarmUiSystem::Open();
  AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
}

bool QuestUiSystem::EventCheckbox(int row_index, float y) {
  const Row& row = rows_[row_index];
  if (row.header || active_tab_ != 1) {
    return false;
  }
  const bool on = QuestAlarmUiSystem::Contains(row.quest_id);
  if (!on && !QuestAlarmUiSystem::CanAdd(row.quest_id)) {
    return true;
  }
  if (!QuestAlarmUiSystem::visible_) {
    QuestAlarmUiSystem::Open();
  }
  if (on) {
    QuestAlarmUiSystem::RemoveQuest(row.quest_id);
  } else {
    QuestAlarmUiSystem::AddQuest(row.quest_id, false);
  }
  rows_dirty_ = true;
  (void)y;
  return true;
}

bool QuestUiSystem::EventUI(SDL_Event* event) {
  EnsureRows();
  const SDL_FPoint mouse{event->button.x, event->button.y};
  const int line = static_cast<int>((mouse.y - (pos_.y + kRowTop)) / kRowPitch);
  const int index = pages_[0] + line;
  const bool in_list =
      line >= 0 && line < kRows && mouse.x >= pos_.x + 10 &&
      mouse.x <= pos_.x + 221 && mouse.y >= pos_.y + kRowTop &&
      mouse.y < pos_.y + kRowTop + kRows * kRowPitch;

  if (in_list && index < static_cast<int>(rows_.size())) {
    const Row& row = rows_[index];
    if (row.header) {
      if (mouse.y >= pos_.y + kRowTop + line * kRowPitch &&
          mouse.y < pos_.y + kRowTop + 19 + line * kRowPitch) {
        EventFold(row.area);
        return true;
      }
    } else {
      if (active_tab_ == 1) {
        SDL_FRect check{static_cast<float>(pos_.x + kCheckX),
                        static_cast<float>(pos_.y + kRowTop +
                                           line * kRowPitch),
                        12, 12};
        if (SDL_PointInRectFloat(&mouse, &check)) {
          return EventCheckbox(index, 0);
        }
      }
      detail_quest_ = row.quest_id;
      read_quests_.insert(row.quest_id);
      detail_ = true;
      pages_[1] = 0;
      AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
      return true;
    }
  }

  auto& components = GetComponent();
  for (auto& component : components) {
    if (auto* tab = std::get_if<Tab>(&component)) {
      if (auto i = tab->Click()) {
        if (active_tab_ != *i) {
          active_tab_ = *i;
          pages_ = {0, 0};
          detail_ = false;
          detail_quest_.clear();
          BuildRows();
          return true;
        }
      }
    }
  }
  if (DispatchButtonClick(components, true)) {
    return true;
  }
  int scroll_index = 0;
  for (auto& component : components) {
    if (auto* scroll = std::get_if<Scroll>(&component)) {
      const uint32_t value = scroll->Click();
      if (scroll_index == list_scroll_ord_) {
        pages_[0] = static_cast<int>(value);
      } else if (scroll_index == detail_scroll_ord_) {
        pages_[1] = static_cast<int>(value);
      }
      scroll_index++;
    }
  }
  return false;
}

void QuestUiSystem::EventMotionBtAudio(SDL_Event* event) {
  static int8_t bt_audio = -1;
  const int8_t bt_in =
      static_cast<int8_t>(ButtonHoverIndex(GetComponent()));
  if (bt_in != -1 && bt_audio != bt_in) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseOver");
  }
  bt_audio = bt_in;
}

bool QuestUiSystem::EventMotion(SDL_Event* event) { return true; }

void QuestUiSystem::EventWheel(SDL_Event* event) {
  if (CursorGameInstance::cursor_ui_ != Render) {
    return;
  }
  auto& mouse = Window::mouse_pos_;
  const SDL_FRect detail_rect{pos_.x + kPanelX, pos_.y,
                              static_cast<float>(kPanelW),
                              static_cast<float>(kPanelH)};
  const int dy = event->wheel.integer_y;
  if (detail_ && SDL_PointInRectFloat(&mouse, &detail_rect)) {
    const int max = std::max(0, detail_units_ - kDetailPage);
    if (dy > 0 && pages_[1] > 0) {
      --pages_[1];
    }
    if (dy < 0 && pages_[1] < max) {
      ++pages_[1];
    }
    return;
  }
  const int max = std::max(0, static_cast<int>(rows_.size()) - kRows);
  if (dy > 0 && pages_[0] > 0) {
    --pages_[0];
  }
  if (dy < 0 && pages_[0] < max) {
    ++pages_[0];
  }
}

bool QuestUiSystem::Event(SDL_Event* event) {
  static int vscroll_drag = -1;
  bool r = true;
  switch (event->type) {
    case SDL_EVENT_KEY_DOWN: {
      if (event->key.scancode == SDL_SCANCODE_ESCAPE) {
        Close();
        return false;
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (event->button.button == SDL_BUTTON_LEFT &&
          CursorGameInstance::cursor_ui_ == Render) {
        EventTop();
        EventDragStart(event);
        DispatchScrollDragStart(GetComponent(), vscroll_drag,
                                {event->button.x, event->button.y});
        r = false;
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (event->button.button == SDL_BUTTON_LEFT &&
          CursorGameInstance::cursor_ui_ == Render) {
        r = !EventUI(event);
      }
      EventDragEnd();
      vscroll_drag = -1;
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      int page_slot = -1;
      if (vscroll_drag == list_scroll_ord_) {
        page_slot = 0;
      } else if (vscroll_drag == detail_scroll_ord_) {
        page_slot = 1;
      }
      if (vscroll_drag >= 0 && page_slot >= 0) {
        uint32_t value =
            static_cast<uint32_t>(std::max(pages_[page_slot], 0));
        if (DispatchScrollDragMove(GetComponent(), vscroll_drag,
                                   {event->motion.x, event->motion.y}, value)) {
          pages_[page_slot] = static_cast<int>(value);
        }
      }
      EventDragMove(event);
      EventMotionBtAudio(event);
      break;
    }
    case SDL_EVENT_MOUSE_WHEEL: {
      EventWheel(event);
      break;
    }
    default: {
      break;
    }
  }
  return r;
}

void QuestUiSystem::EventDragStart(SDL_Event* event) {
  const auto wh = LoadWh();
  SDL_FRect rect{pos_.x, pos_.y, wh.x, 20};
  const SDL_FPoint mouse{event->button.x, event->button.y};
  if (SDL_PointInRectFloat(&mouse, &rect)) {
    drag_ = {pos_.x - event->button.x, pos_.y - event->button.y};
  }
}

void QuestUiSystem::EventDragEnd() { drag_ = std::nullopt; }

void QuestUiSystem::EventDragMove(SDL_Event* event) {
  if (drag_.has_value()) {
    const auto [w, h] = LoadWh();
    pos_ = WindowPositionMemory::Drag(
        &Render, {event->motion.x + drag_->x, event->motion.y + drag_->y}, w,
        h);
    WindowPositionMemory::Save(&Render, pos_);
  }
}

bool QuestUiSystem::CursorIn() {
  const auto [w, h] = LoadWh();
  auto& mouse = Window::mouse_pos_;
  SDL_FRect rect{pos_.x, pos_.y, w, h};
  return SDL_PointInRectFloat(&mouse, &rect);
}

void QuestUiSystem::Toggle() {
  if (std::ranges::contains(System::render_systems_, &Render)) {
    Close();
  } else {
    Open();
  }
}

void QuestUiSystem::AcceptQuest(const std::u16string& id) {
  if (detail_quest_ == id) {
    detail_quest_.clear();
    detail_ = false;
  }
}

void QuestUiSystem::CompleteQuest(const std::u16string& id) {
  if (detail_quest_ == id) {
    detail_quest_.clear();
    detail_ = false;
    pages_[1] = 0;
  }
}

}  // namespace sdlms
