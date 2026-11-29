#include "src/client/system/ui/component/text_input.h"

#include "src/client/game_instance/text_game_instance.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"

#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_scancode.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>

namespace sdlms {

void TextInput::Close() {
  active = false;
  if (type.test(kIme)) {
    SDL_StopTextInput(SDL_GetKeyboardFocus());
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
  // 文本与光标在输入框内垂直居中（原来固定 +2 会顶到框底）。
  // DrawLine 的 y 是行盒顶部，字形落在 [y+lh-bearing, y+lh]，
  // 只按行盒居中文字会偏低，这里对文字做一次光学补偿；
  // 光标则按“字形高度”在框内居中（不跟着文字一起上移）。
  // 文字按底部对齐：字形底边贴住输入框下边（only 1px 内边距）。
  const float optical = std::floor(line_height * 0.13f + 0.5f);
  const float draw_y = rect_y +
                       (static_cast<float>(r.h) - line_height) * 0.5f -
                       optical;
  const float caret_h = std::max(4.0f, std::min(line_height - 4.0f,
                                                static_cast<float>(r.h)));
  const float caret_y = rect_y + (static_cast<float>(r.h) - caret_h) * 0.5f;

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
  const bool has_selection = cur_next.has_value();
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
          SDL_RenderFillRect(Window::renderer_, &cursor_rect);
        }
      }
      // 可选：当光标在显示区域外时，在边缘显示指示符
      else if (cursor_display_pos < 0) {
        // 光标在左侧被裁剪，在左边缘显示小标记
        SDL_FRect cursor_rect = {rect_x, caret_y, 2.0f, caret_h};
        SDL_SetRenderDrawColor(Window::renderer_, cur_color.r,
                               cur_color.g, cur_color.b,
                               cur_color.a);
        SDL_RenderFillRect(Window::renderer_, &cursor_rect);
      } else if (cursor_display_pos > static_cast<int>(display_text.length())) {
        // 光标在右侧被裁剪，在右边缘显示小标记
        SDL_FRect cursor_rect = {rect_x + max_width - 2.0f, caret_y, 2.0f,
                                 caret_h};
        SDL_SetRenderDrawColor(Window::renderer_, cur_color.r,
                               cur_color.g, cur_color.b,
                               cur_color.a);
        SDL_RenderFillRect(Window::renderer_, &cursor_rect);
      }
    }
  }

  // ============================================================
  // 6. 文本渲染配置
  // ============================================================
  Freetype::LoadAligned(true);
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
      SDL_RenderFillRect(Window::renderer_, &sel_rect);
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
  Freetype::LoadAligned(false);
  Freetype::LoadBold(false);
}

