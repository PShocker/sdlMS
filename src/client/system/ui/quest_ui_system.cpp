#include "src/client/system/ui/quest_ui_system.h"

#include "src/client/game/game_npc.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/npc_game_instance.h"
#include "src/client/game_instance/quest_game_instance.h"
#include "src/client/game_instance/text_game_instance.h"
#include "src/client/game_instance/trap_game_instance.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/render/npc_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/component/check_box.h"
#include "src/client/system/ui/component/scroll.h"
#include "src/client/system/ui/component/tab.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/client/system/ui/quest_alarm_ui_system.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system/ui/tooltip_ui_system.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <wz/Node.h>
#include <wz/Property.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <optional>
#include <string>
#include <vector>


namespace sdlms {

namespace {

std::u16string NumStr(int n) {
  auto tmp = std::to_string(n);
  return {tmp.begin(), tmp.end()};
}

// 取 <index> 子节点: 取不到先退回上一层, 仍没有就往上一层之上找 (如 QuestInfo/0
// 缺失时用 QuestInfo/1)
wz::Node* LoadNodeAt(wz::Node* parent, int index) {
  auto count = static_cast<int>(parent->children_count());
  for (int i = index; i >= 0; --i) {
    if (auto* node = parent->find(NumStr(i))) {
      return node;
    }
  }
  for (int i = index + 1; i < count; ++i) {
    if (auto* node = parent->find(NumStr(i))) {
      return node;
    }
  }
  return parent->find(NumStr(0));
}

}  // namespace
// 列表每页行数
static constexpr int kPageRows = 16;

int QuestUiSystem::LoadVscrNum0() {
  std::flat_map<int8_t, std::vector<GameQuest>> quests;
  switch (active_tab_) {
    case 0:
      quests = QuestGameInstance::LoadUiAvaliableQuest();
      break;
    case 1:
      quests = QuestGameInstance::LoadUiProgressQuest();
      break;
    case 2:
      quests = QuestGameInstance::LoadUiCompleteQuest();
      break;
    default: {
      break;
    }
  }
  int count = 0;
  for (auto [k, v] : quests) {
    if (v.empty()) {
      continue;
    }
    count++;
    if (!disable_fold_.contains(k)) {
      count += v.size();
    }
  }
  return count;
}

int QuestUiSystem::LoadVscrNum1() {
  int h = 0;
  auto info = LoadDetailStr();
  Freetype::LoadSize(12);
  h += Freetype::LoadRh(info, 265, 1.3, std::nullopt);
  if (QuestGameInstance::progress_quests_.contains(detail_quest_)) {
    h += LoadDetailSummaryBackgrndH();
  } else {
    h += 18;
  }
  auto lh = Freetype::LoadLh();
  return h / lh;
}

int QuestUiSystem::LoadDetailSummaryBackgrndH() {
  if (detail_quest_.empty()) {
    return 0;
  }
  auto it = QuestGameInstance::progress_quests_.find(detail_quest_);
  if (it == QuestGameInstance::progress_quests_.end()) {
    return 0;
  }
  const auto& q = it->second;
  int h = 0;
  h += static_cast<int>(q.check_item.size()) * 40;
  h += static_cast<int>(q.check_mob.size()) * 25;
  if (h == 0) {
    return 0;
  }
  return h + 15;
}

void QuestUiSystem::RenderBackgrnd() {
  static auto backgrnd = WzResource::LoadTexture(
      WzResource::ui_->find(u"UIWindow.img/Quest/backgrnd"));
  static auto backgrnd2 = WzResource::LoadTexture(
      WzResource::ui_->find(u"UIWindow.img/Quest/backgrnd2"));
  static auto backgrnd3 = WzResource::LoadTexture(
      WzResource::ui_->find(u"UIWindow.img/Quest/backgrnd3"));
  static auto backgrnd4 = WzResource::LoadTexture(
      WzResource::ui_->find(u"UIWindow.img/Quest/backgrnd4"));
  static auto backgrnd5 = WzResource::LoadTexture(
      WzResource::ui_->find(u"UIWindow.img/Quest/backgrnd5"));
  static auto notice0 = WzResource::LoadTexture(
      WzResource::ui_->find(u"UIWindow.img/Quest/notice0"));
  static auto notice1 = WzResource::LoadTexture(
      WzResource::ui_->find(u"UIWindow.img/Quest/notice1"));
  static auto notice2 = WzResource::LoadTexture(
      WzResource::ui_->find(u"UIWindow.img/Quest/notice2"));
  static auto notice3 = WzResource::LoadTexture(
      WzResource::ui_->find(u"UIWindow.img/Quest/notice3"));
  SDL_FRect pos_rect{
      pos_.x,
      pos_.y,
      static_cast<float>(backgrnd->w),
      static_cast<float>(backgrnd->h),
  };
  Window::Render(backgrnd, nullptr, &pos_rect);

  if (detail_) {
    const SDL_FPoint detail_lt{245, 0};
    pos_rect = {
        pos_.x + detail_lt.x,
        pos_.y,
        static_cast<float>(backgrnd2->w),
        static_cast<float>(backgrnd2->h),
    };
    Window::Render(backgrnd2, nullptr, &pos_rect);
  }
}

UIComponents& QuestUiSystem::GetComponent() {
  components_.clear();
  std::vector<wz::Node*> buttons_nodes = {
      WzResource::ui_->find(u"Basic.img/BtClose"),
      WzResource::ui_->find(u"Quest.img/Quest/list/BtDetail"),
  };
  std::vector<SDL_FRect> buttons_rect = {
      SDL_FRect{227, 6, 12, 12},    //
      SDL_FRect{183, 374, 57, 17},  //
  };
  std::vector<Button::Callback> callbacks = {
      EventButtonClose,
      EventButtonDetail,
  };
  if (detail_) {
    buttons_nodes.push_back(WzResource::ui_->find(u"Basic.img/BtHide"));
    buttons_rect.push_back(SDL_FRect{530, 6, 13, 12});
    callbacks.push_back(EventButtonDetail);
  }
  // 详情面板按钮: 放弃任务 / 任务提醒
  if (detail_ && !detail_quest_.empty()) {
    if (QuestGameInstance::progress_quests_.contains(detail_quest_)) {
      buttons_nodes.push_back(
          WzResource::ui_->find(u"Quest.img/Quest/quest_info/BtArlim"));
      buttons_rect.push_back(SDL_FRect{406, 374, 77, 17});
      callbacks.push_back(EventButtonAlarm);
      buttons_nodes.push_back(
          WzResource::ui_->find(u"Quest.img/Quest/quest_info/BtGiveup"));
      buttons_rect.push_back(SDL_FRect{488, 374, 57, 17});
      callbacks.push_back(EventButtonGiveup);
    }
  }

  for (size_t i = 0; i < buttons_nodes.size(); ++i) {
    SDL_FRect rect = buttons_rect[i];
    rect.x += pos_.x;
    rect.y += pos_.y;
    rect.x = (int)rect.x;
    rect.y = (int)rect.y;
    components_.push_back(
        Button{.node = buttons_nodes[i],
               .rect = rect,
               .callback = callbacks[i],
               .enable = true,
               .focused = CursorGameInstance::cursor_ui_ == Render &&
                          !CursorGameInstance::modal_overlay_});
  }

  const static auto tab_node =
      WzResource::ui_->find(u"Quest.img/Quest/list/Tab");
  std::vector<SDL_FRect> tab_rects;
  for (uint8_t i = 0; i < 3; i++) {
    tab_rects.push_back(SDL_FRect{static_cast<float>(int(pos_.x + 6 + i * 72)),
                                  static_cast<float>(int(pos_.y + 24)), 72,
                                  19});
  }
  components_.push_back(
      Tab{tab_node, u"enabled", u"disabled", tab_rects, active_tab_});

  auto cursor_in = CursorGameInstance::cursor_ui_;
  bool top =
      cursor_in == Render && CursorGameInstance::modal_overlay_ == nullptr;

  int scroll_ord = 0;
  list_scroll_ord_ = -1;
  detail_scroll_ord_ = -1;
  const SDL_FPoint vscr_lt{225, 48};
  // 当前 tab 没有任务时显示空列表 notice，不显示左侧滚动条
  if (LoadVscrNum0() > 0) {
    Scroll vscr(pages_[0], static_cast<uint32_t>(LoadVscrNum0()), 318, 16);
    vscr.pos = {static_cast<float>(pos_.x + vscr_lt.x),
                static_cast<float>(pos_.y + vscr_lt.y)};
    vscr.top = top;
    components_.push_back(vscr);
    list_scroll_ord_ = scroll_ord++;
  }

  const SDL_FPoint detail_lt{532, 122};
  if (detail_ && !detail_quest_.empty()) {
    Scroll detail_vscr(pages_[1], static_cast<uint32_t>(LoadVscrNum1()), 244,
                       16);
    detail_vscr.pos = {static_cast<float>(pos_.x + detail_lt.x),
                       static_cast<float>(pos_.y + detail_lt.y)};
    detail_vscr.top = top;
    components_.push_back(detail_vscr);
    detail_scroll_ord_ = scroll_ord++;
  }
  return components_;
}


static std::optional<int> fold;
static std::optional<std::u16string> d_quest;

void QuestUiSystem::RenderAreaName(int i, int y, int count) {
  const SDL_FPoint lt{10, 50};
  auto t = WzResource::LoadTexture(
      WzResource::ui_->find(u"Quest.img/Quest/icon/icon0"));
  int px = pos_.x + lt.x;
  int py = pos_.y + y + lt.y;

  SDL_FRect pos_rect{
      static_cast<float>(px - 2),
      static_cast<float>(py - 2),
      static_cast<float>(215),
      static_cast<float>(19),
  };
  SDL_SetRenderDrawColor(Window::renderer_, 154, 176, 203, 255);
  Window::FillRect(&pos_rect);

  std::u16string state = u"normal";

  pos_rect = {
      static_cast<float>(px),
      static_cast<float>(py),
      static_cast<float>(t->w),
      static_cast<float>(t->h),
  };
  bool mouse_in = SDL_PointInRectFloat(&Window::mouse_pos_, &pos_rect);
  // 渲染所有按钮
  bool mouse_down = Window::mouse_state_ & SDL_BUTTON_LMASK;
  bool cursor_on_ui = CursorGameInstance::cursor_ui_ == Render;
  bool modal_blocked = CursorGameInstance::modal_overlay_;
  if (cursor_on_ui && !modal_blocked && mouse_in) {
    state = mouse_down ? u"pressed" : u"mouseOver";
  }
  // AreaName 的展开/收起按钮：鼠标首次移入时播放提示音
  static int hovered_area = -1;
  if (cursor_on_ui && !modal_blocked && mouse_in) {
    if (hovered_area != i) {
      AudioGameInstance::PlayNow(u"UI.img/BtMouseOver");
    }
    hovered_area = i;
  } else if (hovered_area == i) {
    hovered_area = -1;
  }
  auto node = WzResource::ui_->find(u"Basic.img/BtMin");
  if (disable_fold_.contains(i)) {
    node = WzResource::ui_->find(u"Basic.img/BtMax");
  }
  auto texture = WzResource::LoadTexture(node->find((state + u"/0")));
  Window::Render(texture, nullptr, &pos_rect);
  if (mouse_in) {
    fold = i;
  }

  auto name = QuestGameInstance::LoadAreaName(i);
  auto tmp = std::format(" ({})", count);
  name = name + std::u16string{tmp.begin(), tmp.end()};
  Freetype::LoadSize(12);
  Freetype::LoadColor(255, 255, 255, 255);
  Freetype::DrawLine(name, px + 17, py - 3);
}

static std::u16string quest_name;
static std::u16string checkbox_quest_name;

// 当前页签（0 可接 / 1 进行中 / 2 已完成）的任务列表，按分组返回。
static std::flat_map<int8_t, std::vector<GameQuest>> LoadTabQuests(uint8_t tab) {
  switch (tab) {
    case 1: {
      return QuestGameInstance::LoadUiProgressQuest();
    }
    case 2: {
      return QuestGameInstance::LoadUiCompleteQuest();
    }
    default: {
      return QuestGameInstance::LoadUiAvaliableQuest();
    }
  }
}

void QuestUiSystem::RenderQuest(GameQuest& q, int y) {
  const SDL_FPoint lt{10, 50};
  int px = pos_.x + lt.x;
  int py = pos_.y + y + lt.y;

  int str_len = 0;
  int str_left = 0;
  switch (active_tab_) {
    case 0: {
      str_left = 17;
      str_len = 26;
      static auto t = WzResource::LoadTexture(
          WzResource::ui_->find(u"Quest.img/Quest/icon/icon0"));
      SDL_FRect pos_rect{
          static_cast<float>(px),
          static_cast<float>(py),
          static_cast<float>(t->w),
          static_cast<float>(t->h),
      };
      Window::Render(t, nullptr, &pos_rect);
      break;
    }
    case 1: {
      str_left = 30;
      str_len = 26;
      CheckBox check{
          .rect = SDL_FRect{static_cast<float>(px), static_cast<float>(py)},
          .checked = QuestAlarmUiSystem::quests_.contains(q.quest_id)};
      check.Render();
      if (check.Hover()) {
        checkbox_quest_name = q.quest_id;
      }
      std::vector<int> delays = {
          120, 120, 120, 120, 120, 120, 120, 4000,
      };
      auto AnimateData = TrapGameInstance::LoadAnimateIndex(delays);
      auto render_index = std::to_string(AnimateData.index);
      auto icon = WzResource::LoadTexture(
          WzResource::ui_->find(u"Quest.img/Quest/icon/icon2")
              ->get_child(render_index));
      SDL_FRect icon_rect{check.rect.x + check.rect.w, check.rect.y,
                          static_cast<float>(icon->w),
                          static_cast<float>(icon->h)};
      Window::Render(icon, nullptr, &icon_rect);
      break;
    }
    case 2: {
      // 已完成任务: 播放 Quest.img/Quest/icon/icon6 动画
      str_left = 17;
      str_len = 26;
      std::vector<int> delays = {
          120, 120, 120, 120, 120, 120, 120, 4000,
      };
      auto animate = TrapGameInstance::LoadAnimateIndex(delays);
      auto render_index = std::to_string(animate.index);
      auto icon = WzResource::LoadTexture(
          WzResource::ui_->find(u"Quest.img/Quest/icon/icon6")
              ->get_child(render_index));
      SDL_FRect pos_rect{
          static_cast<float>(px),
          static_cast<float>(py),
          static_cast<float>(icon->w),
          static_cast<float>(icon->h),
      };
      Window::Render(icon, nullptr, &pos_rect);
      break;
    }
  }
  auto node = QuestGameInstance::LoadQuestNode(q.quest_id);
  node = node->find(u"QuestInfo/name");
  auto name = static_cast<wz::Property<std::u16string>*>(node)->get();
  SDL_FRect pos_rect;
  pos_rect = {
      static_cast<float>(px + str_left - 2),
      static_cast<float>(py - 2),
      static_cast<float>(215 - str_left),
      static_cast<float>(18),
  };
  auto& mouse_pos = Window::mouse_pos_;
  if (SDL_PointInRectFloat(&mouse_pos, &pos_rect)) {
    quest_name = name;
  }
  if (detail_quest_ == q.quest_id) {
    SDL_SetRenderDrawColor(Window::renderer_, 51, 100, 148, 255);
    Window::FillRect(&pos_rect);
    Freetype::LoadColor(255, 255, 255, 255);
  } else if (IsWorthlessQuest(q)) {
    // 无价值任务(等级超出太多)灰显
    Freetype::LoadColor(178, 178, 178, 255);
  } else {
    Freetype::LoadColor(0, 0, 0, 255);
  }
  if (name.size() > str_len) {
    name = name.substr(0, str_len) + u"...";
  }
  Freetype::LoadSize(12);
  Freetype::DrawLine(name, px + str_left, py - 3);

  pos_rect = {
      static_cast<float>(px - 2),
      static_cast<float>(py - 2),
      static_cast<float>(215),
      static_cast<float>(22),
  };
  if (SDL_PointInRectFloat(&mouse_pos, &pos_rect)) {
    d_quest = q.quest_id;
  }
}

void QuestUiSystem::RenderQuests() {
  const int MAX_DISPLAY_ITEMS = kPageRows;
  std::flat_map<int8_t, std::vector<GameQuest>> quests;
  switch (active_tab_) {
    case 0:
      quests = QuestGameInstance::LoadUiAvaliableQuest();
      break;
    case 1:
      quests = QuestGameInstance::LoadUiProgressQuest();
      break;
    case 2:
      quests = QuestGameInstance::LoadUiCompleteQuest();
      break;
    default:
      return;  // 或处理无效tab
  }
  int i = -pages_[0];
  fold = std::nullopt;
  d_quest = std::nullopt;
  quest_name = u"";
  checkbox_quest_name = u"";

  // 当前 tab 没有任何任务时，在列表区域显示对应提示图。
  bool has_quest = false;
  for (const auto& [k, v] : quests) {
    if (!v.empty()) {
      has_quest = true;
      break;
    }
  }
  if (!has_quest) {
    const char16_t* notice_path = u"Quest.img/Quest/list/notice0";
    switch (active_tab_) {
      case 1:
        notice_path = u"Quest.img/Quest/list/notice1";
        break;
      case 2:
        notice_path = u"Quest.img/Quest/list/notice2";
        break;
      default:
        break;
    }
    auto* notice_node = WzResource::ui_->find(notice_path);
    auto* texture = WzResource::LoadTexture(notice_node);
    auto origin = WzResource::LoadFpoint(notice_node->get_child(u"origin"));
    SDL_FRect pos_rect{
        pos_.x - origin.x,
        pos_.y - origin.y,
        static_cast<float>(texture->w),
        static_cast<float>(texture->h),
    };
    Window::Render(texture, nullptr, &pos_rect);
    return;
  }

  for (const auto& [k, v] : quests) {
    if (i >= MAX_DISPLAY_ITEMS)
      break;
    if (i >= 0) {
      RenderAreaName(k, i * 20, static_cast<int>(v.size()));
    }
    i++;
    if (disable_fold_.contains(k)) {
      continue;
    }
    for (auto& q : v) {
      if (i >= MAX_DISPLAY_ITEMS)
        break;
      if (i >= 0) {
        RenderQuest(q, i * 20);
      }
      i++;
    }
  }
  return;
}

void QuestUiSystem::RenderDetailAvaliable() {
  if (QuestGameInstance::progress_quests_.contains(detail_quest_) ||
      QuestGameInstance::complete_quests_.contains(detail_quest_)) {
    return;
  }
  auto node = QuestGameInstance::LoadQuestNode(detail_quest_);
  node = node->find(u"Check/0/npc");
  Freetype::LoadSize(12);
  SDL_Rect clip_rect{
      static_cast<int>(pos_.x + 260),
      static_cast<int>(pos_.y + 125),
      270,
      240,
  };
  SDL_SetRenderClipRect(Window::renderer_, &clip_rect);
  if (node != nullptr) {
    auto npc_i = static_cast<wz::Property<int>*>(node)->get();
    auto tmp = std::format("{:07d}", npc_i);
    std::u16string npc_id{tmp.begin(), tmp.end()};
    auto npc_name = NpcGameInstance::LoadNpcText(npc_id, u"name");
    node = WzResource::LoadMSNode(u"talkNPC");
    auto npc_str = static_cast<wz::Property<std::u16string>*>(node)->get();
    npc_str = npc_str + npc_name;
    Freetype::LoadBold(true);
    Freetype::LoadColor(0, 0, 193, 255);
    Freetype::DrawLine(npc_str, pos_.x + 260, pos_.y + 126);
    Freetype::LoadBold(false);
  }
  auto info = LoadDetailStr();
  Freetype::LoadColor(0, 0, 0, 255);
  Freetype::DrawRstr(info, pos_.x + 260, pos_.y + 148 - pages_[1] * 18, 265,
                     1.3, std::nullopt);
  SDL_SetRenderClipRect(Window::renderer_, NULL);
}

void QuestUiSystem::RenderDetailComplete() {
  if (!QuestGameInstance::complete_quests_.contains(detail_quest_)) {
    return;
  }
  // 和可接任务一样显示任务文本, 但没有 "talk to npc"
  auto info = LoadDetailStr();
  Freetype::LoadSize(12);
  Freetype::LoadColor(0, 0, 0, 255);
  SDL_Rect clip_rect{
      static_cast<int>(pos_.x + 260),
      static_cast<int>(pos_.y + 125),
      270,
      240,
  };
  SDL_SetRenderClipRect(Window::renderer_, &clip_rect);
  Freetype::DrawRstr(info, pos_.x + 260, pos_.y + 148 - pages_[1] * 18, 265,
                     1.3, std::nullopt);
  SDL_SetRenderClipRect(Window::renderer_, NULL);
}

void QuestUiSystem::RenderDetailProgress() {
  if (!QuestGameInstance::progress_quests_.contains(detail_quest_)) {
    return;
  }
  auto left = 260;
  auto top = 125;
  SDL_Rect clip_rect = {
      static_cast<int>(pos_.x + left),
      static_cast<int>(pos_.y + top),
      270,
      240,
  };
  // 启用裁剪
  SDL_SetRenderClipRect(Window::renderer_, &clip_rect);
  RenderDetailSummary();
  auto info = LoadDetailStr();
  int h = 140;
  auto backgrnd_h = LoadDetailSummaryBackgrndH();
  if (backgrnd_h == 0) {
    h = 130;
  } else {
    h += backgrnd_h;
  }
  Freetype::LoadSize(12);
  Freetype::LoadColor(0, 0, 0, 255);
  Freetype::DrawRstr(info, pos_.x + 260, pos_.y + h - pages_[1] * 18, 265,
                     1.3, std::nullopt);
  SDL_SetRenderClipRect(Window::renderer_, NULL);
}

void QuestUiSystem::RenderDetailSummaryBackgrnd() {
  static auto t = WzResource::LoadTexture(
      WzResource::ui_->find(u"Quest.img/Quest/quest_info/summary_pattern/t"));
  static auto c = WzResource::LoadTexture(
      WzResource::ui_->find(u"Quest.img/Quest/quest_info/summary_pattern/c"));
  static auto b = WzResource::LoadTexture(
      WzResource::ui_->find(u"Quest.img/Quest/quest_info/summary_pattern/b"));
  auto left = 260;
  auto top = 125 - pages_[1] * 18;
  auto h = LoadDetailSummaryBackgrndH();
  SDL_FRect pos_rect{
      static_cast<float>((int)pos_.x + left),
      static_cast<float>((int)pos_.y + top),
      static_cast<float>(t->w),
      static_cast<float>(t->h),
  };
  Window::Render(t, nullptr, &pos_rect);
  pos_rect.y += t->h;
  pos_rect.h = h;
  Window::RenderTiled(c, nullptr, 1.0, &pos_rect);
  pos_rect.y += pos_rect.h;
  pos_rect.h = b->h;
  Window::Render(b, nullptr, &pos_rect);
}

void QuestUiSystem::RenderDetailSummary() {
  if (!QuestGameInstance::progress_quests_.contains(detail_quest_)) {
    return;
  }
  auto h = LoadDetailSummaryBackgrndH();
  if (h <= 0) {
    return;
  }
  RenderDetailSummaryBackgrnd();
  auto left = 260;
  auto top = 125 - pages_[1] * 18;
  static auto t2 = WzResource::LoadTexture(WzResource::ui_->find(
      u"Quest.img/Quest/quest_info/summary_icon/summary"));
  SDL_FRect pos_rect{
      static_cast<float>((int)pos_.x + left + 5),
      static_cast<float>((int)pos_.y + top + 5),
      static_cast<float>(t2->w),
      static_cast<float>(t2->h),
  };
  Window::Render(t2, nullptr, &pos_rect);
  auto q = QuestGameInstance::progress_quests_.at(detail_quest_);
  top = pos_rect.y + pos_rect.h + 5;
  for (auto [k, v] : q.check_mob) {
    auto mob_name = MobGameInstance::LoadMobName(k);
    int num = 0;
    if (q.mob.contains(k)) {
      num = q.mob.at(k).count;
    }
    int count = v.count;
    auto tmp = std::format("{}/{}", num, count);
    mob_name = mob_name + u" " + std::u16string{tmp.begin(), tmp.end()};
    Freetype::LoadColor(0, 0, 0, 255);
    Freetype::LoadSize(12);
    Freetype::DrawLine(mob_name, pos_rect.x + 5, top);
    top += 25;
  }
  for (auto [k, v] : q.check_item) {
    wz::Node* node;
    std::u16string name;
    if (ItemGameInstance::CheckItem(k)) {
      node = ItemGameInstance::LoadItemInfo(k, 1);
      name = ItemGameInstance::LoadItemText(k, u"name");
    } else {
      node = EquipGameInstance::LoadEquipInfo(k);
      name = EquipGameInstance::LoadEquipName(k);
    }
    auto t = WzResource::LoadTexture(node->get_child(u"icon"));
    SDL_FRect pos_rect{
        static_cast<float>((int)pos_.x + left + 5),
        static_cast<float>((int)top),
        static_cast<float>(t->w),
        static_cast<float>(t->h),
    };
    Window::Render(t, nullptr, &pos_rect);
    Freetype::LoadSize(12);
    Freetype::LoadColor(0, 0, 0, 255);
    int num = q.item.contains(k) ? q.item.at(k).count : 0;
    int count = v.count;
    auto tmp = std::format("{}/{}", num, count);
    name = name + u" " + std::u16string{tmp.begin(), tmp.end()};
    Freetype::DrawLine(name, pos_rect.x + 5 + t->w,
                       pos_rect.y - 12 + t->h / 2);
    top += 40;
  }
}

std::u16string QuestUiSystem::LoadDetailStr() {
  if (detail_quest_.empty()) {
    return u"";
  }
  auto index = QuestGameInstance::LoadQuestProgress(detail_quest_);
  // 已完成的任务显示完成后的文本
  if (auto it = QuestGameInstance::complete_quests_.find(detail_quest_);
      it != QuestGameInstance::complete_quests_.end()) {
    index = it->second.index;
  }
  std::u16string info;
  auto node = QuestGameInstance::LoadQuestNode(detail_quest_);
  node = node->get_child(u"QuestInfo");
  info = TextGameInstance::LoadRstr(LoadNodeAt(node, index));
  return info;
}

static const SDL_FPoint detail_lt = {245, 0};

void QuestUiSystem::RenderQuestDetail() {
  if (!detail_) {
    return;
  }
  if (detail_quest_.empty()) {
    return;
  }
  // render npc
  auto node = QuestGameInstance::LoadQuestNode(detail_quest_);
  node = node->find(u"Check/0/npc");
  if (node != nullptr) {
    auto npc_i = static_cast<wz::Property<int>*>(node)->get();
    auto tmp = std::format("{:07d}", npc_i);
    std::u16string npc_id{tmp.begin(), tmp.end()};
    GameNpc npc;
    npc.id = npc_id;
    npc.action = u"stand";
    const auto& camera = CameraGameInstance::camera_;
    npc.pos.x = camera.x + pos_.x + 488;
    npc.pos.y = camera.y + pos_.y + 115;
    npc.ani_index = 0;
    NpcRenderSystem::RenderNpc(npc);
  }
  // level
  Freetype::LoadSize(12);
  Freetype::LoadColor(255, 255, 255, 255);
  node = WzResource::LoadMSNode(u"lv");
  auto lv_str = static_cast<wz::Property<std::u16string>*>(node)->get();
  node = QuestGameInstance::LoadQuestNode(detail_quest_);
  node = node->find(u"Check/0/lvmin");
  int lv = 1;
  if (node) {
    lv = static_cast<wz::Property<int>*>(node)->get();
  }
  auto tmp = std::to_string(lv);
  lv_str = lv_str + u" " + std::u16string{tmp.begin(), tmp.end()} + u"+" +
           u" (" + detail_quest_ + u")";
  Freetype::DrawLine(lv_str, pos_.x + 269, pos_.y + 70);

  // name
  node = QuestGameInstance::LoadQuestNode(detail_quest_);
  node = node->find(u"QuestInfo/name");
  auto name = static_cast<wz::Property<std::u16string>*>(node)->get();
  if (name.size() > 19) {
    name = name.substr(0, 19) + u"...";
  }
  Freetype::LoadBold(true);
  Freetype::LoadColor(255, 255, 255, 255);
  Freetype::LoadSize(12);
  Freetype::DrawLine(name, pos_.x + 276, pos_.y + 36);
  Freetype::LoadBold(false);
  RenderDetailAvaliable();
  RenderDetailComplete();
  RenderDetailProgress();
}

bool QuestUiSystem::Render() {
  RenderBackgrnd();
  RenderUI();
  RenderQuests();
  RenderQuestDetail();
  return true;
}

SDL_FPoint QuestUiSystem::LoadWh() {
  if (detail_) {
    return {553, 398};
  } else {
    return {247, 398};
  }
}

void QuestUiSystem::Open() {
  const bool was_open = std::ranges::contains(System::render_systems_, &Render);
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    detail_ = true;

    // 进入角色后第一次打开 QuestUI：没有选中任务、或者选中的任务不在当前页签
    // 的列表里（读档时会把 detail_quest_ 预置成某个进行中的任务，但当前页签
    // 可能显示的是"可接任务"），且列表里有任务时，默认选中第一个。
    bool selected_in_tab = false;
    if (!detail_quest_.empty()) {
      for (const auto& [k, v] : LoadTabQuests(active_tab_)) {
        for (const auto& q : v) {
          if (q.quest_id == detail_quest_) {
            selected_in_tab = true;
            break;
          }
        }
        if (selected_in_tab) {
          break;
        }
      }
    }
    if (!selected_in_tab) {
      TrySelectTopQuest();
      pages_[1] = 0;
    }

    auto wh = LoadWh();
    auto& camera = CameraGameInstance::camera_;
    pos_.x = (camera.w - wh.x) / 2;
    pos_.y = (camera.h - wh.y) / 2;

    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);

