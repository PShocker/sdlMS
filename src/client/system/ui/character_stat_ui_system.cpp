#include "src/client/system/ui/character_stat_ui_system.h"

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system/ui/window_position_memory.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace sdlms {

namespace {

// ===========================================================================
// 版式：逐项对齐 maplegd StatWindow（src/ui/stat_window.gd + cw/CharacterStat.tscn）
// ---------------------------------------------------------------------------
// 文字锚点全部读 UI/CharacterStat.img 的 vector:*（maplegd 用
// layout.get_vector(...) 取的就是这同一批数据），读不到才退回这里的默认值。
// 按钮的坐标不在节点树里，而是写在画布的 origin 上（取负），例如
// Main/button:hpup/normal/0 的 origin 是 (-148,-99)：下面按钮矩形与这些
// origin 一一对应。
// ===========================================================================
constexpr float kMainW = 185.0f;  // Main/backgrnd
constexpr float kMainH = 281.0f;  // Main/backgrnd

// Detail 组相对 Main 的左上角：maplegd DETAIL_AT (181,0) + 布局偏移 (0,58)。
// 它的底图 Detail/backgrnd（187x223）正好落在 (181,58)-(368,281)。
constexpr float kDetailX = 181.0f;
constexpr float kDetailY = 58.0f;
constexpr float kDetailW = 187.0f;
constexpr float kDetailH = 223.0f;

constexpr float kDragHeight = 25.0f;    // maplegd DRAG_HEIGHT
constexpr float kNameWidth = 112.0f;    // maplegd NAME_WIDTH
constexpr float kAbilityWidth = 86.0f;  // maplegd ABILITY_WIDTH（STR..LUK 的值框）
constexpr uint8_t kFontSize = 12;       // maplegd FONT_SIZE
// 095 SetShoeAttr / StatDetail 的跳跃力上限是 123%（旧值 120 只是
// maplegd SHOWN_JUMP_RANGE 的近似，会让 incJump=23 时面板显示 120 而实际
// 移动已经按 123% 计算）。
constexpr int32_t kJumpMin = 80;
constexpr int32_t kJumpMax = 123;

// 文字颜色（maplegd TEXT_COLOR / ABOVE_BASE_COLOR / BELOW_BASE_COLOR）
enum class TextColor : uint8_t { kNormal, kAbove, kBelow };

void LoadTextColor(TextColor color) {
  switch (color) {
    case TextColor::kAbove: {
      Freetype::LoadColor(255, 0, 0, 255);
      break;
    }
    case TextColor::kBelow: {
      Freetype::LoadColor(0, 0, 255, 255);
      break;
    }
    default: {
      Freetype::LoadColor(0, 0, 0, 255);
      break;
    }
  }
}

SDL_FPoint LoadVec(const char16_t* path, SDL_FPoint fallback) {
  auto* node = WzResource::ui_->find(std::u16string{path});
  if (node == nullptr || node->type != wz::Type::Vector2D) {
    return fallback;
  }
  return WzResource::LoadFpoint(node);
}

std::u16string Num(int64_t num) {
  const auto s = std::to_string(num);
  return {s.begin(), s.end()};
}

// 按像素宽度截断，超出补 "..."（maplegd TextFormat.cut_to_width）。
std::u16string CutToWidth(std::u16string text, float max_w) {
  if (Freetype::LoadW(text) <= max_w) {
    return text;
  }
  while (!text.empty() && Freetype::LoadW(text + u"...") > max_w) {
    text.pop_back();
  }
  return text + u"...";
}

// Main 页的文字锚点（CharacterStat.img/Main/vector:*）。
struct MainLayout {
  SDL_FPoint name{60, 33};
  SDL_FPoint job{61, 55};
  SDL_FPoint job_sub{61, 67};
  SDL_FPoint level{60, 79};
  SDL_FPoint hp{60, 97};
  SDL_FPoint mp{60, 115};
  SDL_FPoint exp{60, 133};
  SDL_FPoint fame{60, 151};
  SDL_FPoint str{60, 175};
  SDL_FPoint dex{60, 193};
  SDL_FPoint intt{60, 211};
  SDL_FPoint luk{60, 229};
  SDL_FPoint ap{90, 258};
};

// Detail 页的文字锚点（CharacterStat.img/Detail/vector:*，相对 Detail 组）。
struct DetailLayout {
  SDL_FPoint attack{78, 10};
  SDL_FPoint pdd{78, 28};
  SDL_FPoint mad{78, 46};
  SDL_FPoint mdd{78, 64};
  SDL_FPoint acc{78, 82};
  SDL_FPoint eva{78, 100};
  SDL_FPoint crt{78, 118};
  SDL_FPoint crd{78, 136};
  SDL_FPoint spd{78, 154};
  SDL_FPoint jmp{78, 172};
};

const MainLayout& GetMainLayout() {
  static const MainLayout layout = [] {
    MainLayout l;
    l.name = LoadVec(u"CharacterStat.img/Main/vector:name", l.name);
    l.job = LoadVec(u"CharacterStat.img/Main/vector:job", l.job);
    l.job_sub = LoadVec(u"CharacterStat.img/Main/vector:job_sub", l.job_sub);
    l.level = LoadVec(u"CharacterStat.img/Main/vector:level", l.level);
    l.hp = LoadVec(u"CharacterStat.img/Main/vector:hp", l.hp);
    l.mp = LoadVec(u"CharacterStat.img/Main/vector:mp", l.mp);
    l.exp = LoadVec(u"CharacterStat.img/Main/vector:exp", l.exp);
    l.fame = LoadVec(u"CharacterStat.img/Main/vector:fame", l.fame);
    l.str = LoadVec(u"CharacterStat.img/Main/vector:strValue_lt", l.str);
    l.dex = LoadVec(u"CharacterStat.img/Main/vector:dexValue_lt", l.dex);
    l.intt = LoadVec(u"CharacterStat.img/Main/vector:intValue_lt", l.intt);
    l.luk = LoadVec(u"CharacterStat.img/Main/vector:lukValue_lt", l.luk);
    l.ap = LoadVec(u"CharacterStat.img/Main/vector:ap", l.ap);
    return l;
  }();
  return layout;
}

const DetailLayout& GetDetailLayout() {
  static const DetailLayout layout = [] {
    DetailLayout l;
    l.attack = LoadVec(u"CharacterStat.img/Detail/vector:attack", l.attack);
    l.pdd = LoadVec(u"CharacterStat.img/Detail/vector:pdd", l.pdd);
    l.mad = LoadVec(u"CharacterStat.img/Detail/vector:mad", l.mad);
    l.mdd = LoadVec(u"CharacterStat.img/Detail/vector:mdd", l.mdd);
    l.acc = LoadVec(u"CharacterStat.img/Detail/vector:acc", l.acc);
    l.eva = LoadVec(u"CharacterStat.img/Detail/vector:eva", l.eva);
    l.crt = LoadVec(u"CharacterStat.img/Detail/vector:crt", l.crt);
    l.crd = LoadVec(u"CharacterStat.img/Detail/vector:crd", l.crd);
    l.spd = LoadVec(u"CharacterStat.img/Detail/vector:spd", l.spd);
    l.jmp = LoadVec(u"CharacterStat.img/Detail/vector:jmp", l.jmp);
    return l;
  }();
  return layout;
}

// 窗口坐标（pos_ + 锚点）里的一行字。
void DrawAt(const std::u16string& text, SDL_FPoint at, TextColor color) {
  LoadTextColor(color);
  Freetype::DrawLine(text, at.x, at.y);
}

// STR..LUK：总值和 AP 值相同时只显示总值，否则 "总值 (AP+n)"；宽度超过
// 86px 时缩成 "总值 (+...)"（maplegd StatWindow._set_ability）。
std::u16string AbilityText(uint32_t base, uint32_t total) {
  if (total == base) {
    return Num(total);
  }
  const char16_t mark = total > base ? u'+' : u'-';
  const uint32_t diff = total > base ? total - base : base - total;
  auto text = Num(total) + u" (" + Num(base) + std::u16string(1, mark) +
              Num(diff) + u")";
  if (Freetype::LoadW(text) > kAbilityWidth) {
    text = Num(total) + u" (" + std::u16string(1, mark) + u"...)";
  }
  return text;
}

// Detail 的一行：和"不含 Buff / 药水"的基准值比较，更高画红 (+n)、更低画蓝
// (-n)、相等画黑（maplegd StatWindow._set_compared）。
void DrawCompared(SDL_FPoint at, int64_t shown, int64_t base,
                  const std::u16string& unit) {
  if (shown > base) {
    DrawAt(Num(shown) + unit + u" (+" + Num(shown - base) + unit + u")", at,
           TextColor::kAbove);
    return;
  }
  if (shown < base) {
    DrawAt(Num(shown) + unit + u" (" + Num(shown - base) + unit + u")", at,
           TextColor::kBelow);
    return;
  }
  DrawAt(Num(shown) + unit, at, TextColor::kNormal);
}

// 经验百分比（maplegd StatWindow._get_exp_percent：min(exp, needed-1) * 100 /
// needed）。满级或查不到表时是 0。
int ExpPercent(uint64_t exp, uint64_t needed) {
  if (needed == 0 || needed == UINT64_MAX) {
    return 0;
  }
  const uint64_t capped = std::min(exp, needed - 1);
  return static_cast<int>(capped * 100 / needed);
}

// 职业小图：Main/Job/main/<大分支> 与 Main/Job/sub/<大分支>/<职业>。
// 主职业图相对 vector:job 上移一点，副职业图按自身高度贴住职业栏下沿
// （vector:level 上方 3px）；图片高度变化后两者不会重叠或压到下一行。
void RenderJobImage() {
  const auto& self_job = CharacterGameInstance::self_.job;
  if (self_job.empty()) {
    return;
  }
  auto* job_node = WzResource::ui_->find(u"CharacterStat.img/Main/Job");
  if (job_node == nullptr) {
    return;
  }
  const auto& layout = GetMainLayout();
  const std::u16string branch{self_job[0]};

  auto texture_of = [](wz::Node* node) -> SDL_Texture* {
    return node == nullptr ? nullptr : WzResource::LoadTexture(node);
  };
  SDL_Texture* main_texture =
      texture_of(job_node->find(u"main/" + branch));
  // 初心者的职业号是 "000"，小图里的键是 "0"。
  const auto sub_job = self_job == u"000" ? std::u16string{u"0"} : self_job;
  auto* sub_node = job_node->find(u"sub/" + branch);
  SDL_Texture* sub_texture =
      sub_node == nullptr ? nullptr : texture_of(sub_node->get_child(sub_job));

  auto draw = [](SDL_Texture* texture, SDL_FPoint at) {
    if (texture == nullptr) {
      return;
    }
    SDL_FRect pos_rect{
        static_cast<float>(static_cast<int>(at.x)),
        static_cast<float>(static_cast<int>(at.y)),
        static_cast<float>(texture->w),
        static_cast<float>(texture->h),
    };
    Window::Render(texture, nullptr, &pos_rect);
  };

  // 主职业图比原锚点上移一点；副职业图按自身高度贴住职业栏下沿。
  // 两张图的宽高都取实际贴图，换字号或素材高度时不用再改坐标。
  constexpr float kMainJobLift = 2.0f;
  constexpr float kJobImageGap = 1.0f;
  constexpr float kJobRowBottomInset = 3.0f;  // 等级行锚点上方 3px 是职业栏下沿
  float main_y = layout.job.y - kMainJobLift;
  float sub_y = layout.job_sub.y;
  if (sub_texture != nullptr) {
    sub_y = layout.level.y - kJobRowBottomInset -
            static_cast<float>(sub_texture->h);
  }
  if (main_texture != nullptr && sub_texture != nullptr) {
    main_y = std::min(
        main_y, sub_y - kJobImageGap - static_cast<float>(main_texture->h));
  }

  draw(main_texture,
       {CharacterStatUiSystem::pos_.x + layout.job.x,
        CharacterStatUiSystem::pos_.y + main_y});
  draw(sub_texture,
       {CharacterStatUiSystem::pos_.x + layout.job_sub.x,
        CharacterStatUiSystem::pos_.y + sub_y});
}

// ===========================================================================
// 拖动贴边吸附（maplegd WindowPlacement 的 SNAP_DISTANCE）
// ---------------------------------------------------------------------------
// 窗口位置不落盘：每次打开都居中，拖动时只在离屏幕边缘 10px 内贴一下。
// 「详细」展开状态留在内存里（本次会话内开关有效），不写文件。
// ===========================================================================
constexpr float kSnapDistance = 10.0f;

// 拖动时贴边吸附（maplegd WindowPlacement._snap_to_line 的屏幕边那一半，
// 和背包窗 SnapToEdge 同一条规则）。
float SnapToEdge(float value, float max_value) {
  if (std::fabs(value) <= kSnapDistance) {
    return 0.0f;
  }
  if (std::fabs(value - max_value) <= kSnapDistance) {
    return max_value;
  }
  return value;
}

// ===========================================================================
// 悬停提示（maplegd StatWindow.TOOL_TIPS + UiToolTip）
// ---------------------------------------------------------------------------
// 主属性的标签（{stat}Label_lt → {stat}Label_rb，不含 rb）和 Detail 的每一行
// （TT 锚点 + 61x14）悬停 500ms 后，在鼠标 +(20,10) 冒出一个提示框并跟着鼠标；
// 换一个字段重新计时。文案读 String_cn.img 的 statTip/*，没有就用兜底中文。
// ===========================================================================
constexpr float kTipWidth = 300.0f;   // maplegd UiToolTip.DEFAULT_WIDTH
constexpr float kTipLineH = 16.0f;    // LINE_HEIGHT
constexpr float kTipExtraH = 10.0f;   // EXTRA_HEIGHT
constexpr float kTipTextX = 10.0f;    // TEXT_AT
constexpr float kTipTextY = 5.0f;     // TEXT_AT
constexpr float kTipPad = 5.0f;       // PAD：折行宽度 = 300 - 2*5
constexpr SDL_FPoint kTipFromMouse{20.0f, 10.0f};
// Detail 各行的命中框（maplegd TOOL_TIPS 里写死的 61x14）。
constexpr SDL_FPoint kDetailTipSize{61.0f, 14.0f};

struct ToolTipField {
  const char16_t* lt;        // 命中框左上角的 vector 路径
  const char16_t* rb;        // 右下角的 vector 路径；nullptr 时用 kDetailTipSize
  bool detail;               // 坐标是否相对 Detail 组
  const char16_t* key;       // String_cn.img 的键
  const char16_t* fallback;  // 数据里没有这个键时的中文文案
};

// 量好之后的提示：命中框（窗口坐标）和它是不是 Detail 的行。文案每次现查
// （语言切换后立刻生效）。
struct ToolTipFieldHit {
  SDL_FRect rect;
  bool detail;
};

// 顺序与 maplegd StatWindow.TOOL_TIPS 一致。
const ToolTipField kToolTipFields[] = {
    {u"Main/vector:strLabel_lt", u"Main/vector:strLabel_rb", false,
     u"statTip/str",
     u"战士的主要属性。提高战士造成的伤害，并小幅提高弓箭手与飞侠造成的伤害。"
     u"同时提高武器防御力。"},
    {u"Main/vector:dexLabel_lt", u"Main/vector:dexLabel_rb", false,
     u"statTip/dex",
     u"弓箭手的主要属性。提高弓箭手造成的伤害，并小幅提高战士与飞侠造成的伤害。"
     u"对非法师职业还会提高命中率。"},
    {u"Main/vector:intLabel_lt", u"Main/vector:intLabel_rb", false,
     u"statTip/int",
     u"法师的主要属性。小幅提高法师造成的伤害与命中率，同时提高魔法攻击力，"
     u"并小幅提高魔法防御力。"},
    {u"Main/vector:lukLabel_lt", u"Main/vector:lukLabel_rb", false,
     u"statTip/luk",
     u"飞侠的主要属性。提高飞侠造成的伤害，同时提高回避率、小幅提高命中率，"
     u"并减少死亡时损失的经验值。"},
    {u"Detail/vector:attackTT", nullptr, true, u"statTip/attack",
     u"使用当前武器普通攻击时可造成的伤害范围。伤害下限可以通过熟练度提高。"},
    {u"Detail/vector:WepDefTT", nullptr, true, u"statTip/wepdef",
     u"减少受到物理攻击时承受的伤害。"},
    {u"Detail/vector:magicTT", nullptr, true, u"statTip/magic",
     u"决定魔法攻击造成的伤害。"},
    {u"Detail/vector:magicDefTT", nullptr, true, u"statTip/magicdef",
     u"减少受到魔法攻击时承受的伤害。"},
    {u"Detail/vector:AccTT", nullptr, true, u"statTip/acc",
     u"决定攻击命中怪物的概率。怪物的回避率越高，需要的命中率就越高。"},
    {u"Detail/vector:EvaTT", nullptr, true, u"statTip/eva",
     u"决定回避怪物物理攻击的概率。怪物的命中率越高，需要的回避率就越高。"},
    {u"Detail/vector:CritRateTT", nullptr, true, u"statTip/critrate",
     u"决定攻击出现暴击的概率。暴击造成的额外伤害由暴击伤害决定。"},
    {u"Detail/vector:CritDamTT", nullptr, true, u"statTip/critdam",
     u"决定暴击时造成的伤害增幅。"},
    {u"Detail/vector:speedTT", nullptr, true, u"statTip/speed",
     u"决定角色的移动速度。"},
    {u"Detail/vector:jumpTT", nullptr, true, u"statTip/jump",
     u"决定角色的跳跃高度。"},
};

// 提示的命中框（窗口坐标），第一次用到时从 WZ 里量出来。
const std::vector<ToolTipFieldHit>& GetToolTipFields() {
  static const std::vector<ToolTipFieldHit> fields = [] {
    std::vector<ToolTipFieldHit> out;
    for (const auto& field : kToolTipFields) {
      // 表里写的是 .img 内的相对路径（和 maplegd 的常量同名），这里补前缀。
      const std::u16string lt_path =
          u"CharacterStat.img/" + std::u16string{field.lt};
      const SDL_FPoint lt = LoadVec(lt_path.c_str(), {0.0f, 0.0f});
      SDL_FPoint size = kDetailTipSize;
      if (field.rb != nullptr) {
        const std::u16string rb_path =
            u"CharacterStat.img/" + std::u16string{field.rb};
        const SDL_FPoint rb = LoadVec(rb_path.c_str(), lt);
        size = {rb.x - lt.x, rb.y - lt.y};
      }
      if (field.detail) {
        // 主属性标签用的是窗口坐标，Detail 的行要再加上 Detail 组的位移
        out.push_back({{lt.x + kDetailX, lt.y + kDetailY, size.x, size.y},
                       true});
      } else {
        out.push_back({{lt.x, lt.y, size.x, size.y}, false});
      }
    }
    return out;
  }();
  return fields;
}

// 鼠标压在哪个提示上；detail 为 false 时不认 Detail 的行。没命中返回 -1。
int HitToolTip(SDL_FPoint mouse, bool detail) {
  const auto& fields = GetToolTipFields();
  for (size_t i = 0; i < fields.size(); ++i) {
    if (fields[i].detail && !detail) {
      continue;
    }
    SDL_FRect rect = fields[i].rect;
    rect.x += CharacterStatUiSystem::pos_.x;
    rect.y += CharacterStatUiSystem::pos_.y;
    if (SDL_PointInRectFloat(&mouse, &rect)) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

// 按像素宽度折行：有空格就在空格处断，中文没有空格就整字断。
std::vector<std::u16string> WrapTipText(const std::u16string& text) {
  const float width = kTipWidth - kTipPad * 2.0f;
  std::vector<std::u16string> lines;
  std::u16string line;
  for (const char16_t c : text) {
    if (c == u'\n') {
      lines.push_back(line);
      line.clear();
      continue;
    }
    if (!line.empty() && Freetype::LoadW(line + std::u16string(1, c)) > width) {
      const auto space = line.find_last_of(u' ');
      if (space != std::u16string::npos && space > 0) {
        lines.push_back(line.substr(0, space));
        line = line.substr(space + 1);
      } else {
        lines.push_back(line);
        line.clear();
      }
    }
    line.push_back(c);
  }
  lines.push_back(line);
  return lines;
}

// 画提示框：UI/UIToolTip.img/Skill/Frame 的九宫格 + 白字 12 号，行距 16。
void RenderTipBox(SDL_FPoint at, const std::u16string& text) {
  Freetype::LoadSize(kFontSize);
  const auto lines = WrapTipText(text);
  const float height = kTipExtraH + kTipLineH * static_cast<float>(lines.size());

  auto piece = [](const char16_t* name) {
    return WzResource::LoadTexture(WzResource::ui_->find(
        u"UIToolTip.img/Skill/Frame/" + std::u16string{name}));
  };
  SDL_Texture* nw = piece(u"nw");
  SDL_Texture* n = piece(u"n");
  SDL_Texture* ne = piece(u"ne");
  SDL_Texture* w = piece(u"w");
  SDL_Texture* c = piece(u"c");
  SDL_Texture* e = piece(u"e");
  SDL_Texture* sw = piece(u"sw");
  SDL_Texture* s = piece(u"s");
  SDL_Texture* se = piece(u"se");
  if (nw != nullptr && n != nullptr && ne != nullptr && w != nullptr &&
      c != nullptr && e != nullptr && sw != nullptr && s != nullptr &&
      se != nullptr) {
    const float corner_w = static_cast<float>(nw->w);
    const float corner_h = static_cast<float>(nw->h);
    const float mid_w = std::max(0.0f, kTipWidth - corner_w * 2.0f);
    const float mid_h = std::max(0.0f, height - corner_h * 2.0f);
    auto draw = [at](SDL_Texture* texture, float dx, float dy, float dw,
                     float dh) {
      SDL_FRect dst{at.x + dx, at.y + dy, dw, dh};
      Window::Render(texture, nullptr, &dst);
    };
    draw(nw, 0, 0, corner_w, corner_h);
    draw(n, corner_w, 0, mid_w, corner_h);
    draw(ne, corner_w + mid_w, 0, corner_w, corner_h);
    draw(w, 0, corner_h, corner_w, mid_h);
    draw(c, corner_w, corner_h, mid_w, mid_h);
    draw(e, corner_w + mid_w, corner_h, corner_w, mid_h);
    draw(sw, 0, corner_h + mid_h, corner_w, corner_h);
    draw(s, corner_w, corner_h + mid_h, mid_w, corner_h);
    draw(se, corner_w + mid_w, corner_h + mid_h, corner_w, corner_h);
  }

  Freetype::LoadColor(255, 255, 255, 255);
  for (size_t i = 0; i < lines.size(); ++i) {
    Freetype::DrawLine(lines[i], at.x + kTipTextX,
                       at.y + kTipTextY + kTipLineH * static_cast<float>(i));
  }
}

}  // namespace

SDL_FPoint CharacterStatUiSystem::LoadWh() {
  return {kMainW, kMainH};
}

void CharacterStatUiSystem::RenderBackgrnd() {
  static auto backgrnd = WzResource::LoadTexture(
      WzResource::ui_->find(u"CharacterStat.img/Main/backgrnd"));
  SDL_FRect pos_rect{pos_.x, pos_.y, static_cast<float>(backgrnd->w),
                     static_cast<float>(backgrnd->h)};
  Window::Render(backgrnd, nullptr, &pos_rect);
}

void CharacterStatUiSystem::RenderText() {
  const auto& layout = GetMainLayout();
  const auto& self = CharacterGameInstance::self_;
  Freetype::LoadSize(kFontSize);
  auto at = [](SDL_FPoint p) {
    return SDL_FPoint{CharacterStatUiSystem::pos_.x + p.x,
                      CharacterStatUiSystem::pos_.y + p.y};
  };

  // 名字：112px 内截断（maplegd _cut_name）
  DrawAt(CutToWidth(self.name, kNameWidth), at(layout.name), TextColor::kNormal);
  // 职业：两张小图
  RenderJobImage();
  // LEVEL
  DrawAt(Num(self.level), at(layout.level), TextColor::kNormal);

  // HP / MP：当前 / 上限（maplegd "%d/%d"）
  DrawAt(Num(CharacterStatGameInstance::GetHp()) + u"/" +
             Num(CharacterStatGameInstance::GetHpMax()),
         at(layout.hp), TextColor::kNormal);
  DrawAt(Num(CharacterStatGameInstance::GetMp()) + u"/" +
             Num(CharacterStatGameInstance::GetMpMax()),
         at(layout.mp), TextColor::kNormal);

  // EXP："经验 (百分比%)"（maplegd "%d (%d%%)"）
  const auto exp = CharacterStatGameInstance::GetExp();
  const auto exp_max = CharacterStatGameInstance::GetExpMax();
  DrawAt(Num(exp) + u" (" + Num(ExpPercent(exp, exp_max)) + u"%)",
         at(layout.exp), TextColor::kNormal);

  // FAME
  DrawAt(Num(self.fame), at(layout.fame), TextColor::kNormal);

  // STR..LUK：总值与 AP 值不同时才带括号。这个客户端的 STR..LUK 没有 Buff
  // 来源（buff 只有 pad/mad/acc/avd/pdd/mdd/速度/跳跃），所以 maplegd 那套
  // "高于装备值画红、低于画蓝"的分支永远走不到，这里一律黑色。
  DrawAt(AbilityText(CharacterStatGameInstance::GetStrAp(),
                      CharacterStatGameInstance::GetStrPoint()),
         at(layout.str), TextColor::kNormal);
  DrawAt(AbilityText(CharacterStatGameInstance::GetDexAp(),
                      CharacterStatGameInstance::GetDexPoint()),
         at(layout.dex), TextColor::kNormal);
  DrawAt(AbilityText(CharacterStatGameInstance::GetIntAp(),
                      CharacterStatGameInstance::GetIntPoint()),
         at(layout.intt), TextColor::kNormal);
  DrawAt(AbilityText(CharacterStatGameInstance::GetLukAp(),
                      CharacterStatGameInstance::GetLukPoint()),
         at(layout.luk), TextColor::kNormal);
}

void CharacterStatUiSystem::RenderRemainAp() {
  const auto& layout = GetMainLayout();
  Freetype::LoadSize(kFontSize);
  DrawAt(Num(CharacterStatGameInstance::GetRemainAp()),
         {pos_.x + layout.ap.x, pos_.y + layout.ap.y}, TextColor::kNormal);
}

UIComponents& CharacterStatUiSystem::GetComponent() {
  components_.clear();
  const bool focused = CursorGameInstance::cursor_ui_ == Render &&
                       !CursorGameInstance::modal_overlay_;
  // maplegd：stats.ap <= 0 时 12 个 AP 按钮全部 disabled，关闭 / 详细不受影响。
  const bool has_ap = CharacterStatGameInstance::GetRemainAp() > 0;

  auto add = [&](const char16_t* path, SDL_FRect rect, Button::Callback callback,
                 bool enable) {
    rect.x += static_cast<float>(static_cast<int>(pos_.x));
    rect.y += static_cast<float>(static_cast<int>(pos_.y));
    components_.push_back(Button{
        .node = WzResource::ui_->find(std::u16string{path}),
        .rect = rect,
        .callback = std::move(callback),
        .enable = enable,
        .focused = focused,
    });
  };

  // 关闭 / 详细（两者的画布 outlink 到 Basic.img/BtClose、CharacterStat 自己
  // 的 button:detail，坐标取自画布 origin）
  add(u"CharacterStat.img/Main/button:close", {166, 6, 12, 12}, Close, true);
  add(u"CharacterStat.img/Main/button:detail", {122, 256, 47, 18},
      EventButtonDetailToggle, true);

  // AP 加点：+1 与「全部」（坐标 = 画布 origin；hp 99 / mp 117 / str 177 /
  // dex 195 / int 213 / luk 231，x = 148 加 1 点、161 加全部）
  add(u"CharacterStat.img/Main/button:hpup", {148, 99, 12, 12},
      EventButtonHpInc, has_ap);
  add(u"CharacterStat.img/Main/button:hpupall", {161, 99, 12, 12},
      EventButtonHpIncMax, has_ap);
  add(u"CharacterStat.img/Main/button:mpup", {148, 117, 12, 12},
      EventButtonMpInc, has_ap);
  add(u"CharacterStat.img/Main/button:mpupall", {161, 117, 12, 12},
      EventButtonMpIncMax, has_ap);
  add(u"CharacterStat.img/Main/button:strup", {148, 177, 12, 12},
      EventButtonStrInc, has_ap);
  add(u"CharacterStat.img/Main/button:strupall", {161, 177, 12, 12},
      EventButtonStrIncMax, has_ap);
  add(u"CharacterStat.img/Main/button:dexup", {148, 195, 12, 12},
      EventButtonDexInc, has_ap);
  add(u"CharacterStat.img/Main/button:dexupall", {161, 195, 12, 12},
      EventButtonDexIncMax, has_ap);
  add(u"CharacterStat.img/Main/button:intup", {148, 213, 12, 12},
      EventButtonIntInc, has_ap);
  add(u"CharacterStat.img/Main/button:intupall", {161, 213, 12, 12},
      EventButtonIntIncMax, has_ap);
  add(u"CharacterStat.img/Main/button:lukup", {148, 231, 12, 12},
      EventButtonLukInc, has_ap);
  add(u"CharacterStat.img/Main/button:lukupall", {161, 231, 12, 12},
      EventButtonLukIncMax, has_ap);

  // Detail 自己的「收起」键（Detail/button:hide，画布 origin 是 (-164,-203)）
  if (detail_) {
    add(u"CharacterStat.img/Detail/button:hide",
        {kDetailX + 164, kDetailY + 203, 13, 12}, EventButtonDetailToggle,
        true);
  }
  return components_;
}

void CharacterStatUiSystem::RenderDetail() {
  static auto backgrnd = WzResource::LoadTexture(
      WzResource::ui_->find(u"CharacterStat.img/Detail/backgrnd"));
  SDL_FRect pos_rect = {pos_.x + kDetailX, pos_.y + kDetailY,
                        static_cast<float>(backgrnd->w),
                        static_cast<float>(backgrnd->h)};
  Window::Render(backgrnd, nullptr, &pos_rect);

  const auto& layout = GetDetailLayout();
  const auto& unbuff = CharacterStatGameInstance::GetUnbuffStat();
  Freetype::LoadSize(kFontSize);
  auto at = [](SDL_FPoint p) {
    return SDL_FPoint{CharacterStatUiSystem::pos_.x + kDetailX + p.x,
                      CharacterStatUiSystem::pos_.y + kDetailY + p.y};
  };

  // 攻击范围 "min - max"。面板的伤害已经含 Buff / 药水的物攻（法师看魔攻）加成；
  // maplegd 只把"有加成"这种情况标红（ATT 行不会变蓝，Phase 4 audit STAT-04）。
  const bool attack_buffed = CharacterStatGameInstance::GetBuffPad() > 0 ||
                             CharacterStatGameInstance::GetItemAttack() > 0 ||
                             CharacterStatGameInstance::GetBuffMad() > 0 ||
                             CharacterStatGameInstance::GetItemMagic() > 0;
  DrawAt(Num(CharacterStatGameInstance::GetMinAtk()) + u" - " +
             Num(CharacterStatGameInstance::GetMaxAtk()),
         at(layout.attack),
         attack_buffed ? TextColor::kAbove : TextColor::kNormal);

  // 物防 / 魔攻 / 魔防 / 命中 / 回避：和去掉 Buff 的基准值比
  DrawCompared(at(layout.pdd), CharacterStatGameInstance::GetDef(),
               unbuff.attack_def, u"");
  DrawCompared(at(layout.mad), CharacterStatGameInstance::GetMagic(),
               unbuff.magic, u"");
  DrawCompared(at(layout.mdd), CharacterStatGameInstance::GetMdef(),
               unbuff.magic_def, u"");
  DrawCompared(at(layout.acc), CharacterStatGameInstance::GetAcc(),
               unbuff.accuracy, u"");
  DrawCompared(at(layout.eva), CharacterStatGameInstance::GetAvd(),
               unbuff.avoid, u"");

  // 暴击率 / 暴击伤害 / 移速 / 跳跃（都是百分比）。暴击这两项没有 Buff 来源，
  // 基准就等于自身（maplegd 也是把同一个值传两次），所以永远是黑色。
  DrawCompared(at(layout.crt), CharacterStatGameInstance::GetCritRate(),
               CharacterStatGameInstance::GetCritRate(), u"%");
  DrawCompared(at(layout.crd), CharacterStatGameInstance::GetCritDamage(),
               CharacterStatGameInstance::GetCritDamage(), u"%");
  DrawCompared(at(layout.spd), CharacterStatGameInstance::GetTotalSpeed(),
               unbuff.speed, u"%");
  DrawCompared(at(layout.jmp),
               std::clamp<int32_t>(CharacterStatGameInstance::GetTotalJump(),
                                   kJumpMin, kJumpMax),
               unbuff.jump, u"%");
}

void CharacterStatUiSystem::RenderToolTip() {
  // 和 maplegd 一样只在鼠标压在本窗口上时认字段（别的窗口盖住时不弹）。
  // 注意：这里**有意**去掉 maplegd 的 500ms 等待（TOOL_TIP_DELAY_MS），
  // 按需求改成鼠标一压上字段就弹、移开就消失。
  const bool on_top = CursorGameInstance::cursor_ui_ == Render;
  tool_tip_ = on_top ? HitToolTip(Window::mouse_pos_, detail_) : -1;
  if (tool_tip_ < 0) {
    return;
  }
  const auto& field = kToolTipFields[static_cast<size_t>(tool_tip_)];
  RenderTipBox({Window::mouse_pos_.x + kTipFromMouse.x,
                Window::mouse_pos_.y + kTipFromMouse.y},
               WzResource::LoadMSString(field.key, field.fallback));
}

bool CharacterStatUiSystem::Render() {
  RenderBackgrnd();
  RenderText();
  RenderRemainAp();
  if (detail_) {
    RenderDetail();
  }
  RenderUI();
  RenderToolTip();
  return true;
}

void CharacterStatUiSystem::Open() {
  const bool was_open = std::ranges::contains(System::render_systems_, &Render);
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    auto wh = LoadWh();
    auto& camera = CameraGameInstance::camera_;
    // 窗口位置只在本次运行内记住（不落盘）：拖过位置再打开，回到上次的位置；
    // 第一次打开才放在屏幕正中。
    if (auto last = WindowPositionMemory::Load(&Render, wh.x, wh.y)) {
      pos_ = *last;
    } else {
      pos_.x = (camera.w - wh.x) / 2;
      pos_.y = (camera.h - wh.y) / 2;
    }
    tool_tip_ = -1;

    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
    if (!was_open) {
      AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
    }
  }
}

void CharacterStatUiSystem::Close() {
  const bool was_open = std::ranges::contains(System::render_systems_, &Render);
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);

  EventDragEnd();
  tool_tip_ = -1;
  if (was_open) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
  }
}

