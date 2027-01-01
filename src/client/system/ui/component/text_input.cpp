#include "src/client/system/ui/component/text_input.h"

#include "src/client/game_instance/text_game_instance.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"

#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_scancode.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>
#include <ranges>
#include <string>

namespace sdlms {

namespace {

// SDL 对数字小键盘始终给出 SDLK_KP_* 键码（即使 NumLock 打开也不是
// SDLK_0..9）。文本输入的非 IME 数字框走 KEY_DOWN 手写字符的路径，如果不
// 归一化，小键盘数字会被当成 symbol：数字专用框直接拒绝，允许符号的框则
// 把 0x40000062 截成 char 变成乱码。
SDL_Keycode NormalizeNumpadKeycode(SDL_Keycode key) {
  // 小键盘 1..9 在 SDL 的键码里连续，0 单独排在 9 后面。
  if (key >= SDLK_KP_1 && key <= SDLK_KP_9) {
    return static_cast<SDL_Keycode>(SDLK_1 + (key - SDLK_KP_1));
  }
  switch (key) {
    case SDLK_KP_0:
      return SDLK_0;
    case SDLK_KP_PERIOD:
    case SDLK_KP_DECIMAL:
      return SDLK_PERIOD;
    case SDLK_KP_DIVIDE:
      return SDLK_SLASH;
    case SDLK_KP_MULTIPLY:
      return SDLK_ASTERISK;
    case SDLK_KP_MINUS:
      return SDLK_MINUS;
    case SDLK_KP_PLUS:
      return SDLK_PLUS;
    case SDLK_KP_EQUALS:
    case SDLK_KP_EQUALSAS400:
      return SDLK_EQUALS;
    default:
      return key;
  }
}

// ---------------------------------------------------------------------------
// UTF-16 caret and word helpers
// ---------------------------------------------------------------------------

bool IsHighSurrogate(char16_t c) { return c >= 0xD800 && c <= 0xDBFF; }
bool IsLowSurrogate(char16_t c) { return c >= 0xDC00 && c <= 0xDFFF; }

// Caret positions are UTF-16 code-unit indexes.  An arrow/backspace may cross
// only one code point, so never stop on the boundary inside a surrogate pair.
int PrevCodePoint(const std::u16string& text, int pos) {
  pos = std::clamp(pos, 0, static_cast<int>(text.size()));
  if (pos == 0) return 0;
  if (pos >= 2 && IsLowSurrogate(text[pos - 1]) &&
      IsHighSurrogate(text[pos - 2])) {
    return pos - 2;
  }
  return pos - 1;
}

int NextCodePoint(const std::u16string& text, int pos) {
  pos = std::clamp(pos, 0, static_cast<int>(text.size()));
  if (pos >= static_cast<int>(text.size())) return static_cast<int>(text.size());
  if (pos + 1 < static_cast<int>(text.size()) && IsHighSurrogate(text[pos]) &&
      IsLowSurrogate(text[pos + 1])) {
    return pos + 2;
  }
  return pos + 1;
}

int SnapCodePoint(const std::u16string& text, int pos) {
  pos = std::clamp(pos, 0, static_cast<int>(text.size()));
  if (pos > 0 && pos < static_cast<int>(text.size()) &&
      IsLowSurrogate(text[pos]) && IsHighSurrogate(text[pos - 1])) {
    return pos - 1;
  }
  return pos;
}

char32_t CodePointAt(const std::u16string& text, int pos) {
  const char16_t first = text[pos];
  if (IsHighSurrogate(first) && pos + 1 < static_cast<int>(text.size()) &&
      IsLowSurrogate(text[pos + 1])) {
    return 0x10000 + ((static_cast<char32_t>(first) - 0xD800) << 10) +
           (static_cast<char32_t>(text[pos + 1]) - 0xDC00);
  }
  return first;
}

enum class WordCharClass { kSpace, kWord, kCjk, kOther };

bool IsSpaceCodePoint(char32_t c) {
  return c == u' ' || c == u'\t' || c == u'\r' || c == u'\n' ||
         c == 0x00A0 || (c >= 0x2000 && c <= 0x200A) || c == 0x202F ||
         c == 0x205F || c == 0x3000;
}

bool IsCjkCodePoint(char32_t c) {
  return (c >= 0x2E80 && c <= 0x2FFF) || (c >= 0x3040 && c <= 0x30FF) ||
         (c >= 0x3100 && c <= 0x312F) || (c >= 0x3400 && c <= 0x4DBF) ||
         (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0xF900 && c <= 0xFAFF) ||
         (c >= 0xAC00 && c <= 0xD7AF) || (c >= 0x20000 && c <= 0x2FA1F);
}

bool IsOtherPunctuation(char32_t c) {
  if (c < 0x80) {
    return !((c >= u'0' && c <= u'9') || (c >= u'A' && c <= u'Z') ||
             (c >= u'a' && c <= u'z') || c == u'_');
  }
  if ((c >= 0x2000 && c <= 0x206F) || (c >= 0x3001 && c <= 0x303F) ||
      (c >= 0xFE30 && c <= 0xFE4F) || (c >= 0xFF01 && c <= 0xFF65) ||
      (c >= 0x2190 && c <= 0x2BFF) || (c >= 0x1F000 && c <= 0x1FAFF)) {
    return true;
  }
  return false;
}

WordCharClass ClassifyCodePoint(char32_t c) {
  if (IsSpaceCodePoint(c)) return WordCharClass::kSpace;
  if (IsCjkCodePoint(c)) return WordCharClass::kCjk;
  if (IsOtherPunctuation(c)) return WordCharClass::kOther;
  return WordCharClass::kWord;
}

WordCharClass ClassAt(const std::u16string& text, int pos) {
  return ClassifyCodePoint(CodePointAt(text, pos));
}

WordCharClass ClassBefore(const std::u16string& text, int pos) {
  return ClassAt(text, PrevCodePoint(text, pos));
}

// Word navigation follows the platform text-box convention: a word is a run of
// letters/digits/underscore, trailing whitespace belongs to the jump, and a
// punctuation run is its own token.  CJK text has no dictionary here, so each
// ideograph/kana/syllable is one token rather than Ctrl+Backspace swallowing
// the whole sentence.
int MoveWordLeft(const std::u16string& text, int pos) {
  pos = SnapCodePoint(text, pos);
  int i = pos;
  while (i > 0 && ClassBefore(text, i) == WordCharClass::kSpace) {
    i = PrevCodePoint(text, i);
  }
  if (i <= 0) return 0;
  const WordCharClass cls = ClassBefore(text, i);
  if (cls == WordCharClass::kWord) {
    while (i > 0 && ClassBefore(text, i) == WordCharClass::kWord) {
      i = PrevCodePoint(text, i);
    }
  } else if (cls == WordCharClass::kCjk) {
    i = PrevCodePoint(text, i);
  } else {
    while (i > 0 && ClassBefore(text, i) == WordCharClass::kOther) {
      i = PrevCodePoint(text, i);
    }
  }
  return i;
}

int MoveWordRight(const std::u16string& text, int pos) {
  const int size = static_cast<int>(text.size());
  pos = SnapCodePoint(text, pos);
  if (pos >= size) return size;
  int i = pos;
  const WordCharClass cls = ClassAt(text, i);
  if (cls == WordCharClass::kWord) {
    while (i < size && ClassAt(text, i) == WordCharClass::kWord) {
      i = NextCodePoint(text, i);
    }
  } else if (cls == WordCharClass::kCjk) {
    i = NextCodePoint(text, i);
  } else if (cls == WordCharClass::kSpace) {
    while (i < size && ClassAt(text, i) == WordCharClass::kSpace) {
      i = NextCodePoint(text, i);
    }
  } else {
    while (i < size && ClassAt(text, i) == WordCharClass::kOther) {
      i = NextCodePoint(text, i);
    }
  }
  while (i < size && ClassAt(text, i) == WordCharClass::kSpace) {
    i = NextCodePoint(text, i);
  }
  return i;
}

// ---------------------------------------------------------------------------
// Selection / history state
// ---------------------------------------------------------------------------

void ClampCaret(TextInput& input) {
  input.cur = std::clamp(input.cur, 0, static_cast<int>(input.text.size()));
  if (input.cur_next.has_value()) {
    input.cur_next =
        std::clamp(*input.cur_next, 0, static_cast<int>(input.text.size()));
  }
}

bool HasSelection(const TextInput& input) {
  return input.cur_next.has_value() && *input.cur_next != input.cur;
}

int SelectionStart(const TextInput& input) {
  return HasSelection(input) ? std::min(input.cur, *input.cur_next) : input.cur;
}

int SelectionEnd(const TextInput& input) {
  return HasSelection(input) ? std::max(input.cur, *input.cur_next) : input.cur;
}

TextInput::HistoryState CaptureHistoryState(const TextInput& input) {
  return {input.text, input.cur, input.cur_next};
}

void RememberHistoryState(TextInput& input) {
  ClampCaret(input);
  input.tracked_state_ = CaptureHistoryState(input);
}

constexpr size_t kMaxInputUndoSteps = 100;

// Direct writes to .text/.cur by the owning UI (history browsing, clearing
// after send, script defaults, ...) are not edits made through TextInput.
// Discard the old undo/redo stacks instead of restoring text from another
// lifecycle of the field.
void SyncHistoryTracking(TextInput& input) {
  ClampCaret(input);
  const TextInput::HistoryState current = CaptureHistoryState(input);
  const bool same = input.tracked_state_.has_value() &&
                    input.tracked_state_->text == current.text &&
                    input.tracked_state_->cur == current.cur &&
                    input.tracked_state_->cur_next == current.cur_next;
  if (!same) {
    input.undo_stack_.clear();
    input.redo_stack_.clear();
    input.typing_group_ = false;
  }
  input.tracked_state_ = current;
}

void PushUndoState(TextInput& input) {
  input.undo_stack_.push_back(CaptureHistoryState(input));
  if (input.undo_stack_.size() > kMaxInputUndoSteps) {
    input.undo_stack_.erase(input.undo_stack_.begin());
  }
  input.redo_stack_.clear();
}

// typing=true coalesces consecutive text insertion into one undo step.
// Every other edit (paste/delete/cut) is a step of its own.
void BeginEdit(TextInput& input, bool typing) {
  if (typing && input.typing_group_) return;
  PushUndoState(input);
  input.typing_group_ = typing;
}

void RestoreHistoryState(TextInput& input, TextInput::HistoryState state) {
  input.text = std::move(state.text);
  input.cur = state.cur;
  input.cur_next = state.cur_next;
  input.composition.clear();
  input.typing_group_ = false;
  ClampCaret(input);
  RememberHistoryState(input);
}

bool UndoEdit(TextInput& input) {
  if (!input.composition.empty() || input.undo_stack_.empty()) return false;
  input.redo_stack_.push_back(CaptureHistoryState(input));
  TextInput::HistoryState state = std::move(input.undo_stack_.back());
  input.undo_stack_.pop_back();
  RestoreHistoryState(input, std::move(state));
  return true;
}

bool RedoEdit(TextInput& input) {
  if (!input.composition.empty() || input.redo_stack_.empty()) return false;
  input.undo_stack_.push_back(CaptureHistoryState(input));
  TextInput::HistoryState state = std::move(input.redo_stack_.back());
  input.redo_stack_.pop_back();
  RestoreHistoryState(input, std::move(state));
  return true;
}

void RememberAfterEdit(TextInput& input) {
  ClampCaret(input);
  RememberHistoryState(input);
}

void SetCaret(TextInput& input, int target, bool selecting) {
  target = std::clamp(target, 0, static_cast<int>(input.text.size()));
  if (selecting) {
    if (!input.cur_next.has_value()) input.cur_next = input.cur;
    input.cur = target;
  } else {
    input.cur = target;
    input.cur_next.reset();
  }
  input.typing_group_ = false;
  RememberAfterEdit(input);
}

void SelectAllText(TextInput& input) {
  input.cur = static_cast<int>(input.text.size());
  input.cur_next = 0;
  input.typing_group_ = false;
  RememberAfterEdit(input);
}

// ---------------------------------------------------------------------------
// Editing operations (all keep undo history and caret/selection consistent)
// ---------------------------------------------------------------------------

void InsertTextInput(TextInput& input, const std::u16string& raw, bool typing) {
  if (raw.empty()) return;
  ClampCaret(input);
  const int start = SelectionStart(input);
  const int end = SelectionEnd(input);
  const size_t selected = static_cast<size_t>(end - start);
  const size_t remaining = input.text.size() - selected;
  const size_t limit =
      input.max_size > 0 ? static_cast<size_t>(input.max_size) : 0;
  const size_t capacity = limit > remaining ? limit - remaining : 0;
  if (capacity == 0) return;
  size_t take = std::min(raw.size(), capacity);
  // max_size is measured in UTF-16 code units like the old substr(max_size)
  // behaviour; never leave half of a surrogate pair at the boundary.
  while (take > 0 && take < raw.size() && IsHighSurrogate(raw[take - 1]) &&
         IsLowSurrogate(raw[take])) {
    --take;
  }
  if (take == 0) return;
  BeginEdit(input, typing);
  input.text.replace(static_cast<size_t>(start), selected, raw, 0, take);
  input.cur = start + static_cast<int>(take);
  input.cur_next.reset();
  RememberAfterEdit(input);
}

void EraseSelection(TextInput& input) {
  if (!HasSelection(input)) return;
  const int start = SelectionStart(input);
  const int end = SelectionEnd(input);
  BeginEdit(input, false);
  input.text.erase(static_cast<size_t>(start),
                   static_cast<size_t>(end - start));
  input.cur = start;
  input.cur_next.reset();
  RememberAfterEdit(input);
}

void DeleteBackward(TextInput& input, bool by_word) {
  ClampCaret(input);
  if (HasSelection(input)) {
    EraseSelection(input);
    return;
  }
  const int pos = SnapCodePoint(input.text, input.cur);
  const int start =
      by_word ? MoveWordLeft(input.text, pos) : PrevCodePoint(input.text, pos);
  if (start >= pos) return;
  BeginEdit(input, false);
  input.text.erase(static_cast<size_t>(start),
                   static_cast<size_t>(pos - start));
  input.cur = start;
  input.cur_next.reset();
  RememberAfterEdit(input);
}

void DeleteForward(TextInput& input, bool by_word) {
  ClampCaret(input);
  if (HasSelection(input)) {
    EraseSelection(input);
    return;
  }
  const int start = SnapCodePoint(input.text, input.cur);
  const int end = by_word ? MoveWordRight(input.text, start)
                          : NextCodePoint(input.text, start);
  if (end <= start) return;
  BeginEdit(input, false);
  input.text.erase(static_cast<size_t>(start),
                   static_cast<size_t>(end - start));
  input.cur = start;
  input.cur_next.reset();
  RememberAfterEdit(input);
}

bool CopySelection(TextInput& input) {
  if (!HasSelection(input)) return false;
  const std::u16string selected =
      input.text.substr(static_cast<size_t>(SelectionStart(input)),
                        static_cast<size_t>(SelectionEnd(input) -
                                            SelectionStart(input)));
  const std::string utf8 = TextGameInstance::LoadU8str(selected);
  return SDL_SetClipboardText(utf8.c_str());
}

void CutSelection(TextInput& input) {
  if (!HasSelection(input)) return;
  if (!CopySelection(input)) return;
  EraseSelection(input);
}

bool FilterClipboardText(const TextInput& input, const std::u16string& source,
                         std::u16string& filtered) {
  filtered.clear();
  for (size_t i = 0; i < source.size(); ++i) {
    const char16_t c = source[i];
    if (input.type.test(TextInput::kAscii) &&
        (c < 0x20 || c > 0x7e)) {
      continue;
    }
    if (c == u'\r' || c == u'\n') {
      if (!input.type.test(TextInput::kIme)) return false;
      filtered.push_back(u' ');
      if (c == u'\r' && i + 1 < source.size() && source[i + 1] == u'\n') ++i;
      continue;
    }
    if (input.type.test(TextInput::kIme)) {
      if (c < u' ') return false;
      filtered.push_back(c);
      continue;
    }
    const bool digit = c >= u'0' && c <= u'9';
    const bool letter =
        (c >= u'A' && c <= u'Z') || (c >= u'a' && c <= u'z');
    if (digit) {
      if (!input.type.test(TextInput::kDigit)) return false;
    } else if (letter) {
      if (!input.type.test(TextInput::kLetter)) return false;
    } else if (!input.type.test(TextInput::kSymbol)) {
      return false;
    }
    filtered.push_back(c);
  }
  return !filtered.empty();
}

void PasteFromClipboard(TextInput& input) {
  char* clip = SDL_GetClipboardText();
  if (clip == nullptr) return;
  std::u16string source = TextGameInstance::LoadU16str(clip);
  SDL_free(clip);
  std::u16string filtered;
  if (!FilterClipboardText(input, source, filtered)) return;
  InsertTextInput(input, filtered, false);
}

// ---------------------------------------------------------------------------
// Right-click editing menu
// ---------------------------------------------------------------------------

enum InputMenuItem : int {
  kMenuUndo = 0,
  kMenuRedo,
  kMenuCut,
  kMenuCopy,
  kMenuPaste,
  kMenuDelete,
  kMenuSelectAll,
  kInputMenuItemCount,
};

constexpr int kMenuFontSize = 12;
constexpr float kMenuWidth = 156.0f;
constexpr float kMenuRowHeight = 20.0f;
constexpr float kMenuPadding = 3.0f;

const std::array<std::u16string, kInputMenuItemCount> kMenuLabels = {
    u"撤销", u"重做", u"剪切", u"复制", u"粘贴", u"删除", u"全选"};
const std::array<std::u16string, kInputMenuItemCount> kMenuKeys = {
    u"Ctrl+Z", u"Ctrl+Y", u"Ctrl+X", u"Ctrl+C", u"Ctrl+V", u"Del", u"Ctrl+A"};

float ContextMenuHeight() {
  return kMenuPadding * 2 +
         kMenuRowHeight * static_cast<float>(kInputMenuItemCount);
}

struct InputContextMenuState {
  TextInput* owner = nullptr;
  SDL_FPoint pos{};
  SDL_FRect rect{};
  bool swallow_mouse_up = false;
};

InputContextMenuState g_input_context_menu;

bool ContextMenuItemEnabled(const TextInput& input, int item) {
  switch (item) {
    case kMenuUndo:
      return input.composition.empty() && !input.undo_stack_.empty();
    case kMenuRedo:
      return input.composition.empty() && !input.redo_stack_.empty();
    case kMenuCut:
    case kMenuCopy:
      return HasSelection(input);
    case kMenuPaste:
      return true;
    case kMenuDelete:
      return HasSelection(input) ||
             SnapCodePoint(input.text, input.cur) <
                 static_cast<int>(input.text.size());
    case kMenuSelectAll:
      return !input.text.empty();
    default:
      return false;
  }
}

int ContextMenuItemAt(SDL_FPoint point) {
  const SDL_FRect& rect = g_input_context_menu.rect;
  if (!SDL_PointInRectFloat(&point, &rect)) return -1;
  const float rel_y = point.y - rect.y - kMenuPadding;
  if (rel_y < 0) return -1;
  const int item = static_cast<int>(rel_y / kMenuRowHeight);
  if (item < 0 || item >= kInputMenuItemCount) return -1;
  return item;
}

void ExecuteInputMenuItem(TextInput& input, int item) {
  switch (item) {
    case kMenuUndo:
      UndoEdit(input);
      break;
    case kMenuRedo:
      RedoEdit(input);
      break;
    case kMenuCut:
      CutSelection(input);
      break;
    case kMenuCopy:
      CopySelection(input);
      break;
    case kMenuPaste:
      PasteFromClipboard(input);
      break;
    case kMenuDelete:
      DeleteForward(input, false);
      break;
    case kMenuSelectAll:
      SelectAllText(input);
      break;
    default:
      break;
  }
  RememberHistoryState(input);
}

bool InputContextMenuEvent(SDL_Event* event);
bool RenderInputContextMenu();

bool ContextMenuHooksInstalled() {
  return std::ranges::contains(System::event_systems_, &InputContextMenuEvent);
}

bool ContextMenuRenderHookInstalled() {
  return std::ranges::contains(System::render_systems_,
                               &RenderInputContextMenu);
}

void CloseInputContextMenu() {
  g_input_context_menu = {};
  std::erase(System::event_systems_, &InputContextMenuEvent);
  std::erase(System::render_systems_, &RenderInputContextMenu);
}

// Hide the menu but keep the event hook until the matching mouse-up has been
// swallowed.  Without this the release could click a button behind the menu.
void DismissInputContextMenuAndSwallowMouseUp() {
  g_input_context_menu.owner = nullptr;
  g_input_context_menu.swallow_mouse_up = true;
  g_input_context_menu.rect = {};
  std::erase(System::render_systems_, &RenderInputContextMenu);
}

SDL_FPoint PlaceInputContextMenu(SDL_FPoint anchor) {
  const float width = kMenuWidth;
  const float height = ContextMenuHeight();
  float x = std::floor(anchor.x);
  float y = std::floor(anchor.y);
  const float screen_w =
      Window::logic_w_ > 0 ? static_cast<float>(Window::logic_w_) : width;
  const float screen_h =
      Window::logic_h_ > 0 ? static_cast<float>(Window::logic_h_) : height;
  if (x + width > screen_w) x = screen_w - width;
  if (y + height > screen_h) y = anchor.y - height;
  x = std::clamp(x, 0.0f, std::max(0.0f, screen_w - width));
  y = std::clamp(y, 0.0f, std::max(0.0f, screen_h - height));
  return {x, y};
}

void OpenInputContextMenu(TextInput& input, SDL_FPoint anchor) {
  // A scene switch can replace either system vector while a menu is open;
  // do not let that stale global state block future menus.
  if (!ContextMenuHooksInstalled() || !ContextMenuRenderHookInstalled()) {
    g_input_context_menu = {};
  }
  if (g_input_context_menu.owner != nullptr) return;
  g_input_context_menu.owner = &input;
  g_input_context_menu.swallow_mouse_up = false;
  g_input_context_menu.pos = PlaceInputContextMenu(anchor);
  g_input_context_menu.rect = {g_input_context_menu.pos.x,
                               g_input_context_menu.pos.y, kMenuWidth,
                               ContextMenuHeight()};
  input.typing_group_ = false;
  if (!std::ranges::contains(System::event_systems_, &InputContextMenuEvent)) {
    System::event_systems_.insert(System::event_systems_.begin(),
                                  &InputContextMenuEvent);
  }
  if (!std::ranges::contains(System::render_systems_,
                             &RenderInputContextMenu)) {
    auto it = std::ranges::find(System::render_systems_,
                                &CursorRenderSystem::Render);
    if (it != System::render_systems_.end()) {
      System::render_systems_.insert(it, &RenderInputContextMenu);
    } else {
      System::render_systems_.push_back(&RenderInputContextMenu);
    }
  }
}

bool RenderInputContextMenu() {
  const auto& state = g_input_context_menu;
  if (state.owner == nullptr || Window::renderer_ == nullptr) return true;
  const TextInput& input = *state.owner;
  const SDL_FRect& rect = state.rect;

  // Border/shadow + background, drawn with the same integer snapping helpers
  // as the rest of the UI.
  SDL_SetRenderDrawColor(Window::renderer_, 74, 79, 88, 255);
  SDL_FRect shadow{rect.x + 2.0f, rect.y + 2.0f, rect.w, rect.h};
  Window::FillRect(&shadow);
  SDL_SetRenderDrawColor(Window::renderer_, 132, 141, 154, 255);
  Window::FillRect(&rect);
  SDL_FRect inner{rect.x + 1.0f, rect.y + 1.0f, rect.w - 2.0f,
                  rect.h - 2.0f};
  SDL_SetRenderDrawColor(Window::renderer_, 247, 248, 250, 255);
  Window::FillRect(&inner);

  Freetype::LoadSize(kMenuFontSize);
  Freetype::LoadBold(false);
  for (int i = 0; i < kInputMenuItemCount; ++i) {
    const float row_y =
        rect.y + kMenuPadding + kMenuRowHeight * static_cast<float>(i);
    const SDL_FRect row{rect.x + 1.0f, row_y, rect.w - 2.0f, kMenuRowHeight};
    const bool enabled = ContextMenuItemEnabled(input, i);
    const bool hovered =
        enabled && SDL_PointInRectFloat(&Window::mouse_pos_, &row);
    if (hovered) {
      SDL_SetRenderDrawColor(Window::renderer_, 51, 120, 215, 255);
      Window::FillRect(&row);
    }
    if (enabled) {
      Freetype::LoadColor(hovered ? 255 : 24, hovered ? 255 : 29,
                          hovered ? 255 : 36, 255);
    } else {
      Freetype::LoadColor(154, 160, 169, 255);
    }
    const float text_y = row_y +
                         (kMenuRowHeight - kMenuFontSize) * 0.5f - 4.0f;
    Freetype::DrawLine(kMenuLabels[i], row.x + 10.0f, text_y);
    const float key_width = Freetype::LoadW(kMenuKeys[i]);
    Freetype::DrawLine(kMenuKeys[i], row.x + row.w - 10.0f - key_width,
                       text_y);
  }
  Freetype::LoadBold(false);
  return true;
}

bool InputContextMenuEvent(SDL_Event* event) {
  auto& state = g_input_context_menu;
  if (state.owner == nullptr) {
    // Only the pending mouse-up swallow is left.
    if (event->type == SDL_EVENT_MOUSE_BUTTON_UP) {
      state = {};
      std::erase(System::event_systems_, &InputContextMenuEvent);
      return false;
    }
    if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
      state = {};
      std::erase(System::event_systems_, &InputContextMenuEvent);
      return true;
    }
    return true;
  }