    EventMotion(nullptr);
    if (!was_open) {
      AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
    }
  }
}

void QuestUiSystem::Close() {
  const bool was_open = std::ranges::contains(System::render_systems_, &Render);
  std::erase(System::render_systems_, Render);
  std::erase(System::render_systems_, RenderInfo);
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
  fold.reset();
  d_quest.reset();
  quest_name.clear();
  checkbox_quest_name.clear();
  drag_.reset();
}

void QuestUiSystem::EventTop() {
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);

    EventMotion(nullptr);
  }
}

void QuestUiSystem::EventDragStart(SDL_Event* event) {
  auto wh = LoadWh();
  SDL_FRect pos_rect = {pos_.x, pos_.y, wh.x, 20};
  SDL_FPoint mouse_pos = {event->button.x, event->button.y};
  if (SDL_PointInRectFloat(&mouse_pos, &pos_rect)) {
    drag_ = {pos_.x - event->button.x, pos_.y - event->button.y};
  }
  return;
}

void QuestUiSystem::EventDragEnd() {
  drag_ = std::nullopt;
  return;
}

void QuestUiSystem::EventDragMove(SDL_Event* event) {
  if (drag_.has_value()) {
    pos_ = {event->motion.x + drag_->x, event->motion.y + drag_->y};
    auto& camera = CameraGameInstance::camera_;
    auto [w, h] = LoadWh();
    pos_.x = std::clamp(pos_.x, (float)0, camera.w - w);
    pos_.y = std::clamp(pos_.y, (float)0, camera.h - h);
  }
  return;
}