void CharacterStatUiSystem::Toggle() {
  auto fn = &Render;
  if (std::ranges::contains(System::render_systems_, fn)) {
    Close();
  } else {
    Open();
  }
}

void CharacterStatUiSystem::EventButtonDetailToggle() {
  // 展开状态只留在内存里（本次会话内开关有效），不写文件。
  detail_ = !detail_;
}

void CharacterStatUiSystem::EventButtonHpInc() {
  auto remain = CharacterStatGameInstance::GetRemainAp();
  if (remain == 0) {
    return;
  }
  CharacterStatGameInstance::SetHpAp(CharacterStatGameInstance::GetHpAp() + 1);
  CharacterStatGameInstance::SetRemainAp(remain - 1);
}

void CharacterStatUiSystem::EventButtonHpIncMax() {
  if (CharacterStatGameInstance::GetRemainAp() == 0) {
    return;
  }
  NoticeUiSystem::data_ = 0;
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kApInc;
  NoticeUiSystem::Open();
}

void CharacterStatUiSystem::EventButtonMpInc() {
  auto remain = CharacterStatGameInstance::GetRemainAp();
  if (remain == 0) {
    return;
  }
  CharacterStatGameInstance::SetMpAp(CharacterStatGameInstance::GetMpAp() + 1);
  CharacterStatGameInstance::SetRemainAp(remain - 1);
}

