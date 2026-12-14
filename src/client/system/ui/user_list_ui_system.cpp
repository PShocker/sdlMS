#include "src/client/system/ui/user_list_ui_system.h"

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/friend_game_instance.h"
#include "src/client/game_instance/party_game_instance.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/component/scroll.h"
#include "src/client/system/ui/minimap_ui_system.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/freetype/freetype.h"
#include "src/common/request/client_request.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_main.h"
#include <wz/Node.h>
#include <wz/Property.h>

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace sdlms {

namespace {

using std::u16string;

// ---------------------------------------------------------------------------
// 版式常量：全部照 maplegd（src/ui/user_list_window.gd、src/ui/buddy_tab.gd），
// 坐标都是窗口坐标，窗口内容原点 = UI/UserList.img/vector:childwnd_lt。
// ---------------------------------------------------------------------------

// 页签：素材画布 73 x 20，但图本身只有左边 59 px（右边 14 px 是透明的），
// 所以按 59 排才是一个挨一个（maplegd 里 73 间距会留出 14 px 空档）。
// 槽位 0 Buddy / 1 Party / 2 Guild（只有图，不可选）/ 3 Blacklist
constexpr float kTabLeft = 10.0f;
constexpr float kTabTop = 24.0f;          // 普通帧
constexpr float kTabSelectedTop = 23.0f;  // 选中帧
constexpr float kTabW = 59.0f;
constexpr float kTabH = 21.0f;
constexpr int kGuildSlot = 2;

// 右上角关闭按钮（CLOSE_FROM_RIGHT）
constexpr float kCloseFromRight = 21.0f;
constexpr float kCloseTop = 8.0f;

// maplegd WindowPlacement.get_cascade_default(id = USER_LIST 7)：k = 2*7 -
// 39*(7/20) + 2 = 16，步长 15（800x600 用 12），也就是 1366x768 的 (240,240)
// / 800x600 的 (192,192)；maplegd 的 hud_windows.gd 里叫 USER_LIST_POSITION。
constexpr float kCascadeStep = 15.0f;
constexpr float kCascadeStepSmall = 12.0f;
constexpr float kCascadeK = 16.0f;

// 每页共用的列表骨架，偏移相对 vector:list_lt = (8,57)
constexpr float kHeadRelY = 30.0f;
constexpr float kRowsRelY = 51.0f;
constexpr float kRowH = 18.0f;
constexpr float kCountRelX = 272.0f;
constexpr float kCountRelY = 5.0f;

// Party 页
constexpr float kPartyNameX = 19.0f;    // Party/Member/name
constexpr float kPartyNameY = 3.0f;
constexpr float kPartyNameW = 95.0f;    // Party/Member/nameWidth
constexpr float kPartyJobX = 122.0f;    // Party/Member/job
constexpr float kPartyJobY = 2.0f;
constexpr float kPartyJobW = 89.0f;     // Party/Member/jobWidth
constexpr float kPartyLevelX = 223.0f;  // Party/Member/level
constexpr float kPartyLevelY = 2.0f;
constexpr float kPartyHighlightX = 2.0f;
constexpr float kPartyLeaderX = 3.0f;
constexpr float kPartyLeaderY = 3.0f;
constexpr int kPartyMax = 6;
constexpr float kPickupRight = 286.0f;  // Party/vector:pickup_text
constexpr float kPickupTop = 294.0f;
constexpr float kShowHpRight = 287.0f;  // Party/vector:showhp_text
constexpr float kShowHpTop = 310.0f;
constexpr float kShowHpBoxX = 210.0f;   // maplegd SHOW_HP_BOX_AT
constexpr float kShowHpBoxY = 312.0f;

// Buddy 页
constexpr float kBuddyNameX = 23.0f;
constexpr float kBuddyNameY = 2.0f;
constexpr float kBuddyNameW = 94.0f;
constexpr float kBuddyJobX = 122.0f;
constexpr float kBuddyJobY = 2.0f;
constexpr float kBuddyJobW = 86.0f;
constexpr float kBuddyLevelX = 224.0f;
constexpr float kBuddyLevelY = 2.0f;
constexpr float kBuddyHighlightX = 2.0f;
constexpr float kBuddyNoneX = 26.0f;
constexpr float kBuddyNoneY = 3.0f;
constexpr int kBuddyMax = 50;
constexpr int kBlacklistMax = 100;

// Buddy 页的分组头（maplegd BuddyTab）：rel 30 起，21 高；−/+ 开关在 (3,3)，
// 分组名 "%s (%d/%d)" 在 (19,2)，白字压 #4A82BC 阴影（阴影偏 +1,+1）。
constexpr float kGroupRelY = 30.0f;
constexpr float kGroupToggleX = 3.0f;
constexpr float kGroupToggleY = 3.0f;
constexpr float kGroupTextX = 19.0f;
constexpr float kGroupTextY = 2.0f;
constexpr uint8_t kGroupShadowR = 0x4A;
constexpr uint8_t kGroupShadowG = 0x82;
constexpr uint8_t kGroupShadowB = 0xBC;

// UiColors.TEXT_DISABLED / TEXT_DARK
constexpr uint8_t kTextDisabled = 0xA5;
constexpr uint8_t kFooterR = 0x24;
constexpr uint8_t kFooterG = 0x47;
constexpr uint8_t kFooterB = 0x6B;
constexpr uint8_t kTextBlack = 0x00;

// ---------------------------------------------------------------------------
// 小工具
// ---------------------------------------------------------------------------

u16string U16FromNum(int32_t num) {
  const std::string s = std::to_string(num);
  return {s.begin(), s.end()};
}

SDL_FPoint LoadVec(const u16string& path, SDL_FPoint fallback) {
  auto* node = WzResource::ui_->find(path);
  if (node == nullptr || node->type != wz::Type::Vector2D) {
    return fallback;
  }
  return WzResource::LoadFpoint(node);
}

int LoadInt(const u16string& path, int fallback) {
  auto* node = WzResource::ui_->find(path);
  if (node == nullptr) {
    return fallback;
  }
  if (node->type == wz::Type::Int) {
    return static_cast<wz::Property<int32_t>*>(node)->get();
  }
  if (node->type == wz::Type::UnsignedShort) {
    return static_cast<wz::Property<uint16_t>*>(node)->get();
  }
  return fallback;
}

SDL_Texture* LoadTex(const u16string& path) {
  auto* node = WzResource::ui_->find(path);
  return node != nullptr ? WzResource::LoadTexture(node) : nullptr;
}

// 画一张画布，位置按画布 origin 取负（maplegd: position = -origin）。
void RenderCanvasByOrigin(const u16string& path, float wx, float wy) {
  auto* node = WzResource::ui_->find(path);
  if (node == nullptr) {
    return;
  }
  auto* tex = WzResource::LoadTexture(node);
  if (tex == nullptr) {
    return;
  }
  SDL_FPoint origin{0.0f, 0.0f};
  if (auto* o = node->get_child(u"origin");
      o != nullptr && o->type == wz::Type::Vector2D) {
    origin = WzResource::LoadFpoint(o);
  }
  SDL_FRect r{wx - origin.x, wy - origin.y, static_cast<float>(tex->w),
              static_cast<float>(tex->h)};
  Window::Render(tex, nullptr, &r);
}

// 画一张画布，位置就是左上角（origin 为 0 的列表件、页签）。
void RenderTexAt(const u16string& path, float x, float y) {
  auto* tex = LoadTex(path);
  if (tex == nullptr) {
    return;
  }
  SDL_FRect r{x, y, static_cast<float>(tex->w), static_cast<float>(tex->h)};
  Window::Render(tex, nullptr, &r);
}

void DrawText(const u16string& str, float x, float y, uint8_t r, uint8_t g,
              uint8_t b) {
  Freetype::LoadColor(r, g, b, 255);
  Freetype::DrawLine(str, x, y);
}

// 右端对齐到 right（maplegd 的满右对齐标签）。
void DrawTextRight(const u16string& str, float right, float y, uint8_t r,
                   uint8_t g, uint8_t b) {
  const float w = Freetype::LoadW(str);
  DrawText(str, right - w, y, r, g, b);
}

// 超宽用 "..." 截断（maplegd TextFormat.cut_to_width）。
u16string CutToWidth(const u16string& str, float max_w) {
  if (max_w <= 0.0f || Freetype::LoadW(str) <= max_w) {
    return str;
  }
  const u16string ellipsis = u"...";
  const float ellipsis_w = Freetype::LoadW(ellipsis);
  u16string out = str;
  while (!out.empty() && Freetype::LoadW(out) + ellipsis_w > max_w) {
    out.pop_back();
  }
  return out + ellipsis;
}

// UserList.img/number 的 5x7 字模，'/' 那一格叫 slash。
u16string GlyphName(char16_t c) {
  return c == u'/' ? u"slash" : u16string(1, c);
}

// "[n/max]" 右对齐到 right，top 是字模顶端。
void RenderCountGlyphs(float right, float top, int n, int max_n) {
  std::vector<SDL_Texture*> textures;
  float total = 0.0f;
  auto push = [&](const u16string& name) {
    if (auto* tex = LoadTex(u"UserList.img/number/" + name); tex != nullptr) {
      textures.push_back(tex);
      total += static_cast<float>(tex->w);
    }
  };
  push(u"[");
  for (char16_t c : U16FromNum(n)) {
    push(GlyphName(c));
  }
  push(u"slash");
  for (char16_t c : U16FromNum(max_n)) {
    push(GlyphName(c));
  }
  push(u"]");
  float x = right - total;
  for (auto* tex : textures) {
    SDL_FRect r{x, top, static_cast<float>(tex->w), static_cast<float>(tex->h)};
    Window::Render(tex, nullptr, &r);
    x += static_cast<float>(tex->w);
  }
}

// Display HP 复选框：Basic.img/CheckBox/0 的 0 未勾、1 勾选。
void RenderCheckBox(float x, float y) {
  auto* tex = LoadTex(UserListUiSystem::show_hp_ ? u"Basic.img/CheckBox/0/1"
                                                 : u"Basic.img/CheckBox/0/0");
  if (tex == nullptr) {
    return;
  }
  SDL_FRect r{x, y, static_cast<float>(tex->w), static_cast<float>(tex->h)};
  Window::Render(tex, nullptr, &r);
}

// ---------------------------------------------------------------------------
// 按钮：位置＝normal/0 画布 origin 取负（maplegd: position = -normal.origin）
// ---------------------------------------------------------------------------

bool ButtonRect(const u16string& page, const u16string& name, SDL_FRect* out) {
  auto* node = WzResource::ui_->find(u"UserList.img/" + page + u"/" + name +
                                     u"/normal/0");
  if (node == nullptr) {
    return false;
  }
  auto* tex = WzResource::LoadTexture(node);
  if (tex == nullptr) {
    return false;
  }
  SDL_FPoint origin{0.0f, 0.0f};
  if (auto* o = node->get_child(u"origin");
      o != nullptr && o->type == wz::Type::Vector2D) {
    origin = WzResource::LoadFpoint(o);
  }
  *out = SDL_FRect{-origin.x, -origin.y, static_cast<float>(tex->w),
                   static_cast<float>(tex->h)};
  return true;
}

void RenderButton(const u16string& page, const u16string& name, bool enabled,
                  float wx, float wy) {
  SDL_FRect box{};
  if (!ButtonRect(page, name, &box)) {
    return;
  }
  box.x += wx;
  box.y += wy;
  const u16string base = u"UserList.img/" + page + u"/" + name;
  const bool hover = SDL_PointInRectFloat(&Window::mouse_pos_, &box);
  const bool pressed = UserListUiSystem::pressed_ == name && hover;
  const char16_t* state = !enabled ? u"disabled/0"
                            : pressed ? u"pressed/0"
                            : hover   ? u"mouseOver/0"
                                      : u"normal/0";
  auto* tex = LoadTex(base + u"/" + state);
  if (tex == nullptr) {
    tex = LoadTex(base + u"/normal/0");
  }
  if (tex == nullptr) {
    return;
  }
  SDL_FRect r{box.x, box.y, static_cast<float>(tex->w),
              static_cast<float>(tex->h)};
  Window::Render(tex, nullptr, &r);
}

bool HitButton(const u16string& page, const u16string& name, bool enabled,
               SDL_FPoint mouse, float wx, float wy) {
  if (!enabled) {
    return false;
  }
  SDL_FRect box{};
  if (!ButtonRect(page, name, &box)) {
    return false;
  }
  box.x += wx;
  box.y += wy;
  return SDL_PointInRectFloat(&mouse, &box);
}

// ---------------------------------------------------------------------------
// 每页的列表几何 / 滚动条
// ---------------------------------------------------------------------------

struct PageGeo {
  SDL_FPoint list_lt{8.0f, 57.0f};
  float head_rel_y = kHeadRelY;  // 表头相对 list_lt 的 y
  float rows_rel_y = kRowsRelY;  // 第一行相对 list_lt 的 y
  int max_rows = 10;             // 列表能放下几行（list_rb - 行区顶）
};

// 列表骨架在页面里的两种纵向排法：Party/Blacklist 直接表头；
// Buddy 先在 rel 30 放分组头（title_group 21 高），再表头。
constexpr PageGeo kPlainGeo{};
constexpr PageGeo kBuddyGeo{.head_rel_y = 51.0f, .rows_rel_y = 72.0f};

PageGeo LoadPageGeo(const u16string& root, PageGeo geo) {
  geo.list_lt = LoadVec(u"UserList.img/" + root + u"/vector:list_lt", {8.0f, 57.0f});
  const SDL_FPoint rb =
      LoadVec(u"UserList.img/" + root + u"/vector:list_rb", {289.0f, 297.0f});
  const float usable = rb.y - (geo.list_lt.y + geo.rows_rel_y);
  geo.max_rows = std::max(1, static_cast<int>(usable / kRowH));
  return geo;
}

struct ScrollCfg {
  float x = 292.0f;
  float y = 57.0f;
  int length = 270;
};

ScrollCfg LoadScrollCfg(const u16string& root) {
  ScrollCfg cfg;
  const u16string base = u"UserList.img/" + root + u"/scroll:list_scroll";
  const SDL_FPoint lt = LoadVec(base + u"/lt", {cfg.x, cfg.y});
  cfg.x = lt.x;
  cfg.y = lt.y;
  cfg.length = LoadInt(base + u"/length", cfg.length);
  return cfg;
}

// 一页的骨架：底部面板、标题条、表头、行体、收尾、计数、滚动条。
// 返回数据行原点（窗口坐标）。
SDL_FPoint RenderListChrome(const u16string& root, const u16string& title,
                            const u16string& panel, int items, int count_max,
                            int top_row, PageGeo geo, float wx, float wy) {
  geo = LoadPageGeo(root, geo);
  const ScrollCfg scfg = LoadScrollCfg(root);
  const u16string base = u"UserList.img/" + root + u"/";
  RenderCanvasByOrigin(base + panel, wx, wy);
  RenderTexAt(base + title, wx + geo.list_lt.x, wy + geo.list_lt.y);
  RenderTexAt(base + u"list_head", wx + geo.list_lt.x,
              wy + geo.list_lt.y + geo.head_rel_y);
  const int drawn = std::clamp(items, 0, geo.max_rows);
  const int bodies = std::max(1, drawn);
  for (int i = 0; i < bodies; ++i) {
    RenderTexAt(base + u"list_body", wx + geo.list_lt.x,
                wy + geo.list_lt.y + geo.rows_rel_y +
                    kRowH * static_cast<float>(i));
  }
  RenderTexAt(base + u"list_tail", wx + geo.list_lt.x,
              wy + geo.list_lt.y + geo.rows_rel_y +
                  kRowH * static_cast<float>(bodies));
  RenderCountGlyphs(wx + geo.list_lt.x + kCountRelX,
                    wy + geo.list_lt.y + kCountRelY, items, count_max);
  const int max_top = std::max(0, items - geo.max_rows);
  Scroll scroll(static_cast<uint32_t>(std::clamp(top_row, 0, max_top)),
                static_cast<uint32_t>(std::max(items, geo.max_rows)), scfg.length,
                static_cast<uint32_t>(geo.max_rows));
  scroll.pos = {wx + scfg.x, wy + scfg.y};
  scroll.top = CursorGameInstance::cursor_ui_ == UserListUiSystem::Render;
  scroll.Render();
  return {wx + geo.list_lt.x, wy + geo.list_lt.y + geo.rows_rel_y};
}

// ---------------------------------------------------------------------------
// 行数据 / 按钮可用状态
// ---------------------------------------------------------------------------

struct RowText {
  u16string name;
  u16string job;
  int level = 0;
  bool online = true;
};

RowText MakePartyRow(const GamePartyMember& member) {
  RowText row;
  row.online = member.online;
  if (member.player.character == nullptr) {
    return row;
  }
  row.name.assign(member.player.character->name.begin(),
                  member.player.character->name.end());
  const u16string job_id{member.player.character->job.begin(),
                         member.player.character->job.end()};
  if (!job_id.empty()) {
    if (auto* node = WzResource::LoadMSNode(job_id);
        node != nullptr && node->type == wz::Type::String) {
      row.job = static_cast<wz::Property<u16string>*>(node)->get();
    }
  }
  if (row.job.empty()) {
    row.job = job_id;
  }
  row.level = member.player.character->level;
  return row;
}

struct PartyState {
  bool in_party = false;
  bool leader = false;
  bool other_selected = false;  // 选中的是别人
  bool selected_online = true;
};

PartyState LoadPartyState() {
  PartyState state;
  const auto& data = PartyGameInstance::data_;
  if (!data.has_value()) {
    return state;
  }
  state.in_party = true;
  state.leader = data->captain_id == ServerMain::local_addr_;
  const int selected = UserListUiSystem::selected_;
  if (selected >= 0 && selected < static_cast<int>(data->members.size())) {
    const auto& member = data->members[static_cast<size_t>(selected)];
    state.other_selected = member.player.client_id != ServerMain::local_addr_;
    state.selected_online = member.online;
  }
  return state;
}

// maplegd ui-windows.md 53：哪些按钮亮。
bool PartyButtonEnabled(const u16string& name, const PartyState& state) {
  if (name == u"button:create") {
    return !state.in_party;
  }
  if (name == u"button:invite") {
    return false;  // 邀请功能还没做，保持 disabled 帧
  }
  if (name == u"button:expel") {
    return state.leader && state.other_selected;
  }
  if (name == u"button:leave") {
    return state.in_party;
  }
  if (name == u"button:pickup") {
    return state.leader;
  }
  if (name == u"button:leader") {
    return state.leader && state.other_selected && state.selected_online;
  }
  return false;  // whisper / talk 恒 disabled
}

struct BuddyState {
  bool has_selection = false;
  bool has_friends = false;
};

bool BuddyButtonEnabled(const u16string& name, const BuddyState& state) {
  if (name == u"button:add") {
    return false;  // 加好友功能没做，保持 disabled 帧
  }
  if (name == u"button:delete" || name == u"button:whisper") {
    return state.has_selection;
  }
  if (name == u"button:mystatus") {
    return true;
  }
  if (name == u"button:creategroup") {
    return state.has_friends;
  }
  return false;  // talk 恒 disabled
}

// 页脚 "My Location - <地图名>"（maplegd MY_LOCATION）。
u16string LocationText() {
  u16string name = MinimapUiSystem::LoadMapName(SceneSystemInstance::map_id_).map_name;
  if (name.empty()) {
    name = u"?";
  }
  return WzResource::LoadMSString(u"userlist2/t0", u"My Location - ") + name;
}

// ---------------------------------------------------------------------------
// 三个页签页面
// ---------------------------------------------------------------------------

void RenderPartyPage(float wx, float wy) {
  const auto& data = PartyGameInstance::data_;
  const int count =
      data.has_value() ? static_cast<int>(data->members.size()) : 0;
  const SDL_FPoint rows = RenderListChrome(u"Party", u"title",
                                           u"layer:back_partry", count, kPartyMax,
                                           UserListUiSystem::scroll_, kPlainGeo, wx, wy);
  Freetype::LoadSize(12);
  if (count == 0) {
    DrawText(u"none", rows.x + kPartyNameX, rows.y + kPartyNameY, kTextDisabled,
             kTextDisabled, kTextDisabled);
  } else {
    const auto& party = data.value();
    const int max_rows = LoadPageGeo(u"Party", kPlainGeo).max_rows;
    const int first = std::clamp(UserListUiSystem::scroll_, 0,
                                 std::max(0, count - max_rows));
    for (int i = 0; i < count && i < max_rows; ++i) {
      const int index = first + i;
      if (index >= count) {
        break;
      }
      const auto& member = party.members[static_cast<size_t>(index)];
      const float top = rows.y + kRowH * static_cast<float>(i);
      const bool selected = UserListUiSystem::selected_ == index;
      if (selected) {
        RenderTexAt(u"UserList.img/Party/Member/selected",
                    rows.x + kPartyHighlightX, top);
      }
      if (member.player.client_id == party.captain_id) {
        // 队长星标常亮：leader_normal 的 outlink 是 PartyHP.img/bossOff（灰星），
        // leader_selected 才是 bossOn（亮金星），所以不能按行是否选中来切换。
        RenderTexAt(u"UserList.img/Party/Member/leader_selected",
                    rows.x + kPartyLeaderX, top + kPartyLeaderY);
      }
      const RowText row = MakePartyRow(member);
      const uint8_t color =
          selected ? 255 : (row.online ? kTextBlack : kTextDisabled);
      DrawText(CutToWidth(row.name, kPartyNameW), rows.x + kPartyNameX,
               top + kPartyNameY, color, color, color);
      DrawText(CutToWidth(row.job, kPartyJobW), rows.x + kPartyJobX,
               top + kPartyJobY, color, color, color);
      DrawText(U16FromNum(row.level), rows.x + kPartyLevelX,
               top + kPartyLevelY, color, color, color);
    }
  }
  // Pick-Up Rights / Display HP：只在队伍里显示（maplegd P56-07）
  const PartyState state = LoadPartyState();
  if (state.in_party) {
    const u16string pickup =
        WzResource::LoadMSString(u"userlist2/t1", u"Pick-Up Rights: ") +
        u16string(
            UserListUiSystem::pickup_all_
                ? u"All"
                : WzResource::LoadMSString(u"userlist2/t2", u"Party Leader"));
    DrawTextRight(pickup, wx + kPickupRight, wy + kPickupTop, kTextBlack,
                  kTextBlack, kTextBlack);
    DrawTextRight(WzResource::LoadMSString(u"userlist2/t3", u"Display HP"),
                  wx + kShowHpRight, wy + kShowHpTop, kTextBlack, kTextBlack,
                  kTextBlack);
    RenderCheckBox(wx + kShowHpBoxX, wy + kShowHpBoxY);
  }
  for (const char16_t* name :
       {u"button:create", u"button:invite", u"button:expel", u"button:leave",
        u"button:pickup", u"button:leader", u"button:whisper", u"button:talk"}) {
    const u16string button(name);
    RenderButton(u"Party", button, PartyButtonEnabled(button, state), wx, wy);
  }
}

void RenderBuddyPage(float wx, float wy) {
  const auto& friends = FriendGameInstance::friends_;
  const int count = static_cast<int>(friends.size());
  const PageGeo geo = LoadPageGeo(u"Buddy", kBuddyGeo);
  const SDL_FPoint rows =
      RenderListChrome(u"Buddy", u"title_buddy", u"layer:back_buddy", count,
                       kBuddyMax, 0, kBuddyGeo, wx, wy);
  Freetype::LoadSize(12);
  // 分组头：sdlMS 没有分组数据，全部算 Default Group（maplegd 的分组头
  // title_group + BtMin + "名字 (在线/总数)"，白字压 #4A82BC 阴影）。
  const float group_x = wx + geo.list_lt.x;
  const float group_y = wy + geo.list_lt.y + kGroupRelY;
  RenderTexAt(u"UserList.img/Buddy/title_group", group_x, group_y);
  RenderTexAt(u"Basic.img/BtMin/normal/0", group_x + kGroupToggleX,
              group_y + kGroupToggleY);
  const u16string group_text =
      WzResource::LoadMSString(u"userlist2/t4", u"Default Group (") +
      U16FromNum(count) + u"/" + U16FromNum(count) + u")";
  DrawText(group_text, group_x + kGroupTextX + 1.0f,
           group_y + kGroupTextY + 1.0f, kGroupShadowR, kGroupShadowG,
           kGroupShadowB);
  DrawText(group_text, group_x + kGroupTextX, group_y + kGroupTextY, 255, 255,
           255);
  if (count == 0) {
    DrawText(u"none", rows.x + kBuddyNoneX, rows.y + kBuddyNoneY, kTextDisabled,
             kTextDisabled, kTextDisabled);
  } else {
    const int max_rows = geo.max_rows;
    for (int i = 0; i < count && i < max_rows; ++i) {
      const auto& friend_ = friends[static_cast<size_t>(i)];
      const float top = rows.y + kRowH * static_cast<float>(i);
      const bool selected = UserListUiSystem::buddy_selected_ == i;
      if (selected) {
        RenderTexAt(u"UserList.img/Buddy/Member/selected",
                    rows.x + kBuddyHighlightX, top);
      }
      const uint8_t color = selected ? 255 : kTextBlack;
      DrawText(CutToWidth(friend_.name, kBuddyNameW), rows.x + kBuddyNameX,
               top + kBuddyNameY, color, color, color);
      DrawText(CutToWidth(friend_.job, kBuddyJobW), rows.x + kBuddyJobX,
               top + kBuddyJobY, color, color, color);
      if (friend_.level > 0) {
        DrawText(U16FromNum(friend_.level), rows.x + kBuddyLevelX,
                 top + kBuddyLevelY, color, color, color);
      }
    }
  }
  // 页脚：mystatus_back 底条 + "My Status" + "My Location - <地图>"
  const SDL_FPoint page_lt = LoadVec(u"UserList.img/vector:childwnd_lt", {7.0f, 50.0f});
  const SDL_FPoint location_lt =
      LoadVec(u"UserList.img/Buddy/location_lt", {3.0f, 263.0f});
  const SDL_FPoint location_rb =
      LoadVec(u"UserList.img/Buddy/location_rb", {181.0f, 279.0f});
  const SDL_FPoint status =
      LoadVec(u"UserList.img/Buddy/my_status_offset", {281.0f, 263.0f});
  RenderCanvasByOrigin(u"UserList.img/Buddy/mystatus_back", wx, wy);
  DrawText(CutToWidth(LocationText(), location_rb.x - location_lt.x),
           wx + page_lt.x + location_lt.x, wy + page_lt.y + location_lt.y,
           kFooterR, kFooterG, kFooterB);
  DrawTextRight(WzResource::LoadMSString(u"userlist2/t5", u"My Status: Online"),
                wx + page_lt.x + status.x, wy + page_lt.y + status.y, kFooterR,
                kFooterG, kFooterB);
  const BuddyState state{
      .has_selection = UserListUiSystem::buddy_selected_ >= 0 &&
                       UserListUiSystem::buddy_selected_ < count,
      .has_friends = count > 0,
  };
  for (const char16_t* name :
       {u"button:add", u"button:delete", u"button:mystatus",
        u"button:creategroup", u"button:whisper", u"button:talk"}) {
    const u16string button(name);
    RenderButton(u"Buddy", button, BuddyButtonEnabled(button, state), wx, wy);
  }
}

void RenderBlacklistPage(float wx, float wy) {
  const SDL_FPoint rows =
      RenderListChrome(u"Blacklist", u"title_blacklist", u"layer:back_blacklist",
                       0, kBlacklistMax, 0, kPlainGeo, wx, wy);
  Freetype::LoadSize(12);
  DrawText(u"none", rows.x + kBuddyNoneX, rows.y + kBuddyNoneY, kTextDisabled,
           kTextDisabled, kTextDisabled);
  for (const char16_t* name : {u"button:add", u"button:delete"}) {
    RenderButton(u"Blacklist", u16string(name), false, wx, wy);
  }
}

// 页签槽位 → active_tab_（Guild 槽位只画图，不切页）
struct TabSlot {
  int slot;
  int tab;
};
constexpr TabSlot kTabSlots[] = {{0, 0}, {1, 1}, {3, 2}};

void RenderTabs(float wx, float wy) {
  RenderTexAt(u"UserList.img/tab:mainTab/normal/2",
              wx + kTabLeft + kTabW * kGuildSlot, wy + kTabTop);
  for (const auto& tab_slot : kTabSlots) {
    const bool selected = UserListUiSystem::active_tab_ == tab_slot.tab;
    u16string path = u"UserList.img/tab:mainTab/";
    path += selected ? u"selected/" : u"normal/";
    path += static_cast<char16_t>(u'0' + tab_slot.slot);
    RenderTexAt(path, wx + kTabLeft + kTabW * static_cast<float>(tab_slot.slot),
                wy + (selected ? kTabSelectedTop : kTabTop));
  }
}

// 点页签条：命中返回 true；Guild 槽位吃点击但不切页（maplegd 同）。
bool HitTab(SDL_FPoint mouse, float wx, float wy, int* tab) {
  for (const auto& tab_slot : kTabSlots) {
    SDL_FRect r{wx + kTabLeft + kTabW * static_cast<float>(tab_slot.slot),
                wy + kTabSelectedTop, kTabW, kTabH};
    if (SDL_PointInRectFloat(&mouse, &r)) {
      *tab = tab_slot.tab;
      return true;
    }
  }
  SDL_FRect guild{wx + kTabLeft + kTabW * kGuildSlot, wy + kTabSelectedTop, kTabW,
                  kTabH};
  return SDL_PointInRectFloat(&mouse, &guild);
}

void RenderCloseBtn(float wx, float wy, float w) {
  auto* tex = LoadTex(u"Basic.img/BtClose/normal/0");
  if (tex == nullptr) {
    return;
  }
  SDL_FRect r{wx + w - kCloseFromRight, wy + kCloseTop, static_cast<float>(tex->w),
              static_cast<float>(tex->h)};
  const bool hover = SDL_PointInRectFloat(&Window::mouse_pos_, &r);
  const bool pressed = UserListUiSystem::close_pressed_ && hover;
  const char16_t* state =
      pressed ? u"pressed/0" : hover ? u"mouseOver/0" : u"normal/0";
  auto* state_tex = LoadTex(u"Basic.img/BtClose/" + u16string(state));
  Window::Render(state_tex != nullptr ? state_tex : tex, nullptr, &r);
}

}  // namespace

void UserListUiSystem::RenderBackgrnd(float x, float y, float w, float h) {
  (void)w;
  (void)h;
  static auto bg = WzResource::LoadTexture(WzResource::ui_->find(u"UserList.img/backgrnd"));
  if (bg == nullptr) {
    return;
  }
  SDL_FRect r{x, y, static_cast<float>(bg->w), static_cast<float>(bg->h)};
  Window::Render(bg, nullptr, &r);
}

SDL_FPoint UserListUiSystem::LoadWh() {
  // 窗口尺寸就是 UserList.img/backgrnd 的尺寸（maplegd：312 x 389）
  static auto bg = WzResource::LoadTexture(WzResource::ui_->find(u"UserList.img/backgrnd"));
  if (bg != nullptr) {
    return {static_cast<float>(bg->w), static_cast<float>(bg->h)};
  }
  return {312.0f, 389.0f};
}

bool UserListUiSystem::Render() {
  auto [w, h] = LoadWh();
  RenderBackgrnd(pos_.x, pos_.y, w, h);
  switch (active_tab_) {
    case 0:
      RenderBuddyPage(pos_.x, pos_.y);
      break;
    case 2:
      RenderBlacklistPage(pos_.x, pos_.y);
      break;
    default:
      RenderPartyPage(pos_.x, pos_.y);
      break;
  }
  RenderTabs(pos_.x, pos_.y);
  RenderCloseBtn(pos_.x, pos_.y, w);
  return true;
}

void UserListUiSystem::Open() {
  auto it = std::ranges::find(System::render_systems_, &Render);
  if (it != System::render_systems_.end()) {
    return;
  }
  it = std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    // 每次打开都清掉上一次残留的按下态
    close_pressed_ = false;
    pressed_.clear();
    show_hp_pressed_ = false;
    pressed_tab_ = active_tab_;
    // 第一次打开摆在 maplegd 的位置（USER_LIST_POSITION），之后保持玩家拖到
    // 的地方（maplegd MapleWindow.placed 的语义）。
    const auto [ww, hh] = LoadWh();
    const auto& cam = CameraGameInstance::camera_;
    if (!placed_) {
      placed_ = true;
      const float step = (cam.w == 800.0f && cam.h == 600.0f)
                             ? kCascadeStepSmall
                             : kCascadeStep;
      pos_ = {kCascadeK * step, kCascadeK * step};
    }
    pos_.x = std::clamp(pos_.x, 0.0f, std::max(0.0f, cam.w - ww));
    pos_.y = std::clamp(pos_.y, 0.0f, std::max(0.0f, cam.h - hh));
    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
    AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
  }
}