  switch (event->type) {
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        const int item = ContextMenuItemAt(Window::mouse_pos_);
        if (item >= 0 && ContextMenuItemEnabled(*state.owner, item)) {
          TextInput* owner = state.owner;
          DismissInputContextMenuAndSwallowMouseUp();
          ExecuteInputMenuItem(*owner, item);
          return false;
        }
      }
      DismissInputContextMenuAndSwallowMouseUp();
      return false;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP:
      return false;
    case SDL_EVENT_MOUSE_WHEEL:
    case SDL_EVENT_TEXT_INPUT:
    case SDL_EVENT_TEXT_EDITING:
      return false;
    case SDL_EVENT_KEY_DOWN: {
      const SDL_Scancode scan = event->key.scancode;
      if (scan == SDL_SCANCODE_ESCAPE) {
        CloseInputContextMenu();
        return false;
      }
      if (scan == SDL_SCANCODE_RETURN || scan == SDL_SCANCODE_KP_ENTER) {
        const int item = ContextMenuItemAt(Window::mouse_pos_);
        if (item >= 0 && ContextMenuItemEnabled(*state.owner, item)) {
          TextInput* owner = state.owner;
          CloseInputContextMenu();
          ExecuteInputMenuItem(*owner, item);
        } else {
          CloseInputContextMenu();
        }
        return false;
      }
      // Other shortcuts are swallowed while the menu is open; Esc closes it
      // and gives the keyboard back to the field.
      return false;
    }
    default:
      return true;
  }
}

