#include "src/client/system/ui/option_ui_system.h"

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/keyboard_game_instance.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/chat_log_ui_system.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system/ui/statusbar_ui_system.h"
#include "src/client/system/ui/statusbar_menu_ui_system.h"
#include "src/client/system/ui/window_position_memory.h"
#include "src/client/system_instance/game_save_system_instance.h"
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
#include <flat_map>
#include <format>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace sdlms {

namespace {

// 面板尺寸（Options.img/backgrnd 的 canvas 大小）
constexpr float kPanelW = 375.0f;
constexpr float kPanelH = 495.0f;
// tab 个数
constexpr uint8_t kTabCount = 5;
// 下拉列表每项高度
constexpr float kComboRowH = 16.0f;
// 声音滑块的取值范围：maplegd/095 是 0..19（master 默认 19，其余通道默认 15）
constexpr int32_t kVolumeMax = 19;
// 顶部拖动区（maplegd DRAG_HEIGHT）
constexpr float kDragHeight = 50.0f;
// 文字提示框（maplegd UiToolTip：300 宽、每行 16px、上下留 10px）
constexpr float kToolTipWidth = 300.0f;
constexpr float kToolTipLineH = 16.0f;
constexpr float kToolTipPad = 10.0f;
// 焦点键
constexpr char16_t kButtonOk[] = u"button:OK";
constexpr char16_t kButtonCancel[] = u"button:Cancel";
constexpr char16_t kButtonClose[] = u"button:Close";

// maplegd ScreenResolution.RESOLUTIONS 的 10 个分辨率，外加一个 1600x900
// （原版没有这一档）。下标会存进存档，所以新增档位只能追加在末尾。
struct Resolution {
  int32_t w;
  int32_t h;
};
constexpr std::array<Resolution, 11> kResolutions = {{
    {800, 600},   {1024, 768},  {1280, 720},  {1366, 768},  {1920, 1080},
    {1920, 1200}, {2560, 1440}, {2560, 1600}, {2732, 1536}, {3840, 2160},
    // 1600x900 只能追加在末尾：存档里的 resolution 是这个数组的下标，插到
    // 中间会让旧存档的 1920x1080 等档位错位。下拉列表里再按尺寸排回去
    // （见 ResolutionRows）。
    {1600, 900},
}};

// 最小分辨率 1366x768（下标 3）：比它小的档位（800x600 / 1024x768 / 1280x720）
// 不再出现在分辨率下拉框里，旧存档存到小档位时也按 1366x768 处理。
constexpr int32_t kMinResolutionIndex = 3;
constexpr int32_t kMaxResolutionIndex =
    static_cast<int32_t>(kResolutions.size()) - 1;

bool IsVolumeName(const std::u16string& name) {
  return name == u"volMV" || name == u"volBG" || name == u"volSE" ||
         name == u"volMSE" || name == u"volSSE";
}

int32_t LoadInt(wz::Node* node, const char16_t* name, int32_t fallback) {
  auto* child = node == nullptr ? nullptr : node->get_child(name);
  if (child == nullptr || child->type != wz::Type::Int) {
    return fallback;
  }
  return static_cast<wz::Property<int32_t>*>(child)->get();
}

int32_t LoadUShort(wz::Node* node, const char16_t* name, int32_t fallback) {
  auto* child = node == nullptr ? nullptr : node->get_child(name);
  if (child == nullptr || child->type != wz::Type::UnsignedShort) {
    return fallback;
  }
  return static_cast<int32_t>(
      static_cast<wz::Property<uint16_t>*>(child)->get());
}

bool LoadBox(wz::Node* node, SDL_FRect* out) {
  if (node == nullptr) {
    return false;
  }
  auto* lt = node->get_child(u"lt");
  auto* rb = node->get_child(u"rb");
  if (lt != nullptr && rb != nullptr && lt->type == wz::Type::Vector2D &&
      rb->type == wz::Type::Vector2D) {
    auto l = static_cast<wz::Property<wz::WzVec2D>*>(lt)->get();
    auto r = static_cast<wz::Property<wz::WzVec2D>*>(rb)->get();
    *out = SDL_FRect{static_cast<float>(l.x), static_cast<float>(l.y),
                     static_cast<float>(r.x - l.x),
                     static_cast<float>(r.y - l.y)};
    return true;
  }
  auto* pos = node->get_child(u"pos");
  auto* width = node->get_child(u"width");
  auto* height = node->get_child(u"height");
  if (pos != nullptr && width != nullptr && height != nullptr) {
    auto p = static_cast<wz::Property<wz::WzVec2D>*>(pos)->get();
    *out = SDL_FRect{static_cast<float>(p.x), static_cast<float>(p.y),
                     static_cast<float>(
                         static_cast<wz::Property<int32_t>*>(width)->get()),
                     static_cast<float>(
                         static_cast<wz::Property<int32_t>*>(height)->get())};
    return true;
  }
  return false;
}

std::u16string ToU16(const std::string& text) {
  return std::u16string(text.begin(), text.end());
}

std::u16string ToU16(int32_t value) {
  return ToU16(std::to_string(value));
}

// wz 的 ToolTip 用字面 "\n" 表示换行（maplegd 的 tooltip 也读这个）。
std::u16string UnescapeNewlines(std::u16string text) {
  std::u16string out;
  out.reserve(text.size());
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == u'\\' && i + 1 < text.size() && text[i + 1] == u'n') {
      out.push_back(u'\n');
      ++i;
    } else {
      out.push_back(text[i]);
    }
  }
  return out;
}

// 单行文字裁到 clip_area：Combo 的选中项/下拉行 12px 时会超出 221 宽的列表框，
// 用 SDL 的裁剪矩形截掉，和 maplegd 的 clip_contents 一致。竖直方向由调用方
// 传整行/整个框的裁剪区（文字居中后行框会伸到行外，不能拿文字 y 当裁剪顶）。
void DrawClippedLine(const std::u16string& text, float x, float y,
                     const SDL_FRect& clip_area) {
  if (text.empty() || clip_area.w <= 0.0f || clip_area.h <= 0.0f) {
    return;
  }
  SDL_Rect clip{static_cast<int>(std::floor(clip_area.x)),
                static_cast<int>(std::floor(clip_area.y)),
                static_cast<int>(std::ceil(clip_area.w)),
                static_cast<int>(std::ceil(clip_area.h))};
  SDL_SetRenderClipRect(Window::renderer_, &clip);
  Freetype::DrawLine(text, x, y);
  SDL_SetRenderClipRect(Window::renderer_, nullptr);
}

// 当前字号（调用前先 LoadSize）的文字在 rect 里垂直居中后，DrawLine 要传的
// 行框顶部 y。DrawLine 的基线在 y + LoadLh()，光用行高居中会偏低（行框里
// 下方的 descender 留白比 SimSun 字面的留白多），所以改成用 ascender /
// descender 的字面框去对 rect 中心。
float CenteredLineTop(const SDL_FRect& rect) {
  const float line_h = Freetype::LoadLh();
  const float ascent = Freetype::LoadAscent();
  const float descent = Freetype::LoadDescent();
  const float baseline = rect.y + (rect.h + ascent - descent) / 2.0f;
  // 取整，避免文字落在半像素上发虚。
  return std::round(baseline - line_h);
}

}  // namespace

// ---------------------------------------------------------------------------
// 页签 / key / 值
// ---------------------------------------------------------------------------

std::u16string OptionUiSystem::LoadTabName(uint8_t tab) {
  switch (static_cast<TabEnum>(tab)) {
    case TabEnum::kGraphic:
      return u"graphic";
    case TabEnum::kSound:
      return u"sound";
    case TabEnum::kGame:
      return u"game";
    case TabEnum::kSocial:
      return u"social";
    case TabEnum::kController:
      return u"controller";
  }
  return u"graphic";
}

wz::Node* OptionUiSystem::LoadTabNode(uint8_t tab) {
  if (WzResource::ui_ == nullptr) {
    return nullptr;
  }
  return WzResource::ui_->find(u"Options.img/" + LoadTabName(tab));
}

std::u16string OptionUiSystem::MakeKey(uint8_t tab,
                                       const std::u16string& name) {
  return LoadTabName(tab) + u"/" + name;
}

std::u16string OptionUiSystem::ElementKey(const Element& element) {
  return element.kind_name + u":" + element.name;
}

std::flat_map<std::u16string, int32_t>& OptionUiSystem::Values() {
  static std::flat_map<std::u16string, int32_t> values;
  return values;
}

std::flat_map<std::u16string, int32_t>& OptionUiSystem::AppliedValues() {
  static std::flat_map<std::u16string, int32_t> values;
  return values;
}

std::flat_map<std::u16string, int32_t>& OptionUiSystem::SnapshotValues() {
  static std::flat_map<std::u16string, int32_t> values;
  return values;
}

std::flat_map<std::u16string, int32_t>& OptionUiSystem::SnapshotApplied() {
  static std::flat_map<std::u16string, int32_t> values;
  return values;
}

int32_t OptionUiSystem::Value(uint8_t tab, const std::u16string& name) {
  auto& values = Values();
  auto it = values.find(MakeKey(tab, name));
  if (it != values.end()) {
    return it->second;
  }
  return DefaultValue(tab, name);
}

void OptionUiSystem::SetValue(uint8_t tab, const std::u16string& name,
                              int32_t val) {
  Values()[MakeKey(tab, name)] = ClampValue(tab, name, val);
}

int32_t OptionUiSystem::AppliedValue(uint8_t tab, const std::u16string& name) {
  auto& values = AppliedValues();
  auto it = values.find(MakeKey(tab, name));
  if (it != values.end()) {
    return it->second;
  }
  // 和 maplegd GameOptions.get_value 一样：没有存过的项读默认值。
  return DefaultValue(tab, name);
}

void OptionUiSystem::EditValue(uint8_t tab, const std::u16string& name,
                               int32_t value) {
  const auto key = MakeKey(tab, name);
  const int32_t clamped = ClampValue(tab, name, value);
  Values()[key] = clamped;
  if (IsLiveKey(key)) {
    AppliedValues()[key] = clamped;
    Apply();
  }
}

bool OptionUiSystem::IsSocialKey(const std::u16string& key) {
  return key.starts_with(u"social/");
}

