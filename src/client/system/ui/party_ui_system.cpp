#include "src/client/system/ui/party_ui_system.h"
#include "src/server/server_main.h"

#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/party_game_instance.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/component/scroll.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/freetype/freetype.h"
#include "src/common/request/client_request.h"
#include "src/common/wz/wz_resource.h"
#include <wz/Property.h>

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <wz/Node.h>

#include <algorithm>
#include <string>
#include <functional>
#include <cstdio>

namespace sdlms {

namespace {

// 内容区原点：UI/UserList.img/vector:childwnd_lt（默认 7,50）
SDL_FPoint LoadChildwndLt() {
  SDL_FPoint lt{7.0f, 50.0f};
  if (auto* n = WzResource::ui_->find(u"UserList.img/vector:childwnd_lt");
      n != nullptr && n->type == wz::Type::Vector2D) {
    auto v = static_cast<wz::Property<wz::WzVec2D>*>(n)->get();
    lt = {static_cast<float>(v.x), static_cast<float>(v.y)};
  }
  return lt;
}

struct ListScrollCfg {
  float x = 292.0f;
  float y = 57.0f;
  int length = 258;
  int wheel = 289;
};

// 滚动条参数全部取自 UI/UserList.img/Party/scroll:list_scroll
const ListScrollCfg& LoadListScrollCfg() {
  static ListScrollCfg cfg = [] {
    ListScrollCfg c;
    if (auto* n = WzResource::ui_->find(u"UserList.img/Party/scroll:list_scroll")) {
      if (auto* lt = n->get_child(u"lt"); lt != nullptr &&
                                          lt->type == wz::Type::Vector2D) {
        auto v = static_cast<wz::Property<wz::WzVec2D>*>(lt)->get();
        c.x = static_cast<float>(v.x);
        c.y = static_cast<float>(v.y);
      }
      if (auto* len = n->get_child(u"length");
          len != nullptr && len->type == wz::Type::Int) {
        c.length = static_cast<wz::Property<int32_t>*>(len)->get();
      }
      if (auto* wh = n->get_child(u"wheelRange");
          wh != nullptr && wh->type == wz::Type::Int) {
        c.wheel = static_cast<wz::Property<int32_t>*>(wh)->get();
      }
    }
    return c;
  }();
  return cfg;
}

std::u16string U16FromNum(uint32_t num) {
  auto s = std::to_string(num);
  return {s.begin(), s.end()};
}

// 参考图量取（窗口坐标，含 7px 边框）：
//   名字字形第一行 y=17，行距 24 → 17/41/65/89
//   HP 条外框 y=16（13 高），红色内层从 19 起
//   图标 ✚ y=17..23，★ 15x14 居中于名字行
constexpr float kRowH = 24;       // 行距
constexpr float kTopPad = 3;      // 顶部留白
constexpr float kBottomPad = 8;   // 底部留白（含下边框）
constexpr float kIconX = 8;       // 图标左边缘（星标和 ✚ 都从这开始）
constexpr float kNameX = 29;      // 名字左边缘
constexpr float kBarGap = 10;     // 名字与 HP 条之间的间距
constexpr float kBarW = 93;       // HP 条宽度（graduation 横向拉伸）
constexpr float kBarH = 13;
constexpr float kBarRight = 8;    // HP 条距窗口右边
constexpr float kMinW = 150;      // 窗口最小宽度

}  // namespace

void PartyUiSystem::RenderBackgrnd(float x, float y, float w, float h) {
  (void)w;
  (void)h;
  static auto bg =
      WzResource::LoadTexture(WzResource::ui_->find(u"UserList.img/backgrnd"));
  if (bg == nullptr) {
    return;
  }
  SDL_FRect r{x, y, static_cast<float>(bg->w), static_cast<float>(bg->h)};
  SDL_RenderTexture(Window::renderer_, bg, nullptr, &r);
}

void PartyUiSystem::RenderMembers() {
  if (!PartyGameInstance::data_.has_value()) {
    return;
  }
  const auto& party = PartyGameInstance::data_.value();
  // 布局全部取自 UI/UserList.img/Party/Member:
  //   name=(19,3) job=(122,2) level=(223,2) leader=(3,3)
  //   marginY=3, 列表区 vector:list_lt=(8,57)
  static auto leader_icon = WzResource::LoadTexture(
      WzResource::ui_->find(u"PartyHP.img/bossOn"));
  constexpr float kListX = 8.0f;
  // 表头 list_head 占 ~18px，数据行从它下面开始
  const float kListY = LoadListScrollCfg().y + 49.0f;
  constexpr float kRowH = 16.0f;
  constexpr float kMarginY = 3.0f;
  constexpr int kMaxRows = 16;

  Freetype::LoadSize(12);
  Freetype::LoadAligned(true);
  const int first = std::clamp(scroll_, 0,
                               std::max(0, static_cast<int>(party.members.size()) - kMaxRows));
  for (size_t k = static_cast<size_t>(first);
       k < party.members.size() && k < static_cast<size_t>(first + kMaxRows);
       ++k) {
    const auto& m = party.members[k];
    const size_t i = k - static_cast<size_t>(first);
    const float base_x = pos_.x + kListX;
    const float base_y = pos_.y + kListY + kRowH * static_cast<float>(i) +
                         kMarginY;
    // 队长标记
    if (m.player.client_id == party.captain_id && leader_icon != nullptr) {
      SDL_FRect r{base_x + 3, base_y - 3, static_cast<float>(leader_icon->w),
                  static_cast<float>(leader_icon->h)};
      SDL_RenderTexture(Window::renderer_, leader_icon, nullptr, &r);
    }
    std::u16string name;
    std::u16string job;
    int level = 0;
    if (m.player.character != nullptr) {
      name.assign(m.player.character->name.begin(),
                  m.player.character->name.end());
      // 职业 id -> 职业名（String.img/<job>）
      const std::u16string job_id{m.player.character->job.begin(),
                                  m.player.character->job.end()};
      if (!job_id.empty()) {
        if (auto* node =
                WzResource::ms_->get_root()->find(u"String.img/" + job_id);
            node != nullptr) {
          job = static_cast<wz::Property<std::u16string>*>(node)->get();
        }
      }
      if (job.empty()) {
        job = job_id;
      }
      level = m.player.character->level;
    }
    if (m.online) {
      Freetype::LoadColor(0, 0, 0, 255);
    } else {
      Freetype::LoadColor(130, 130, 130, 255);
    }
    Freetype::DrawLine(name, base_x + 19, base_y);
    Freetype::DrawLine(job, base_x + 122, base_y - 1);
    std::string lv = std::to_string(level);
    std::u16string lv16{lv.begin(), lv.end()};
    Freetype::DrawLine(lv16, base_x + 223, base_y - 1);
  }
}

SDL_FPoint PartyUiSystem::LoadWh() {
  // 095: 窗口尺寸就是 UserList.img/backgrnd 的尺寸
  static auto bg =
      WzResource::LoadTexture(WzResource::ui_->find(u"UserList.img/backgrnd"));
  if (bg != nullptr) {
    return {static_cast<float>(bg->w), static_cast<float>(bg->h)};
  }
  return {315.0f, 392.0f};
}


namespace {

// 按钮位置全部来自 UI/UserList.img/Party/button:*/normal/0 的 origin（取负即左上角）
struct PartyButtonDef {
  const char16_t* name;
  float x;
  float y;
  bool disabled;
};

// INVITE 暂不实现功能，直接画 disabled 帧
constexpr PartyButtonDef kPartyButtons[] = {
    {u"button:create", 28, 342, false},   {u"button:expel", 87, 342, false},
    {u"button:invite", 28, 363, true},    {u"button:leader", 146, 363, false},
    {u"button:leave", 87, 363, false},    {u"button:pickup", 146, 342, false},
    {u"button:whisper", 239, 342, false}, {u"button:talk", 239, 363, false},
};

}  // namespace

void PartyUiSystem::RenderButtons() {
  for (const auto& def : kPartyButtons) {
    std::u16string base = std::u16string(u"UserList.img/Party/") + def.name;
    const bool hover =
        CursorGameInstance::cursor_ui_ == Render && pos_.x + def.x <= Window::mouse_pos_.x &&
        Window::mouse_pos_.x < pos_.x + def.x + 60 &&
        pos_.y + def.y <= Window::mouse_pos_.y &&
        Window::mouse_pos_.y < pos_.y + def.y + 20;
    std::u16string path = base + (def.disabled ? u"/disabled/0"
                                  : hover      ? u"/mouseOver/0"
                                               : u"/normal/0");
    auto* node = WzResource::ui_->find(path);
    if (node == nullptr) {
      continue;
    }
    auto* tex = WzResource::LoadTexture(node);
    if (tex == nullptr) {
      continue;
    }
    SDL_FRect r{pos_.x + def.x, pos_.y + def.y, static_cast<float>(tex->w),
                static_cast<float>(tex->h)};
    SDL_RenderTexture(Window::renderer_, tex, nullptr, &r);
  }
}

namespace {

// 列表区：list_head（NAME/JOB/LU 表头）+ list_body（平铺的行底）
// 位置来自 UI/UserList.img/Party/vector:list_lt = (8,57) / list_rb = (289,315)
void RenderListFrame(float px, float py) {
  static auto head =
      WzResource::LoadTexture(WzResource::ui_->find(u"UserList.img/Party/list_head"));
  static auto body =
      WzResource::LoadTexture(WzResource::ui_->find(u"UserList.img/Party/list_body"));
  if (head == nullptr) {
    return;
  }
  SDL_FRect hr{px, py, static_cast<float>(head->w), static_cast<float>(head->h)};
  SDL_RenderTexture(Window::renderer_, head, nullptr, &hr);
  if (body == nullptr) {
    return;
  }
  // 表头下面平铺到列表底部（57 + 258 = 315）
  constexpr float kListBottom = 296.0f;
  for (float y = py + static_cast<float>(head->h); y < kListBottom;
       y += static_cast<float>(body->h)) {
    SDL_FRect br{px, y, static_cast<float>(body->w),
                 static_cast<float>(body->h)};
    SDL_RenderTexture(Window::renderer_, body, nullptr, &br);
  }
}

}  // namespace

namespace {

// 成员数 (n/6)：数字用状态栏 HP/MP 同一套素材 StatusBar.img/gauge/number，
// 位置放在 PARTY LIST 标题条右端（参考图）
void RenderMemberCount(float px, float py) {
  const int n = PartyGameInstance::data_.has_value()
                    ? static_cast<int>(PartyGameInstance::data_->members.size())
                    : 0;
  auto* node = WzResource::ui_->find(u"StatusBar.img/gauge/number");
  if (node == nullptr) {
    return;
  }
  float x = px;
  auto draw_child = [&](const std::u16string& name) {
    auto* child = node->get_child(name);
    if (child == nullptr) {
      return;  // 该字符素材不存在就跳过，绝不能让 LoadTexture 拿到空指针
    }
    auto* tex = WzResource::LoadTexture(child);
    if (tex == nullptr) {
      return;
    }
    SDL_FRect r{x, py, static_cast<float>(tex->w), static_cast<float>(tex->h)};
    SDL_RenderTexture(Window::renderer_, tex, nullptr, &r);
    x += static_cast<float>(tex->w);
  };
  draw_child(u"[");
  if (n >= 10) {
    draw_child(std::u16string(1, static_cast<char16_t>(u'0' + n / 10)));
  }
  draw_child(std::u16string(1, static_cast<char16_t>(u'0' + n % 10)));
  draw_child(u"slash");
  draw_child(u"6");
  draw_child(u"]");
}

}  // namespace


namespace {

// PARty LIST 标题 + Pick-Up Rights（纯文字，不加载任何不确定的 WZ 节点）
void RenderTexts(float px, float py) {
  Freetype::LoadAligned(true);
  Freetype::LoadSize(12);
  // 标题横条：直接用 UI/UserList.img/Party/title（自带 PARTY LIST 文字和队伍图标）
  {
    static auto title_tex = WzResource::LoadTexture(
        WzResource::ui_->find(u"UserList.img/Party/title"));
    if (title_tex != nullptr) {
      // 标题条：顶部与右侧滚动条顶部对齐（scroll:list_scroll 的 lt.y），
      // x 从内容区原点 vector:childwnd_lt 开始
      const auto childwnd = LoadChildwndLt();
      const auto& scfg = LoadListScrollCfg();
      SDL_FRect r{px + childwnd.x, py + scfg.y,
                  static_cast<float>(title_tex->w),
                  static_cast<float>(title_tex->h)};
      SDL_RenderTexture(Window::renderer_, title_tex, nullptr, &r);
    }
  }
  // Pick-Up Rights：列表下方、按钮上方，右对齐
  Freetype::LoadColor(0, 0, 0, 255);
  const std::u16string pick = u"Pick-Up Rights: All";
  const float pw = Freetype::LoadW(pick);
  // 右端与下方 Display HP 文字右端对齐（滚动条左缘 - 4），并上移避开复选框
  const auto& scfg = LoadListScrollCfg();
  Freetype::DrawLine(pick, px + scfg.x - 4.0f - pw, py + scfg.y + 230.0f);
}

}  // namespace

namespace {

// “Display HP”复选框：用 Basic.img/CheckBox 的 normal/checked 贴图，
// 节点不存在时只画文字（不会崩）
void RenderShowHp(float px, float py) {
  const bool on = PartyUiSystem::show_hp_;
  // px 传右侧对齐位置，py 传滚动条底部；文字在勾选框右侧
  const std::u16string label = u"Display HP";
  Freetype::LoadAligned(true);
  Freetype::LoadSize(12);
  const float tw = Freetype::LoadW(label);
  // Basic.img/CheckBox 的结构是 0/0..0/3：0=未选中, 2=选中
  auto* node = WzResource::ui_->find(
      on ? u"Basic.img/CheckBox/0/2" : u"Basic.img/CheckBox/0/0");
  SDL_Texture* tex = node != nullptr ? WzResource::LoadTexture(node) : nullptr;
  const float box_w = tex != nullptr ? static_cast<float>(tex->w) : 0.0f;
  const float total_w = box_w + (box_w > 0 ? 4.0f : 0.0f) + tw;
  float x = px - total_w;
  if (tex != nullptr) {
    SDL_FRect r{x, py, box_w, static_cast<float>(tex->h)};
    SDL_RenderTexture(Window::renderer_, tex, nullptr, &r);
    x += box_w + 4.0f;
  }
  Freetype::LoadColor(0, 0, 0, 255);
  Freetype::DrawLine(label, x, py - 1.0f);
}

}  // namespace

namespace {

// 列表滚动条（UI/UserList.img/Party/scroll:list_scroll: path=Basic.img/VScr4,
// lt=(292,57), length=258）

void RenderListScroll(float px, float py, int total, int visible, int top) {
  const auto& cfg = LoadListScrollCfg();
  const int max_top = std::max(0, total - visible);
  Scroll scroll(static_cast<uint32_t>(max_top - top),
                static_cast<uint32_t>(std::max(total, visible)), cfg.length,
                static_cast<uint32_t>(visible));
  scroll.pos = {px, py};
  scroll.top = CursorGameInstance::cursor_ui_ == PartyUiSystem::Render;
  scroll.Render();
}

}  // namespace

namespace {

// 顶部页签 Buddy / Party / Blacklist（UI/UserList.img/tab:mainTab）
// UI 元素的宽高一律与贴图一致（不缩放）；起点取 tab:mainTab/lt，依次横排。
void RenderTabs(float win_x, float win_y) {
  auto* node = WzResource::ui_->find(u"UserList.img/tab:mainTab");
  SDL_FPoint lt{7.0f, 25.0f};
  if (node != nullptr) {
    if (auto* n = node->get_child(u"lt");
        n != nullptr && n->type == wz::Type::Vector2D) {
      auto v = static_cast<wz::Property<wz::WzVec2D>*>(n)->get();
      lt = {static_cast<float>(v.x), static_cast<float>(v.y)};
    }
  }
  constexpr int kSelected = 1;
  float x = win_x + lt.x;
  for (int i = 0; i < 3; ++i) {
    std::u16string path = u"UserList.img/tab:mainTab/";
    path += (i == kSelected) ? u"selected/" : u"normal/";
    path += static_cast<char16_t>(u'0' + i);
    auto* tex = WzResource::LoadTexture(WzResource::ui_->find(path));
    if (tex == nullptr) {
      continue;
    }
    SDL_FRect r{x, win_y + lt.y, static_cast<float>(tex->w),
                static_cast<float>(tex->h)};
    SDL_RenderTexture(Window::renderer_, tex, nullptr, &r);
    x += static_cast<float>(tex->w);
  }
}

}  // namespace

namespace {


}  // namespace

bool PartyUiSystem::Render() {
  // 没有队伍也要能打开（显示空列表 0/6）
  auto [w, h] = LoadWh();
  RenderBackgrnd(pos_.x, pos_.y, w, h);
  const auto childwnd = LoadChildwndLt();
  // 列表(表头)紧接在 PARTY LIST 标题条下方
  // 标题条高 27，再留 4px 间距
  const float list_top = pos_.y + LoadListScrollCfg().y + 31.0f;
  RenderListFrame(pos_.x + childwnd.x, list_top);
  {
    const int total = PartyGameInstance::data_.has_value()
                          ? static_cast<int>(PartyGameInstance::data_->members.size())
                          : 0;
    const auto& scfg = LoadListScrollCfg();
    RenderListScroll(pos_.x + scfg.x, pos_.y + scfg.y, total, 16, scroll_);
  }
  RenderMembers();
  RenderTexts(pos_.x, pos_.y);
  // 成员数画在标题条之后，避免被 title 贴图盖掉
  RenderMemberCount(pos_.x + 250.0f, pos_.y + LoadListScrollCfg().y + 6.0f);
  // 页签画在标题条之后，否则会被 PARTY LIST 盖住
  RenderTabs(pos_.x, pos_.y);
  {
    const auto& scfg2 = LoadListScrollCfg();
    RenderShowHp(pos_.x + scfg2.x - 4.0f,
                 pos_.y + scfg2.y + static_cast<float>(scfg2.length) - 12.0f);
  }

  RenderButtons();
  return true;
}

void PartyUiSystem::Open() {
  auto it = std::ranges::find(System::render_systems_, &Render);
  if (it != System::render_systems_.end()) {
    return;
  }
  it = std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    // 095 CUIPartyHP：默认停在左上角（聊天框下方）。
    pos_ = {10, 130};
    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
  }
}

