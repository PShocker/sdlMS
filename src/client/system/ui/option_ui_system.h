#pragma once

#include "src/client/system/ui/component/ui_component.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>
#include <wz/Node.h>

#include <cstdint>
#include <flat_map>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

// The in-game options window, described by `UI/Options.img` and kept aligned
// with maplegd's `ui/options_window.gd` (the reference implementation):
//
// * every tab (graphic, sound, game, social, controller) owns child nodes
//   named `<kind>:<name>`; the window parses them instead of hard-coding
//   positions, keeps every value addressed by "<tab>/<element>" so it can be
//   saved, and pushes the values other systems read on Apply();
// * the sound and game tabs apply while the window is open (LIVE_TABS);
//   the other tabs only on OK, and Cancel restores the values from opening;
// * resolution/fullscreen are picked from one combo (windowed rows first,
//   then full-screen rows), a map may lock the resolution, and a mode the
//   display cannot show is refused with a notice (maplegd SP 4691 / 4387);
// * Cancel/Close ask "Save changes before exit?" (maplegd SP 6051);
// * keyboard: Tab / Shift+Tab focus, arrows/Home/End on sliders, arrows/Enter
//   on combos, Space on buttons, Enter = OK, Esc = cancel; the mouse wheel
//   moves a slider under the cursor;
// * the window is modal: the game underneath receives neither keys nor clicks.
class OptionUiSystem : public UiComponentHost<OptionUiSystem> {
 public:
  enum class TabEnum : uint8_t {
    kGraphic,
    kSound,
    kGame,
    kSocial,
    kController,
  };

  // wz 里 5 个 tab 的节点名，顺序与 TabEnum 一致
  static std::u16string LoadTabName(uint8_t tab);
  static wz::Node* LoadTabNode(uint8_t tab);

  // ---- 设置值（key = "<tab>/<element>"）----
  static int32_t Value(uint8_t tab, const std::u16string& name);
  static void SetValue(uint8_t tab, const std::u16string& name, int32_t val);
  // 已经生效的值（确认 OK 之后），供其它系统读（如宠物药剂袋的 HP/MP Warning）。
  static int32_t AppliedValue(uint8_t tab, const std::u16string& name);

  // 从存档读入 / 写回存档，并把影响其它系统的项推下去。
  // apply=false 只刷新窗口里的临时值，不改变已经生效的配置。
  static void Load(bool apply = true);
  static void Save();

  static void Open();
  static void Close();
  static bool Render();
  static bool Event(SDL_Event* event);
  static bool CursorIn();
  static void Toggle();
  static UIComponents& GetComponent();

  // ---- 其它系统查询的选项 ----
  static uint8_t HpWarnPercent();
  static uint8_t MpWarnPercent();
  // 0 = No Labels, 1 = Name Only, 2 = HP Only, 3 = Name and HP
  static uint8_t EnemyInfo();
  static uint8_t ChatFontSize();
  // maplegd GameOptions.get_skill_alpha：我的技能 = 滑块值 + 20（MINE_ALPHA_BASE），
  // 其他 = 滑块值；返回 0..100 的百分比。
  static uint8_t SkillAlphaPercent(bool mine);

  // 地图可以禁止改分辨率（maplegd 的 is_resolution_locked）：本工程还没有
  // 地图级开关，先留入口；OK 时按 maplegd 的 SP 4691 处理。
  static void SetResolutionLocked(bool locked);
  static bool IsResolutionLocked();

  // Alt+Enter 切换全屏（maplegd ScreenScaler._input，受 Windowed 开关控制）。
  static void ToggleFullscreenHotkey();

  // Social 页的开关（whisper / inviteParty / trade / ...）；没有存过的项
  // 按 maplegd 的默认值（默认开）处理。
  static bool SocialEnabled(const std::u16string& name);

 private:
  enum class Kind : uint8_t {
    kStaticText,
    kCheck,
    kSlider,
    kCombo,
    kEdit,
    kButton,
    kLayer,
  };

  // 一条 wz 里的控件描述
  struct Element {
    Kind kind = Kind::kStaticText;
    std::u16string kind_name;  // "staticText"/"check"/"slider"/"combo"/...
    std::u16string name;
    wz::Node* node = nullptr;
    SDL_FRect rect = {};  // 绘制/命中矩形（check 是 12x12 的美术矩形）
    SDL_FRect box = {};   // wz 的 lt/rb 矩形（check 偏移前）
    int32_t width = 0;    // slider 轨道长度
    int32_t range = 0;    // slider 档位数（wz range；0 = 按名字查表）
    int32_t f_type = 283;
    int32_t align_h = 0;  // 0 左 / 1 右 / 2 中（maplegd UiStaticText）
    int32_t align_v = 0;  // 0 上 / 1 中 / 2 下
    int32_t line_margin = 0;
    bool wrap = false;
    bool drop_shadow = false;
    std::u16string text;     // staticText 的文案（SID 查表或 text 直接给）
    std::u16string tooltip;  // check / button 的 ToolTip
    std::vector<std::u16string> selects;  // combo 选项
    int32_t text_left = 8;
    int32_t text_top = 2;
    int32_t box_w = 221;
    int32_t box_dx = 1;
    int32_t box_dy = -1;
    int32_t max_len = 2;
    bool number = false;
    bool disabled = false;
  };