void UserListUiSystem::Close() {
  const bool was_open = std::ranges::contains(System::render_systems_, &Render);
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  // 点 X 后窗口立刻销毁，收不到鼠标松开事件，这里复位按下态
  close_pressed_ = false;
  pressed_.clear();
  show_hp_pressed_ = false;
  if (was_open) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
  }
}

void UserListUiSystem::EventTop() {
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  auto it = std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
  }
}

void UserListUiSystem::EventDragStart(SDL_Event* event) {
  auto [w, h] = LoadWh();
  (void)h;
  // 只有顶部标题条可以拖拽（maplegd DRAG_HEIGHT = 24）
  SDL_FRect title{pos_.x, pos_.y, w, 24};
  SDL_FPoint mouse_pos = {event->button.x, event->button.y};
  if (SDL_PointInRectFloat(&mouse_pos, &title)) {
    drag_ = {pos_.x - event->button.x, pos_.y - event->button.y};
  }
}

void UserListUiSystem::EventDragEnd() {
  drag_ = std::nullopt;
}

void UserListUiSystem::EventDragMove(SDL_Event* event) {
  if (drag_.has_value()) {
    pos_ = {event->motion.x + drag_->x, event->motion.y + drag_->y};
    auto& camera = CameraGameInstance::camera_;
    auto [w, h] = LoadWh();
    pos_.x = std::clamp(pos_.x, (float)0, camera.w - w);
    pos_.y = std::clamp(pos_.y, (float)0, camera.h - h);
  }
}

