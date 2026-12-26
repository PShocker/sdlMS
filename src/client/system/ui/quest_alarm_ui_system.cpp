#include "src/client/system/ui/quest_alarm_ui_system.h"

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/quest_check_instance.h"
#include "src/client/game_instance/quest_game_instance.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/client/system/ui/maple_chat_ui_system.h"
#include "src/client/system/ui/quest_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <wz/Property.h>

#include <algorithm>
#include <cstdint>
#include <format>
#include <limits>
#include <string>

namespace sdlms {

namespace {

// maplegd src/ui/quest_helper.gd constants.
constexpr int kWidth = 223;
constexpr int kMaxQuests = 5;
constexpr int kTopHeight = 25;
constexpr int kMinHeight = 20;
constexpr int kLine = 18;
constexpr int kFirstLine = 20;
constexpr int kTextX = 5;
constexpr int kDeleteX = 208;
constexpr float kNameWidth = 193.0f;
constexpr float kRequirementRight = 198.0f;
constexpr uint8_t kFontSize = 12;

std::u16string Str(const char* s) {
  std::string tmp(s);
  return {tmp.begin(), tmp.end()};
}

std::u16string QuestName(const std::u16string& id) {
  auto* node = QuestGameInstance::LoadQuestNode(id);
  if (node == nullptr) {
    return id;
  }
  auto* name = node->find(u"QuestInfo/name");
  if (name == nullptr || name->type != wz::Type::String) {
    return id;
  }
  return static_cast<wz::Property<std::u16string>*>(name)->get();
}

// 按像素宽度截断，超出时补 "..."（maplegd TextFormat.cut_to_width）。
std::u16string CutToWidth(std::u16string text, float width) {
  if (Freetype::LoadW(text) <= width) {
    return text;
  }
  static const std::u16string kDots = u"...";
  // Keep at least one character, like maplegd TextFormat.cut_to_width.
  while (text.size() > 1 && Freetype::LoadW(text + kDots) > width) {
    text.pop_back();
  }
  return text + kDots;
}

std::u16string FormatNumericId(int id, int width) {
  std::string text = std::to_string(id);
  if (text.size() < static_cast<size_t>(width)) {
    text.insert(0, static_cast<size_t>(width) - text.size(), '0');
  }
  return {text.begin(), text.end()};
}

int IndexNumber(const std::u16string& key) {
  int value = 0;
  bool any = false;
  for (const char16_t c : key) {
    if (c < u'0' || c > u'9') {
      break;
    }
    value = value * 10 + static_cast<int>(c - u'0');
    any = true;
  }
  return any ? value : std::numeric_limits<int>::max();
}

// The WZ Check entries are indexed "0", "1", ...; maplegd's get_entries sorts
// by that number. GameQuest::check_item/check_mob are flat_maps, so recover the
// data order for display (the check values are still read from the live quest).
template <typename T>
std::vector<std::u16string> RequirementIdsInDataOrder(
    const GameQuest& quest, const std::flat_map<std::u16string, T>& checks,
    const char16_t* group_name, int id_width) {
  std::vector<std::u16string> result;
  auto* node = QuestGameInstance::LoadQuestNode(quest.quest_id);
  auto* check = node == nullptr ? nullptr : node->get_child(u"Check");
  const std::string step_key = std::to_string(quest.index);
  const std::u16string step_key16{step_key.begin(), step_key.end()};
  auto* step = check == nullptr ? nullptr : check->get_child(step_key16);
  auto* group = step == nullptr ? nullptr : step->get_child(group_name);
  if (group != nullptr) {
    std::vector<std::pair<int, std::u16string>> ordered;
    if (auto* children = group->get_children(); children != nullptr) {
      for (const auto& [key, values] : *children) {
        for (auto* entry : values) {
          if (entry == nullptr) {
            continue;
          }
          auto* id_node = entry->get_child(u"id");
          if (id_node == nullptr || id_node->type != wz::Type::Int) {
            continue;
          }
          auto id = FormatNumericId(
              static_cast<wz::Property<int32_t>*>(id_node)->get(), id_width);
          if (!checks.contains(id)) {
            continue;
          }
          ordered.emplace_back(IndexNumber(key), std::move(id));
        }
      }
    }
    std::ranges::sort(ordered, [](const auto& a, const auto& b) {
      return a.first < b.first;
    });
    for (auto& [_, id] : ordered) {
      result.push_back(std::move(id));
    }
  }
  // Never drop a live requirement if the WZ node is missing or malformed.
  if (result.size() < checks.size()) {
    for (const auto& [id, _] : checks) {
      if (std::ranges::find(result, id) == result.end()) {
        result.push_back(id);
      }
    }
  }
  return result;
}

int PositiveRequirementLines(const GameQuest& quest) {
  int lines = 0;
  for (const auto& [_, need] : quest.check_item) {
    if (need.count > 0) {
      ++lines;
    }
  }
  for (const auto& [_, need] : quest.check_mob) {
    if (need.count > 0) {
      ++lines;
    }
  }
  return lines;
}

const GameQuest* Tracked(const std::u16string& id) {
  auto it = QuestGameInstance::progress_quests_.find(id);
  return it == QuestGameInstance::progress_quests_.end() ? nullptr : &it->second;
}

int QuestArea(const std::u16string& id) {
  auto* node = QuestGameInstance::LoadQuestNode(id);
  if (node == nullptr) {
    return 0;
  }
  auto* area = node->find(u"QuestInfo/area");
  if (area == nullptr || area->type != wz::Type::Int) {
    return 0;
  }
  return static_cast<wz::Property<int32_t>*>(area)->get();
}

bool CompleteCheckReferencesQuest(const GameQuest& quest, int completed_id) {
  auto* node = QuestGameInstance::LoadQuestNode(quest.quest_id);
  auto* check = node == nullptr ? nullptr : node->get_child(u"Check");
  const std::string step_key = std::to_string(quest.index);
  const std::u16string step_key16{step_key.begin(), step_key.end()};
  auto* step = check == nullptr ? nullptr : check->get_child(step_key16);
  auto* references = step == nullptr ? nullptr : step->get_child(u"quest");
  if (references == nullptr || references->get_children() == nullptr) {
    return false;
  }
  for (const auto& [_, values] : *references->get_children()) {
    for (auto* entry : values) {
      if (entry == nullptr) {
        continue;
      }
      auto* id_node = entry->get_child(u"id");
      if (id_node != nullptr && id_node->type == wz::Type::Int &&
          static_cast<wz::Property<int32_t>*>(id_node)->get() == completed_id) {
        return true;
      }
    }
  }
  return false;
}

SDL_Texture* Art(const char16_t* path) {
  return WzResource::LoadTexture(WzResource::ui_->find(path));
}

}  // namespace

bool QuestAlarmUiSystem::Contains(const std::u16string& id) {
  return std::ranges::find(quests_, id) != quests_.end();
}

size_t QuestAlarmUiSystem::Count() { return quests_.size(); }

int QuestAlarmUiSystem::QuestLines(const std::u16string& id) {
  const auto* quest = Tracked(id);
  if (quest == nullptr) {
    return 0;
  }
  return PositiveRequirementLines(*quest);
}

int QuestAlarmUiSystem::ContentHeight() {
  if (quests_.empty()) {
    return 0;
  }
  int total = 0;
  for (const auto& id : quests_) {
    total += kLine * (QuestLines(id) + 2);
  }
  return std::max(total - kLine, 0);
}

bool QuestAlarmUiSystem::HasRequirements(const std::u16string& id) {
  const auto* quest = Tracked(id);
  return quest != nullptr && PositiveRequirementLines(*quest) > 0;
}

bool QuestAlarmUiSystem::IsDone(const std::u16string& id) {
  const auto* quest = Tracked(id);
  if (quest == nullptr) {
    return false;
  }
  for (const auto& [item_id, need] : quest->check_item) {
    if (need.count == 0) {
      continue;
    }
    const auto it = quest->item.find(item_id);
    const uint32_t held = it == quest->item.end() ? 0 : it->second.count;
    if (held < need.count) {
      return false;
    }
  }
  for (const auto& [mob_id, need] : quest->check_mob) {
    if (need.count == 0) {
      continue;
    }
    const auto it = quest->mob.find(mob_id);
    const uint32_t killed = it == quest->mob.end() ? 0 : it->second.count;
    if (killed < need.count) {
      return false;
    }
  }
  return true;
}

bool QuestAlarmUiSystem::Refused(const std::u16string& id, bool automatic) {
  if (automatic && !auto_) {
    return true;
  }
  if (Contains(id)) {
    return true;
  }
  if (quests_.size() >= kMaxQuests) {
    return true;
  }
  if (automatic && excluded_.contains(id)) {
    return true;
  }
  if (!HasRequirements(id)) {
    return true;
  }
  // Maple Island quests leave the helper off the island, unless completed.
  if (SceneSystemInstance::map_id_ >= 10000000 &&
      QuestArea(id) == 1 &&
      !QuestGameInstance::complete_quests_.contains(id)) {
    return true;
  }
  return false;
}

bool QuestAlarmUiSystem::CanAdd(const std::u16string& id) {
  return !Refused(id, false);
}

bool QuestAlarmUiSystem::AddQuest(const std::u16string& id, bool automatic) {
  if (Refused(id, automatic)) {
    return false;
  }
  if (automatic) {
    quests_.push_back(id);
    added_ms_[id] = Window::dt_now_;
  } else {
    // A manual add goes before the first auto-added quest.
    size_t at = quests_.size();
    for (size_t i = 0; i < quests_.size(); ++i) {
      if (added_ms_.contains(quests_[i])) {
        at = i;
        break;
      }
    }
    at = std::min<size_t>(at, kMaxQuests - 1);
    quests_.insert(quests_.begin() + static_cast<std::ptrdiff_t>(at), id);
  }
  // Adding a quest expands the helper (maplegd: collapsed = false).
  max_ = true;
  visible_ = true;
  closed_ = false;
  return true;
}

void QuestAlarmUiSystem::RemoveQuest(const std::u16string& id) {
  std::erase(quests_, id);
  added_ms_.erase(id);
}

void QuestAlarmUiSystem::Clear() {
  quests_.clear();
  added_ms_.clear();
  row_rects_.clear();
}

void QuestAlarmUiSystem::OnRecordChanged(const std::u16string& id) {
  if (restoring_) {
    return;
  }
  if (!QuestGameInstance::progress_quests_.contains(id)) {
    RemoveQuest(id);
    return;
  }
  OnProgress(id, true);
}

void QuestAlarmUiSystem::OnProgress(const std::u16string& id, bool may_add) {
  if (restoring_) {
    return;
  }
  const auto* quest = Tracked(id);
  if (quest == nullptr || !HasRequirements(id) ||
      QuestCheckInstance::CheckComplete(id, QuestCheckInstance::kAnyNpc) ==
          QuestCheckInstance::kCompleteOk) {
    // maplegd only refreshes here: a completable or requirement-less quest is
    // not auto-registered.
    return;
  }
  if (Contains(id)) {
    if (auto it = added_ms_.find(id); it != added_ms_.end()) {
      it->second = Window::dt_now_;
    }
    return;
  }
  if (may_add) {
    AddQuest(id, true);
  }
}

void QuestAlarmUiSystem::AcceptQuest(const std::u16string& id) {
  OnRecordChanged(id);
}

void QuestAlarmUiSystem::CompleteQuest(const std::u16string& id) {
  RemoveQuest(id);
}

void QuestAlarmUiSystem::OnQuestCompleted(const std::u16string& id) {
  RemoveQuest(id);
  if (restoring_) {
    return;
  }
  const int completed_id = IndexNumber(id);
  if (completed_id == 0) {
    return;
  }
  // maplegd ClientQuests.apply_record: completing a quest re-adds the started
  // quests whose complete check names it (linked_alarm).
  std::vector<std::u16string> linked;
  for (const auto& [linked_id, quest] : QuestGameInstance::progress_quests_) {
    if (CompleteCheckReferencesQuest(quest, completed_id)) {
      linked.push_back(linked_id);
    }
  }
  for (const auto& linked_id : linked) {
    AddQuest(linked_id, true);
  }
}

void QuestAlarmUiSystem::PruneUnfinishedAutoForLogout() {
  std::vector<std::u16string> removed;
  for (const auto& id : quests_) {
    if (added_ms_.contains(id) && !IsDone(id)) {
      removed.push_back(id);
    }
  }
  for (const auto& id : removed) {
    std::erase(quests_, id);
    added_ms_.erase(id);
  }
  row_rects_.clear();
}

void QuestAlarmUiSystem::Expire() {
  if (added_ms_.empty()) {
    return;
  }
  const uint64_t now = Window::dt_now_;
  std::vector<std::u16string> expired;
  for (const auto& [id, added] : added_ms_) {
    if (now > added + kExpireMs && !IsDone(id)) {
      expired.push_back(id);
    }
  }
  for (const auto& id : expired) {
    RemoveQuest(id);
  }
}

SDL_FPoint QuestAlarmUiSystem::LoadWh() {
  const bool shown = max_ && !quests_.empty();
  return {static_cast<float>(kWidth),
          static_cast<float>(shown ? ContentHeight() + kTopHeight + 5
                                   : kMinHeight)};
}

float QuestAlarmUiSystem::LineY(int index) {
  return static_cast<float>(kFirstLine + kLine * index);
}

void QuestAlarmUiSystem::RenderBackgrnd() {
  const bool shown = max_ && !quests_.empty();
  if (!shown) {
    auto* min = Art(u"Quest.img/QuestAlarm/backgrndmin");
    SDL_FRect rect{pos_.x, pos_.y, static_cast<float>(min->w),
                   static_cast<float>(min->h)};
    Window::Render(min, nullptr, &rect);
    return;
  }
  auto* max = Art(u"Quest.img/QuestAlarm/backgrndmax");
  auto* center = Art(u"Quest.img/QuestAlarm/backgrndcenter");
  auto* bottom = Art(u"Quest.img/QuestAlarm/backgrndbottom");
  SDL_FRect rect{pos_.x, pos_.y, static_cast<float>(max->w),
                 static_cast<float>(max->h)};
  Window::Render(max, nullptr, &rect);
  const int content = ContentHeight();
  SDL_FRect center_rect{pos_.x, pos_.y + kTopHeight,
                        static_cast<float>(center->w),
                        static_cast<float>(content)};
  Window::RenderTiled(center, nullptr, 1, &center_rect);
  SDL_FRect brect{pos_.x, pos_.y + kTopHeight + content,
                  static_cast<float>(bottom->w),
                  static_cast<float>(bottom->h)};
  Window::Render(bottom, nullptr, &brect);
}

void QuestAlarmUiSystem::RenderTitle() {
  auto title = WzResource::LoadMSString(u"Helper", u"Quest Helper");
  const auto count = std::format("({}/{})", quests_.size(), kMaxQuests);
  title += std::u16string{count.begin(), count.end()};
  Freetype::LoadSize(kFontSize);
  Freetype::LoadBold(false);
  Freetype::LoadColor(0, 0, 0, 255);
  Freetype::DrawLine(title, pos_.x + 5, pos_.y);

  // BtAuto: normal art while AUTO is on, disabled art while off, still clickable.
  const SDL_FRect rect{pos_.x + 173, pos_.y + 4, 21, 12};
  const bool hover = CursorGameInstance::cursor_ui_ == Render &&
                     !CursorGameInstance::modal_overlay_ &&
                     SDL_PointInRectFloat(&Window::mouse_pos_, &rect);
  auto* art = Art(auto_ ? (hover ? u"Quest.img/QuestAlarm/BtAuto/mouseOver/0"
                                 : u"Quest.img/QuestAlarm/BtAuto/normal/0")
                        : u"Quest.img/QuestAlarm/BtAuto/disabled/0");
  if (art != nullptr) {
    Window::Render(art, nullptr, &rect);
  }
}

void QuestAlarmUiSystem::RenderQuests() {
  row_rects_.clear();
  if (!max_ || quests_.empty()) {
    return;
  }
  int index = 0;
  for (const auto& id : quests_) {
    const auto* quest = Tracked(id);
    const float name_y = pos_.y + LineY(index);

    // The quest name (12px bold, cut to maplegd's 193 px).
    Freetype::LoadSize(kFontSize);
    Freetype::LoadBold(true);
    Freetype::LoadColor(0, 0, 0, 255);
    const std::u16string name = CutToWidth(QuestName(id), kNameWidth);
    Freetype::DrawLine(name, pos_.x + kTextX, name_y);

    // BtDelete at (208, y + 6).
    const int lines = quest == nullptr ? 0 : QuestLines(id);
    RowRect row;
    row.id = id;
    row.name = {pos_.x + kTextX, name_y, 203.0f,
                static_cast<float>(kLine * (lines + 1))};
    auto* del = Art(u"Quest.img/QuestAlarm/BtDelete/normal/0");
    if (del != nullptr) {
      row.remove = {pos_.x + kDeleteX, name_y + 6, static_cast<float>(del->w),
                    static_cast<float>(del->h)};
      Window::Render(del, nullptr, &row.remove);
    }
    row_rects_.push_back(row);
    if (quest == nullptr) {
      Freetype::LoadBold(false);
      index += 2;
      continue;
    }
    float line_y = name_y + kLine;
    Freetype::LoadBold(false);
    for (const auto& item_id :
         RequirementIdsInDataOrder(*quest, quest->check_item, u"item", 8)) {
      const auto need_it = quest->check_item.find(item_id);
      if (need_it == quest->check_item.end() || need_it->second.count == 0) {
        continue;
      }
      const auto& need = need_it->second;
      uint32_t held = 0;
      if (auto it = quest->item.find(item_id); it != quest->item.end()) {
        held = it->second.count;
      }
      std::u16string item_name;
      if (ItemGameInstance::CheckItem(item_id)) {
        item_name = ItemGameInstance::LoadItemText(item_id, u"name");
      } else {
        item_name = EquipGameInstance::LoadEquipName(item_id);
      }
      const auto count_text = std::format("{} / {} ", held, need.count);
      const std::u16string count{count_text.begin(), count_text.end()};
      const float count_width = Freetype::LoadW(count);
      Freetype::DrawLine(count, pos_.x + kTextX, line_y);
      Freetype::DrawLine(
          CutToWidth(item_name, kRequirementRight - count_width),
          pos_.x + kTextX + count_width, line_y);
      line_y += kLine;
    }
    for (const auto& mob_id :
         RequirementIdsInDataOrder(*quest, quest->check_mob, u"mob", 7)) {
      const auto need_it = quest->check_mob.find(mob_id);
      if (need_it == quest->check_mob.end() || need_it->second.count == 0) {
        continue;
      }
      const auto& need = need_it->second;
      uint32_t killed = 0;
      if (auto it = quest->mob.find(mob_id); it != quest->mob.end()) {
        killed = it->second.count;
      }
      const auto count_text = std::format("{} / {} ", killed, need.count);
      const std::u16string count{count_text.begin(), count_text.end()};
      const float count_width = Freetype::LoadW(count);
      Freetype::DrawLine(count, pos_.x + kTextX, line_y);
      Freetype::DrawLine(
          CutToWidth(MobGameInstance::LoadMobName(mob_id),
                     kRequirementRight - count_width),
          pos_.x + kTextX + count_width, line_y);
      line_y += kLine;
    }
    index += lines + 2;
  }
}

UIComponents& QuestAlarmUiSystem::GetComponent() {
  components_.clear();
  const SDL_FPoint pos = pos_;
  // The BtMin/BtMax art follows the opened/expanded state, independently of
  // whether the list has quests (an empty open helper still draws compact).
  if (max_) {
    components_.push_back(Button{
        .node = WzResource::ui_->find(u"Basic.img/BtMin"),
        .rect = SDL_FRect{pos.x + 195, pos.y + 4, 12, 12},
        .callback = EventButtonMin,
        .enable = true,
        .focused = CursorGameInstance::cursor_ui_ == Render &&
                   !CursorGameInstance::modal_overlay_,
    });
  } else {
    components_.push_back(Button{
        .node = WzResource::ui_->find(u"Basic.img/BtMax"),
        .rect = SDL_FRect{pos.x + 195, pos.y + 4, 12, 12},
        .callback = EventButtonMax,
        .enable = true,
        .focused = CursorGameInstance::cursor_ui_ == Render &&
                   !CursorGameInstance::modal_overlay_,
    });
  }
  components_.push_back(Button{
      .node = WzResource::ui_->find(u"Basic.img/BtClose"),
      .rect = SDL_FRect{pos.x + 208, pos.y + 4, 12, 12},
      .callback = EventButtonClose,
      .enable = true,
      .focused = CursorGameInstance::cursor_ui_ == Render &&
                 !CursorGameInstance::modal_overlay_,
  });
  return components_;
}

void QuestAlarmUiSystem::EventButtonAuto() { auto_ = !auto_; }

void QuestAlarmUiSystem::EventButtonMax() { max_ = true; }

void QuestAlarmUiSystem::EventButtonMin() { max_ = false; }

void QuestAlarmUiSystem::EventButtonClose() { Close(); }

bool QuestAlarmUiSystem::EventUI(SDL_Event* event) {
  const SDL_FPoint mouse{event->button.x, event->button.y};
  // BtAuto first: it is drawn by us, not part of the component list.
  const SDL_FRect auto_rect{pos_.x + 173, pos_.y + 4, 21, 12};
  if (SDL_PointInRectFloat(&mouse, &auto_rect)) {
    EventButtonAuto();
    AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
    return true;
  }
  for (const auto& row : row_rects_) {
    if (SDL_PointInRectFloat(&mouse, &row.remove)) {
      const std::u16string name = QuestName(row.id);
      excluded_.insert(row.id);
      RemoveQuest(row.id);
      MapleChatUiSystem::AddChat(
          u"[" + name +
              WzResource::LoadMSString(
                  u"questalarm2/t1",
                  u"] It has been excluded from the auto alarm and it will not "
                  u"be automatically registered until you re-log-on."),
          4);  // MapleChatUiSystem::LineColor::kGray (maplegd ChatType.GRAY).
      AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
      return true;
    }
  }
  if (max_ && !quests_.empty()) {
    for (const auto& row : row_rects_) {
      if (!SDL_PointInRectFloat(&mouse, &row.name)) {
        continue;
      }
      const uint64_t now = Window::dt_now_;
      if (last_click_id_ == row.id && now <= last_click_ms_ + 500) {
        last_click_id_.clear();
        QuestUiSystem::ShowQuestDetail(row.id);
      } else {
        last_click_id_ = row.id;
        last_click_ms_ = now;
        added_ms_.erase(row.id);  // a click keeps an auto-added quest
      }
      return true;
    }
  }
  return DispatchButtonClick(GetComponent(), true);
}

void QuestAlarmUiSystem::Open() {
  visible_ = true;
  closed_ = false;
  max_ = true;
}

void QuestAlarmUiSystem::Close() {
  visible_ = false;
  closed_ = true;
  Clear();
  EventDragEnd();
}

void QuestAlarmUiSystem::Reset() {
  Clear();
  excluded_.clear();
  auto_ = true;
  closed_ = false;
  visible_ = true;
  max_ = true;
  row_rects_.clear();
  last_click_id_.clear();
  last_click_ms_ = 0;
  EventDragEnd();
}

bool QuestAlarmUiSystem::CursorIn() {
  if (!visible_) {
    return false;
  }
  const auto [w, h] = LoadWh();
  SDL_FRect rect{pos_.x, pos_.y, w, h};
  return SDL_PointInRectFloat(&Window::mouse_pos_, &rect);
}

bool QuestAlarmUiSystem::Render() {
  if (!visible_) {
    return true;
  }
  Expire();
  RenderBackgrnd();
  RenderTitle();
  RenderQuests();
  RenderUI();
  return true;
}

void QuestAlarmUiSystem::EventTop() {
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
  }
}

