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
  return static_cast<int>(quest->check_item.size() +
                          quest->check_mob.size());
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
  return quest != nullptr &&
         (!quest->check_item.empty() || !quest->check_mob.empty());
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
  if (Contains(id)) {
    if (auto it = added_ms_.find(id); it != added_ms_.end()) {
      it->second = Window::dt_now_;
    }
    return;
  }
  // maplegd on_record: only started quests that still need something are added.
  if (HasRequirements(id) &&
      QuestCheckInstance::CheckComplete(id, QuestCheckInstance::kAnyNpc) !=
          QuestCheckInstance::kCompleteOk) {
    AddQuest(id, true);
  }
}

void QuestAlarmUiSystem::AcceptQuest(const std::u16string& id) {
  OnRecordChanged(id);
}

void QuestAlarmUiSystem::CompleteQuest(const std::u16string& id) {
  RemoveQuest(id);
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

    // The quest name (12px bold, cut to 25 characters).
    Freetype::LoadSize(kFontSize);
    Freetype::LoadBold(true);
    Freetype::LoadColor(0, 0, 0, 255);
    std::u16string name = QuestName(id);
    if (name.size() > 25) {
      name = name.substr(0, 25) + u"...";
    }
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
    for (const auto& [item_id, need] : quest->check_item) {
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
      const auto count = std::format("{}/{} ", held, need.count);
      const std::u16string line{count.begin(), count.end()};
      Freetype::DrawLine(line + item_name, pos_.x + kTextX, line_y);
      line_y += kLine;
    }
    for (const auto& [mob_id, need] : quest->check_mob) {
      uint32_t killed = 0;
      if (auto it = quest->mob.find(mob_id); it != quest->mob.end()) {
        killed = it->second.count;
      }
      const auto count = std::format("{}/{} ", killed, need.count);
      const std::u16string line{count.begin(), count.end()};
      Freetype::DrawLine(line + MobGameInstance::LoadMobName(mob_id),
                         pos_.x + kTextX, line_y);
      line_y += kLine;
    }
    index += lines + 2;
  }
}

UIComponents& QuestAlarmUiSystem::GetComponent() {
  components_.clear();
  const SDL_FPoint pos = pos_;
  const bool shown = max_ && !quests_.empty();
  if (shown) {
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

void QuestAlarmUiSystem::EventButtonMax() {
  if (quests_.empty()) {
    MapleChatUiSystem::AddChat(
        WzResource::LoadMSString(u"questalarm2/t0",
                                 u"There are no quests in the quest helper."),
        1);
    return;
  }
  max_ = true;
}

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
          1);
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