  static std::vector<Element> LoadElements(uint8_t tab);
  static std::u16string LoadText(const std::u16string& sid);
  static std::u16string MakeKey(uint8_t tab, const std::u16string& name);
  static std::u16string ElementKey(const Element& element);
  static int32_t DefaultValue(uint8_t tab, const std::u16string& name);
  static int32_t ClampValue(uint8_t tab, const std::u16string& name, int32_t val);
  static int32_t SliderMax(const Element& element, uint8_t tab);

  static void RenderBackgrnd();
  static void RenderContent();
  static void RenderComboList();
  static void RenderToolTip();
  static void DrawElement(const Element& element, bool active);
  static void DrawCheck(const Element& element);
  static void DrawCombo(const Element& element, bool open);
  static void DrawEdit(const Element& element);
  static void DrawStaticText(const Element& element);
  static void DrawTextBlock(const std::u16string& text, const SDL_FRect& rect,
                            int32_t f_type, bool wrap, int32_t align_h,
                            int32_t align_v, int32_t line_margin, bool glow);
  static std::vector<std::u16string> WrapParagraph(const std::u16string& text,
                                                   float width);

  static bool EventUI(SDL_Event* event);
  static void EventButtonOk();
  static void EventButtonCancel();
  static void EventButtonClose();
  static void EventTop();
  static void EventDragStart(SDL_Event* event);
  static void EventDragEnd();
  static void EventDragMove(SDL_Event* event);
  static void EventMotionBtAudio(SDL_Event* event);
  static void EventSlider(SDL_Event* event);
  static void EventWheel(SDL_Event* event);
  static bool EventKey(SDL_Event* event);
  static bool HandleFocusKey(SDL_Keycode key);
  static std::vector<std::u16string> FocusOrder();
  static void CycleFocus(int step);
  static void SetFocus(const std::u16string& key);
  static void ToggleCheck(const Element& element);
  static void SetComboIndex(const Element& element, int index);
  static void ClickComboList(const Element& element, SDL_FPoint mouse);
  static void UpdateComboHighlight(SDL_FPoint mouse);
  static void ScrollSlider(const Element& element, int step);
  static void UpdateToolTip();
  static void HideToolTip();

  static void AskSave();
  static void Confirm();
  static void Cancel();
  static void CloseNow();
  static void ShowNotice(const std::u16string& text);
  static void Apply();
  static void RestoreSnapshot();
  static void EditValue(uint8_t tab, const std::u16string& name, int32_t value);

  static std::u16string CharacterName();
  static bool IsSocialKey(const std::u16string& key);
  static std::u16string SaveKey(const std::u16string& key);
  static bool IsLiveKey(const std::u16string& key);
  static bool IsNoticeOpen();

  // resolution / fullscreen
  struct ResRow {
    int index;
    int fullscreen;
  };
  static std::vector<ResRow> ResolutionRows();
  static std::u16string ResolutionLabel(int index, bool fullscreen);
  static std::u16string SelectedResolutionText();
  static bool FitsDisplay(int w, int h);

  // 值 / 存档
  static std::flat_map<std::u16string, int32_t>& Values();
  // 已经生效的值：只有确认（OK）时才从 Values 同步过来。
  static std::flat_map<std::u16string, int32_t>& AppliedValues();
  static std::flat_map<std::u16string, int32_t>& SnapshotValues();
  static std::flat_map<std::u16string, int32_t>& SnapshotApplied();

  static inline bool loaded_ = false;
  static inline std::u16string loaded_character_;
  static inline std::optional<SDL_FPoint> drag_;
  static inline bool dragging_slider_ = false;
  static inline std::optional<std::u16string> dragging_slider_key_;
  static inline std::optional<std::u16string> open_combo_;  // 展开的 combo key
  static inline int combo_highlight_ = 0;
  static inline std::u16string focus_key_;  // 空 = 没有焦点
  static inline std::u16string edit_text_;  // 正在输入的 edit 文本
  static inline std::u16string tooltip_text_;
  static inline SDL_FRect tooltip_box_ = {};
  static inline bool tooltip_visible_ = false;
  static inline bool resolution_locked_ = false;
  static inline uint8_t active_tab_ = 0;
  static inline SDL_FPoint pos_ = {0, 0};
  // 鼠标按下/抬起：页签在按下时切换，抬起时不要再点一次。
  static inline bool pressed_inside_ = false;
  static inline bool press_on_tab_ = false;
};

}  // namespace sdlms