bool OptionUiSystem::IsLiveKey(const std::u16string& key) {
  if (key == u"game/language") {
    return false;  // maplegd: language is the one game-tab control not live
  }
  return key.starts_with(u"sound/") || key.starts_with(u"game/");
}

std::u16string OptionUiSystem::CharacterName() {
  return CharacterGameInstance::self_.name;
}

std::u16string OptionUiSystem::SaveKey(const std::u16string& key) {
  if (!IsSocialKey(key)) {
    return key;
  }
  auto name = CharacterName();
  if (name.empty()) {
    return key;
  }
  return u"char/" + name + u"/" + key;
}

int32_t OptionUiSystem::DefaultValue(uint8_t tab,
                                     const std::u16string& name) {
  (void)tab;
  if (IsVolumeName(name)) {
    return name == u"volMV" ? 19 : 15;
  }
  if (name == u"alphaMine") {
    return 80;
  }
  if (name == u"alphaOther") {
    return 100;
  }
  if (name == u"damageSkin" || name == u"backGround" ||
      name == u"effectTexture") {
    return 3;
  }
  if (name == u"chatFontsize") {
    return 0;
  }
  if (name == u"flashHP" || name == u"flashMP") {
    return 10;
  }
  if (name == u"StickSensitivity") {
    return 50;
  }
  if (name == u"memorySize") {
    return 16;
  }
  if (name == u"burstCount") {
    return 5;
  }
  if (name == u"resolution") {
    return kMinResolutionIndex;  // 1366x768（最小分辨率）
  }
  if (name == u"monster") {
    return 3;  // Show Name and HP
  }
  if (name == u"filetype") {
    return 1;  // JPEG
  }
  // 「启用 Alt+Enter 全屏」：全屏模式已移除，这一项固定为未选中的禁用态。
  if (name == u"maxResolutionShortcutNotUsed") {
    return 0;
  }
  // maplegd 默认开着的开关
  if (name == u"vsync" ||
      name == u"petBack" || name == u"auto" || name == u"muteUnfocused" ||
      name == u"inviteGuild" || name == u"whisper" || name == u"inviteTalk" ||
      name == u"talkFriend" || name == u"inviteParty" || name == u"trade" ||
      name == u"inviteFriend" || name == u"friendLoginAlarm") {
    return 1;
  }
  return 0;
}

int32_t OptionUiSystem::ClampValue(uint8_t tab, const std::u16string& name,
                                   int32_t val) {
  (void)tab;
  auto clamp_to = [val](int32_t lo, int32_t hi) {
    return std::clamp(val, lo, hi);
  };
  if (IsVolumeName(name)) {
    return clamp_to(0, kVolumeMax);
  }
  if (name == u"alphaMine") {
    return clamp_to(0, 80);
  }
  if (name == u"alphaOther") {
    return clamp_to(0, 100);
  }
  if (name == u"damageSkin" || name == u"backGround" ||
      name == u"effectTexture") {
    return clamp_to(0, 3);
  }
  if (name == u"chatFontsize") {
    return clamp_to(0, 3);
  }
  if (name == u"flashHP" || name == u"flashMP") {
    return clamp_to(0, 19);
  }
  if (name == u"StickSensitivity") {
    return clamp_to(0, 99);
  }
  if (name == u"burstCount") {
    return clamp_to(2, 10);
  }
  if (name == u"memorySize") {
    return clamp_to(2, 64);
  }
  if (name == u"resolution") {
    return clamp_to(kMinResolutionIndex, kMaxResolutionIndex);
  }
  if (name == u"fullscreen") {
    return 0;  // 全屏选项已移除：客户端只做窗口化
  }
  if (name == u"maxResolutionShortcutNotUsed") {
    return 0;  // 「启用 Alt+Enter 全屏」固定未选中（配合禁用态）
  }
  if (name == u"monster") {
    return clamp_to(0, 3);
  }
  if (name == u"filetype") {
    return clamp_to(1, 2);
  }
  if (name == u"uiResolution" || name == u"loc" || name == u"DPadSlots") {
    return clamp_to(0, 2);
  }
  if (name == u"damage") {
    return clamp_to(0, 5);
  }
  if (name == u"language") {
    return 0;
  }
  // 开关（check）
  return clamp_to(0, 1);
}

int32_t OptionUiSystem::SliderMax(const Element& element, uint8_t tab) {
  (void)tab;
  const auto& name = element.name;
  if (IsVolumeName(name)) {
    return kVolumeMax;
  }
  if (name == u"alphaMine") {
    return 80;
  }
  if (name == u"alphaOther") {
    return 100;
  }
  if (name == u"damageSkin" || name == u"backGround" ||
      name == u"effectTexture") {
    return 3;
  }
  if (name == u"chatFontsize") {
    return 3;
  }
  if (name == u"flashHP" || name == u"flashMP") {
    return 19;
  }
  if (name == u"StickSensitivity") {
    return 99;
  }
  if (element.range > 0) {
    return element.range - 1;
  }
  return 100;
}

// ---------------------------------------------------------------------------
// 解析 wz
// ---------------------------------------------------------------------------

std::u16string OptionUiSystem::LoadText(const std::u16string& sid) {
  if (sid.empty() || WzResource::string_ == nullptr) {
    return u"";
  }
  auto* node = WzResource::LoadStringNode(u"StringTable.img/" + sid);
  if (node == nullptr || node->type != wz::Type::String) {
    return u"";
  }
  return static_cast<wz::Property<std::u16string>*>(node)->get();
}

std::vector<OptionUiSystem::Element> OptionUiSystem::LoadElements(uint8_t tab) {
  std::vector<Element> elements;
  auto* node = LoadTabNode(tab);
  if (node == nullptr || node->get_children() == nullptr) {
    return elements;
  }
  for (const auto& [key, list] : *node->get_children()) {
    if (list.empty() || list[0] == nullptr) {
      continue;
    }
    auto colon = key.find(u':');
    if (colon == std::u16string::npos) {
      continue;
    }
    Element element;
    element.kind_name = key.substr(0, colon);
    element.name = key.substr(colon + 1);
    element.node = list[0];
    if (element.kind_name == u"layer") {
      continue;  // 背景图单独画
    }
    if (element.kind_name == u"staticText") {
      element.kind = Kind::kStaticText;
      if (auto* sid = element.node->get_child(u"SID")) {
        element.text =
            LoadText(static_cast<wz::Property<std::u16string>*>(sid)->get());
      } else if (auto* text = element.node->get_child(u"text")) {
        element.text =
            static_cast<wz::Property<std::u16string>*>(text)->get();
      }
      element.f_type = LoadInt(element.node, u"fType", 283);
      element.align_h = LoadInt(element.node, u"alignHorizontal", 0);
      element.align_v = LoadInt(element.node, u"alignVertical", 0);
      element.line_margin = LoadInt(element.node, u"lineMargin", 0);
      element.wrap = LoadUShort(element.node, u"wrap", 1) != 0;
      element.drop_shadow = LoadUShort(element.node, u"dropShadow", 0) != 0;
      if (!LoadBox(element.node, &element.box)) {
        continue;
      }
      element.rect = element.box;
    } else if (element.kind_name == u"check") {
      element.kind = Kind::kCheck;
      if (!LoadBox(element.node, &element.box)) {
        continue;
      }
      const int32_t h_align = LoadInt(element.node, u"horizontalAlignment", 0);
      float x = element.box.x;
      float y = element.box.y;
      if (h_align == 1) {
        // maplegd: 居中的 check 用 (rb - lt - 12) / 2，再 + CHECK_OFFSET。
        x += std::floor((element.box.w - 12.0f) / 2.0f);
        y += std::floor((element.box.h - 12.0f) / 2.0f);
      }
      element.rect = SDL_FRect{x + 2.0f, y + 1.0f, 12.0f, 12.0f};
      if (auto* tip = element.node->get_child(u"ToolTip")) {
        element.tooltip =
            static_cast<wz::Property<std::u16string>*>(tip)->get();
      }
      // maplegd DISABLED：英文语言下不能开 itemNameEnglish；公会功能未做。
      // maxResolutionShortcutNotUsed（"启用 Alt+Enter 全屏"）：全屏模式已移除，
      // 这一行保留但勾选框禁用（灰掉，点不动）。
      element.disabled =
          element.name == u"itemNameEnglish" || element.name == u"inviteGuild" ||
          element.name == u"maxResolutionShortcutNotUsed";
    } else if (element.kind_name == u"slider") {
      element.kind = Kind::kSlider;
      auto* lt = element.node->get_child(u"lt");
      if (lt == nullptr || lt->type != wz::Type::Vector2D) {
        continue;
      }
      auto l = static_cast<wz::Property<wz::WzVec2D>*>(lt)->get();
      element.width = LoadInt(element.node, u"width", 0);
      element.range = LoadInt(element.node, u"range", 0);
      element.rect = SDL_FRect{static_cast<float>(l.x), static_cast<float>(l.y),
                               static_cast<float>(element.width),
                               kComboRowH};
    } else if (element.kind_name == u"combo") {
      element.kind = Kind::kCombo;
      if (!LoadBox(element.node, &element.box)) {
        continue;
      }
      element.rect = element.box;
      element.text_left = LoadInt(element.node, u"textLeft", 8);
      element.text_top = LoadInt(element.node, u"textTop", 2);
      element.box_w = LoadInt(element.node, u"boxWidth", 221);
      element.box_dx = LoadInt(element.node, u"boxPosX", 1);
      element.box_dy = LoadInt(element.node, u"boxPosY", -1);
      auto* contents = element.node->get_child(u"contents");
      if (contents != nullptr && contents->get_children() != nullptr) {
        for (const auto& [group_key, group] : *contents->get_children()) {
          (void)group_key;
          if (group.empty() || group[0] == nullptr) {
            continue;
          }
          for (const auto& [index, entry] : *group[0]->get_children()) {
            (void)index;
            if (entry.empty() || entry[0] == nullptr) {
              continue;
            }
            auto* string = entry[0]->get_child(u"string");
            if (string == nullptr) {
              continue;
            }
            element.selects.push_back(
                static_cast<wz::Property<std::u16string>*>(string)->get());
          }
        }
      }
    } else if (element.kind_name == u"edit") {
      element.kind = Kind::kEdit;
      if (!LoadBox(element.node, &element.box)) {
        continue;
      }
      element.rect = element.box;
      element.max_len = LoadInt(element.node, u"maxlen", 2);
      element.number = LoadInt(element.node, u"number", 1) != 0;
      // WZ 里连续截图的 checkbox 和 burst 数字都叫 inarow，存档键会冲突；
      // burst 数字单独叫 burstCount（kind 还是 edit）。
      if (element.name == u"inarow") {
        element.name = u"burstCount";
      }
    } else if (element.kind_name == u"button") {
      element.kind = Kind::kButton;
      auto* normal = element.node->get_child(u"normal");
      auto* canvas = normal == nullptr ? nullptr : normal->get_child(u"0");
      if (canvas == nullptr) {
        continue;
      }
      auto* origin = canvas->get_child(u"origin");
      if (origin == nullptr || origin->type != wz::Type::Vector2D) {
        continue;
      }
      auto o = static_cast<wz::Property<wz::WzVec2D>*>(origin)->get();
      auto* texture = WzResource::LoadTexture(canvas);
      if (texture == nullptr) {
        continue;
      }
      element.rect = SDL_FRect{-static_cast<float>(o.x),
                               -static_cast<float>(o.y),
                               static_cast<float>(texture->w),
                               static_cast<float>(texture->h)};
      if (auto* tip = element.node->get_child(u"ToolTip")) {
        element.tooltip =
            static_cast<wz::Property<std::u16string>*>(tip)->get();
      }
    } else {
      continue;
    }
    elements.push_back(std::move(element));
  }
  return elements;
}