void PartyUiSystem::Close() {
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
}

void PartyUiSystem::EventTop() {
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
  }
}

void PartyUiSystem::EventDragStart(SDL_Event* event) {
  auto [w, h] = LoadWh();
  // 整块面板都能按住拖动（原来只允许拖顶部 20px 的标题条）
  SDL_FRect pos_rect = {pos_.x, pos_.y, w, h};
  SDL_FPoint mouse_pos = {event->button.x, event->button.y};
  if (SDL_PointInRectFloat(&mouse_pos, &pos_rect)) {
    drag_ = {pos_.x - event->button.x, pos_.y - event->button.y};
    return;
  }
  // 兜底：按旧逻辑只拖标题条
  SDL_FRect title{pos_.x, pos_.y, w, 20};
  if (SDL_PointInRectFloat(&mouse_pos, &title)) {
    drag_ = {pos_.x - event->button.x, pos_.y - event->button.y};
  }
  return;
}

void PartyUiSystem::EventDragEnd() {
  drag_ = std::nullopt;
  return;
}

void PartyUiSystem::EventDragMove(SDL_Event* event) {
  if (drag_.has_value()) {
    pos_ = {event->motion.x + drag_->x, event->motion.y + drag_->y};
    auto& camera = CameraGameInstance::camera_;
    auto [w, h] = LoadWh();
    pos_.x = std::clamp(pos_.x, (float)0, camera.w - w);
    pos_.y = std::clamp(pos_.y, (float)0, camera.h - h);
  }
  return;
}