void QuestAlarmUiSystem::EventDragStart(SDL_Event* event) {
  auto wh = LoadWh();
  SDL_FRect pos_rect = {pos_.x, pos_.y, wh.x, 20.0f};
  SDL_FPoint mouse_pos = {event->button.x, event->button.y};
  if (SDL_PointInRectFloat(&mouse_pos, &pos_rect)) {
    drag_ = {pos_.x - event->button.x, pos_.y - event->button.y};
  }
}

void QuestAlarmUiSystem::EventDragEnd() { drag_ = std::nullopt; }

void QuestAlarmUiSystem::EventDragMove(SDL_Event* event) {
  if (drag_.has_value()) {
    pos_ = {event->motion.x + drag_->x, event->motion.y + drag_->y};
    auto& camera = CameraGameInstance::camera_;
    auto [w, h] = LoadWh();
    pos_.x = std::clamp(pos_.x, 0.0f, camera.w - w);
    pos_.y = std::clamp(pos_.y, 0.0f, camera.h - h);
  }
}

bool QuestAlarmUiSystem::Event(SDL_Event* event) {
  if (!visible_) {
    return true;
  }
  bool r = true;
  switch (event->type) {
    case SDL_EVENT_KEY_DOWN: {
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (event->button.button == SDL_BUTTON_LEFT &&
          CursorGameInstance::cursor_ui_ == Render) {
        EventTop();
        EventDragStart(event);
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
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      EventDragMove(event);
      break;
    }
    default: {
      break;
    }
  }
  return r;
}

}  // namespace sdlms