// ---------------------------------------------------------------------------
// 读档 / 存档 / 应用
// ---------------------------------------------------------------------------

namespace {

// 旧存档（没有 graphic/fullscreen 这个 key）里滑块存的是 0..100，这里换算成
// maplegd 的原始值；新存档只做 clamp。
int32_t MigrateLegacy(uint8_t tab, const std::u16string& name, int32_t value) {
  (void)tab;
  auto scale = [value](int32_t max_value) {
    if (max_value <= 0) {
      return 0;
    }
    return (value * max_value + 50) / 100;
  };
  if (IsVolumeName(name)) {
    return value > kVolumeMax ? scale(kVolumeMax) : value;
  }
  if (name == u"alphaMine") {
    return value > 80 ? scale(80) : value;
  }
  if (name == u"alphaOther") {
    return std::clamp(value, 0, 100);
  }
  if (name == u"damageSkin" || name == u"chatFontsize" ||
      name == u"backGround" || name == u"effectTexture") {
    return value > 3 ? scale(3) : value;
  }
  if (name == u"flashHP" || name == u"flashMP") {
    return value > 19 ? scale(19) : value;
  }
  if (name == u"StickSensitivity") {
    return std::min(value, 99);
  }
  if (name == u"filetype") {
    return value + 1;  // 旧版存的是下拉下标（0=JPEG），maplegd 存 1=JPEG
  }
  if (name == u"monster") {
    return value == 0 ? 3 : value;  // 旧版默认 No Labels，maplegd 默认 3
  }
  if (name == u"vsync" || name == u"petBack") {
    return 1;  // 旧版默认 0，maplegd 默认 1
  }
  if (name == u"resolution") {
    // 旧版只有两项：0=1366x768、1=1920x1080；更旧的 10 档下标里的小档位
    // 现在统一抬到最小分辨率 1366x768。
    if (value == 0) {
      return 3;
    }
    if (value == 1) {
      return 4;
    }
    return std::clamp(value, kMinResolutionIndex, kMaxResolutionIndex);
  }
  return value;
}

}  // namespace

void OptionUiSystem::Load(bool apply) {
  auto& saved = GameSaveSystemInstance::save_.options;
  auto& values = Values();
  values.clear();
  const bool legacy = !saved.contains(u"graphic/fullscreen");
  const auto character = CharacterName();

  for (uint8_t tab = 0; tab < kTabCount; ++tab) {
    for (const auto& element : LoadElements(tab)) {
      const auto key = MakeKey(tab, element.name);
      int32_t value = DefaultValue(tab, element.name);
      // 社交项按角色分开存；没有角色（选角页）时不读旧的无前缀 key，
      // 让新角色从 maplegd 的默认值开始。
      if (!(IsSocialKey(key) && character.empty())) {
        auto it = saved.find(SaveKey(key));
        if (it != saved.end()) {
          value = it->second;
          if (legacy) {
            value = MigrateLegacy(tab, element.name, value);
          }
        }
      }
      values[key] = ClampValue(tab, element.name, value);
    }
  }
  {
    // 全屏选项已移除：存档里的旧值忽略，始终保持窗口化（键还留着，避免
    // 旧存档被当作 "没有 graphic/fullscreen" 的旧版数据去走迁移）。
    values[u"graphic/fullscreen"] = 0;
  }

  loaded_ = true;
  loaded_character_ = character;
  if (apply) {
    AppliedValues() = values;
    Apply();
  }
}

void OptionUiSystem::Save() {
  auto& saved = GameSaveSystemInstance::save_.options;
  auto& values = Values();
  const auto character = CharacterName();
  for (uint8_t tab = 0; tab < kTabCount; ++tab) {
    for (const auto& element : LoadElements(tab)) {
      const auto key = MakeKey(tab, element.name);
      auto it = values.find(key);
      if (it != values.end()) {
        it->second = ClampValue(tab, element.name, it->second);
      }
    }
  }
  for (const auto& [key, value] : values) {
    if (IsSocialKey(key) && character.empty()) {
      continue;  // 没有角色时不落盘，避免把某个角色的开关写成全局的
    }
    saved[SaveKey(key)] = value;
  }
  AppliedValues() = values;
  Apply();
  // maplegd 的 OK 会立刻写 options.cfg；这里借存档系统落盘（退出时也会写）。
  // 写不进去要提示，不然玩家以为存上了。
  GameSaveSystemInstance::SaveGameAndNotify();
}

uint8_t OptionUiSystem::HpWarnPercent() {
  // maplegd 的 hp_warning 是 0..19，宠物逻辑按 5% * 档位 比较。
  const int32_t value = std::clamp(
      AppliedValue(static_cast<uint8_t>(TabEnum::kGame), u"flashHP"), 0, 19);
  return static_cast<uint8_t>(value * 5);
}

uint8_t OptionUiSystem::MpWarnPercent() {
  const int32_t value = std::clamp(
      AppliedValue(static_cast<uint8_t>(TabEnum::kGame), u"flashMP"), 0, 19);
  return static_cast<uint8_t>(value * 5);
}

uint8_t OptionUiSystem::EnemyInfo() {
  return static_cast<uint8_t>(std::clamp(
      AppliedValue(static_cast<uint8_t>(TabEnum::kGame), u"monster"), 0, 3));
}

uint8_t OptionUiSystem::ChatFontSize() {
  // maplegd 只存 0..3 四档；像素值由这边定，默认档保持原来的 12px。
  static constexpr std::array<uint8_t, 4> kSizes = {12, 13, 14, 16};
  const int32_t level = std::clamp(
      AppliedValue(static_cast<uint8_t>(TabEnum::kSocial), u"chatFontsize"), 0,
      3);
  return kSizes[static_cast<size_t>(level)];
}

uint8_t OptionUiSystem::SkillAlphaPercent(bool mine) {
  const auto graphic = static_cast<uint8_t>(TabEnum::kGraphic);
  int32_t percent =
      AppliedValue(graphic, mine ? u"alphaMine" : u"alphaOther");
  if (mine) {
    percent += 20;  // maplegd MINE_ALPHA_BASE
  }
  return static_cast<uint8_t>(std::clamp(percent, 0, 100));
}

void OptionUiSystem::SetResolutionLocked(bool locked) {
  resolution_locked_ = locked;
}

bool OptionUiSystem::IsResolutionLocked() {
  return resolution_locked_;
}

bool OptionUiSystem::SocialEnabled(const std::u16string& name) {
  return AppliedValue(static_cast<uint8_t>(TabEnum::kSocial), name) != 0;
}

void OptionUiSystem::Apply() {
  const auto graphic = static_cast<uint8_t>(TabEnum::kGraphic);
  const auto sound = static_cast<uint8_t>(TabEnum::kSound);

  // 分辨率 + V-Sync（maplegd apply_display）：全屏选项已移除，固定窗口化。
  const int32_t resolution_index = std::clamp(
      AppliedValue(graphic, u"resolution"), kMinResolutionIndex,
      kMaxResolutionIndex);
  const auto& resolution = kResolutions[static_cast<size_t>(resolution_index)];
  Window::SetFullscreen(false);
  if (Window::logic_w_ != resolution.w || Window::logic_h_ != resolution.h) {
    Window::SetResolution(resolution.w, resolution.h);
    auto& camera = CameraGameInstance::camera_;
    CameraGameInstance::Load(camera.x, camera.y,
                             static_cast<float>(resolution.w),
                             static_cast<float>(resolution.h));
    // 状态栏的聊天输入框把屏幕坐标缓存在 chat_.r 里；不重算的话，已经
    // 输入的文字和光标会画在旧分辨率的坐标处（漂到游戏画面上）。
    StatusbarUiSystem::UpdateChatInputRect();
  }
  Window::SetVSync(AppliedValue(graphic, u"vsync") != 0);

  const auto volume = [sound](const std::u16string& name) {
    return std::clamp(AppliedValue(sound, name), 0, kVolumeMax);
  };
  AudioGameInstance::SetVolumes(
      volume(u"volMV"), volume(u"volBG"), volume(u"volSE"), volume(u"volMSE"),
      volume(u"volSSE"));
  AudioGameInstance::SetMutes(AppliedValue(sound, u"muteMV") != 0,
                              AppliedValue(sound, u"muteBG") != 0,
                              AppliedValue(sound, u"muteSE") != 0,
                              AppliedValue(sound, u"muteMSE") != 0,
                              AppliedValue(sound, u"muteSSE") != 0,
                              AppliedValue(sound, u"muteUnfocused") != 0);

  ChatLogUiSystem::chat_font_size_ = ChatFontSize();
}