// True when a typed key was consumed by an editing command (so it must not be
// synthesized into text by the fallback path in Event()).
bool HandleKeyDown(TextInput& input, const SDL_KeyboardEvent& key) {
  if (!input.active) return false;
  const bool ctrl = (key.mod & SDL_KMOD_CTRL) != 0;
  const bool shift = (key.mod & SDL_KMOD_SHIFT) != 0;
  const int size = static_cast<int>(input.text.size());
  const int caret = SnapCodePoint(input.text, input.cur);

  if (ctrl) {
    if (shift) {
      switch (key.scancode) {
        case SDL_SCANCODE_Z:
          RedoEdit(input);
          return true;
        case SDL_SCANCODE_LEFT:
          SetCaret(input, MoveWordLeft(input.text, caret), true);
          return true;
        case SDL_SCANCODE_RIGHT:
          SetCaret(input, MoveWordRight(input.text, caret), true);
          return true;
        case SDL_SCANCODE_HOME:
          SetCaret(input, 0, true);
          return true;
        case SDL_SCANCODE_END:
          SetCaret(input, size, true);
          return true;
        default:
          return true;
      }
    }
    switch (key.scancode) {
      case SDL_SCANCODE_A:
        SelectAllText(input);
        return true;
      case SDL_SCANCODE_C:
      case SDL_SCANCODE_INSERT:
        CopySelection(input);
        return true;
      case SDL_SCANCODE_X:
        CutSelection(input);
        return true;
      case SDL_SCANCODE_V:
        PasteFromClipboard(input);
        return true;
      case SDL_SCANCODE_Z:
        UndoEdit(input);
        return true;
      case SDL_SCANCODE_Y:
        RedoEdit(input);
        return true;
      case SDL_SCANCODE_BACKSPACE:
        DeleteBackward(input, true);
        return true;
      case SDL_SCANCODE_DELETE:
        DeleteForward(input, true);
        return true;
      case SDL_SCANCODE_LEFT:
        if (HasSelection(input)) {
          SetCaret(input, SelectionStart(input), false);
        } else {
          SetCaret(input, MoveWordLeft(input.text, caret), false);
        }
        return true;
      case SDL_SCANCODE_RIGHT:
        if (HasSelection(input)) {
          SetCaret(input, SelectionEnd(input), false);
        } else {
          SetCaret(input, MoveWordRight(input.text, caret), false);
        }
        return true;
      case SDL_SCANCODE_HOME:
        SetCaret(input, 0, false);
        return true;
      case SDL_SCANCODE_END:
        SetCaret(input, size, false);
        return true;
      default:
        // Preserve the old behaviour: Ctrl chords are never inserted as text.
        return true;
    }
  }

  if (shift) {
    switch (key.scancode) {
      case SDL_SCANCODE_INSERT:
        PasteFromClipboard(input);
        return true;
      case SDL_SCANCODE_DELETE:
        CutSelection(input);
        return true;
      case SDL_SCANCODE_LEFT:
        SetCaret(input, PrevCodePoint(input.text, caret), true);
        return true;
      case SDL_SCANCODE_RIGHT:
        SetCaret(input, NextCodePoint(input.text, caret), true);
        return true;
      case SDL_SCANCODE_HOME:
        SetCaret(input, 0, true);
        return true;
      case SDL_SCANCODE_END:
        SetCaret(input, size, true);
        return true;
      default:
        break;
    }
  }

  switch (key.scancode) {
    case SDL_SCANCODE_LEFT:
      if (HasSelection(input)) {
        SetCaret(input, SelectionStart(input), false);
      } else {
        SetCaret(input, PrevCodePoint(input.text, caret), false);
      }
      return true;
    case SDL_SCANCODE_RIGHT:
      if (HasSelection(input)) {
        SetCaret(input, SelectionEnd(input), false);
      } else {
        SetCaret(input, NextCodePoint(input.text, caret), false);
      }
      return true;
    case SDL_SCANCODE_HOME:
      SetCaret(input, 0, false);
      return true;
    case SDL_SCANCODE_END:
      SetCaret(input, size, false);
      return true;
    case SDL_SCANCODE_BACKSPACE:
      DeleteBackward(input, false);
      return true;
    case SDL_SCANCODE_DELETE:
      DeleteForward(input, false);
      return true;
    default:
      return false;
  }
}

}  // namespace

