#include "src/client/system/ui/skill_ui_system.h"

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/component/scroll.h"
#include "src/client/system/ui/component/tab.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/client/system/ui/tooltip_ui_system.h"
#include "src/client/system/ui/window_position_memory.h"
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
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

namespace {

std::u16string TruncateText(const std::u16string& text, float max_width) {
  if (Freetype::LoadW(text) <= max_width) {
    return text;
  }
  const std::u16string dots = u"...";
  const float dots_width = Freetype::LoadW(dots);
  if (dots_width >= max_width) {
    return dots;
  }
  std::u16string result;
  for (char16_t c : text) {
    auto next = result + c;
    if (Freetype::LoadW(next) + dots_width > max_width) {
      break;
    }
    result = std::move(next);
  }
  return result + dots;
}

bool MeetsSkillRequirements(const std::u16string& id) {
  // 本地 WZ 的 req 前置表（095 reqSkill 同义）统一走公共判定。
  return JobSkillGameInstance::MeetsSkillReq(id);
}

bool CanUpgradeSkill(const std::u16string& id, int active_tab) {
  const auto& sps = JobSkillGameInstance::remain_point_;
  if (sps.size() <= static_cast<size_t>(active_tab) ||
      sps.at(active_tab) == 0) {
    return false;
  }
  if (!MeetsSkillRequirements(id)) {
    return false;
  }
  return JobSkillGameInstance::LoadSkiLevel(id) <
         SkillGameInstance::LoadSkiMaxLvl(id);
}

bool ShouldGraySkillIcon(const std::u16string& id) {
  // 已学会的技能不灰；0 级且前置不满足才灰。
  return JobSkillGameInstance::LoadSkiLevel(id) == 0 &&
         !MeetsSkillRequirements(id);
}
}  // namespace

SDL_FPoint SkillUiSystem::LoadWh() {
  return {197, 371};
}

bool SkillUiSystem::CursorIn() {
  auto [w, h] = LoadWh();
  auto& mouse = Window::mouse_pos_;
  SDL_FRect pos_rect{pos_.x, pos_.y, w, h};
  return SDL_PointInRectFloat(&mouse, &pos_rect);
}

void SkillUiSystem::Open() {
  const bool was_open = std::ranges::contains(System::render_systems_, &Render);
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    auto wh = LoadWh();
    auto& camera = CameraGameInstance::camera_;
    if (auto last = WindowPositionMemory::Load(&Render, wh.x, wh.y)) {
      pos_ = *last;
    } else {
      pos_.x = (camera.w - wh.x) / 2;
      pos_.y = (camera.h - wh.y) / 2;
    }

    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);

    EventMotion(nullptr);
    if (!was_open) {
      AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
    }
  }
}

void SkillUiSystem::Close() {
  const bool was_open = std::ranges::contains(System::render_systems_, &Render);
  std::erase(System::render_systems_, Render);
  std::erase(System::render_systems_, RenderInfo);
  std::erase(System::event_systems_, Event);

  EventDragEnd();
  if (was_open) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
  }
}

void SkillUiSystem::Reset() {
  active_tab_ = 0;
  page_ = 0;
  pos_ = {0, 0};
  drag_.reset();
}

void SkillUiSystem::SelectFirstJobTab() {
  active_tab_ = 1;
  page_ = 0;
}

void SkillUiSystem::SelectSecondJobTab() {
  // 技能树按 [新手, 一转, 二转, ...] 排列，二转就是最后一个职业页。
  ResetJobTab();
}

void SkillUiSystem::ResetJobTab() {
  auto ski_tree =
      JobSkillGameInstance::LoadSkiTree(CharacterGameInstance::self_.job);
  if (ski_tree.empty()) {
    active_tab_ = 0;
  } else {
    active_tab_ = static_cast<uint8_t>(ski_tree.size() - 1);
  }
  page_ = 0;
}