void OptionUiSystem::RestoreSnapshot() {
  Values() = SnapshotValues();
  AppliedValues() = SnapshotApplied();
  Apply();
}

// ---------------------------------------------------------------------------
// 分辨率行
// ---------------------------------------------------------------------------

bool OptionUiSystem::FitsDisplay(int w, int h) {
  if (Window::win_ == nullptr) {
    return true;
  }
  const auto display = SDL_GetDisplayForWindow(Window::win_);
  SDL_Rect bounds{};
  if (display == 0 || !SDL_GetDisplayBounds(display, &bounds)) {
    return true;
  }
  return w <= bounds.w && h <= bounds.h;
}

std::vector<OptionUiSystem::ResRow> OptionUiSystem::ResolutionRows() {
  const auto graphic = static_cast<uint8_t>(TabEnum::kGraphic);
  const int32_t current_res = std::clamp(
      AppliedValue(graphic, u"resolution"), kMinResolutionIndex,
      kMaxResolutionIndex);
  std::vector<ResRow> rows;
  // 只列窗口化档位：全屏档位已移除；小于 1366x768 的档位也不提供。
  for (int i = kMinResolutionIndex;
       i < static_cast<int>(kResolutions.size()); ++i) {
    const bool is_current = i == current_res;
    if (is_current ||
        FitsDisplay(kResolutions[static_cast<size_t>(i)].w,
                    kResolutions[static_cast<size_t>(i)].h)) {
      rows.push_back(ResRow{.index = i});
    }
  }
  // 1600x900 在 kResolutions 里是追加在末尾的（存档下标不能变），下拉列表
  // 显示时按尺寸排到 1366x768 和 1920x1080 之间。
  std::ranges::sort(rows, [](const ResRow& a, const ResRow& b) {
    const auto& ra = kResolutions[static_cast<size_t>(a.index)];
    const auto& rb = kResolutions[static_cast<size_t>(b.index)];
    return ra.w != rb.w ? ra.w < rb.w : ra.h < rb.h;
  });
  return rows;
}

std::u16string OptionUiSystem::ResolutionLabel(int index) {
  const auto& resolution = kResolutions[static_cast<size_t>(
      std::clamp(index, 0, static_cast<int>(kResolutions.size()) - 1))];
  return ToU16(std::format("{:4d} x {:4d}", resolution.w, resolution.h));
}

std::u16string OptionUiSystem::SelectedResolutionText() {
  const auto rows = ResolutionRows();
  const auto graphic = static_cast<uint8_t>(TabEnum::kGraphic);
  const int32_t res = std::clamp(Value(graphic, u"resolution"),
                                 kMinResolutionIndex, kMaxResolutionIndex);
  for (const auto& row : rows) {
    if (row.index == res) {
      return ResolutionLabel(row.index);
    }
  }
  return ResolutionLabel(res);
}

// ---------------------------------------------------------------------------
// 渲染
// ---------------------------------------------------------------------------

void OptionUiSystem::RenderBackgrnd() {
  static auto backgrnd =
      WzResource::LoadTexture(WzResource::ui_->find(u"Options.img/backgrnd"));
  SDL_FRect pos_rect{std::round(pos_.x), std::round(pos_.y), kPanelW, kPanelH};
  if (backgrnd != nullptr) {
    pos_rect.w = static_cast<float>(backgrnd->w);
    pos_rect.h = static_cast<float>(backgrnd->h);
    Window::Render(backgrnd, nullptr, &pos_rect);
  }

  auto* node = LoadTabNode(active_tab_);
  if (node == nullptr) {
    return;
  }
  auto* layer = node->get_child(u"layer:backgrnd");
  if (layer == nullptr) {
    return;
  }
  auto* texture = WzResource::LoadTexture(layer);
  auto* origin_node = layer->get_child(u"origin");
  if (texture == nullptr || origin_node == nullptr) {
    return;
  }
  auto origin =
      static_cast<wz::Property<wz::WzVec2D>*>(origin_node)->get();
  SDL_FRect rect{pos_rect.x - static_cast<float>(origin.x),
                 pos_rect.y - static_cast<float>(origin.y),
                 static_cast<float>(texture->w),
                 static_cast<float>(texture->h)};
  Window::Render(texture, nullptr, &rect);
}

std::vector<std::u16string> OptionUiSystem::WrapParagraph(
    const std::u16string& paragraph, float width) {
  std::vector<std::u16string> lines;
  if (width <= 0.0f) {
    lines.push_back(paragraph);
    return lines;
  }
  std::u16string line;
  size_t last_space = std::u16string::npos;
  for (char16_t c : paragraph) {
    if (c == u' ') {
      last_space = line.size();
    }
    line.push_back(c);
    if (line.size() <= 1 || Freetype::LoadW(line) <= width) {
      continue;
    }
    if (last_space != std::u16string::npos && last_space > 0) {
      std::u16string rest = line.substr(last_space + 1);
      line.resize(last_space);
      lines.push_back(std::move(line));
      line = std::move(rest);
    } else {
      std::u16string rest(1, c);
      line.pop_back();
      if (!line.empty()) {
        lines.push_back(std::move(line));
      }
      line = std::move(rest);
    }
    last_space = line.find_last_of(u' ');
  }
  if (!line.empty() || lines.empty()) {
    lines.push_back(std::move(line));
  }
  return lines;
}

void OptionUiSystem::DrawTextBlock(const std::u16string& text,
                                   const SDL_FRect& rect, int32_t f_type,
                                   bool wrap, int32_t align_h, int32_t align_v,
                                   int32_t line_margin, bool glow) {
  if (text.empty()) {
    return;
  }
  // Options 窗口统一用 12 号字；fType 283 仍是说明文字的深蓝色。
  constexpr uint8_t size = 12;
  SDL_Color color{255, 255, 255, 255};
  if (f_type == 283) {
    color = SDL_Color{36, 71, 107, 255};  // #24476B
  }
  Freetype::LoadSize(size);
  const float line_h = Freetype::LoadLh();
  const float ascent = Freetype::LoadAscent();
  const float descent = Freetype::LoadDescent();
  const float pitch = line_h + static_cast<float>(line_margin);

  std::vector<std::u16string> lines;
  std::u16string paragraph;
  for (char16_t c : text) {
    if (c == u'\r') {
      continue;
    }
    if (c == u'\n') {
      auto part = wrap ? WrapParagraph(paragraph, rect.w)
                       : std::vector<std::u16string>{paragraph};
      lines.insert(lines.end(), std::make_move_iterator(part.begin()),
                   std::make_move_iterator(part.end()));
      paragraph.clear();
      continue;
    }
    paragraph.push_back(c);
  }
  auto part = wrap ? WrapParagraph(paragraph, rect.w)
                   : std::vector<std::u16string>{paragraph};
  lines.insert(lines.end(), std::make_move_iterator(part.begin()),
               std::make_move_iterator(part.end()));

  // 用字形实际占用的 ascender/descender 来算墨迹块，而不是整行行框：
  // SimSun 12px 的行框下方留白比上方多，按 line_h 居中会让文字整体偏下。
  // 单行时这与 DrawCombo/RenderComboList 用的 CenteredLineTop 完全一致；
  // 多行时同样按整体墨迹块居中，行间距仍是 pitch。
  const float block =
      lines.empty() ? 0.0f
                    : (static_cast<float>(lines.size() - 1) * pitch + ascent +
                       descent);
  float top = rect.y;
  if (align_v == 1) {
    top += (rect.h - block) / 2.0f;
  } else if (align_v == 2) {
    top += rect.h - block;
  }

  for (size_t i = 0; i < lines.size(); ++i) {
    const auto& line = lines[i];
    if (line.empty()) {
      continue;
    }
    const float width = Freetype::LoadW(line);
    float x = rect.x;
    if (align_h == 1) {
      x += rect.w - width;
    } else if (align_h == 2) {
      x += std::floor((rect.w - width) / 2.0f);
    }
    const float y =
        std::round(top + ascent - line_h + pitch * static_cast<float>(i));
    if (glow) {
      Freetype::LoadColor(0, 0, 51, 10);
      for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
          Freetype::DrawLine(line, x + static_cast<float>(dx),
                             y + static_cast<float>(dy));
        }
      }
    }
    Freetype::LoadColor(color.r, color.g, color.b, color.a);
    Freetype::DrawLine(line, x, y);
  }
  Freetype::LoadColor(255, 255, 255, 255);
}

void OptionUiSystem::DrawStaticText(const Element& element) {
  SDL_FRect rect = element.rect;
  rect.x += std::round(pos_.x);
  rect.y += std::round(pos_.y);
  DrawTextBlock(element.text, rect, element.f_type, true, element.align_h,
                element.align_v, element.line_margin,
                element.drop_shadow || element.f_type == 280);
}

void OptionUiSystem::DrawCheck(const Element& element) {
  const int frame = (Value(active_tab_, element.name) != 0 ? 1 : 0) +
                    (element.disabled ? 2 : 0);
  auto* texture = WzResource::LoadTexture(
      WzResource::ui_->find(u"Basic.img/CheckBox/0/" + ToU16(frame)));
  if (texture == nullptr) {
    return;
  }
  SDL_FRect rect{element.rect.x + std::round(pos_.x),
                 element.rect.y + std::round(pos_.y),
                 static_cast<float>(texture->w),
                 static_cast<float>(texture->h)};
  Window::Render(texture, nullptr, &rect);
}

