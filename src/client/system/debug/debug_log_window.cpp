#include "src/client/system/debug/debug_log_window.h"
#include "src/client/system/input/keyboard_input_system.h"
#include "src/client/window/window.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace sdlms {

namespace {

constexpr size_t kMaxLogLines = 1000;
constexpr int kLogicalWidth = 960;
constexpr int kLogicalHeight = 600;
constexpr int kMargin = 8;
constexpr int kLineHeight = SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE + 4;
constexpr int kHeaderHeight = 18;
constexpr int kFooterHeight = 18;

struct LogLine {
  std::string text;
  SDL_LogPriority priority = SDL_LOG_PRIORITY_INFO;
};

std::mutex g_mutex;
std::deque<LogLine> g_lines;
// 0 = 跟随最新；>0 = 从最新处向上滚了多少行。
int g_scroll = 0;

#ifndef _WIN32
SDL_LogOutputFunction g_previous_output = nullptr;
void* g_previous_userdata = nullptr;
#endif
bool g_installed = false;

SDL_Window* g_window = nullptr;
SDL_Renderer* g_renderer = nullptr;
SDL_WindowID g_window_id = 0;
bool g_visible = false;

const char* PriorityTag(SDL_LogPriority priority) {
  switch (priority) {
    case SDL_LOG_PRIORITY_VERBOSE:
      return "V";
    case SDL_LOG_PRIORITY_DEBUG:
      return "D";
    case SDL_LOG_PRIORITY_INFO:
      return "I";
    case SDL_LOG_PRIORITY_WARN:
      return "W";
    case SDL_LOG_PRIORITY_ERROR:
      return "E";
    case SDL_LOG_PRIORITY_CRITICAL:
      return "C";
    default:
      return "?";
  }
}

// SDL 的 debug font 只覆盖 ASCII；把 UTF-8 的非 ASCII 码点替换成 '?'，
// 避免中文路径/错误文字被拆成乱码字节。
std::string AsciiForDebugFont(const char* text) {
  std::string out;
  if (text == nullptr) {
    return out;
  }
  const auto* p = reinterpret_cast<const unsigned char*>(text);
  while (*p != 0) {
    const unsigned char c = *p;
    if (c < 0x20) {
      if (c == '\t') {
        out += "  ";
      }
      ++p;
      continue;
    }
    if (c < 0x80) {
      out.push_back(static_cast<char>(c));
      ++p;
      continue;
    }
    int extra = 1;
    if ((c & 0xE0) == 0xC0) {
      extra = 1;
    } else if ((c & 0xF0) == 0xE0) {
      extra = 2;
    } else if ((c & 0xF8) == 0xF0) {
      extra = 3;
    }
    out.push_back('?');
    for (int i = 0; i < extra && p[1] != 0; ++i) {
      ++p;
    }
    ++p;
  }
  return out;
}

void AppendLogLine(SDL_LogPriority priority, const std::string& text) {
  std::lock_guard lock(g_mutex);
  const std::string prefix = std::string("[") + PriorityTag(priority) + "] ";
  g_lines.push_back(LogLine{prefix + text, priority});
  if (g_lines.size() > kMaxLogLines) {
    g_lines.pop_front();
  }
  if (g_scroll > 0) {
    ++g_scroll;
  }
}

void SDLCALL LogOutput(void*, int category, SDL_LogPriority priority,
                       const char* message) {
  if (message != nullptr) {
    const std::string text = AsciiForDebugFont(message);
    size_t start = 0;
    while (start <= text.size()) {
      const size_t end = text.find('\n', start);
      AppendLogLine(priority,
                    text.substr(start, end == std::string::npos
                                           ? std::string::npos
                                           : end - start));
      if (end == std::string::npos) {
        break;
      }
      start = end + 1;
    }
  }
#ifdef _WIN32
  // FreeConsole 只解除控制台控制事件；SDL 的默认输出还会写继承的
  // stdout/stderr 句柄。这里不再转发给默认输出，只保留 OutputDebugString，
  // 日志在 F12 窗口和 DebugView 可见，原终端不再收到。
  if (message != nullptr) {
    OutputDebugStringA(message);
    OutputDebugStringA("\n");
  }
#else
  if (g_previous_output != nullptr) {
    g_previous_output(g_previous_userdata, category, priority, message);
  }
#endif
}

bool EnsureWindow() {
  if (g_window != nullptr && g_renderer != nullptr) {
    return true;
  }
  g_window = SDL_CreateWindow(
      "sdlMS Debug Log - PrtSc", 960, 600,
      SDL_WINDOW_UTILITY | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN);
  if (g_window == nullptr) {
    return false;
  }
  g_window_id = SDL_GetWindowID(g_window);
  g_renderer = SDL_CreateRenderer(g_window, SDL_SOFTWARE_RENDERER);
  if (g_renderer == nullptr) {
    SDL_DestroyWindow(g_window);
    g_window = nullptr;
    g_window_id = 0;
    return false;
  }
  SDL_SetWindowMinimumSize(g_window, 480, 240);
  SDL_SetRenderLogicalPresentation(g_renderer, kLogicalWidth, kLogicalHeight,
                                   SDL_LOGICAL_PRESENTATION_LETTERBOX);
  return true;
}

void DrawLogWindow() {
  if (g_renderer == nullptr || !g_visible) {
    return;
  }
  SDL_SetRenderDrawColor(g_renderer, 12, 16, 22, 255);
  SDL_RenderClear(g_renderer);

  std::vector<LogLine> visible;
  size_t total = 0;
  {
    std::lock_guard lock(g_mutex);
    total = g_lines.size();
    const int visible_lines =
        std::max(1, (kLogicalHeight - kHeaderHeight - kFooterHeight -
                     2 * kMargin) /
                        kLineHeight);
    const int max_scroll =
        std::max(0, static_cast<int>(total) - visible_lines);
    g_scroll = std::clamp(g_scroll, 0, max_scroll);
    const int start =
        std::max(0, static_cast<int>(total) - visible_lines - g_scroll);
    const int end =
        std::min(static_cast<int>(total), start + visible_lines);
    visible.assign(g_lines.begin() + start, g_lines.begin() + end);
  }

  SDL_SetRenderDrawColor(g_renderer, 120, 220, 255, 255);
  char header[160];
  std::snprintf(header, sizeof(header),
                "sdlMS debug log (SDL_Log)   lines %zu   scroll %d",
                total, g_scroll);
  SDL_RenderDebugText(g_renderer, static_cast<float>(kMargin),
                      static_cast<float>(kMargin), header);

  int y = kMargin + kHeaderHeight;
  for (const auto& line : visible) {
    switch (line.priority) {
      case SDL_LOG_PRIORITY_ERROR:
      case SDL_LOG_PRIORITY_CRITICAL:
        SDL_SetRenderDrawColor(g_renderer, 255, 110, 110, 255);
        break;
      case SDL_LOG_PRIORITY_WARN:
        SDL_SetRenderDrawColor(g_renderer, 255, 215, 100, 255);
        break;
      case SDL_LOG_PRIORITY_VERBOSE:
      case SDL_LOG_PRIORITY_DEBUG:
        SDL_SetRenderDrawColor(g_renderer, 160, 185, 165, 255);
        break;
      default:
        SDL_SetRenderDrawColor(g_renderer, 225, 230, 235, 255);
        break;
    }
    std::string text = line.text;
    constexpr size_t kMaxChars =
        (kLogicalWidth - 2 * kMargin) / SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE;
    if (text.size() > kMaxChars) {
      text.resize(kMaxChars - 1);
      text.push_back('.');
    }
    SDL_RenderDebugText(g_renderer, static_cast<float>(kMargin),
                        static_cast<float>(y), text.c_str());
    y += kLineHeight;
  }

  SDL_SetRenderDrawColor(g_renderer, 130, 140, 150, 255);
  SDL_RenderDebugText(g_renderer, static_cast<float>(kMargin),
                      static_cast<float>(kLogicalHeight - kFooterHeight),
                      "PrtSc: hide/show   Wheel: scroll   Close: hide");
  SDL_RenderPresent(g_renderer);
}

void Hide() {
  g_visible = false;
  if (g_window != nullptr) {
    SDL_HideWindow(g_window);
  }
  // 与模态 UI 一致：关闭时也清掉按键状态，避免残留方向输入继续驱动角色。
  KeyboardInputSystem::Reset();
}

void SuppressGameMouse() {
  Window::mouse_pos_ = Window::kOutsideMousePos;
  Window::mouse_state_ = 0;
  if (!SDL_CursorVisible()) {
    SDL_ShowCursor();
  }
}

}  // namespace