void QuestUiSystem::Toggle() {
  auto fn = &Render;
  if (std::ranges::contains(System::render_systems_, fn)) {
    Close();
  } else {
    Open();
  }
}

bool QuestUiSystem::CursorIn() {
  auto [w, h] = LoadWh();
  auto& mouse = Window::mouse_pos_;
  SDL_FRect pos_rect{pos_.x, pos_.y, w, h};
  return SDL_PointInRectFloat(&mouse, &pos_rect);
}

bool QuestUiSystem::EventCheckbox() {
  if (!checkbox_quest_name.empty()) {
    auto fn = &QuestAlarmUiSystem::Render;
    if (!std::ranges::contains(System::render_systems_, fn)) {
      QuestAlarmUiSystem::Open();
    }
    if (QuestAlarmUiSystem::quests_.contains(checkbox_quest_name)) {
      QuestAlarmUiSystem::quests_.erase(checkbox_quest_name);
    } else {
      QuestAlarmUiSystem::quests_.insert(checkbox_quest_name);
    }
    return true;
  }
  return false;
}

void QuestUiSystem::EventFold() {
  if (fold.has_value()) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
    if (disable_fold_.contains(fold.value())) {
      disable_fold_.erase(fold.value());
    } else {
      disable_fold_.insert(fold.value());
    }
  }
  auto count = LoadVscrNum0();
  count = std::max(count - 16, 0);
  pages_[0] = std::min(pages_[0], count);
}