void OptionUiSystem::DrawCombo(const Element& element, bool open) {
  (void)open;
  SDL_FRect rect = element.rect;
  rect.x += std::round(pos_.x);
  rect.y += std::round(pos_.y);

  const bool hover = SDL_PointInRectFloat(&Window::mouse_pos_, &rect);
  std::u16string state = u"normal";
  if (element.disabled) {
    state = u"disabled";
  } else if (hover) {
    state = (Window::mouse_state_ & SDL_BUTTON_LMASK) != 0 ? u"pressed"
                                                           : u"mouseOver";
  }
  auto load_piece = [&state](int piece) {
    return WzResource::LoadTexture(
        WzResource::ui_->find(u"Basic.img/ComboBox/" + state + u"/" +
                              ToU16(piece)));
  };
  SDL_Texture* left = load_piece(0);
  SDL_Texture* center = load_piece(1);
  SDL_Texture* right = load_piece(2);
  if (left == nullptr || center == nullptr || right == nullptr) {
    return;
  }
  SDL_FRect piece{rect.x, rect.y, static_cast<float>(left->w),
                  static_cast<float>(left->h)};
  Window::Render(left, nullptr, &piece);
  piece.x += static_cast<float>(left->w);
  piece.w = std::max(0.0f, rect.w - static_cast<float>(left->w + right->w));
  Window::RenderTiled(center, nullptr, 1.0f, &piece);
  piece.x += piece.w;
  piece.w = static_cast<float>(right->w);
  Window::Render(right, nullptr, &piece);

  std::u16string label;
  if (element.name == u"resolution") {
    label = SelectedResolutionText();
  } else {
    const int offset = element.name == u"filetype" ? 1 : 0;
    const int index = std::clamp(
        Value(active_tab_, element.name) - offset, 0,
        std::max(0, static_cast<int>(element.selects.size()) - 1));
    if (!element.selects.empty()) {
      label = element.selects[static_cast<size_t>(index)];
    }
  }
  if (!label.empty()) {
    Freetype::LoadSize(12);
    Freetype::LoadColor(0, 0, 0, 255);
    const float text_x =
        rect.x + static_cast<float>(element.text_left);
    SDL_FRect text_clip{
        text_x, rect.y,
        std::max(0.0f, rect.w - static_cast<float>(element.text_left) - 18.0f),
        rect.h};
    // 选中项垂直居中（不再用 WZ 的 textTop —— 12px SimSun 的行框比
    // 原版字体高，按 textTop 画会贴到框底）。
    DrawClippedLine(label, text_x, CenteredLineTop(rect), text_clip);
    Freetype::LoadColor(255, 255, 255, 255);
  }
}

void OptionUiSystem::DrawEdit(const Element& element) {
  std::u16string text;
  const bool focused = focus_key_ == ElementKey(element);
  if (focused && !edit_text_.empty()) {
    text = edit_text_;
  } else {
    text = ToU16(Value(active_tab_, element.name));
  }
  SDL_FRect rect{element.rect.x + std::round(pos_.x),
                 element.rect.y + std::round(pos_.y),
                 std::max(0.0f, element.rect.w), element.rect.h};
  Freetype::LoadSize(12);
  Freetype::LoadColor(0, 0, 0, 255);
  // 数字/文本按字形墨迹垂直居中在 edit 的 lt-rb 框内。
  Freetype::DrawLine(text, rect.x, CenteredLineTop(rect));
  Freetype::LoadColor(255, 255, 255, 255);
}

void OptionUiSystem::DrawElement(const Element& element, bool active) {
  (void)active;
  switch (element.kind) {
    case Kind::kCheck:
      DrawCheck(element);
      break;
    case Kind::kCombo:
      DrawCombo(element, open_combo_.has_value() &&
                             *open_combo_ == ElementKey(element));
      break;
    case Kind::kEdit:
      DrawEdit(element);
      break;
    default:
      break;
  }
}

void OptionUiSystem::RenderContent() {
  const auto elements = LoadElements(active_tab_);
  for (const auto& element : elements) {
    if (element.kind == Kind::kStaticText) {
      DrawStaticText(element);
    }
  }
  for (const auto& element : elements) {
    if (element.kind == Kind::kCheck || element.kind == Kind::kCombo ||
        element.kind == Kind::kEdit) {
      DrawElement(element, true);
    }
  }
}

void OptionUiSystem::RenderComboList() {
  if (!open_combo_.has_value()) {
    return;
  }
  const auto elements = LoadElements(active_tab_);
  const Element* open_element = nullptr;
  for (const auto& element : elements) {
    if (element.kind == Kind::kCombo &&
        *open_combo_ == ElementKey(element)) {
      open_element = &element;
      break;
    }
  }
  if (open_element == nullptr) {
    open_combo_.reset();
    return;
  }
  const auto& element = *open_element;
  SDL_FRect rect = element.rect;
  rect.x += std::round(pos_.x);
  rect.y += std::round(pos_.y);

  std::vector<std::u16string> labels;
  if (element.name == u"resolution") {
    for (const auto& row : ResolutionRows()) {
      labels.push_back(ResolutionLabel(row.index));
    }
  } else {
    labels = element.selects;
  }
  if (labels.empty()) {
    open_combo_.reset();
    return;
  }
  const int count = static_cast<int>(labels.size());
  const float list_x = rect.x + static_cast<float>(element.box_dx);
  const float list_y = rect.y + static_cast<float>(kComboRowH);
  const float list_w = static_cast<float>(element.box_w);
  const float list_h = static_cast<float>(count) * kComboRowH;

  SDL_SetRenderDrawBlendMode(Window::renderer_, SDL_BLENDMODE_BLEND);
  SDL_SetRenderDrawColor(Window::renderer_, 0x99, 0x99, 0x99, 255);
  SDL_FRect list{list_x, list_y, list_w, list_h + 1.0f};
  Window::FillRect(&list);
  SDL_SetRenderDrawColor(Window::renderer_, 0xEE, 0xEE, 0xEE, 255);
  SDL_FRect fill{list_x + 1.0f, list_y + 1.0f, list_w - 2.0f, list_h - 1.0f};
  Window::FillRect(&fill);

  Freetype::LoadSize(12);
  for (int i = 0; i < count; ++i) {
    SDL_FRect row{list_x + 1.0f, list_y + 1.0f + kComboRowH * static_cast<float>(i),
                  list_w - 2.0f, kComboRowH - 1.0f};
    const bool highlighted = i == combo_highlight_;
    if (highlighted) {
      SDL_SetRenderDrawColor(Window::renderer_, 0xA5, 0xA1, 0x98, 255);
      Window::FillRect(&row);
    }
    Freetype::LoadColor(highlighted ? 255 : 0, highlighted ? 255 : 0,
                        highlighted ? 255 : 0, 255);
    SDL_FRect row_clip{row.x + 6.0f, row.y, row.w - 8.0f, row.h};
    DrawClippedLine(labels[static_cast<size_t>(i)], row_clip.x,
                    CenteredLineTop(row), row_clip);
  }
  Freetype::LoadColor(255, 255, 255, 255);
}