namespace {

// 对选中成员发组队指令：step4=踢出，step5=转让队长（服务端要求队长权限）
void SendPartyOpToSelected(int step) {
  if (!PartyGameInstance::data_.has_value()) {
    return;
  }
  const auto& party = PartyGameInstance::data_.value();
  if (UserListUiSystem::selected_ < 0 ||
      UserListUiSystem::selected_ >= static_cast<int>(party.members.size())) {
    return;
  }
  const auto& m = party.members[static_cast<size_t>(UserListUiSystem::selected_)];
  if (m.player.client_id == ServerMain::local_addr_) {
    return;  // 不能对自己操作
  }
  fbs::ClientCharacterPartyT cp;
  cp.step = static_cast<uint8_t>(step);
  cp.to_id = m.player.client_id;
  ClientRequest::SendToHost(cp);
}

// 转让队长：先弹 Yes/No 确认（095 String[2782]："要把队长转让给 %s 吗？"），
// 确认后才发 CP 145 step6。确认框里锁定的是点击那一刻的成员，避免之后改选中。
void AskChangeLeader() {
  if (!PartyGameInstance::data_.has_value()) {
    return;
  }
  const auto& party = PartyGameInstance::data_.value();
  const int selected = UserListUiSystem::selected_;
  if (selected < 0 || selected >= static_cast<int>(party.members.size())) {
    return;
  }
  const auto& member = party.members[static_cast<size_t>(selected)];
  if (member.player.client_id == ServerMain::local_addr_ ||
      member.player.character == nullptr) {
    return;  // 不能转让给自己
  }
  const u16string name{member.player.character->name.begin(),
                       member.player.character->name.end()};
  const uint64_t target = member.player.client_id;
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kConfirm;
  NoticeUiSystem::notice_text_ =
      WzResource::LoadMSString(u"user_list/t0", u"要把队长转让给 ") + name +
      WzResource::LoadMSString(u"user_list/t1", u" 吗？");
  NoticeUiSystem::on_confirm_ = [target] {
    fbs::ClientCharacterPartyT cp;
    cp.step = 5;
    cp.to_id = target;
    ClientRequest::SendToHost(cp);
  };
  NoticeUiSystem::Open();
}

// 列表行命中：返回行号，-1 = 没点在行上（在列表空白处时返回 -2）。
int HitRow(SDL_FPoint mouse, const u16string& root, PageGeo geo, float wx,
           float wy, int count) {
  geo = LoadPageGeo(root, geo);
  const float rows_x = wx + geo.list_lt.x;
  const float rows_y = wy + geo.list_lt.y + geo.rows_rel_y;
  for (int i = 0; i < count && i < geo.max_rows; ++i) {
    SDL_FRect row{rows_x, rows_y + kRowH * static_cast<float>(i), 281.0f, kRowH};
    if (SDL_PointInRectFloat(&mouse, &row)) {
      return i;
    }
  }
  SDL_FRect list{rows_x, rows_y, 279.0f, kRowH * static_cast<float>(geo.max_rows)};
  return SDL_PointInRectFloat(&mouse, &list) ? -2 : -1;
}

}  // namespace