void TextInput::Close() {
  if (g_input_context_menu.owner == this) {
    CloseInputContextMenu();
  }
  active = false;
  // 没上屏的组合串（输入法里正在拼的那段）留在本对象上，关掉输入框后它还在：
  // 下一次事件处理会把它当成还在输入（TextInput::Event 不看 active）。
  composition.clear();
  if (type.test(kIme)) {
    // SDL_GetKeyboardFocus() 在没有键盘焦点时是 NULL，而 SDL3 的
    // SDL_StopTextInput(NULL) 直接返回失败 —— 输入法就一直开着（交易成功/失败
    // 时交易窗是网络包悄悄关掉的，这一点尤其容易踩到）。退回主窗口。
    SDL_Window* window = SDL_GetKeyboardFocus();
    if (window == nullptr) {
      window = Window::win_;
    }
    // 先撤掉组合串（SDL_ClearComposition：把候选框/未上屏的串一起收掉）和
    // 输入区域，再停文本输入。只调 SDL_StopTextInput 时，正在拼字的输入法会
    // 把候选框留在屏幕上，看着就是"输入法没关"。
    SDL_ClearComposition(window);
    SDL_SetTextInputArea(window, nullptr, 0);
    SDL_StopTextInput(window);
  }
}

void TextInput::Active() {
  active = true;
  if (type.test(kIme)) {
    SDL_Window* sdl_window = SDL_GetKeyboardFocus();
    SDL_StartTextInput(sdl_window);
    SDL_SetTextInputArea(sdl_window, &r, 0);
  }
}