void PartyUiSystem::EventButtonLeave() {
  // 退队（095 SendWithdrawPartyMsg → CP 145 step2）。
  fbs::ClientCharacterPartyT cp;
  cp.step = 3;
  ClientRequest::SendToHost(cp);
}

void PartyUiSystem::Toggle() {
  auto fn = &Render;
  if (std::ranges::contains(System::render_systems_, fn)) {
    Close();
  } else {
    Open();
    // 没有队伍时按 P 直接打开邀请面板（095 CUIPartySearch 的入口）。
  }
}

bool PartyUiSystem::CursorIn() {
  auto [w, h] = LoadWh();
  auto& mouse = Window::mouse_pos_;
  SDL_FRect pos_rect{pos_.x, pos_.y, w, h};
  return SDL_PointInRectFloat(&mouse, &pos_rect);
}

bool PartyUiSystem::Event(SDL_Event* event) {
  bool r = true;
  switch (event->type) {
    case SDL_EVENT_MOUSE_WHEEL: {
      const auto& scfg = LoadListScrollCfg();
      SDL_FRect list{pos_.x + 8.0f, pos_.y + scfg.y, 280.0f,
                     static_cast<float>(scfg.length)};
      SDL_FPoint mp{event->wheel.mouse_x, event->wheel.mouse_y};
      if (SDL_PointInRectFloat(&mp, &list)) {
        const int total = PartyGameInstance::data_.has_value()
                              ? static_cast<int>(
                                    PartyGameInstance::data_->members.size())
                              : 0;
        const int max_top = std::max(0, total - 16);
        const int step = event->wheel.y > 0 ? -3 : 3;
        scroll_ = std::clamp(scroll_ + step, 0, max_top);
        return true;
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      // 滚动条：点击翻页
      {
        const auto& scfg = LoadListScrollCfg();
        SDL_FRect track{pos_.x + scfg.x, pos_.y + scfg.y, 15.0f,
                        static_cast<float>(scfg.length)};
        SDL_FPoint mp{event->button.x, event->button.y};
        if (SDL_PointInRectFloat(&mp, &track)) {
          const int total = PartyGameInstance::data_.has_value()
                                ? static_cast<int>(
                                      PartyGameInstance::data_->members.size())
                                : 0;
          const int max_top = std::max(0, total - 16);
          Scroll scroll(static_cast<uint32_t>(max_top - scroll_),
                        static_cast<uint32_t>(std::max(total, 16)),
                        scfg.length, 16u);
          scroll.pos = {track.x, track.y};
          const uint32_t page = scroll.Click(mp);
          scroll_ = std::clamp(max_top - static_cast<int>(page), 0, max_top);
          return true;
        }
      }
      // 左键：先判断按钮，再判断成员行
      if (event->button.button == SDL_BUTTON_LEFT) {
        SDL_FPoint mp{event->button.x, event->button.y};
        for (const auto& def : kPartyButtons) {
          if (def.disabled) {
            continue;
          }
          std::u16string base =
              std::u16string(u"UserList.img/Party/") + def.name;
          auto* tex = WzResource::LoadTexture(
              WzResource::ui_->find(base + u"/normal/0"));
          if (tex == nullptr) {
            continue;
          }
          SDL_FRect br{pos_.x + def.x, pos_.y + def.y,
                       static_cast<float>(tex->w), static_cast<float>(tex->h)};
          if (SDL_PointInRectFloat(&mp, &br)) {
            if (std::u16string(def.name) == u"button:leave") {
              EventButtonLeave();
            }
            return true;
          }
        }
        // Display HP 复选框
        {
          SDL_FRect cb{pos_.x + 176.0f, pos_.y + 288.0f, 90.0f, 16.0f};
          if (SDL_PointInRectFloat(&mp, &cb)) {
            show_hp_ = !show_hp_;
            return true;
          }
        }
        if (PartyGameInstance::data_.has_value()) {
          const auto& party = PartyGameInstance::data_.value();
          for (size_t i = 0; i < party.members.size(); ++i) {
            const float ry = pos_.y + kTopPad + kRowH * static_cast<float>(i);
            SDL_FRect row{pos_.x + kIconX, ry, 150.0f, kRowH};
            if (SDL_PointInRectFloat(&mp, &row)) {
              selected_ = static_cast<int>(i);
              return true;
            }
          }
        }
      }
      if (event->button.button == SDL_BUTTON_LEFT) {
        auto [w, h] = LoadWh();
        SDL_FRect panel{pos_.x, pos_.y, w, h};
        SDL_FPoint mp{event->button.x, event->button.y};
        // 鼠标在面板范围内就能开始拖动（不再要求先悬停到 Render 状态）
        if (CursorGameInstance::cursor_ui_ == Render ||
            SDL_PointInRectFloat(&mp, &panel)) {
          EventTop();
          EventDragStart(event);
          r = false;
        }
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        if (CursorGameInstance::cursor_ui_ == Render) {
        }
        EventDragEnd();
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      EventDragMove(event);
      break;
    }
    case SDL_EVENT_KEY_DOWN: {
      // 右键成员 / 无队伍时按 P 已由键位系统 Toggle；
      // 这里处理：在队伍中按 ESC 附近无动作，保持简单。
      break;
    }
    default: {
      break;
    }
  }

  return r;
}

}  // namespace sdlms