void SkillUiSystem::EventTop() {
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

void SkillUiSystem::EventDragStart(SDL_Event* event) {
  auto wh = LoadWh();
  SDL_FRect pos_rect = {pos_.x, pos_.y, wh.x, 20};
  SDL_FPoint mouse_pos = {event->button.x, event->button.y};
  if (SDL_PointInRectFloat(&mouse_pos, &pos_rect)) {
    drag_ = {pos_.x - event->button.x, pos_.y - event->button.y};
  }
  return;
}

void SkillUiSystem::EventDragEnd() {
  drag_ = std::nullopt;
  return;
}

void SkillUiSystem::EventDragMove(SDL_Event* event) {
  if (drag_.has_value()) {
    pos_ = {event->motion.x + drag_->x, event->motion.y + drag_->y};
    auto& camera = CameraGameInstance::camera_;
    auto [w, h] = LoadWh();
    pos_.x = std::clamp(pos_.x, (float)0, camera.w - w);
    pos_.y = std::clamp(pos_.y, (float)0, camera.h - h);
    WindowPositionMemory::Save(&Render, pos_);
  }
  return;
}

void SkillUiSystem::RenderBackgrnd() {
  static auto back_texture =
      WzResource::LoadTexture(WzResource::ui_->find(u"Skill.img/backgrnd"));
  SDL_FRect pos_rect = {
      pos_.x,
      pos_.y,
      (float)back_texture->w,
      (float)back_texture->h,
  };
  Window::Render(back_texture, nullptr, &pos_rect);
}

static std::u16string mouse_skill_id;

void SkillUiSystem::RenderSkillEntry() {
  mouse_skill_id = u"";
  auto entry =
      WzResource::LoadTexture(WzResource::ui_->find(u"Skill.img/entry/skill1"));

  const SDL_FPoint lt{8, 99};
  const SDL_FPoint rb{184, 334};
  const SDL_FPoint pos_icon{2, 2};
  const uint8_t max_scroll_num = 6;
  const auto l =
      (rb.y - lt.y - max_scroll_num * entry->h) / (max_scroll_num - 1);
  auto self_job = CharacterGameInstance::self_.job;
  auto ski_tree = JobSkillGameInstance::LoadSkiTree(self_job);
  JobType jt = ski_tree.at(active_tab_);

  auto& mouse_pos = Window::mouse_pos_;
  // 判断按钮是否被遮挡
  auto cursor_in = CursorGameInstance::cursor_ui_;
  uint8_t i = 0;
  auto nodes = JobSkillGameInstance::LoadJobSkis(jt);
  for (auto it = nodes.begin() + page_; it != nodes.end(); ++it) {
    auto& k = it->first;
    auto& v = it->second;
    if (i >= max_scroll_num) {
      break;
    }
    auto skl_id = std::string{k.begin(), k.end()};
    auto skl_id2 = std::stoi(skl_id);

    SDL_Texture* ski_texture;
    auto ski_level = JobSkillGameInstance::LoadSkiLevel(k);
    const bool disabled = ShouldGraySkillIcon(k);
    SDL_Texture* entry_texture = entry;
    SDL_FRect pos_rect = {
        pos_.x + lt.x + 2,
        pos_.y + lt.y + i * entry->h + l * i + 2,
        static_cast<float>(32),
        static_cast<float>(32),
    };
    if (SDL_PointInRectFloat(&mouse_pos, &pos_rect)) {
      mouse_skill_id = k;
    }
    if (!disabled) {
      if (SDL_PointInRectFloat(&mouse_pos, &pos_rect) && cursor_in == Render &&
          !CursorGameInstance::modal_overlay_) {
        ski_texture =
            WzResource::LoadTexture(v[0]->get_child(u"iconMouseOver"));
      } else {
        ski_texture = WzResource::LoadTexture(v[0]->get_child(u"icon"));
      }
    } else {
      // 0 级且前置不满足（或没有可加点数）：灰色禁用。
      ski_texture = WzResource::LoadTexture(v[0]->get_child(u"iconDisabled"));
      entry_texture = WzResource::LoadTexture(
          WzResource::ui_->find(u"Skill.img/entry/skill0"));
    }
    // render backgrnd
    pos_rect = {
        pos_.x + lt.x,
        pos_.y + lt.y + i * entry->h + l * i,
        static_cast<float>(entry_texture->w),
        static_cast<float>(entry_texture->h),
    };
    Window::Render(entry_texture, nullptr, &pos_rect);

    pos_rect = {
        pos_.x + lt.x + 2,
        pos_.y + lt.y + i * entry->h + l * i + 2,
        static_cast<float>(ski_texture->w),
        static_cast<float>(ski_texture->h),
    };
    Window::Render(ski_texture, nullptr, &pos_rect);
    // render ski_name
    auto ski_name = SkillGameInstance::LoadSkiName(k);
    Freetype::LoadColor(disabled ? 128 : 0, disabled ? 128 : 0,
                        disabled ? 128 : 0, 255);
    Freetype::LoadSize(12);
    Freetype::DrawLine(TruncateText(ski_name.name, 100),
                       pos_.x + lt.x + 40, pos_rect.y - 3);
    auto ski_level2 = std::to_string(ski_level);
    auto ski_level3 = std::u16string{ski_level2.begin(), ski_level2.end()};
    Freetype::DrawLine(ski_level3, pos_.x + lt.x + 40, pos_rect.y + 15);

    i++;
  }
}

bool SkillUiSystem::RenderInfo() {
  if (!mouse_skill_id.empty() && !CursorGameInstance::modal_overlay_ &&
      CursorGameInstance::cursor_ui_ == Render) {
    auto& mouse_pos = Window::mouse_pos_;
    SDL_FPoint show_pos = {mouse_pos.x + 15, mouse_pos.y + 15};
    TooltipUiSystem::RenderSkill(
        mouse_skill_id, JobSkillGameInstance::LoadSkiLevel(mouse_skill_id),
        show_pos.x, show_pos.y);
  }
  return true;
}

static std::u16string ski_button_id = u"";

UIComponents& SkillUiSystem::GetComponent() {
  const static std::array<Button::Callback, 1> kCallbacks = {
      EventClose,
  };

  components_.clear();
  ski_button_id = u"";

  auto wh = LoadWh();
  auto self_job = CharacterGameInstance::self_.job;
  auto ski_tree = JobSkillGameInstance::LoadSkiTree(self_job);
  JobType jt = ski_tree.at(active_tab_);
  self_job = JobSkillGameInstance::LoadJobId(jt);
  auto skill_node = JobSkillGameInstance::LoadJobSkis(jt);

  const int max_scroll = 6;
  const int entry_h = 35;
  const float l = (334 - 99 - max_scroll * entry_h) / (max_scroll - 1);

  // 构建按钮列表
  std::vector<wz::Node*> nodes = {WzResource::ui_->find(u"Basic.img/BtClose")};
  std::vector<SDL_FRect> rects = {{wh.x - 20, 8, 12, 12}};

  const auto disable_ski = [](std::u16string id) {
    return !CanUpgradeSkill(id, active_tab_);
  };

  std::vector<bool> disable = {
      false,
  };

  for (int i = 0; i < max_scroll && i < skill_node.size(); ++i) {
    nodes.push_back(WzResource::ui_->find(u"Basic.img/BtUP"));
    rects.push_back({8 + 146, 99 + i * entry_h + l * i + 22, 12, 12});
    auto id = (skill_node.begin() + page_ + i)->first;
    disable.push_back(disable_ski(id));
  }

  // 渲染所有按钮
  bool cursor_on_ui = CursorGameInstance::cursor_ui_ == Render;
  bool modal_blocked = CursorGameInstance::modal_overlay_;

  for (size_t i = 0; i < nodes.size(); ++i) {
    SDL_FRect rect = {rects[i].x + (int)pos_.x, rects[i].y + (int)pos_.y,
                      rects[i].w, rects[i].h};
    Button button{.node = nodes[i],
                  .rect = rect,
                  .enable = !disable[i],
                  .focused = cursor_on_ui && !modal_blocked};
    if (i >= 1 && button.Hover()) {
      ski_button_id = (skill_node.begin() + page_ + (i - 1))->first;
    }
    components_.push_back(button);
    if (i < kCallbacks.size()) {
      std::get<Button>(components_.back()).callback = kCallbacks[i];
    }
  }

  static auto tab_node = WzResource::ui_->find(u"Skill.img/tab:grade");
  std::vector<SDL_FRect> tab_rects;
  for (size_t i = 0; i < ski_tree.size(); i++) {
    tab_rects.push_back(
        SDL_FRect{static_cast<float>(int(pos_.x) + 5 + 33 * (int)i),
                  static_cast<float>(int(pos_.y) + 24), 33, 19});
  }
  components_.push_back(
      Tab{tab_node, u"selected", u"normal", tab_rects, active_tab_});

  const SDL_FPoint vscr_lt{174, 98};
  const uint32_t vscr_length = 236;
  Scroll scroll(page_, static_cast<uint32_t>(skill_node.size()), vscr_length,
                6);
  scroll.pos = {static_cast<float>((int)pos_.x + vscr_lt.x),
                static_cast<float>((int)pos_.y + vscr_lt.y)};
  scroll.top = cursor_on_ui && !modal_blocked;
  components_.push_back(scroll);
  return components_;
}


void SkillUiSystem::RenderBook() {
  auto self_job = CharacterGameInstance::self_.job;
  auto ski_tree = JobSkillGameInstance::LoadSkiTree(self_job);
  JobType jt = ski_tree.at(active_tab_);
  auto job_str = JobSkillGameInstance::LoadJobId(jt);

  auto icon_node = WzResource::skill_->find(job_str + u".img/info/icon");
  auto t = WzResource::LoadTexture(icon_node);
  SDL_FRect pos_rect{
      pos_.x + 15,
      pos_.y + 57,
      static_cast<float>(t->w),
      static_cast<float>(t->h),
  };
  Window::Render(t, nullptr, &pos_rect);

  auto book_node =
      WzResource::LoadStringNode(u"Skill.img/" + job_str + u"/bookName");
  auto book_name = static_cast<wz::Property<std::u16string>*>(book_node)->get();
  Freetype::LoadSize(12);
  Freetype::LoadColor(255, 255, 255, 255);
  Freetype::DrawLine(TruncateText(book_name, 120), pos_rect.x + 35,
                     pos_rect.y + 6);
}

void SkillUiSystem::RenderPoint() {
  uint32_t point = 0;
  if (JobSkillGameInstance::remain_point_.size() > active_tab_) {
    point = JobSkillGameInstance::remain_point_[active_tab_];
  }
  Freetype::LoadSize(12);
  Freetype::LoadColor(0, 0, 0, 255);
  auto str = std::to_string(point);
  std::u16string str2{str.begin(), str.end()};
  auto w = Freetype::LoadW(str2);
  Freetype::DrawLine(str2, pos_.x + 104 - w, pos_.y + 347);
}

bool SkillUiSystem::Render() {
  RenderBackgrnd();
  RenderSkillEntry();
  RenderUI();
  RenderBook();
  RenderPoint();
  return true;
}

void SkillUiSystem::Toggle() {
  auto fn = &Render;
  if (std::ranges::contains(System::render_systems_, fn)) {
    Close();
  } else {
    Open();
  }
}

void SkillUiSystem::EventButtonSkiUp() {
  if (ski_button_id == u"") {
    return;
  }
  if (!CanUpgradeSkill(ski_button_id, active_tab_)) {
    return;
  }
  auto ski_id =
      std::stoi(std::string(ski_button_id.begin(), ski_button_id.end()));
  JobSkillGameInstance::skill_point_[ski_id] += 1;
  JobSkillGameInstance::remain_point_[active_tab_] -= 1;
  CharacterStatGameInstance::Update();
  AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
  return;
}

void SkillUiSystem::EventClose() {
  Close();
}

bool SkillUiSystem::EventUI(SDL_Event* event) {
  if (event->type == SDL_EVENT_MOUSE_BUTTON_UP &&
      event->button.button == SDL_BUTTON_LEFT) {
    EventButtonSkiUp();
  }
  EventClickSki(event);
  auto& components = GetComponent();
  for (auto& component : components) {
    if (auto* tab = std::get_if<Tab>(&component)) {
      if (auto i = tab->Click()) {
        active_tab_ = *i;
        page_ = 0;
        return false;
      }
    }
  }
  bool consumed = DispatchButtonClick(components, true);
  for (auto& component : components) {
    if (auto* scroll = std::get_if<Scroll>(&component)) {
      page_ = scroll->Click();
    }
  }
  return consumed;
}

bool SkillUiSystem::EventClickSki(SDL_Event* event) {
  if (CursorGameInstance::cursor_hand_net_.has_value()) {
    return false;
  }
  if (!mouse_skill_id.empty()) {
    if (event->button.clicks >= 1) {
      auto id = mouse_skill_id;
      if (!SkillGameInstance::LoadSkiActive(id)) {
        return false;
      }
      if (JobSkillGameInstance::LoadSkiLevel(id) == 0) {
        return false;
      }
      auto val = std::string{id.begin(), id.end()};
      auto sub_val = std::stoi(val);

      if (CursorGameInstance::cursor_hand_.has_value()) {
        if (CursorGameInstance::cursor_hand_->type ==
            CursorGameInstance::CursorHandType::kSkill) {
          if (CursorGameInstance::cursor_hand_->sub_val == sub_val) {
            // run_skill
            auto& c = CharacterGameInstance::self_;
            CharacterLogicSystem::RunSkill(c, id);
          }
        }
        CursorGameInstance::cursor_hand_ = std::nullopt;
        AudioGameInstance::PlayNow(u"UI.img/DragEnd");
        return false;
      } else {
        AudioGameInstance::PlayNow(u"UI.img/DragStart");
        CursorGameInstance::cursor_hand_ = {
            .type = CursorGameInstance::CursorHandType::kSkill,
            .val = active_tab_,
            .sub_val = static_cast<uint32_t>(sub_val),
        };
      }
    }
    return true;
  }
  return false;
}

void SkillUiSystem::EventMotion(SDL_Event* event) {
  auto& sys = System::render_systems_;
  std::erase(sys, RenderInfo);
  auto it = std::ranges::find(sys, &CursorRenderSystem::Render);
  if (it != sys.end()) {
    sys.insert(it, RenderInfo);
  }
}

void SkillUiSystem::EventWheel(SDL_Event* event) {
  if (CursorGameInstance::cursor_ui_ != Render) {
    return;
  }
  auto dy = event->wheel.integer_y;
  if (dy > 0) {
    // up
    if (page_ > 0) {
      page_ -= 1;
    }
  } else {
    // down
    auto self_job = CharacterGameInstance::self_.job;
    auto ski_tree = JobSkillGameInstance::LoadSkiTree(self_job);
    JobType jt = ski_tree.at(active_tab_);
    // 根据active_tab获取技能组
    auto skill_node = JobSkillGameInstance::LoadJobSkis(jt);
    int size = skill_node.size() - 6;
    size = std::max(0, size);
    if (page_ < size) {
      page_++;
    }
  }
}

void SkillUiSystem::EventMotionBtAudio(SDL_Event* event) {
  // 重建按钮列表：GetComponent() 会按悬停位置更新 ski_button_id
  GetComponent();
  static std::u16string ski_button_i;
  if (!ski_button_id.empty() && ski_button_i.empty()) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseOver");
    ski_button_i = ski_button_id;
    return;
  }
  ski_button_i = ski_button_id;

  static int8_t bt_audio = -1;
  int8_t bt_in = -1;
  if (!components_.empty() && std::get<Button>(components_[0]).Hover()) {
    bt_in = 0;
  }
  if (bt_in != -1 && bt_audio != bt_in) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseOver");
  }
  bt_audio = bt_in;
}

bool SkillUiSystem::Event(SDL_Event* event) {
  static int vscroll_drag = -1;
  bool r = true;
  switch (event->type) {
    case SDL_EVENT_KEY_DOWN: {
      auto scan_code = event->key.scancode;
      switch (scan_code) {
        case SDL_SCANCODE_ESCAPE: {
          EventClose();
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
      if (vscroll_drag >= 0) {
        uint32_t val = page_;
        if (DispatchScrollDragMove(GetComponent(), vscroll_drag,
                                   {event->motion.x, event->motion.y}, val)) {
          page_ = static_cast<uint8_t>(val);
        }
      }
      EventMotionBtAudio(event);
      EventMotion(event);
      EventDragMove(event);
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

}  // namespace sdlms