void TextInput::Render() const {

  // 光标/选区下标必须夹在文本长度内：程序里清空 text 后（例如发送聊天内容），
  // 不夹会让下面的 text.substr(cur) 抛 std::out_of_range 把客户端打崩。
  cur = std::clamp(cur, 0, static_cast<int>(text.size()));
  if (cur_next.has_value()) {
    cur_next = std::clamp(cur_next.value(), 0, static_cast<int>(text.size()));
  }
  // ============================================================
  // 1. 基础设置和坐标计算
  // ============================================================
  Freetype::LoadSize(font_size);

  const float line_height = Freetype::LoadLh();
  const float rect_x = static_cast<float>(r.x + static_cast<int>(pos.x));
  const float rect_y = static_cast<float>(r.y + static_cast<int>(pos.y));
  const float max_width = static_cast<float>(r.w);
  // 文字垂直居中：DrawLine 的 y 是行盒顶部，12px 字形顶部约在 y+4，
  // 所以按“字形高度 = font_size”来居中（整数字形坐标，避免半像素发虚）。
  const float draw_y =
      std::round(rect_y +
                 (static_cast<float>(r.h) - static_cast<float>(font_size)) *
                     0.5f -
                 4.0f) +
      static_cast<float>(y_offset);
  // 光标和文字对齐：字形顶部约在 draw_y+4，光标高度取字号，
  // 这样无论输入框怎么偏移，光标始终贴着文字、不会顶出框外。
  const float caret_h = static_cast<float>(font_size);
  const float caret_y = draw_y + 4.0f;

  // ============================================================
  // 2. 构建完整文本（当前文本 + 输入法组合文本）
  // ============================================================
  const std::u16string text_before_cursor = text.substr(0, cur);
  const std::u16string text_after_cursor = text.substr(cur);
  const std::u16string full_text =
      text_before_cursor + composition + text_after_cursor;

  // ============================================================
  // 3. 确定选区范围
  // ============================================================
  const bool has_selection = cur_next.has_value() && *cur_next != cur;
  const size_t sel_start =
      has_selection ? std::min(cur, cur_next.value()) : cur;
  const size_t sel_end =
      has_selection ? std::max(cur, cur_next.value()) : cur;

  // ============================================================
  // 4. 文本裁剪（保持光标/选区可见）
  // ============================================================
  std::u16string display_text;
  size_t display_offset = 0;

  if (full_text.empty()) {
    display_text = full_text;
  } else {
    const size_t focus_pos = has_selection ? sel_start : cur;
    float full_width = Freetype::LoadW(full_text);

    if (full_width > max_width) {
      // 以 focus_pos 为中心，向两侧扩展
      size_t left = focus_pos;
      size_t right = focus_pos;

      // 尝试向左扩展
      while (left > 0) {
        size_t new_left = left - 1;
        auto test_text = full_text.substr(new_left, right - new_left);
        if (Freetype::LoadW(test_text) > max_width)
          break;
        left = new_left;
      }

      // 尝试向右扩展
      while (right < full_text.length()) {
        size_t new_right = right + 1;
        auto test_text = full_text.substr(left, new_right - left);
        if (Freetype::LoadW(test_text) > max_width)
          break;
        right = new_right;
      }

      // 如果仍然超出，从右侧逐步裁剪
      float current_width =
          Freetype::LoadW(full_text.substr(left, right - left));
      while (current_width > max_width && right > left + 1) {
        right--;
        current_width = Freetype::LoadW(full_text.substr(left, right - left));
      }

      // 如果还是超出，从左侧裁剪（极端情况）
      while (current_width > max_width && left < right - 1) {
        left++;
        current_width = Freetype::LoadW(full_text.substr(left, right - left));
      }

      display_offset = left;
      display_text = full_text.substr(left, right - left);

      if (display_text.empty() && !full_text.empty()) {
        display_text = full_text.substr(0, 1);
        display_offset = 0;
      }
    } else {
      display_text = full_text;
      display_offset = 0;
    }
  }

  // ============================================================
  // 5. 光标渲染（仅在激活且无选区时显示闪烁光标）
  // ============================================================
  if (active && !has_selection) {
    const int blink_period = 500;
    if ((Window::dt_now_ % (blink_period * 2)) < blink_period) {
      // 计算光标在显示文本中的相对位置
      const int cursor_display_pos =
          static_cast<int>(cur - display_offset);

      // 检查光标是否在显示区域内
      if (cursor_display_pos >= 0 &&
          cursor_display_pos <= static_cast<int>(display_text.length())) {
        // 计算光标前文本在显示区域中的宽度
        const auto text_before_cursor_display =
            display_text.substr(0, cursor_display_pos);
        const float cursor_x = Freetype::LoadW(text_before_cursor_display);

        // 确保光标不会超出显示区域右边界
        if (cursor_x <= max_width) {
          SDL_FRect cursor_rect = {rect_x + cursor_x, caret_y, 1.0f, caret_h};

          SDL_SetRenderDrawColor(Window::renderer_, cur_color.r,
                                 cur_color.g, cur_color.b,
                                 cur_color.a);
          Window::FillRect(&cursor_rect);
        }
      }
      // 可选：当光标在显示区域外时，在边缘显示指示符
      else if (cursor_display_pos < 0) {
        // 光标在左侧被裁剪，在左边缘显示小标记
        SDL_FRect cursor_rect = {rect_x, caret_y, 2.0f, caret_h};
        SDL_SetRenderDrawColor(Window::renderer_, cur_color.r,
                               cur_color.g, cur_color.b,
                               cur_color.a);
        Window::FillRect(&cursor_rect);
      } else if (cursor_display_pos > static_cast<int>(display_text.length())) {
        // 光标在右侧被裁剪，在右边缘显示小标记
        SDL_FRect cursor_rect = {rect_x + max_width - 2.0f, caret_y, 2.0f,
                                 caret_h};
        SDL_SetRenderDrawColor(Window::renderer_, cur_color.r,
                               cur_color.g, cur_color.b,
                               cur_color.a);
        Window::FillRect(&cursor_rect);
      }
    }
  }

  // ============================================================
  // 6. 文本渲染配置
  // ============================================================
  Freetype::LoadBold(false);
  Freetype::LoadColor(font_color.r, font_color.g,
                      font_color.b, font_color.a);

  // ============================================================
  // 7. 绘制选区背景（蓝色高亮）
  // ============================================================
  if (has_selection) {
    // 计算选区在显示文本中的相对位置
    const int sel_start_adj = static_cast<int>(sel_start - display_offset);
    const int sel_end_adj = static_cast<int>(sel_end - display_offset);

    const int clip_start = std::max(0, sel_start_adj);
    const int clip_end =
        std::min(static_cast<int>(display_text.length()), sel_end_adj);

    if (clip_start < clip_end) {
      const auto text_before_sel = display_text.substr(0, clip_start);
      const auto text_selected =
          display_text.substr(clip_start, clip_end - clip_start);

      const float sel_x = Freetype::LoadW(text_before_sel);
      const float sel_width = Freetype::LoadW(text_selected);

      SDL_FRect sel_rect = {rect_x + sel_x, caret_y, sel_width, caret_h};

      SDL_SetRenderDrawColor(Window::renderer_, 50, 102, 208, 255);
      Window::FillRect(&sel_rect);
    }
  }

  // ============================================================
  // 8. 分段绘制文本（支持选中高亮）
  // ============================================================
  if (has_selection) {
    const int sel_start_adj = static_cast<int>(sel_start - display_offset);
    const int sel_end_adj = static_cast<int>(sel_end - display_offset);

    const int clip_start = std::max(0, sel_start_adj);
    const int clip_end =
        std::min(static_cast<int>(display_text.length()), sel_end_adj);

    float draw_x = rect_x;

    // 8.1 绘制选区前的文本
    if (clip_start > 0) {
      const auto text_before = display_text.substr(0, clip_start);
      Freetype::DrawLine(text_before, draw_x, draw_y);
      draw_x += Freetype::LoadW(text_before);
    }

    // 8.2 绘制选区文本（白色高亮）
    if (clip_start < clip_end) {
      const auto text_selected =
          display_text.substr(clip_start, clip_end - clip_start);
      const auto old_color = font_color;
      Freetype::LoadColor(255, 255, 255, 255);
      Freetype::DrawLine(text_selected, draw_x, draw_y);
      draw_x += Freetype::LoadW(text_selected);
      Freetype::LoadColor(old_color.r, old_color.g, old_color.b, old_color.a);
    }

    // 8.3 绘制选区后的文本
    if (clip_end < static_cast<int>(display_text.length())) {
      const auto text_after = display_text.substr(clip_end);
      Freetype::DrawLine(text_after, draw_x, draw_y);
    }
  } else {
    // 无选区，直接绘制
    if (!display_text.empty()) {
      Freetype::DrawLine(display_text, rect_x, draw_y);
    }
  }

  // ============================================================
  // 9. 恢复设置
  // ============================================================
  Freetype::LoadBold(false);
}