void UserListUiSystem::EventButtonLeave() {
  // 退队（095 SendWithdrawPartyMsg → CP 145 step2）。
  fbs::ClientCharacterPartyT cp;
  cp.step = 3;
  ClientRequest::SendToHost(cp);
}

void UserListUiSystem::ToggleTab(int tab) {
  const int want = std::clamp(tab, 0, 2);
  auto fn = &Render;
  if (std::ranges::contains(System::render_systems_, fn)) {
    // 已经打开：同一个键再按一次关闭，不同键则切换页签
    if (active_tab_ == want) {
      Close();
    } else {
      active_tab_ = want;
    }
    return;
  }
  active_tab_ = want;
  Open();
}

void UserListUiSystem::Toggle() {
  auto fn = &Render;
  if (std::ranges::contains(System::render_systems_, fn)) {
    Close();
  } else {
    Open();
  }
}

bool UserListUiSystem::CursorIn() {
  auto [w, h] = LoadWh();
  auto& mouse = Window::mouse_pos_;
  SDL_FRect pos_rect{pos_.x, pos_.y, w, h};
  return SDL_PointInRectFloat(&mouse, &pos_rect);
}

bool UserListUiSystem::Event(SDL_Event* event) {
  bool r = true;
  const float wx = pos_.x;
  const float wy = pos_.y;
  const u16string root = active_tab_ == 0   ? u"Buddy"
                         : active_tab_ == 2 ? u"Blacklist"
                                            : u"Party";
  const PageGeo geo =
      LoadPageGeo(root, active_tab_ == 0 ? kBuddyGeo : kPlainGeo);
  const ScrollCfg scfg = LoadScrollCfg(root);
  switch (event->type) {
    case SDL_EVENT_MOUSE_WHEEL: {
      SDL_FRect list{wx + geo.list_lt.x, wy + geo.list_lt.y, 281.0f,
                     static_cast<float>(scfg.length)};
      SDL_FPoint mouse{event->wheel.mouse_x, event->wheel.mouse_y};
      if (SDL_PointInRectFloat(&mouse, &list) && active_tab_ == 1) {
        const int total = PartyGameInstance::data_.has_value()
                              ? static_cast<int>(
                                    PartyGameInstance::data_->members.size())
                              : 0;
        const int max_top = std::max(0, total - geo.max_rows);
        const int step = event->wheel.y > 0 ? -3 : 3;
        scroll_ = std::clamp(scroll_ + step, 0, max_top);
        return true;
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      SDL_FPoint mouse{event->button.x, event->button.y};
      // 滚动条：点击翻页
      {
        SDL_FRect track{wx + scfg.x, wy + scfg.y, 15.0f,
                        static_cast<float>(scfg.length)};
        if (SDL_PointInRectFloat(&mouse, &track)) {
          const int total = PartyGameInstance::data_.has_value()
                                ? static_cast<int>(
                                      PartyGameInstance::data_->members.size())
                                : 0;
          const int max_top = std::max(0, total - geo.max_rows);
          Scroll scroll(static_cast<uint32_t>(std::clamp(scroll_, 0, max_top)),
                        static_cast<uint32_t>(std::max(total, geo.max_rows)),
                        scfg.length, static_cast<uint32_t>(geo.max_rows));
          scroll.pos = {track.x, track.y};
          scroll_ = std::clamp(static_cast<int>(scroll.Click(mouse)), 0, max_top);
          return true;
        }
      }
      if (event->button.button == SDL_BUTTON_LEFT) {
        if (active_tab_ == 1) {
          // Party 页按钮
          const PartyState state = LoadPartyState();
          for (const char16_t* name :
               {u"button:create", u"button:invite", u"button:expel",
                u"button:leave", u"button:pickup", u"button:leader",
                u"button:whisper", u"button:talk"}) {
            const u16string button(name);
            if (!HitButton(u"Party", button, PartyButtonEnabled(button, state),
                           mouse, wx, wy)) {
              continue;
            }
            pressed_ = button;
            pressed_tab_ = active_tab_;
            return true;
          }
          // Display HP 复选框（只在队伍里）
          if (state.in_party) {
            auto* box = LoadTex(u"Basic.img/CheckBox/0/0");
            const float box_w =
                box != nullptr ? static_cast<float>(box->w) : 12.0f;
            const float box_h =
                box != nullptr ? static_cast<float>(box->h) : 12.0f;
            SDL_FRect box_rect{wx + kShowHpBoxX, wy + kShowHpBoxY, box_w, box_h};
            if (SDL_PointInRectFloat(&mouse, &box_rect)) {
              show_hp_pressed_ = true;
              return true;
            }
          }
          // 成员行：点中选中，点空白取消
          if (PartyGameInstance::data_.has_value()) {
            const int count =
                static_cast<int>(PartyGameInstance::data_->members.size());
            const int hit = HitRow(mouse, root, kPlainGeo, wx, wy, count);
            if (hit >= 0) {
              selected_ = hit + std::clamp(
                                    scroll_, 0,
                                    std::max(0, count - geo.max_rows));
              return true;
            }
            if (hit == -2) {
              selected_ = -1;
              return true;
            }
          }
        } else if (active_tab_ == 0) {
          // Buddy 页按钮（功能未接入，只做按下帧）
          const BuddyState state{
              .has_selection = buddy_selected_ >= 0 &&
                               buddy_selected_ <
                                   static_cast<int>(
                                       FriendGameInstance::friends_.size()),
              .has_friends = !FriendGameInstance::friends_.empty(),
          };
          for (const char16_t* name :
               {u"button:add", u"button:delete", u"button:mystatus",
                u"button:creategroup", u"button:whisper", u"button:talk"}) {
            const u16string button(name);
            if (HitButton(u"Buddy", button, BuddyButtonEnabled(button, state),
                          mouse, wx, wy)) {
              pressed_ = button;
              pressed_tab_ = active_tab_;
              return true;
            }
          }
          const int hit = HitRow(
              mouse, root, kBuddyGeo, wx, wy,
              static_cast<int>(FriendGameInstance::friends_.size()));
          if (hit >= 0) {
            buddy_selected_ = hit;
            return true;
          }
          if (hit == -2) {
            buddy_selected_ = -1;
            return true;
          }
        }
        // 页签
        {
          int tab = active_tab_;
          if (HitTab(mouse, wx, wy, &tab)) {
            active_tab_ = tab;
            selected_ = -1;
            buddy_selected_ = -1;
            scroll_ = 0;
            return true;
          }
        }
        // 关闭按钮（按下只记状态，松开再关）
        {
          auto* close_tex = LoadTex(u"Basic.img/BtClose/normal/0");
          const auto [ww, wh] = LoadWh();
          (void)wh;
          if (close_tex != nullptr) {
            const float close_w = static_cast<float>(close_tex->w);
            const float close_h = static_cast<float>(close_tex->h);
            SDL_FRect close_rect{wx + ww - kCloseFromRight, wy + kCloseTop,
                                 close_w, close_h};
            if (SDL_PointInRectFloat(&mouse, &close_rect)) {
              close_pressed_ = true;
              return true;
            }
          }
        }
        // 标题条拖拽 / 置顶
        {
          const auto [ww, wh] = LoadWh();
          (void)wh;
          SDL_FRect title_rect{wx, wy, ww, 24.0f};
          if (SDL_PointInRectFloat(&mouse, &title_rect)) {
            EventTop();
            EventDragStart(event);
            return true;
          }
        }
        SDL_FRect panel{wx, wy, LoadWh().x, LoadWh().y};
        if (CursorGameInstance::cursor_ui_ == Render ||
            SDL_PointInRectFloat(&mouse, &panel)) {
          EventTop();
          EventDragStart(event);
          r = false;
        }
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      const u16string released_button = pressed_;
      pressed_.clear();
      // 关闭按钮在松开时触发（按下时只显示 pressed 帧）
      if (close_pressed_) {
        close_pressed_ = false;
        auto* close_tex = LoadTex(u"Basic.img/BtClose/normal/0");
        const auto [ww, wh] = LoadWh();
        (void)wh;
        if (close_tex != nullptr) {
          const float close_w = static_cast<float>(close_tex->w);
          const float close_h = static_cast<float>(close_tex->h);
          SDL_FRect close_rect{wx + ww - kCloseFromRight, wy + kCloseTop,
                               close_w, close_h};
          SDL_FPoint mouse{event->button.x, event->button.y};
          if (SDL_PointInRectFloat(&mouse, &close_rect)) {
            Close();
            return true;
          }
        }
      }
      if (event->button.button == SDL_BUTTON_LEFT) {
        EventDragEnd();
        if (show_hp_pressed_) {
          show_hp_pressed_ = false;
          if (active_tab_ == 1 && LoadPartyState().in_party) {
            auto* box = LoadTex(u"Basic.img/CheckBox/0/0");
            const float box_w =
                box != nullptr ? static_cast<float>(box->w) : 12.0f;
            const float box_h =
                box != nullptr ? static_cast<float>(box->h) : 12.0f;
            const SDL_FRect box_rect{wx + kShowHpBoxX, wy + kShowHpBoxY,
                                     box_w, box_h};
            const SDL_FPoint mouse{event->button.x, event->button.y};
            if (SDL_PointInRectFloat(&mouse, &box_rect)) {
              show_hp_ = !show_hp_;
            }
          }
        }
        // 按钮和 maplegd 的 TextureButton 一样，在左键松开且仍落在按钮上时
        // 才执行并播放 UI.img/BtMouseClick；按下只显示 pressed 帧。
        if (!released_button.empty() && pressed_tab_ == active_tab_) {
          const SDL_FPoint mouse{event->button.x, event->button.y};
          if (active_tab_ == 1) {
            const PartyState state = LoadPartyState();
            if (HitButton(u"Party", released_button,
                          PartyButtonEnabled(released_button, state), mouse, wx,
                          wy)) {
              AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
              if (released_button == u"button:leave") {
                EventButtonLeave();
              } else if (released_button == u"button:expel") {
                SendPartyOpToSelected(4);
              } else if (released_button == u"button:leader") {
                // 095 String[2782]：先弹 Yes/No 确认再转让队长。
                AskChangeLeader();
              } else if (released_button == u"button:pickup") {
                pickup_all_ = !pickup_all_;
              } else if (released_button == u"button:create") {
                fbs::ClientCharacterPartyT cp;
                cp.step = 6;
                ClientRequest::SendToHost(cp);
              }
            }
          } else if (active_tab_ == 0) {
            const BuddyState state{
                .has_selection =
                    buddy_selected_ >= 0 &&
                    buddy_selected_ <
                        static_cast<int>(FriendGameInstance::friends_.size()),
                .has_friends = !FriendGameInstance::friends_.empty(),
            };
            if (HitButton(u"Buddy", released_button,
                          BuddyButtonEnabled(released_button, state), mouse, wx,
                          wy)) {
              AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
            }
          }
        }
      }
      break;
    }
    case SDL_EVENT_KEY_DOWN: {
      if (event->key.scancode == SDL_SCANCODE_ESCAPE) {
        Close();
        return false;
      }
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
