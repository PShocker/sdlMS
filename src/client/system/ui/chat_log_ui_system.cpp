#include "src/client/system/ui/chat_log_ui_system.h"

#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/chat_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/text_game_instance.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/component/scroll.h"
#include "src/client/system/ui/option_ui_system.h"
#include "src/client/system/ui/statusbar_ui_system.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <flat_map>
#include <format>
#include <vector>

namespace sdlms {

namespace {

// ---- maplegd ChatLogView 版式（src/ui/chat_log_view.gd） ----
// 窗口宽 566，左边 x=4（CHAT_LOG_LEFT）；背景底边落在状态栏 y=7
// （CHAT_LOG_BOTTOM），但行/滚动条只到 y=5：状态栏的边框从 y=5 起不透明，
// 日志窗画在状态栏之下，多出的 2px 背景会被状态栏白条盖住（maplegd
// ChatLogView 被 move_child 到状态栏子节点最底层）。背景高度按整行取
// （最多 82，默认字号下是 5 行 x 14 = 70）；行高 = 字号 + 2，行从背景顶部
// 开始往下排；文字左边 9、宽 525（右到 534）。
constexpr float kLogLeft = 4.0f;
constexpr float kLogBottom = 7.0f;
constexpr float kLogContentBottom = 5.0f;
constexpr float kLogWidth = 566.0f;
constexpr float kLogMaxHeight = 82.0f;
constexpr float kLogTextLeft = 9.0f;
constexpr float kLogTextWidth = 525.0f;
constexpr float kLogScrollLeft = 551.0f;

float LogRowHeight() {
  return static_cast<float>(ChatLogUiSystem::chat_font_size_) + 2.0f;
}

int LogVisibleLines() {
  return std::max(1, static_cast<int>(kLogMaxHeight / LogRowHeight()));
}

// 背景/滚动条高度：整行高度，避免最底下一行下面还露出半行背景。
float LogHeight() {
  return static_cast<float>(LogVisibleLines()) * LogRowHeight();
}

// 聊天记录内容/滚动条的顶边（base_y = 状态栏顶边）。内容底边在
// kLogContentBottom，背景再多铺 2px 到 kLogBottom。
float LogTop(float base_y) {
  return base_y + kLogContentBottom - LogHeight();
}

// 当前页在日志里的首行和可见行数。
struct LogPage {
  int start = 0;
  int count = 0;
};

LogPage LoadLogPage(int total) {
  const int visible = LogVisibleLines();
  const int max_page = std::max(0, total - visible);
  const int page = std::clamp(ChatLogUiSystem::page_, 0, max_page);
  const int end = total - page;
  LogPage out;
  out.start = std::max(0, end - visible);
  out.count = end - out.start;
  return out;
}

}  // namespace

static std::vector<std::u16string> WrapChatLine(const std::u16string& str) {
  constexpr float kMaxWidth = kLogTextWidth;
  std::vector<std::u16string> lines;
  std::u16string line;
  float width = 0;
  for (auto c : str) {
    if (c == u'\r') {
      continue;
    }
    if (c == u'\n') {
      lines.push_back(line);
      line.clear();
      width = 0;
      continue;
    }
    const float cw = Freetype::LoadW(std::u16string(1, c));
    if (!line.empty() && width + cw > kMaxWidth) {
      lines.push_back(line);
      line.clear();
      width = 0;
    }
    line.push_back(c);
    width += cw;
  }
  if (!line.empty() || lines.empty()) {
    lines.push_back(line);
  } 
  return lines;
}

std::vector<std::u16string> ChatLogUiSystem::LoadChatLines() {
  Freetype::LoadSize(chat_font_size_);
  const bool timed = OptionUiSystem::AppliedValue(
                         static_cast<uint8_t>(
                             OptionUiSystem::TabEnum::kSocial),
                         u"chatTimeStamp") != 0;
  std::vector<std::u16string> lines;
  line_types_.clear();
  for (const auto& chat : ChatGameInstance::chats_) {
    // 系统提示（095 CHATLOG_ADD type 7）没有发送者，不带“名字:”前缀。
    auto str = chat.type == GameChatEnum::kSystem
                   ? chat.text
                   : chat.owner + u":" + chat.text;
    if (timed && chat.time != 0) {
      // maplegd chat_log.gd:101 的格式："[%02d:%02d] "。
      const std::time_t seconds =
          static_cast<std::time_t>(chat.time / 1000);
      const std::tm* local = std::localtime(&seconds);
      if (local != nullptr) {
        char buffer[16] = {};
        const int length =
            std::snprintf(buffer, sizeof buffer, "[%02d:%02d] ", local->tm_hour,
                          local->tm_min);
        if (length > 0) {
          str = std::u16string(buffer, buffer + length) + str;
        }
      }
    }
    auto wrapped = WrapChatLine(str);
    for (auto& line : wrapped) {
      lines.push_back(std::move(line));
      line_types_.push_back(chat.type);
    }
  }
  return lines;
}

void ChatLogUiSystem::RenderChats() {
  const auto lines = LoadChatLines();
  // 行高跟字号走（maplegd 是字高 + 2）；日志区铺满 82px，字号越大行数越少。
  const float row_height = LogRowHeight();
  const int visible_lines = LogVisibleLines();
  const int total = static_cast<int>(lines.size());
  const int max_page = std::max(0, total - visible_lines);
  page_ = std::clamp(page_, 0, max_page);

  auto screen_w = CameraGameInstance::camera_.w;
  auto screen_h = CameraGameInstance::camera_.h;
  auto base_x = (screen_w - 808) / 2;
  auto base_y = (screen_h - 73);
  const LogPage page = LoadLogPage(total);
  const float log_top = LogTop(base_y);
  const float text_x = base_x + kLogLeft + kLogTextLeft;
  Freetype::LoadSize(chat_font_size_);
  for (int i = 0; i < page.count; ++i) {
    const int line = page.start + i;
    const float row_top = log_top + static_cast<float>(i) * row_height;
    // DrawStr 的 y 是行盒顶部：字形顶部比它高约 4px（maplegd 的文字格从
    // 行顶 -1 开始），所以行盒 y 取 row_top - 2。
    const float y = row_top - 2.0f;
    if (line == selected_line_) {
      SDL_SetRenderDrawBlendMode(Window::renderer_, SDL_BLENDMODE_BLEND);
      SDL_SetRenderDrawColor(Window::renderer_, 70, 110, 180, 150);
      SDL_FRect select_rect{
          base_x + kLogLeft + 7.0f,
          row_top,
          541.0f,
          row_height,
      };
      Window::FillRect(&select_rect);
    }
    const GameChatColor color =
        ChatColor(line_types_[static_cast<size_t>(line)]);
    Freetype::LoadColor(color.r, color.g, color.b, 255);
    Freetype::DrawStr(lines[static_cast<size_t>(line)], text_x, y,
                      kLogTextWidth, 1.1);
  }
}

void ChatLogUiSystem::RenderBackgrnd() {
  auto screen_w = CameraGameInstance::camera_.w;
  auto screen_h = CameraGameInstance::camera_.h;
  auto base_x = (screen_w - 808) / 2;
  auto base_y = (screen_h - 73);
  static auto chatbackgrnd1 = WzResource::LoadTexture(
      WzResource::ui_->find(u"StatusBar.img/chat/canvas:chatbackgrnd1"));
  if (chatbackgrnd1 == nullptr) {
    return;
  }
  // maplegd 的日志窗背景从内容顶铺到状态栏 y=7，但行和滚动条只到 y=5；
  // 多出来的 2px 会画在状态栏白条下面（日志窗整体在状态栏之下）。
  SDL_FRect pos_rect{base_x + kLogLeft, LogTop(base_y), kLogWidth,
                     LogHeight() + (kLogBottom - kLogContentBottom)};

  Window::Render(chatbackgrnd1, nullptr, &pos_rect);
}

bool ChatLogUiSystem::Render() {
  RenderBackgrnd();
  RenderChats();
  RenderUI();
  return true;
}

void ChatLogUiSystem::Open() {
  // maplegd 的 ChatLogView 是状态栏子节点中最底层的一个（move_child(view, 0)）：
  // 日志背景/内容画在状态栏之下，状态栏的白条和顶部边框盖住日志窗底部多出的
  // 2px 背景，避免日志背景压到聊天输入条上。
  auto it =
      std::ranges::find(System::render_systems_, &StatusbarUiSystem::Render);
  if (it != System::render_systems_.end()) {
    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
  }
}

void ChatLogUiSystem::Close() {
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
}

void ChatLogUiSystem::Reset() {
  line_types_.clear();
  page_ = 0;
  selected_line_ = -1;
}

void ChatLogUiSystem::Toggle() {
  auto fn = &Render;
  if (std::ranges::contains(System::render_systems_, fn)) {
    Close();
  } else {
    Open();
  }
}

bool ChatLogUiSystem::CursorIn() {
  auto screen_w = CameraGameInstance::camera_.w;
  auto screen_h = CameraGameInstance::camera_.h;
  auto base_x = (screen_w - 808) / 2;
  auto base_y = (screen_h - 73);
  SDL_FRect rect{
      base_x + kLogLeft,
      LogTop(base_y),
      kLogWidth,
      LogHeight(),
  };
  return SDL_PointInRectFloat(&Window::mouse_pos_, &rect);
}

UIComponents& ChatLogUiSystem::GetComponent() {
  components_.clear();
  const int total = static_cast<int>(LoadChatLines().size());
  const int visible = LogVisibleLines();
  const int max_page = std::max(0, total - visible);
  page_ = std::clamp(page_, 0, max_page);
  const uint32_t first = static_cast<uint32_t>(max_page - page_);
  auto cursor_in = CursorGameInstance::cursor_ui_;
  auto screen_w = CameraGameInstance::camera_.w;
  auto screen_h = CameraGameInstance::camera_.h;
  auto base_x = (screen_w - 808) / 2;
  auto base_y = (screen_h - 73);
  bool top = cursor_in == Render && !CursorGameInstance::modal_overlay_;
  // 展开的聊天记录窗用自己的滚动条素材（CW 把聊天条素材拆到了 ChatLog.img，
  // 095 里 scroll 也在 ChatLog.img/scroll，部件名与 Basic.img/VScr4 一致）。
  Scroll scroll(first, total, static_cast<int32_t>(LogHeight()),
                static_cast<uint32_t>(visible), u"ChatLog.img/scroll");
  scroll.pos = {base_x + kLogLeft + kLogScrollLeft, LogTop(base_y)};
  scroll.top = top;
  components_.push_back(scroll);
  return components_;
}

bool ChatLogUiSystem::EventUI(SDL_Event* event) {
  const int total = static_cast<int>(LoadChatLines().size());
  const int max_page = std::max(0, total - LogVisibleLines());
  for (auto& component : GetComponent()) {
    if (auto* scroll = std::get_if<Scroll>(&component)) {
      auto first = scroll->Click();
      page_ = max_page - static_cast<int>(first);
    }
  }
  return false;
}

bool ChatLogUiSystem::Event(SDL_Event* event) {
  static int vscroll_drag = -1;
  bool r = true;
  switch (event->type) {
    case SDL_EVENT_KEY_DOWN: {
      if (!StatusbarUiSystem::chat_.active &&
          (event->key.mod & SDL_KMOD_CTRL) &&
          event->key.scancode == SDL_SCANCODE_C) {
        auto lines = LoadChatLines();
        std::u16string copied;
        if (selected_line_ >= 0 &&
            selected_line_ < static_cast<int>(lines.size())) {
          copied = lines[selected_line_];
        } else {
          const int total = static_cast<int>(lines.size());
          const LogPage page = LoadLogPage(total);
          for (int i = 0; i < page.count; i++) {
            if (!copied.empty()) {
              copied.push_back(u'\n');
            }
            copied += lines[static_cast<size_t>(page.start + i)];
          }
        }
        if (!copied.empty()) {
          auto utf8 = TextGameInstance::LoadU8str(copied);
          SDL_SetClipboardText(utf8.c_str());
        }
        r = false;
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        if (CursorGameInstance::cursor_ui_ == Render) {
          auto screen_w = CameraGameInstance::camera_.w;
          auto screen_h = CameraGameInstance::camera_.h;
          auto base_x = (screen_w - 808) / 2;
          auto base_y = (screen_h - 73);
          auto lines = LoadChatLines();
          const int total = static_cast<int>(lines.size());
          const LogPage page = LoadLogPage(total);
          const float text_x = base_x + kLogLeft + kLogTextLeft;
          if (event->button.x >= text_x &&
              event->button.x < text_x + kLogTextWidth) {
            const int slot = static_cast<int>(
                (event->button.y - LogTop(base_y)) / LogRowHeight());
            if (slot >= 0 && slot < page.count) {
              selected_line_ = page.start + slot;
            }
          }
          DispatchScrollDragStart(GetComponent(), vscroll_drag,
                                  {event->button.x, event->button.y});
        }
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        if (CursorGameInstance::cursor_ui_ == Render) {
          r = !EventUI(event);
        }
        vscroll_drag = -1;
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      if (vscroll_drag >= 0) {
        const int total = static_cast<int>(LoadChatLines().size());
        const int max_page = std::max(0, total - LogVisibleLines());
        int first = max_page - std::clamp(page_, 0, max_page);
        uint32_t val = static_cast<uint32_t>(std::max(first, 0));
        if (DispatchScrollDragMove(GetComponent(), vscroll_drag,
                                   {event->motion.x, event->motion.y}, val)) {
          page_ = max_page - static_cast<int>(val);
        }
      }
      break;
    }
    case SDL_EVENT_MOUSE_WHEEL: {
      if (CursorGameInstance::cursor_ui_ != Render ||
          !ChatLogUiSystem::CursorIn()) {
        break;
      }
      const int total = static_cast<int>(LoadChatLines().size());
      const int max_page = std::max(0, total - LogVisibleLines());
      if (event->wheel.integer_y > 0) {
        page_ = std::min(max_page, page_ + 1);
      } else if (event->wheel.integer_y < 0) {
        page_ = std::max(0, page_ - 1);
      }
      break;
    }
    default: {
      break;
    }
  }

  return r;
}

}  // namespace sdlms