bool TextInput::ContextMenuIsOpen() {
  return g_input_context_menu.owner != nullptr &&
         ContextMenuHooksInstalled() && ContextMenuRenderHookInstalled();
}

bool TextInput::Event(SDL_Event* event) {
  bool r = false;
  if (event == nullptr) return false;
  SyncHistoryTracking(*this);
  switch (event->type) {
    case SDL_EVENT_TEXT_EDITING: {
      auto text = event->edit.text;
      if (text != nullptr && text[0] != '\0') {
        composition = TextGameInstance::LoadU16str(text);
      } else {
        composition = u"";
      }
      break;
    }
    case SDL_EVENT_TEXT_INPUT: {
      if (event->edit.text != nullptr) {
        std::u16string raw = TextGameInstance::LoadU16str(event->edit.text);
        if (type.test(kAscii)) {
          std::erase_if(raw, [](char16_t c) {
            return c < 0x20 || c > 0x7e;
          });
        }
        InsertTextInput(*this, raw, true);
      }
      break;
    }
    case SDL_EVENT_KEY_DOWN: {
      if (!active) break;
      if (HandleKeyDown(*this, event->key)) break;

      // Printable-key fallback for fields that do not run SDL text input.
      // Editing/navigation keys above already returned, so only characters
      // that should be inserted reach this path.
      SDL_Keycode key =
          SDL_GetKeyFromScancode(event->key.scancode, event->key.mod, true);
      const SDL_Keycode numpad_key = NormalizeNumpadKeycode(key);
      if (numpad_key != key) {
        // NumLock 关闭时小键盘的输入含义是导航键，不应当插入字符。
        if ((event->key.mod & SDL_KMOD_NUM) == 0) {
          break;
        }
        key = numpad_key;
      }
      // 过滤
      bool digit = (key >= SDLK_0 && key <= SDLK_9);
      bool letter = (key >= SDLK_A && key <= SDLK_Z);
      bool symbol = !digit && !letter;
      if (type.test(kAscii) && (key < 0x20 || key > 0x7e)) {
        break;
      }
      if (!type.test(kSymbol)) {
        if (symbol) {
          break;
        }
      }
      if (!type.test(kDigit)) {
        if (digit) {
          break;
        }
      }
      if (!type.test(kLetter)) {
        if (letter) {
          break;
        }
      }
      SDL_Event e{};
      e.type = SDL_EVENT_TEXT_INPUT;
      // 如果是字母且 Caps Lock 开启，手动转换
      if ((event->key.mod & SDL_KMOD_CAPS) && (key >= 'a' && key <= 'z')) {
        key -= 32;  // 小写转大写
      }
      char c[2] = {0, 0};
      c[0] = key;
      e.edit.text = c;
      Event(&e);
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (event->button.button == SDL_BUTTON_RIGHT) {
        if (active) {
          const SDL_Point p = {
              static_cast<int>(Window::mouse_pos_.x),
              static_cast<int>(Window::mouse_pos_.y),
          };
          if (SDL_PointInRect(&p, &this->r)) {
            OpenInputContextMenu(*this, {static_cast<float>(p.x),
                                         static_cast<float>(p.y)});
          }
        }
        break;
      }
      if (event->button.button != SDL_BUTTON_LEFT) break;
      // 普通点击是新的插入点：先清掉旧的选区/锚点。mousedown 后把锚点留在
      // cur_next，拖动时移动 cur（活动端），Shift+方向键也沿用这个模型。
      cur_next = std::nullopt;
      SDL_Point p = {
          static_cast<int>(Window::mouse_pos_.x),
          static_cast<int>(Window::mouse_pos_.y),
      };
      if (SDL_PointInRect(&p, &this->r)) {
        Active();
        typing_group_ = false;
        auto dx = p.x - this->r.x;
        Freetype::LoadSize(font_size);
        auto text_w = Freetype::LoadW(this->text);
        int new_cur = static_cast<int>(this->text.length());
        if (dx < text_w) {
          auto w = 0;
          for (int i = 0; i < static_cast<int>(this->text.length()); i++) {
            auto c = this->text[i];
            auto cw = Freetype::LoadW({c});
            if (w <= dx && dx <= cw + w) {
              new_cur = i;
              break;
            }
            w += cw;
          }
        }
        cur = new_cur;
        cur_next = cur;
        break;
      }
      Close();
      r = true;
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      if ((event->motion.state & SDL_BUTTON_LMASK) != 0 && active) {
        SDL_Point p = {
            static_cast<int>(Window::mouse_pos_.x),
            static_cast<int>(Window::mouse_pos_.y),
        };
        if (SDL_PointInRect(&p, &this->r)) {
          auto dx = p.x - this->r.x;
          Freetype::LoadSize(font_size);
          auto text_w = Freetype::LoadW(this->text);
          int new_cur = static_cast<int>(this->text.length());
          if (dx < text_w) {
            auto w = 0;
            for (int i = 0; i < static_cast<int>(this->text.length()); i++) {
              auto c = this->text[i];
              auto cw = Freetype::LoadW({c});
              if (w <= dx && dx <= cw + w) {
                new_cur = i;
                break;
              }
              w += cw;
            }
          }
          const int anchor = cur_next.value_or(cur);
          cur_next = anchor;
          cur = new_cur;
          typing_group_ = false;
        }
      }
      break;
    }
    default:
      break;
  }
  RememberHistoryState(*this);
  return r;
}

}  // namespace sdlms