void CharacterStatUiSystem::EventButtonMpIncMax() {
  if (CharacterStatGameInstance::GetRemainAp() == 0) {
    return;
  }
  NoticeUiSystem::data_ = 1;
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kApInc;
  NoticeUiSystem::Open();
}

void CharacterStatUiSystem::EventButtonStrInc() {
  auto remain = CharacterStatGameInstance::GetRemainAp();
  if (remain == 0) {
    return;
  }
  CharacterStatGameInstance::SetStrAp(CharacterStatGameInstance::GetStrAp() + 1);
  CharacterStatGameInstance::SetRemainAp(remain - 1);
}

void CharacterStatUiSystem::EventButtonStrIncMax() {
  if (CharacterStatGameInstance::GetRemainAp() == 0) {
    return;
  }
  NoticeUiSystem::data_ = 2;
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kApInc;
  NoticeUiSystem::Open();
}

void CharacterStatUiSystem::EventButtonDexInc() {
  auto remain = CharacterStatGameInstance::GetRemainAp();
  if (remain == 0) {
    return;
  }
  CharacterStatGameInstance::SetDexAp(CharacterStatGameInstance::GetDexAp() + 1);
  CharacterStatGameInstance::SetRemainAp(remain - 1);
}

void CharacterStatUiSystem::EventButtonDexIncMax() {
  if (CharacterStatGameInstance::GetRemainAp() == 0) {
    return;
  }
  NoticeUiSystem::data_ = 3;
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kApInc;
  NoticeUiSystem::Open();
}