void DebugLogWindow::Init() {
  if (g_installed) {
    return;
  }
#ifndef _WIN32
  SDL_GetLogOutputFunction(&g_previous_output, &g_previous_userdata);
#endif
  SDL_SetLogOutputFunction(LogOutput, nullptr);
  g_installed = true;
  AppendLogLine(SDL_LOG_PRIORITY_INFO,
                "debug log window ready; PrtSc shows/hides this window");
}

void DebugLogWindow::Toggle() {
  if (!g_visible) {
    if (!EnsureWindow()) {
      return;
    }
    {
      std::lock_guard lock(g_mutex);
      g_scroll = 0;
    }
    g_visible = true;
    SDL_ShowWindow(g_window);
    SDL_RaiseWindow(g_window);
    // 调试日志窗显示后会成为键盘焦点窗口。它与模态 UI 一样会吞掉原窗口的
    // key-up；若不清空已按下的方向/动作输入，移动中的角色会一直朝原方向走。
    KeyboardInputSystem::Reset();
  } else {
    Hide();
  }
}

bool DebugLogWindow::HandleEvent(const SDL_Event& event) {
  switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
      if (event.key.scancode == SDL_SCANCODE_PRINTSCREEN) {
        if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
          Toggle();
        }
        return true;
      }
      if (g_visible && event.key.windowID == g_window_id) {
        return true;
      }
      break;
    }
    case SDL_EVENT_MOUSE_WHEEL: {
      if (g_visible && event.wheel.windowID == g_window_id) {
        SuppressGameMouse();
        std::lock_guard lock(g_mutex);
        int delta = event.wheel.integer_y;
        if (delta == 0 && event.wheel.y != 0.0f) {
          delta = event.wheel.y > 0.0f ? 1 : -1;
        }
        g_scroll = std::max(0, g_scroll + delta);
        return true;
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      if (g_visible && event.motion.windowID == g_window_id) {
        SuppressGameMouse();
        return true;
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (g_visible && event.button.windowID == g_window_id) {
        SuppressGameMouse();
        return true;
      }
      break;
    }
    case SDL_EVENT_TEXT_INPUT: {
      if (g_visible && event.text.windowID == g_window_id) {
        return true;
      }
      break;
    }
    case SDL_EVENT_TEXT_EDITING: {
      if (g_visible && event.edit.windowID == g_window_id) {
        return true;
      }
      break;
    }
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED: {
      if (event.window.windowID == g_window_id) {
        Hide();
        return true;
      }
      break;
    }
    case SDL_EVENT_WINDOW_MOUSE_LEAVE: {
      if (g_visible && event.window.windowID == g_window_id) {
        return true;
      }
      break;
    }
    default: {
      break;
    }
  }
  return false;
}

void DebugLogWindow::Render() { DrawLogWindow(); }

}  // namespace sdlms