void OptionUiSystem::RenderToolTip() {
  if (!tooltip_visible_ || tooltip_text_.empty() || IsNoticeOpen()) {
    return;
  }
  const auto lines = [] {
    std::vector<std::u16string> out;
    Freetype::LoadSize(12);
    for (const auto& paragraph : [] {
           std::vector<std::u16string> parts;
           std::u16string current;
           for (char16_t c : tooltip_text_) {
             if (c == u'\n') {
               parts.push_back(current);
               current.clear();
             } else {
               current.push_back(c);
             }
           }
           parts.push_back(current);
           return parts;
         }()) {
      auto wrapped = WrapParagraph(paragraph, kToolTipWidth - 10.0f);
      out.insert(out.end(), std::make_move_iterator(wrapped.begin()),
                 std::make_move_iterator(wrapped.end()));
    }
    return out;
  }();

  const float width = kToolTipWidth;
  const float height =
      kToolTipPad + kToolTipLineH * static_cast<float>(lines.size());
  const float x = tooltip_box_.x + tooltip_box_.w;
  const float y = tooltip_box_.y;

  auto piece = [](const char16_t* name) {
    return WzResource::LoadTexture(
        WzResource::ui_->find(u"UIToolTip.img/Skill/Frame/" + std::u16string{name}));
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
    const float mid_w = std::max(0.0f, width - corner_w * 2.0f);
    const float mid_h = std::max(0.0f, height - corner_h * 2.0f);
    auto draw = [x, y](SDL_Texture* texture, float dx, float dy, float dw,
                       float dh) {
      SDL_FRect dst{x + dx, y + dy, dw, dh};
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

  Freetype::LoadSize(12);
  Freetype::LoadColor(255, 255, 255, 255);
  for (size_t i = 0; i < lines.size(); ++i) {
    Freetype::DrawLine(lines[i], x + 10.0f,
                       y + 5.0f + kToolTipLineH * static_cast<float>(i));
  }
}

bool OptionUiSystem::Render() {
  RenderBackgrnd();
  RenderContent();
  RenderUI();
  RenderComboList();
  RenderToolTip();
  return true;
}

// ---------------------------------------------------------------------------
// 组件（按钮 / 页签 / 滑块）
// ---------------------------------------------------------------------------

UIComponents& OptionUiSystem::GetComponent() {
  components_.clear();
  const float px = std::round(pos_.x);
  const float py = std::round(pos_.y);
  const bool top =
      CursorGameInstance::cursor_ui_ == Render &&
      (CursorGameInstance::modal_overlay_ == nullptr ||
       CursorGameInstance::modal_overlay_ == &Render);

  const std::array<std::pair<const char16_t*, Button::Callback>, 3> buttons = {{
      {u"button:OK", EventButtonOk},
      {u"button:Cancel", EventButtonCancel},
      {u"button:Close", EventButtonClose},
  }};
  for (const auto& [name, callback] : buttons) {
    const auto path = u"Options.img/" + std::u16string{name};
    auto* node = WzResource::ui_->find(path);
    // sdlMS.wz 的覆盖节点可能只有部分状态（button:OK 只有 pressed/0），
    // 缺 normal 时回退到原始 Data/UI 的完整节点。
    if (node == nullptr || node->get_child(u"normal") == nullptr) {
      if (auto* fallback = WzResource::ui_->find_fallback(path);
          fallback != nullptr && fallback->get_child(u"normal") != nullptr) {
        node = fallback;
      }
    }
    if (node == nullptr) {
      continue;
    }
    auto* normal = node->get_child(u"normal");
    if (normal == nullptr || normal->get_child(u"0") == nullptr) {
      continue;
    }
    auto* canvas = normal->get_child(u"0");
    auto* origin_node = canvas->get_child(u"origin");
    auto* texture = WzResource::LoadTexture(canvas);
    if (origin_node == nullptr || texture == nullptr) {
      continue;
    }
    auto origin =
        static_cast<wz::Property<wz::WzVec2D>*>(origin_node)->get();
    Button button;
    button.node = node;
    button.rect = SDL_FRect{px - static_cast<float>(origin.x),
                            py - static_cast<float>(origin.y),
                            static_cast<float>(texture->w),
                            static_cast<float>(texture->h)};
    button.enable = true;
    button.focused = top;
    button.callback = callback;
    components_.push_back(button);
  }

  auto* tab_node = WzResource::ui_->find(u"Options.img/tab");
  if (tab_node != nullptr && tab_node->get_child(u"disabled") != nullptr) {
    std::vector<SDL_FRect> tab_rects;
    for (uint8_t i = 0; i < kTabCount; ++i) {
      auto* canvas =
          tab_node->get_child(u"disabled")->get_child(ToU16(i));
      if (canvas == nullptr) {
        continue;
      }
      auto* origin_node = canvas->get_child(u"origin");
      auto* texture = WzResource::LoadTexture(canvas);
      if (origin_node == nullptr || texture == nullptr) {
        continue;
      }
      auto origin =
          static_cast<wz::Property<wz::WzVec2D>*>(origin_node)->get();
      tab_rects.push_back(SDL_FRect{
          px - static_cast<float>(origin.x), py - static_cast<float>(origin.y),
          static_cast<float>(texture->w), static_cast<float>(texture->h)});
    }
    if (!tab_rects.empty()) {
      components_.push_back(
          Tab{tab_node, u"enabled", u"disabled", tab_rects, active_tab_});
    }
  }

  for (const auto& element : LoadElements(active_tab_)) {
    SDL_FRect rect = element.rect;
    rect.x += px;
    rect.y += py;
    if (element.kind == Kind::kSlider) {
      const int32_t max = SliderMax(element, active_tab_);
      const int32_t value = std::clamp(Value(active_tab_, element.name), 0, max);
      Slider slider(static_cast<uint32_t>(value), static_cast<uint32_t>(max),
                    element.width);
      slider.pos = {static_cast<int>(std::lround(rect.x)),
                    static_cast<int>(std::lround(rect.y))};
      components_.push_back(slider);
    } else if (element.kind == Kind::kButton) {
      const bool up = element.name.ends_with(u"Up");
      const bool memory = element.name.starts_with(u"memory");
      const std::u16string field = memory ? u"memorySize" : u"burstCount";
      const int32_t low = 2;
      const int32_t high = memory ? 64 : 10;
      const int32_t step = memory ? 2 : 1;
      const int32_t value = Value(active_tab_, field);
      Button button;
      button.node = element.node;
      button.rect = rect;
      button.enable = up ? value < high : value > low;
      button.focused = top;
      button.callback = [field, up, low, high, step]() {
        int32_t value_now = Value(active_tab_, field);
        value_now = up ? std::min(high, value_now + step)
                       : std::max(low, value_now - step);
        EditValue(active_tab_, field, value_now);
        AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
      };
      components_.push_back(button);
    }
  }

  return components_;
}

// ---------------------------------------------------------------------------
// 焦点 / 键盘
// ---------------------------------------------------------------------------

std::vector<std::u16string> OptionUiSystem::FocusOrder() {
  std::vector<std::u16string> order = {kButtonOk, kButtonCancel, kButtonClose};
  auto elements = LoadElements(active_tab_);
  std::vector<Element> stops;
  for (const auto& element : elements) {
    if (element.disabled) {
      continue;
    }
    if (element.kind == Kind::kCheck || element.kind == Kind::kCombo ||
        element.kind == Kind::kSlider || element.kind == Kind::kEdit ||
        element.kind == Kind::kButton) {
      stops.push_back(element);
    }
  }
  std::ranges::sort(stops, [](const Element& a, const Element& b) {
    if (a.rect.y != b.rect.y) {
      return a.rect.y < b.rect.y;
    }
    return a.rect.x < b.rect.x;
  });
  for (const auto& element : stops) {
    order.push_back(ElementKey(element));
  }
  return order;
}

void OptionUiSystem::SetFocus(const std::u16string& key) {
  focus_key_ = key;
  edit_text_.clear();
  if (key.starts_with(u"edit:")) {
    edit_text_ = ToU16(Value(active_tab_, key.substr(5)));
  }
}

void OptionUiSystem::CycleFocus(int step) {
  if (focus_key_.empty()) {
    return;  // maplegd：点过某个控件之后 Tab 才有效
  }
  auto order = FocusOrder();
  if (order.empty()) {
    return;
  }
  auto it = std::ranges::find(order, focus_key_);
  int at = it == order.end() ? (step > 0 ? 0 : static_cast<int>(order.size()) - 1)
                             : static_cast<int>(it - order.begin());
  at = (at + step + static_cast<int>(order.size())) %
       static_cast<int>(order.size());
  SetFocus(order[static_cast<size_t>(at)]);
}

bool OptionUiSystem::HandleFocusKey(SDL_Keycode key) {
  if (focus_key_.empty()) {
    return false;
  }
  // 按钮：Space 按下
  if (focus_key_ == kButtonOk || focus_key_ == kButtonCancel ||
      focus_key_ == kButtonClose || focus_key_.starts_with(u"button:")) {
    if (key != SDLK_SPACE) {
      return false;
    }
    if (focus_key_ == kButtonOk) {
      AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
      EventButtonOk();
    } else if (focus_key_ == kButtonCancel) {
      AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
      EventButtonCancel();
    } else if (focus_key_ == kButtonClose) {
      AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
      EventButtonClose();
    } else {
      const auto name = focus_key_.substr(7);  // "button:"
      const bool up = name.ends_with(u"Up");
      const bool memory = name.starts_with(u"memory");
      const std::u16string field = memory ? u"memorySize" : u"burstCount";
      const int32_t low = 2;
      const int32_t high = memory ? 64 : 10;
      const int32_t step = memory ? 2 : 1;
      int32_t value = Value(active_tab_, field);
      if ((up && value < high) || (!up && value > low)) {
        value = up ? std::min(high, value + step)
                   : std::max(low, value - step);
        EditValue(active_tab_, field, value);
        AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
      }
    }
    return true;
  }

  // edit：数字输入 / Backspace
  if (focus_key_.starts_with(u"edit:")) {
    const auto name = focus_key_.substr(5);
    auto digit = [key]() -> int {
      if (key >= SDLK_0 && key <= SDLK_9) {
        return static_cast<int>(key - SDLK_0);
      }
      if (key >= SDLK_KP_0 && key <= SDLK_KP_9) {
        return static_cast<int>(key - SDLK_KP_0);
      }
      return -1;
    }();
    if (digit >= 0) {
      if (static_cast<int>(edit_text_.size()) < 2) {
        edit_text_.push_back(static_cast<char16_t>(u'0' + digit));
      }
      if (!edit_text_.empty()) {
        int32_t value = 0;
        for (char16_t c : edit_text_) {
          if (c >= u'0' && c <= u'9') {
            value = value * 10 + static_cast<int32_t>(c - u'0');
          }
        }
        if (name == u"burstCount") {
          if (value >= 2 && value <= 10) {
            EditValue(active_tab_, name, value);
          }
        } else if (value >= 2 && value <= 64) {
          EditValue(active_tab_, name, value);
        }
      }
      return true;
    }
    if (key == SDLK_BACKSPACE) {
      if (!edit_text_.empty()) {
        edit_text_.pop_back();
      }
      return true;
    }
    return false;
  }

  auto elements = LoadElements(active_tab_);
  const Element* found = nullptr;
  for (const auto& element : elements) {
    if (ElementKey(element) == focus_key_) {
      found = &element;
      break;
    }
  }
  if (found == nullptr) {
    return false;
  }
  const auto& element = *found;

  if (element.kind == Kind::kSlider) {
    const int32_t max = SliderMax(element, active_tab_);
    int32_t value = Value(active_tab_, element.name);
    switch (key) {
      case SDLK_LEFT:
      case SDLK_PAGEUP:
        value -= 1;
        break;
      case SDLK_RIGHT:
      case SDLK_PAGEDOWN:
        value += 1;
        break;
      case SDLK_HOME:
        value = 0;
        break;
      case SDLK_END:
        value = max;
        break;
      default:
        return false;
    }
    EditValue(active_tab_, element.name, std::clamp(value, 0, max));
    return true;
  }

  if (element.kind == Kind::kCombo) {
    std::vector<std::u16string> labels;
    if (element.name == u"resolution") {
      for (const auto& row : ResolutionRows()) {
        labels.push_back(ResolutionLabel(row.index));
      }
    } else {
      labels = element.selects;
    }
    const int count = static_cast<int>(labels.size());
    if (count <= 0) {
      return false;
    }
    if (!open_combo_.has_value()) {
      if (key == SDLK_LEFT || key == SDLK_RIGHT || key == SDLK_DOWN) {
        open_combo_ = ElementKey(element);
        const int offset = element.name == u"filetype" ? 1 : 0;
        int index = 0;
        if (element.name == u"resolution") {
          const auto rows = ResolutionRows();
          const int res = Value(active_tab_, u"resolution");
          for (size_t i = 0; i < rows.size(); ++i) {
            if (rows[i].index == res) {
              index = static_cast<int>(i);
              break;
            }
          }
        } else {
          index = std::clamp(Value(active_tab_, element.name) - offset, 0,
                             count - 1);
        }
        combo_highlight_ = index;
        return true;
      }
      return false;
    }
    if (key == SDLK_UP || key == SDLK_DOWN) {
      combo_highlight_ =
          std::clamp(combo_highlight_ + (key == SDLK_UP ? -1 : 1), 0,
                     count - 1);
      return true;
    }
    if (key == SDLK_RETURN || key == SDLK_KP_ENTER) {
      SetComboIndex(element, combo_highlight_);
      open_combo_.reset();
      return true;
    }
    return false;
  }

  // check 不响应按键（maplegd）
  return false;
}

// ---------------------------------------------------------------------------
// 鼠标 / 控件交互
// ---------------------------------------------------------------------------

void OptionUiSystem::ToggleCheck(const Element& element) {
  if (element.disabled) {
    return;
  }
  EditValue(active_tab_, element.name,
            Value(active_tab_, element.name) != 0 ? 0 : 1);
  AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
}

void OptionUiSystem::SetComboIndex(const Element& element, int index) {
  if (element.name == u"resolution") {
    const auto rows = ResolutionRows();
    if (index < 0 || index >= static_cast<int>(rows.size())) {
      return;
    }
    EditValue(static_cast<uint8_t>(TabEnum::kGraphic), u"resolution",
              rows[static_cast<size_t>(index)].index);
  } else {
    const int offset = element.name == u"filetype" ? 1 : 0;
    EditValue(active_tab_, element.name, index + offset);
  }
  AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
}

void OptionUiSystem::ClickComboList(const Element& element, SDL_FPoint mouse) {
  SDL_FRect rect = element.rect;
  rect.x += std::round(pos_.x);
  rect.y += std::round(pos_.y);
  const float list_x = rect.x + static_cast<float>(element.box_dx);
  const float list_y = rect.y + static_cast<float>(kComboRowH);
  const int count = element.name == u"resolution"
                        ? static_cast<int>(ResolutionRows().size())
                        : static_cast<int>(element.selects.size());
  const float list_w = static_cast<float>(element.box_w);
  const float list_h = static_cast<float>(count) * kComboRowH + 1.0f;
  SDL_FRect list{list_x, list_y, list_w, list_h};
  if (!SDL_PointInRectFloat(&mouse, &list)) {
    return;
  }
  const int slot =
      static_cast<int>(std::floor((mouse.y - list_y - 1.0f) / kComboRowH));
  if (slot < 0 || slot >= count) {
    return;
  }
  combo_highlight_ = slot;
  SetComboIndex(element, slot);
}

void OptionUiSystem::UpdateComboHighlight(SDL_FPoint mouse) {
  if (!open_combo_.has_value()) {
    return;
  }
  for (const auto& element : LoadElements(active_tab_)) {
    if (element.kind != Kind::kCombo ||
        *open_combo_ != ElementKey(element)) {
      continue;
    }
    SDL_FRect rect = element.rect;
    rect.x += std::round(pos_.x);
    rect.y += std::round(pos_.y);
    const float list_x = rect.x + static_cast<float>(element.box_dx);
    const float list_y = rect.y + static_cast<float>(kComboRowH);
    const int count = element.name == u"resolution"
                          ? static_cast<int>(ResolutionRows().size())
                          : static_cast<int>(element.selects.size());
    SDL_FRect list{list_x, list_y, static_cast<float>(element.box_w),
                   static_cast<float>(count) * kComboRowH + 1.0f};
    if (!SDL_PointInRectFloat(&mouse, &list)) {
      return;
    }
    const int slot =
        static_cast<int>(std::floor((mouse.y - list_y - 1.0f) / kComboRowH));
    if (slot >= 0 && slot < count) {
      combo_highlight_ = slot;
    }
    return;
  }
}

void OptionUiSystem::ScrollSlider(const Element& element, int step) {
  const int32_t max = SliderMax(element, active_tab_);
  const int32_t value = Value(active_tab_, element.name);
  EditValue(active_tab_, element.name,
            std::clamp(value + step, 0, max));
}

void OptionUiSystem::EventSlider(SDL_Event* event) {
  const bool down = event->type == SDL_EVENT_MOUSE_BUTTON_DOWN;
  SDL_FPoint mouse{event->motion.x, event->motion.y};
  if (down) {
    mouse = SDL_FPoint{event->button.x, event->button.y};
    dragging_slider_ = false;
    dragging_slider_key_ = std::nullopt;
  }
  for (const auto& element : LoadElements(active_tab_)) {
    if (element.kind != Kind::kSlider) {
      continue;
    }
    if (!down &&
        (!dragging_slider_key_.has_value() ||
         *dragging_slider_key_ != ElementKey(element))) {
      continue;
    }
    SDL_FRect rect = element.rect;
    rect.x += std::round(pos_.x);
    rect.y += std::round(pos_.y);
    if (down && !SDL_PointInRectFloat(&mouse, &rect)) {
      continue;
    }
    if (down) {
      dragging_slider_ = true;
      dragging_slider_key_ = ElementKey(element);
      SetFocus(ElementKey(element));
      AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
    }
    const float track_x = rect.x + 2.0f;
    const float track_w = std::max(1.0f, rect.w - 7.0f);
    const float percent =
        std::clamp((mouse.x - track_x) / track_w, 0.0f, 1.0f);
    const int32_t max = SliderMax(element, active_tab_);
    EditValue(active_tab_, element.name,
              static_cast<int32_t>(std::lround(percent * max)));
    return;
  }
}

void OptionUiSystem::EventWheel(SDL_Event* event) {
  if (open_combo_.has_value()) {
    return;
  }
  for (const auto& element : LoadElements(active_tab_)) {
    if (element.kind != Kind::kSlider) {
      continue;
    }
    SDL_FRect rect = element.rect;
    rect.x += std::round(pos_.x);
    rect.y += std::round(pos_.y);
    if (!SDL_PointInRectFloat(&Window::mouse_pos_, &rect)) {
      continue;
    }
    ScrollSlider(element, event->wheel.y > 0 ? 1 : -1);
    return;
  }
}

void OptionUiSystem::UpdateToolTip() {
  tooltip_visible_ = false;
  tooltip_text_.clear();
  if (open_combo_.has_value() || IsNoticeOpen()) {
    return;
  }
  for (const auto& element : LoadElements(active_tab_)) {
    if (element.tooltip.empty()) {
      continue;
    }
    if (element.kind != Kind::kCheck && element.kind != Kind::kButton) {
      continue;
    }
    SDL_FRect rect = element.rect;
    rect.x += std::round(pos_.x);
    rect.y += std::round(pos_.y);
    if (!SDL_PointInRectFloat(&Window::mouse_pos_, &rect)) {
      continue;
    }
    tooltip_text_ = UnescapeNewlines(element.tooltip);
    tooltip_box_ = rect;
    tooltip_visible_ = true;
    return;
  }
}

void OptionUiSystem::HideToolTip() {
  tooltip_visible_ = false;
  tooltip_text_.clear();
}

void OptionUiSystem::EventMotionBtAudio(SDL_Event* event) {
  (void)event;
  static int8_t hover = -1;
  int8_t now = static_cast<int8_t>(ButtonHoverIndex(GetComponent()));
  if (now != -1 && hover != now) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseOver");
  }
  hover = now;
}

void OptionUiSystem::EventDragStart(SDL_Event* event) {
  SDL_FRect pos_rect{pos_.x, pos_.y, kPanelW, kDragHeight};
  SDL_FPoint mouse_pos{event->button.x, event->button.y};
  if (SDL_PointInRectFloat(&mouse_pos, &pos_rect)) {
    drag_ = {pos_.x - event->button.x, pos_.y - event->button.y};
  }
}

void OptionUiSystem::EventDragEnd() {
  drag_ = std::nullopt;
}

void OptionUiSystem::EventDragMove(SDL_Event* event) {
  if (!drag_.has_value()) {
    return;
  }
  auto& camera = CameraGameInstance::camera_;
  pos_.x = std::clamp(event->motion.x + drag_->x, 0.0f, camera.w - kPanelW);
  pos_.y = std::clamp(event->motion.y + drag_->y, 0.0f, camera.h - kPanelH);
  WindowPositionMemory::Save(&Render, pos_);
}

bool OptionUiSystem::EventUI(SDL_Event* event) {
  auto mouse = SDL_FPoint{event->button.x, event->button.y};
  Window::mouse_pos_ = mouse;
  auto& components = GetComponent();

  // 页签在按下时处理（maplegd 的 tab 是 ACTION_MODE_BUTTON_PRESS）。
  // 这里不再处理页签，避免抬起时再切一次、再播一次音效。

  // 展开的下拉列表
  if (open_combo_.has_value()) {
    for (const auto& element : LoadElements(active_tab_)) {
      if (element.kind != Kind::kCombo ||
          *open_combo_ != ElementKey(element)) {
        continue;
      }
      ClickComboList(element, mouse);
      open_combo_.reset();
      return true;
    }
  }

  for (const auto& element : LoadElements(active_tab_)) {
    SDL_FRect rect = element.rect;
    rect.x += std::round(pos_.x);
    rect.y += std::round(pos_.y);
    if (!SDL_PointInRectFloat(&mouse, &rect)) {
      continue;
    }
    if (element.kind == Kind::kButton) {
      const bool up = element.name.ends_with(u"Up");
      const bool memory = element.name.starts_with(u"memory");
      const std::u16string field = memory ? u"memorySize" : u"burstCount";
      const int32_t low = 2;
      const int32_t high = memory ? 64 : 10;
      const int32_t step = memory ? 2 : 1;
      int32_t value = Value(active_tab_, field);
      if ((up && value < high) || (!up && value > low)) {
        value = up ? std::min(high, value + step)
                   : std::max(low, value - step);
        EditValue(active_tab_, field, value);
        AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
      }
      return true;
    }
    if (element.kind == Kind::kCheck) {
      if (!element.disabled) {
        SetFocus(ElementKey(element));
      }
      ToggleCheck(element);
      return true;
    }
    if (element.kind == Kind::kCombo) {
      SetFocus(ElementKey(element));
      open_combo_ = ElementKey(element);
      const int offset = element.name == u"filetype" ? 1 : 0;
      if (element.name == u"resolution") {
        const auto rows = ResolutionRows();
        const int res = Value(active_tab_, u"resolution");
        combo_highlight_ = 0;
        for (size_t i = 0; i < rows.size(); ++i) {
          if (rows[i].index == res) {
            combo_highlight_ = static_cast<int>(i);
            break;
          }
        }
      } else {
        combo_highlight_ = std::clamp(
            Value(active_tab_, element.name) - offset, 0,
            std::max(0, static_cast<int>(element.selects.size()) - 1));
      }
      AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
      return true;
    }
    if (element.kind == Kind::kEdit) {
      SetFocus(ElementKey(element));
      return true;
    }
  }

  // maplegd：点按钮也会把焦点移过去，之后的 Tab / Space 从这里继续。
  {
    int button_index = 0;
    for (auto& component : components) {
      auto* button = std::get_if<Button>(&component);
      if (button == nullptr) {
        continue;
      }
      if (button->Hover()) {
        if (button_index == 0) {
          SetFocus(kButtonOk);
        } else if (button_index == 1) {
          SetFocus(kButtonCancel);
        } else if (button_index == 2) {
          SetFocus(kButtonClose);
        }
      }
      ++button_index;
    }
  }

  if (DispatchButtonClick(components, true)) {
    return true;
  }
  return false;
}

bool OptionUiSystem::IsNoticeOpen() {
  return std::ranges::contains(System::render_systems_, &NoticeUiSystem::Render);
}

bool OptionUiSystem::EventKey(SDL_Event* event) {
  const SDL_Keycode key = event->key.key;
  const bool repeat = event->key.repeat;

  if (IsNoticeOpen()) {
    // 让最上层的确认框处理；剩下的按键一律吞掉。
    return false;
  }

  if (key == SDLK_ESCAPE && !repeat) {
    Cancel();
    return false;
  }
  if (key == SDLK_TAB && !repeat) {
    CycleFocus((event->key.mod & SDL_KMOD_SHIFT) != 0 ? -1 : 1);
    return false;
  }
  if (!focus_key_.empty() && HandleFocusKey(key)) {
    return false;
  }
  if ((key == SDLK_RETURN || key == SDLK_KP_ENTER) && !repeat) {
    Confirm();
    return false;
  }

  // 允许配置成 "option" 的键继续传下去，让 InputSystem 关掉本窗口。
  auto it = KeyboardGameInstance::data_.find(event->key.scancode);
  if (it != KeyboardGameInstance::data_.end() && it->second.type == "ui" &&
      it->second.val == "option") {
    return true;
  }
  // 模态：其余按键全部吞掉，角色不会移动/攻击。
  return false;
}

bool OptionUiSystem::Event(SDL_Event* event) {
  // 确认框（保存询问 / 分辨率提示）在最上层时，本窗口不处理任何输入，
  // 但仍然吞掉事件，避免穿透到下面的界面。
  if (IsNoticeOpen()) {
    return false;
  }
  switch (event->type) {
    case SDL_EVENT_KEY_DOWN:
      return EventKey(event);
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (event->button.button != SDL_BUTTON_LEFT) {
        return false;
      }
      const SDL_FPoint mouse{event->button.x, event->button.y};
      Window::mouse_pos_ = mouse;
      pressed_inside_ = false;
      press_on_tab_ = false;
      SDL_FRect panel{pos_.x, pos_.y, kPanelW, kPanelH};
      if (!SDL_PointInRectFloat(&mouse, &panel)) {
        // 模态：窗外点击不落到游戏，同时收起展开的下拉列表（maplegd 的行为）。
        if (open_combo_.has_value()) {
          open_combo_.reset();
          HideToolTip();
        }
        return false;
      }
      pressed_inside_ = true;
      EventTop();
      // 页签在顶部拖动区内：先给页签，避免点页签变成拖窗口。
      auto& components = GetComponent();
      for (auto& component : components) {
        auto* tab = std::get_if<Tab>(&component);
        if (tab == nullptr) {
          continue;
        }
        if (auto i = tab->Click(mouse)) {
          press_on_tab_ = true;
          if (*i != active_tab_) {
            active_tab_ = *i;
            open_combo_.reset();
            focus_key_.clear();
            HideToolTip();
          }
          return false;
        }
      }
      EventDragStart(event);
      EventSlider(event);
      if (drag_.has_value()) {
        return false;
      }
      // 点击控件时设置焦点；点空白处只清掉 edit 的焦点。
      bool hit = false;
      for (const auto& element : LoadElements(active_tab_)) {
        SDL_FRect rect = element.rect;
        rect.x += std::round(pos_.x);
        rect.y += std::round(pos_.y);
        if (!SDL_PointInRectFloat(&mouse, &rect)) {
          continue;
        }
        if (element.kind == Kind::kCheck || element.kind == Kind::kCombo ||
            element.kind == Kind::kSlider || element.kind == Kind::kEdit ||
            element.kind == Kind::kButton) {
          hit = true;
          break;
        }
      }
      if (!hit && focus_key_.starts_with(u"edit:")) {
        focus_key_.clear();
        edit_text_.clear();
      }
      return false;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (event->button.button != SDL_BUTTON_LEFT) {
        return false;
      }
      dragging_slider_ = false;
      dragging_slider_key_ = std::nullopt;
      if (pressed_inside_ && !press_on_tab_) {
        EventUI(event);
      }
      pressed_inside_ = false;
      press_on_tab_ = false;
      EventDragEnd();
      return false;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      EventMotionBtAudio(event);
      EventDragMove(event);
      if (dragging_slider_ &&
          (Window::mouse_state_ & SDL_BUTTON_LMASK) != 0) {
        EventSlider(event);
      }
      UpdateComboHighlight({event->motion.x, event->motion.y});
      UpdateToolTip();
      return false;
    }
    case SDL_EVENT_MOUSE_WHEEL: {
      EventWheel(event);
      return false;
    }
    default:
      return true;
  }
}