bool TextInput::Event(SDL_Event* event) {
  bool r = false;
  switch (event->type) {
    case SDL_EVENT_TEXT_EDITING: {
      auto text = event->edit.text;
      if (text[0] != '\0') {
        composition = TextGameInstance::LoadU16str(text);
      } else {
        composition = u"";
      }
      break;
    }
    case SDL_EVENT_TEXT_INPUT: {
      if (this->text.length() >= max_size) {
        break;
      }
      auto text = event->edit.text;
      auto cur0 = this->text.length();
      auto str1 = this->text.substr(0, this->cur);
      auto str2 = TextGameInstance::LoadU16str(text);
      auto str3 = this->text.substr(this->cur);
      if (cur_next.has_value()) {
        auto min_index = std::min(this->cur, cur_next.value());
        auto max_index = std::max(this->cur, cur_next.value());
        this->text.replace(min_index, max_index - min_index, str2);
        this->cur = min_index + str2.size();
        cur_next = std::nullopt;
        this->text = this->text.substr(0, max_size);
      } else {
        this->text = str1 + str2 + str3;
        this->text = this->text.substr(0, max_size);
        auto cur1 = this->text.length();
        this->cur += cur1 - cur0;
      }
      break;
    }
    case SDL_EVENT_KEY_DOWN: {
      if (active == false) {
        break;
      }
      auto scan_code = event->key.scancode;
      if (event->key.mod & SDL_KMOD_CTRL) {
        switch (scan_code) {
          case SDL_SCANCODE_C: {
            int begin = 0;
            int end = static_cast<int>(text.size());
            if (cur_next.has_value()) {
              begin = std::min(cur, *cur_next);
              end = std::max(cur, *cur_next);
            }
            auto copied = text.substr(begin, end - begin);
            auto utf8 = TextGameInstance::LoadU8str(copied);
            SDL_SetClipboardText(utf8.c_str());
            break;
          }
          case SDL_SCANCODE_V: {
            char* clip = SDL_GetClipboardText();
            if (clip == nullptr) {
              break;
            }
            std::string paste = clip;
            SDL_free(clip);

            // 按输入框允许的类型校验粘贴内容；任意字符不合法则整次跳过。
            auto source = TextGameInstance::LoadU16str(paste.c_str());
            std::u16string filtered;
            bool valid = true;
            for (auto c : source) {
              if (c == u'\r' || c == u'\n') {
                if (!type.test(kIme)) {
                  valid = false;
                  break;
                }
                filtered.push_back(u' ');
                continue;
              }
              if (type.test(kIme)) {
                if (c < u' ') {
                  valid = false;
                  break;
                }
                filtered.push_back(c);
                continue;
              }
              const bool digit = c >= u'0' && c <= u'9';
              const bool letter = (c >= u'A' && c <= u'Z') ||
                                  (c >= u'a' && c <= u'z');
              if (digit) {
                if (!type.test(kDigit)) {
                  valid = false;
                  break;
                }
              } else if (letter) {
                if (!type.test(kLetter)) {
                  valid = false;
                  break;
                }
              } else if (!type.test(kSymbol)) {
                valid = false;
                break;
              }
              filtered.push_back(c);
            }
            if (!valid || filtered.empty()) {
              break;
            }
            auto paste_text = TextGameInstance::LoadU8str(filtered);
            SDL_Event e{};
            e.type = SDL_EVENT_TEXT_INPUT;
            e.edit.text = paste_text.c_str();
            Event(&e);
            break;
          }
          case SDL_SCANCODE_A: {
            cur = 0;
            cur_next = static_cast<int>(text.size());
            break;
          }
          default: {
            break;
          }
        }
        break;
      }
      switch (scan_code) {
        case SDL_SCANCODE_LEFT: {
          cur--;
          cur = std::clamp(cur, 0, (int)text.length());
          break;
        }
        case SDL_SCANCODE_RIGHT: {
          cur++;
          cur = std::clamp(cur, 0, (int)text.length());
          break;
        }
        case SDL_SCANCODE_BACKSPACE: {
          // 全选时 cur 可能是 0；不能再用 cur > 0 作为前置条件。
          if (active && !text.empty() &&
              (cur_next.has_value() || cur > 0)) {
            if (cur_next.has_value()) {
              auto cur_min = std::min(cur, cur_next.value());
              auto cur_max = std::max(cur, cur_next.value());
              text.erase(cur_min, cur_max - cur_min);
              cur = cur_min;
              cur_next = std::nullopt;
            } else if (cur < text.length()) {
              text.erase(cur - 1, 1);
              cur--;
            } else {
              text.pop_back();
              cur--;
            }
          }
          break;
        }
        default: {
          SDL_Keycode key =
              SDL_GetKeyFromScancode(event->key.scancode, event->key.mod, true);
          // 过滤
          bool digit = (key >= SDLK_0 && key <= SDLK_9);
          bool letter = (key >= SDLK_A && key <= SDLK_Z);
          bool symbol = !digit && !letter;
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
          SDL_Event e;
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
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        SDL_Point p = {
            static_cast<int>(Window::mouse_pos_.x),
            static_cast<int>(Window::mouse_pos_.y),
        };
        cur_next = std::nullopt;
        if (SDL_PointInRect(&p, &this->r)) {
          Active();
          auto dx = p.x - this->r.x;
          Freetype::LoadSize(font_size);
          auto text_w = Freetype::LoadW(this->text);
          if (dx >= text_w) {
            cur = this->text.length();
            break;
          }
          auto w = 0;
          for (int i = 0; i < this->text.length(); i++) {
            auto c = this->text[i];
            auto cw = Freetype::LoadW({c});
            if (w <= dx && dx <= cw + w) {
              cur = i;
              break;
            }
            w += cw;
          }
        } else {
          Close();
          r = true;
        }
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      if (event->motion.state & SDL_BUTTON_LMASK) {
        if (active) {
          SDL_Point p = {
              static_cast<int>(Window::mouse_pos_.x),
              static_cast<int>(Window::mouse_pos_.y),
          };
          if (SDL_PointInRect(&p, &this->r)) {
            auto dx = p.x - this->r.x;
            Freetype::LoadSize(font_size);
            auto text_w = Freetype::LoadW(this->text);
            if (dx >= text_w) {
              cur_next = this->text.length();
              break;
            }
            auto w = 0;
            for (int i = 0; i < this->text.length(); i++) {
              auto c = this->text[i];
              auto cw = Freetype::LoadW({c});
              if (w <= dx && dx <= cw + w) {
                cur_next = i;
                break;
              }
              w += cw;
            }
          }
        }
      }
    }
  }
  return r;
}

}  // namespace sdlms