void CharacterStatUiSystem::EventButtonIntInc() {
  auto remain = CharacterStatGameInstance::GetRemainAp();
  if (remain == 0) {
    return;
  }
  CharacterStatGameInstance::SetIntAp(CharacterStatGameInstance::GetIntAp() + 1);
  CharacterStatGameInstance::SetRemainAp(remain - 1);
}

void CharacterStatUiSystem::EventButtonIntIncMax() {
  if (CharacterStatGameInstance::GetRemainAp() == 0) {
    return;
  }
  NoticeUiSystem::data_ = 4;
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kApInc;
  NoticeUiSystem::Open();
}

void CharacterStatUiSystem::EventButtonLukInc() {
  auto remain = CharacterStatGameInstance::GetRemainAp();
  if (remain == 0) {
    return;
  }
  CharacterStatGameInstance::SetLukAp(CharacterStatGameInstance::GetLukAp() + 1);
  CharacterStatGameInstance::SetRemainAp(remain - 1);
}

void CharacterStatUiSystem::EventButtonLukIncMax() {
  if (CharacterStatGameInstance::GetRemainAp() == 0) {
    return;
  }
  NoticeUiSystem::data_ = 5;
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kApInc;
  NoticeUiSystem::Open();
}

bool CharacterStatUiSystem::EventUI(SDL_Event* event) {
  return DispatchButtonClick(GetComponent(), true);
}