// ---------------------------------------------------------------------------
// 打开 / 关闭 / 确认
// ---------------------------------------------------------------------------

bool OptionUiSystem::CursorIn() {
  auto& mouse = Window::mouse_pos_;
  SDL_FRect pos_rect{pos_.x, pos_.y, kPanelW, kPanelH};
  return SDL_PointInRectFloat(&mouse, &pos_rect);
}

void OptionUiSystem::ShowNotice(const std::u16string& text) {
  if (IsNoticeOpen()) {
    NoticeUiSystem::on_confirm_ = nullptr;
    NoticeUiSystem::on_cancel_ = nullptr;
    NoticeUiSystem::Close();
  }
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
  NoticeUiSystem::notice_text_ = text;
  NoticeUiSystem::on_confirm_ = nullptr;
  NoticeUiSystem::on_cancel_ = nullptr;
  NoticeUiSystem::Open();
}

void OptionUiSystem::AskSave() {
  if (IsNoticeOpen()) {
    NoticeUiSystem::on_confirm_ = nullptr;
    NoticeUiSystem::on_cancel_ = nullptr;
    NoticeUiSystem::Close();
  }
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kConfirm;
  NoticeUiSystem::notice_text_ =
      WzResource::LoadMSString(u"option2/t0", u"Save changes before exit?");
  NoticeUiSystem::on_confirm_ = [] { OptionUiSystem::Confirm(); };
  NoticeUiSystem::on_cancel_ = [] { OptionUiSystem::Cancel(); };
  NoticeUiSystem::Open();
}

