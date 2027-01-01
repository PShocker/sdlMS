#pragma once

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_pixels.h>
#include <SDL3/SDL_rect.h>

#include <bitset>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

// A single-line text field with selection, cursor blinking and IME support.
//
// The owning UI stores the component, calls Active()/Close() to switch focus
// and forwards events to Event(); Render() draws the field at an offset.
struct TextInput {
  int max_size;
  std::u16string text;
  std::u16string composition;
  bool disable = false;
  bool active = false;
  SDL_Rect r;
  SDL_FPoint pos = {5, 5};  // render offset added to `r`

  SDL_Color font_color;
  SDL_Color cur_color = {255, 255, 255, 255};
  int font_size;
  // 文字垂直方向的微调（负数上移），用于对齐不同素材的输入框
  int y_offset = 0;
  // `cur` is the caret / active end of a selection. `cur_next`, when set and
  // different, is the fixed selection anchor. A mouse-down stores the anchor
  // here even before a drag (equal to cur = no visible selection), so
  // Shift+arrows and mouse drags both move the same active end.
  mutable int cur = 0;
  mutable std::optional<int> cur_next = std::nullopt;

  enum TextInputType : size_t {
    kDigit = 0,   // 第0位：允许数字
    kLetter = 1,  // 第1位：允许字母
    kSymbol = 2,  // 第2位：允许符号
    kIme = 3,     // 第3位：允许中文
    kAscii = 4,   // 第4位：只允许可打印 ASCII（32..126，CW 的输入规则）
    kCount,
  };
  std::bitset<kCount> type;

  // Undo/redo history.  A state is the committed text and caret/selection
  // before an edit.  `typing_group_` lets a run of ordinary text input be
  // undone as one step, while navigation and edits such as paste/delete start
  // a new step.  tracked_state_ is the last state seen by Event(); if a caller
  // changes text/cur directly (chat history, clearing after send, ...), the
  // old history is discarded on the next event instead of restoring stale
  // text into the field.
  struct HistoryState {
    std::u16string text;
    int cur = 0;
    std::optional<int> cur_next = std::nullopt;
  };
  std::vector<HistoryState> undo_stack_;
  std::vector<HistoryState> redo_stack_;
  bool typing_group_ = false;
  std::optional<HistoryState> tracked_state_;

  // Leaves the field focused and closes its IME composition.
  void Close();

  // Focuses the field and starts IME input when the field allows it.
  void Active();

  // Draws the field content at `r` offset by `pos`.
  void Render() const;

  // Handles one event for this field; returns true when a click fell outside.
  bool Event(SDL_Event* event);

  // True while a right-click editing menu is visible.  UI systems can use
  // this after forwarding a right-button press to consume that event.
  static bool ContextMenuIsOpen();
};

}  // namespace sdlms