bool CharacterStatUiSystem::Event(SDL_Event* event) {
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

void CharacterStatUiSystem::EventTop() {
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
  }
}

void CharacterStatUiSystem::EventDragStart(SDL_Event* event) {
  auto wh = LoadWh();
  SDL_FRect pos_rect = {pos_.x, pos_.y, wh.x, kDragHeight};
  SDL_FPoint mouse_pos = {event->button.x, event->button.y};
  if (SDL_PointInRectFloat(&mouse_pos, &pos_rect)) {
    drag_ = {pos_.x - event->button.x, pos_.y - event->button.y};
  }
  return;
}

void CharacterStatUiSystem::EventDragEnd() {
  drag_ = std::nullopt;
  return;
}

void CharacterStatUiSystem::EventDragMove(SDL_Event* event) {
  if (drag_.has_value()) {
    pos_ = {event->motion.x + drag_->x, event->motion.y + drag_->y};
    auto& camera = CameraGameInstance::camera_;
    auto wh = LoadWh();
    // 贴边吸附（maplegd WindowPlacement 的屏幕边吸附），再夹进屏幕。
    pos_.x = SnapToEdge(pos_.x, camera.w - wh.x);
    pos_.y = SnapToEdge(pos_.y, camera.h - wh.y);
    pos_.x = std::clamp(pos_.x, (float)0, camera.w - wh.x);
    pos_.y = std::clamp(pos_.y, (float)0, camera.h - wh.y);
    WindowPositionMemory::Save(&Render, pos_);
  }
  return;
}

bool CharacterStatUiSystem::CursorIn() {
  auto wh = LoadWh();
  SDL_FRect pos_rect{pos_.x, pos_.y, wh.x, wh.y};
  if (SDL_PointInRectFloat(&Window::mouse_pos_, &pos_rect)) {
    return true;
  }
  if (detail_) {
    pos_rect.x = pos_.x + kDetailX;
    pos_rect.y = pos_.y + kDetailY;
    pos_rect.w = kDetailW;
    pos_rect.h = kDetailH;
    if (SDL_PointInRectFloat(&Window::mouse_pos_, &pos_rect)) {
      return true;
    }
  }
  return false;
}

}  // namespace sdlms