void OptionUiSystem::Confirm() {
  const auto graphic = static_cast<uint8_t>(TabEnum::kGraphic);
  const int32_t pending_res = std::clamp(Value(graphic, u"resolution"),
                                         kMinResolutionIndex,
                                         kMaxResolutionIndex);
  const int32_t applied_res = std::clamp(
      AppliedValue(graphic, u"resolution"), kMinResolutionIndex,
      kMaxResolutionIndex);
  // 全屏选项已移除，只需要比较分辨率本身。
  const bool resolution_changed = pending_res != applied_res;

  if (resolution_changed && resolution_locked_) {
    RestoreSnapshot();
    CloseNow();
    ShowNotice(WzResource::LoadMSString(
        u"option2/t1", u"You cannot change your\nresolution in this map."));
    return;
  }
  if (resolution_changed &&
      !FitsDisplay(kResolutions[static_cast<size_t>(pending_res)].w,
                   kResolutions[static_cast<size_t>(pending_res)].h)) {
    const auto& resolution = kResolutions[static_cast<size_t>(pending_res)];
    // 文案在 sdlMS.wz；数字插在中间，按片段拼接以免依赖格式化占位符。
    const std::u16string message =
        WzResource::LoadMSString(u"option2/t2a", u"At ") + ToU16(resolution.w) +
        WzResource::LoadMSString(u"option2/t2b", u"x") + ToU16(resolution.h) +
        WzResource::LoadMSString(
            u"option2/t2c",
            u" resolution, this PC\ncannot support windowed mode.");
    SetValue(graphic, u"resolution", applied_res);
    Save();
    CloseNow();
    ShowNotice(message);
    return;
  }
  Save();
  CloseNow();
}

void OptionUiSystem::Cancel() {
  RestoreSnapshot();
  CloseNow();
}

void OptionUiSystem::EventButtonOk() {
  Confirm();
}

void OptionUiSystem::EventButtonCancel() {
  AskSave();
}

void OptionUiSystem::EventButtonClose() {
  AskSave();
}

void OptionUiSystem::CloseNow() {
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  open_combo_.reset();
  drag_.reset();
  dragging_slider_ = false;
  dragging_slider_key_.reset();
  focus_key_.clear();
  edit_text_.clear();
  HideToolTip();
  pressed_inside_ = false;
  press_on_tab_ = false;
  loaded_ = false;  // 下次打开重新读存档
}

void OptionUiSystem::Close() {
  CloseNow();
}

void OptionUiSystem::EventTop() {
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
  }
}

void OptionUiSystem::Open() {
  if (std::ranges::contains(System::render_systems_, &Render)) {
    return;
  }
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it == System::render_systems_.end()) {
    return;
  }
  if (!loaded_ || CharacterName() != loaded_character_) {
    Load(false);
  }
  SnapshotValues() = Values();
  SnapshotApplied() = AppliedValues();
  if (auto last = WindowPositionMemory::Load(&Render, kPanelW, kPanelH)) {
    pos_ = *last;
  } else {
    pos_.x = std::round((CameraGameInstance::camera_.w - kPanelW) / 2);
    pos_.y = std::round((CameraGameInstance::camera_.h - kPanelH) / 2);
  }
  active_tab_ = 0;
  focus_key_.clear();
  edit_text_.clear();
  open_combo_.reset();
  drag_.reset();
  dragging_slider_ = false;
  dragging_slider_key_.reset();
  HideToolTip();
  pressed_inside_ = false;
  press_on_tab_ = false;
  System::render_systems_.insert(it, Render);
  System::event_systems_.insert(System::event_systems_.begin(), Event);
}

void OptionUiSystem::Toggle() {
  if (std::ranges::contains(System::render_systems_, &Render)) {
    EventButtonClose();
    return;
  }
  if (!std::ranges::contains(System::render_systems_,
                             &StatusbarMenuUiSystem::Render)) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
  }
  Open();
}

}  // namespace sdlms