void QuestUiSystem::EventQuest() {
  if (d_quest.has_value()) {
    detail_quest_ = d_quest.value();
    read_quests_.insert(d_quest.value());
    pages_[1] = 0;
    AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
  }
  return;
}

  // 当前 tab 没有任何任务时，在列表区域显示对应提示图。
void QuestUiSystem::TrySelectTopQuest() {
  for (const auto& [k, v] : LoadTabQuests(active_tab_)) {
    if (!v.empty()) {
      detail_quest_ = v.front().quest_id;
      return;
    }
  }
  detail_quest_ = u"";
}

// 无价值任务: 可接任务里等级远低于要求(>= 要求等级+10)
bool QuestUiSystem::IsWorthlessQuest(const GameQuest& q) {
  if (active_tab_ != 0) {
    return false;
  }
  auto node = QuestGameInstance::LoadQuestNode(q.quest_id);
  auto lvmin = node->find(u"Check/0/lvmin");
  if (lvmin == nullptr) {
    return false;
  }
  auto req = static_cast<wz::Property<int>*>(lvmin)->get();
  return CharacterGameInstance::self_.level >= req + 10;
}

void QuestUiSystem::EventButtonClose() {
  Close();
}

void QuestUiSystem::EventButtonDetail() {
  detail_ = !detail_;
}

// 放弃当前选中的进行中任务：先弹出 NoticeUi 的确认框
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
    QuestUiSystem::pages_[1] = 0;
    AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
  };
  NoticeUiSystem::Open();
  AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
}

// 添加/取消任务提醒
void QuestUiSystem::EventButtonAlarm() {
  if (!QuestGameInstance::progress_quests_.contains(detail_quest_)) {
    return;
  }
  auto& quests = QuestAlarmUiSystem::quests_;
  if (quests.contains(detail_quest_)) {
    quests.erase(detail_quest_);
  } else {
    auto alarm = &QuestAlarmUiSystem::Render;
    if (!std::ranges::contains(System::render_systems_, alarm)) {
      // 注意: Open 内部会 Close 并清空提醒列表, 所以先开窗再插入
      QuestAlarmUiSystem::Open();
    }
    if (quests.size() < 5) {
      quests.insert(detail_quest_);
    }
  }
  AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
}

bool QuestUiSystem::EventUI(SDL_Event* event) {
  EventFold();
  EventQuest();
  if (EventCheckbox()) {
    return true;
  }
  auto& components = GetComponent();
  for (auto& component : components) {
    if (auto* tab = std::get_if<Tab>(&component)) {
      if (auto i = tab->Click()) {
        if (active_tab_ != *i) {
          disable_fold_ = {};
          pages_[0] = 0;
          pages_[1] = 0;
          active_tab_ = *i;
          TrySelectTopQuest();
          // components 是在切换 tab 前构建的，里面 Scroll 的 val 还是旧页；
          // 不能继续走下面的 scroll->Click()，否则会把刚重置的 page 写回旧值。
          return false;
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
      const uint32_t val = scroll->Click();
      if (scroll_index == list_scroll_ord_) {
        pages_[0] = static_cast<int>(val);
      } else if (scroll_index == detail_scroll_ord_) {
        pages_[1] = static_cast<int>(val);
      }
      scroll_index++;
    }
  }
  return false;
}

void QuestUiSystem::EventMotionBtAudio(SDL_Event* event) {
  static int8_t bt_audio = -1;
  int8_t bt_in = static_cast<int8_t>(ButtonHoverIndex(GetComponent()));
  if (bt_in != -1 && bt_audio != bt_in) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseOver");
  }
  bt_audio = bt_in;
}

bool QuestUiSystem::RenderInfo() {
  if (CursorGameInstance::cursor_ui_ != Render) {
    return true;
  }
  if (!quest_name.empty() && !CursorGameInstance::modal_overlay_) {
    auto& mouse_pos = Window::mouse_pos_;
    SDL_FPoint show_pos = {mouse_pos.x + 15, mouse_pos.y + 20};
    TooltipUiSystem::RenderStr(quest_name, show_pos.x, show_pos.y);
  }
  return true;
}

void QuestUiSystem::EventMotion(SDL_Event* event) {
  auto& sys = System::render_systems_;
  std::erase(sys, RenderInfo);
  auto it = std::ranges::find(sys, &CursorRenderSystem::Render);
  if (it != sys.end()) {
    sys.insert(it, RenderInfo);
  }
}

void QuestUiSystem::EventWheel(SDL_Event* event) {
  if (CursorGameInstance::cursor_ui_ != Render) {
    return;
  }
  auto& mouse_pos = Window::mouse_pos_;
  SDL_FRect pos_r;
  pos_r.x = (int)pos_.x + detail_lt.x;
  pos_r.y = (int)pos_.y + detail_lt.y;
  pos_r.w = 305;
  pos_r.h = 396;
  const auto wheel_func = [&](int& page, int size) {
    auto dy = event->wheel.integer_y;
    if (page > 0 && dy > 0) {
      page--;
    }
    if (page < size && dy < 0) {
      page++;
    }
    return;
  };
  bool detail_in = SDL_PointInRectFloat(&mouse_pos, &pos_r);
  if (detail_ && detail_in) {
    auto size = LoadVscrNum1() - 16;
    size = std::max(0, size);
    wheel_func(pages_[1], size);
  } else {
    auto size = LoadVscrNum0() - 16;
    size = std::max(0, size);
    wheel_func(pages_[0], size);
  }
  return;
}

bool QuestUiSystem::Event(SDL_Event* event) {
  static int vscroll_drag = -1;
  bool r = true;
  switch (event->type) {
    case SDL_EVENT_KEY_DOWN: {
      auto scan_code = event->key.scancode;
      switch (scan_code) {
        case SDL_SCANCODE_ESCAPE: {
          Close();
          return false;
          break;
        }
        default: {
          break;
        }
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        if (CursorGameInstance::cursor_ui_ == Render) {
          EventTop();
          EventDragStart(event);
          DispatchScrollDragStart(GetComponent(), vscroll_drag,
                                  {event->button.x, event->button.y});
          r = false;
        }
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        if (CursorGameInstance::cursor_ui_ == Render) {
          r = !EventUI(event);
        }
        EventDragEnd();
        vscroll_drag = -1;
      }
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
        uint32_t val = static_cast<uint32_t>(std::max(pages_[page_slot], 0));
        if (DispatchScrollDragMove(GetComponent(), vscroll_drag,
                                   {event->motion.x, event->motion.y}, val)) {
          pages_[page_slot] = static_cast<int>(val);
        }
      }
      EventDragMove(event);
      EventMotionBtAudio(event);
      EventMotion(event);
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

void QuestUiSystem::AcceptQuest(const std::u16string& id) {
  if (detail_quest_ == id) {
    detail_quest_ = u"";
  }
  if (quest_name == id) {
    quest_name = u"";
  }
}

void QuestUiSystem::CompleteQuest(const std::u16string& id) {
  AcceptQuest(id);
}

}  // namespace sdlms
