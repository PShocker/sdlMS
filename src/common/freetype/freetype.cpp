#include "src/common/freetype/freetype.h"

#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/window/window.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <ft2build.h>

#include <cmath>
#include <cstdint>
#include <flat_map>
#include <limits>
#include <string>
#include <vector>
#include FT_FREETYPE_H
#include FT_SYNTHESIS_H  // 这个宏对应 ftsynth.h

namespace sdlms {

namespace {

std::u16string PadId(const std::u16string& digits, size_t width) {
  if (digits.size() >= width) {
    return digits;
  }
  return std::u16string(width - digits.size(), u'0') + digits;
}

uint32_t ParseId(const std::u16string& digits) {
  uint32_t value = 0;
  for (char16_t c : digits) {
    if (c < u'0' || c > u'9') {
      break;
    }
    if (value > (std::numeric_limits<uint32_t>::max() - 9) / 10) {
      break;
    }
    value = value * 10 + static_cast<uint32_t>(c - u'0');
  }
  return value;
}

}  // namespace

void Freetype::LoadSize(uint8_t i) {
  size_ = i;
  FT_Set_Pixel_Sizes(face_, 0, i);
}

void Freetype::LoadColor(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
  color_.r = r;
  color_.g = g;
  color_.b = b;
  color_.a = a;
}

void Freetype::Init() {
  FT_Init_FreeType(&library_);
  FT_New_Face(library_, "./Font/simsun.ttc", 0, &face_);
  FT_Select_Charmap(face_, FT_ENCODING_UNICODE);
  return;
}

float Freetype::LoadCharW(const char16_t c) {
  static std::flat_map<FreetypeCacheKey, float> w_cache;
  FreetypeCacheKey t{
      .c = c,
      .size = size_,
      .bold = bold_,
  };
  if (!w_cache.contains(t)) {
    // 和 DrawChar 一致：加粗的字形要先 embolden，advance 会大 1px 左右，
    // 否则粗体文字量出来的宽度比画出来的窄，后面的字会挤上来。
    FT_Load_Char(face_, c, FT_LOAD_RENDER | FT_LOAD_TARGET_MONO);
    if (bold_) {
      FT_GlyphSlot_Embolden(face_->glyph);
    }
    auto w = face_->glyph->advance.x >> 6;
    w_cache[t] = w;
  }
  return w_cache.at(t);
}

float Freetype::LoadW(const std::u16string& str) {
  float w = 0;
  for (auto c : str) {
    w += LoadCharW(c);
  }
  return w;
}

float Freetype::LoadLh() {
  return face_->size->metrics.height >> 6;
}

float Freetype::LoadAscent() {
  return static_cast<float>(face_->size->metrics.ascender >> 6);
}

float Freetype::LoadDescent() {
  // FreeType 的 descender 是负数（基线下方的距离），这里返回正的距离。
  return static_cast<float>(-(face_->size->metrics.descender >> 6));
}

float Freetype::LoadCh(const std::u16string& str, float w, float h) {
  return DrawCstr(str, 0, 0, w, h, true).height;
}

void Freetype::LoadBold(bool r) {
  bold_ = r;
}

float Freetype::DrawChar(float x, float y, char16_t c) {
  if (c == u'\n') {
    return 0;
  }
  SDL_Texture* texture = nullptr;
  auto line_height = face_->size->metrics.height >> 6;
  float advance = 0;
  int bearing_y = 0;
  FreetypeCacheKey t{
      .c = c,
      .size = size_,
      .bold = bold_,
  };
  if (cache_.contains(t)) {
    auto v = cache_.at(t);
    advance = v.advance;
    bearing_y = v.bearing_y;
    texture = v.texture;
  } else {
    FT_Load_Char(face_, c, FT_LOAD_RENDER | FT_LOAD_TARGET_MONO);
    if (bold_) {
      FT_GlyphSlot_Embolden(face_->glyph);
    }
    auto* bitmap = &face_->glyph->bitmap;
    advance = face_->glyph->advance.x >> 6;
    bearing_y = face_->glyph->metrics.horiBearingY >> 6;
    auto c_width = bitmap->width;
    auto c_height = bitmap->rows;
    if (c_width == 0 || c_height == 0) {
      return advance;
    }
    // argb888
    uint8_t* buffer = (uint8_t*)SDL_calloc(1, c_width * c_height * 4);
    for (int y = 0; y < bitmap->rows; ++y) {
      for (int x = 0; x < bitmap->width; ++x) {
        auto value =
            bitmap->buffer[y * bitmap->pitch + (x >> 3)] & (0x80 >> (x & 7));
        if (value != 0) {
          buffer[(y * bitmap->width + x) * 4] = 255;      // B
          buffer[(y * bitmap->width + x) * 4 + 1] = 255;  // G
          buffer[(y * bitmap->width + x) * 4 + 2] = 255;  // R
          buffer[(y * bitmap->width + x) * 4 + 3] = 255;  // A
        }
      }
    }
    texture = SDL_CreateTexture(Window::renderer_, SDL_PIXELFORMAT_ARGB8888,
                                SDL_TEXTUREACCESS_STATIC, c_width, c_height);
    SDL_UpdateTexture(texture, NULL, buffer, c_width * 4);
    SDL_free(buffer);
    cache_[t] = {advance, bearing_y, texture};
  }
  // 纹理的顶部位置 = 基线位置 - bearingY
  auto pos_y = y + line_height - bearing_y;

  // 字形在自己的 advance 里居中，偏移可能带半个像素（advance - 位图宽 为
  // 奇数）。若先把偏移加到小数 x 上再 floor，带 .5 的字形会比同行其它字形
  // 早（或晚）一个像素换位，角色移动时字距就会一跳一跳。先把行起点 floor
  // 到同一个像素网格，再取整字形在格子内的居中偏移，整行字形就同步移动。
  auto pos_x =
      std::floor(x) +
      static_cast<float>(std::lround((advance - texture->w) / 2.0f));
  SDL_FRect pos_rect{
      pos_x,
      pos_y,
      static_cast<float>(texture->w),
      static_cast<float>(texture->h),
  };
  // 所有文字都按整数像素对齐，避免亚像素位置让字发虚。
  pos_rect.y = std::floor(pos_rect.y);
  SDL_SetTextureColorMod(texture, color_.r, color_.g, color_.b);
  SDL_SetTextureAlphaMod(texture, color_.a);
  Window::Render(texture, nullptr, &pos_rect);
  return advance;
}

void Freetype::DrawLine(const std::u16string& str, float x, float y) {
  auto l = x;
  auto t = y;
  for (auto c : str) {
    l += DrawChar(l, t, c);
  }
}

void Freetype::DrawStr(const std::u16string& str, float x, float y, float w,
                       float h) {
  auto l = x;
  auto t = y;
  auto line_height = face_->size->metrics.height >> 6;
  line_height = line_height * h;
  for (uint32_t i = 0; i < str.size(); i++) {
    auto c = str[i];
    if (l >= x + w || c == u'\n') {
      t += line_height;
      l = x;
    }
    l += DrawChar(l, t, c);
  }
}

void Freetype::DrawDashLine(float x1, float y1, float x2, float y2,
                            float dash_len, float gap_len) {
  float dx = x2 - x1;
  float dy = y2 - y1;
  float total_len = SDL_sqrtf(dx * dx + dy * dy);

  if (total_len <= 0.0f)
    return;

  // 计算单位方向向量
  float ux = dx / total_len;
  float uy = dy / total_len;

  float step = dash_len + gap_len;  // 一个完整的“画+空”周期
  float progress = 0.0f;

  while (progress < total_len) {
    // 当前段起点
    float sx = x1 + ux * progress;
    float sy = y1 + uy * progress;

    // 当前段终点（确保不超过总长）
    float remain = total_len - progress;
    float current_dash = (remain < dash_len) ? remain : dash_len;

    float ex = sx + ux * current_dash;
    float ey = sy + uy * current_dash;

    // 绘制这一小段
    Window::DrawLine(sx, sy, ex, ey);

    progress += step;
  }
}

Freetype::DrawData Freetype::DrawRstr(const std::u16string& str, float x,
                                      float y, float w, float h,
                                      std::optional<SDL_FRect> obstacle,
                                      int default_select, bool dry_run,
                                      int visible_count,
                                      std::vector<RichPiece>* pieces) {
  // === 常量 ===
  // 选项箭头到文字的间距（比原来多留一个空格的位置）。
  constexpr float kBulletOffsetX = 19.0f;
  constexpr float kDashOn = 3.0f;
  constexpr float kDashOff = 3.0f;
  constexpr float kIconLineHeight = 32.0f;
  constexpr SDL_Color kDefaultLineColor{128, 128, 128, 255};
  constexpr SDL_Color kSelectedLineColor{0, 0, 0, 255};
  // 选项文字统一用参考图的蓝色（从参考图取色，约 RGB(48,40,165)）。
  constexpr SDL_Color kOptionColor{48, 40, 165, 255};
  const SDL_Color base_color = color_;
  if (pieces != nullptr) {
    pieces->clear();
  }

  // === 初始化 ===
  const float base_line_height =
      static_cast<float>(face_->size->metrics.height >> 6) * h;
  const float right_edge = x + w;
  const float bottom_edge = y + h;

  auto l = x;
  auto t = y;
  float line_height = base_line_height;

  int select = -1;
  int selected = -1;
  std::vector<SDL_FRect> select_r;
  std::vector<SDL_FPoint> select_dot;
  select_r.reserve(8);
  select_dot.reserve(8);
  // 每个选项在每一视觉行上的文字矩形。选项自动换行后，下划线要逐行
  // 画在每行文字下面，不能不画或只画第一行的一小段。
  struct SelectLine {
    int option;
    SDL_FRect rect;
  };
  std::vector<SelectLine> select_lines;
  float select_line_left = x;

  const bool typing = (visible_count >= 0) && !dry_run;
  size_t drawn = 0;
  bool in_option = false;

  // === 辅助 ===
  const SDL_FRect* obs = obstacle ? &*obstacle : nullptr;

  const auto is_blocked = [obs](float px, float py, float pw,
                                float ph) noexcept {
    if (!obs)
      return false;
    const SDL_FRect rect{px, py, pw, ph};
    return SDL_HasRectIntersectionFloat(&rect, obs);
  };

  // 探测从索引 start 开始、到“下一次实际换行”之前，这一渲染行是否含图标。
  // 模拟实际渲染：累加普通字符宽度，遇到 \n 或超过右边界即停止。
  // startX 用于处理选项缩进（l 的起始位置）。
  const auto line_has_icon_from = [&](size_t start, float start_x) -> bool {
    float used = start_x - x;
    for (size_t j = start; j < str.size(); ++j) {
      const char16_t c = str[j];

      if (c == u'\n')
        break;

      if (c == u'#') {
        if (j + 1 >= str.size())
          continue;
        const char16_t d = str[j + 1];
        if (d == u'i' || d == u'v' || d == u's')
          return true;

        // 跳过转义指令
        switch (d) {
          case u'c':
          case u'b':
          case u'k':
          case u'r':
          case u'e':
          case u'n':
          case u'Y':
          case u'Z':
            ++j;
            continue;
          case u'L':
            if (j + 3 < str.size())
              j += 3;
            continue;
          case u'l':
            ++j;
            continue;
          default:
            continue;
        }
      }

      // 普通字符：累加宽度，超过右边界即视为换行
      used += LoadCharW(c);
      if (used > right_edge - x)
        break;
    }
    return false;
  };

  const auto finish_select_line = [&] {
    if (select < 0 || l <= select_line_left) {
      return;
    }
    // 首行沿用原来的宽度（l - x，含选项缩进的 19px）；折行后的续行
    // 从 x 开始，按这一行实际画出的宽度记录。
    select_lines.push_back(
        SelectLine{select, SDL_FRect{select_line_left, t, l - x, line_height}});
  };

  const auto newline = [&] {
    finish_select_line();
    t += line_height;
    l = x;
    line_height = base_line_height;
    if (select >= 0) {
      select_line_left = l;
    }
  };

  const auto find_placement = [&](float char_width) -> bool {
    while (l + char_width <= right_edge) {
      l += 1.0f;
      if (!is_blocked(l, t, char_width, line_height))
        return true;
    }
    newline();
    while (t + line_height <= bottom_edge) {
      if (!is_blocked(l, t, char_width, line_height))
        return true;
      t += line_height;
    }
    return false;
  };

  const auto should_show = [&]() -> bool {
    if (in_option)
      return true;
    return !typing || drawn < static_cast<size_t>(visible_count);
  };

  SDL_Texture* icon = nullptr;

  // 进入一行时，先根据“本行是否含图标”决定行高
  bool line_checked = false;

  // === 主循环 ===
  for (size_t i = 0; i < str.size(); ++i) {
    const char16_t c = str[i];

    // 每进入新的一行，先探测行高
    if (!line_checked && l == x) {
      // 普通行从 x 开始探测；选项行在 #L 处理时会重新设置 l 并再次探测
      if (line_has_icon_from(i, l)) {
        line_height = kIconLineHeight;
      } else {
        line_height = base_line_height;
      }
      line_checked = true;
    }

    if (c == u'\n') {
      newline();
      line_checked = false;
      continue;
    }

    if (c == u'#') {
      if (i + 1 >= str.size()) {
        continue;
      }
      const char16_t d = str[i + 1];
      switch (d) {
        case u'c':
          LoadColor(240, 224, 104, 255);
          ++i;
          break;
        case u'b':
          // #b 用选项色（参考图取色），和 #L 选项文字同一颜色。
          LoadColor(kOptionColor.r, kOptionColor.g, kOptionColor.b,
                    kOptionColor.a);
          ++i;
          break;
        case u'k':
          LoadColor(0, 0, 0, 255);
          ++i;
          break;
        case u'g':
          LoadColor(0, 255, 0, 255);
          ++i;
          break;
        case u'd':
          LoadColor(0x51, 0x37, 0x8C, 255);
          ++i;
          break;
        case u'y':
          LoadColor(0xAA, 0xAA, 0xAA, 255);
          ++i;
          break;
        case u'r':
          LoadColor(255, 0, 0, 255);
          ++i;
          break;
        case u'e':
          LoadBold(true);
          ++i;
          break;
        case u'n':
          LoadBold(false);
          ++i;
          break;
        case u'Y':
          // 道具 tooltip 的高亮色 #FF9900（maplegd UiColors.HIGHLIGHT）。
          LoadColor(255, 153, 0, 255);
          ++i;
          break;
        case u'Z':
          // 宠物 tooltip 的橙色 #FF8A18（maplegd ItemToolTip.PET_ORANGE）。
          LoadColor(255, 138, 24, 255);
          ++i;
          break;
        case u'w':
          // Silent marker (the client uses it to make the reward text show at
          // once; the dialog's typewriter itself is handled outside).
          ++i;
          break;
        case u'L': {
          if (i + 3 >= str.size())
            break;
          i += 3;
          // 选项下标不能再用 ++select：select 在每行结束时会重置为 -1，
          // 否则第二行开始的选项会重新从 0 计数，导致第二个选项没有下划线。
          select = static_cast<int>(select_r.size());
          l = x + kBulletOffsetX;
          select_line_left = l;
          in_option = true;
          // 当前选中项用深紫，其它选项浅蓝灰。
          LoadColor(kOptionColor.r, kOptionColor.g, kOptionColor.b,
                    kOptionColor.a);

          // 选项行缩进后，重新探测本行是否含图标
          line_height =
              line_has_icon_from(i + 1, l) ? kIconLineHeight : base_line_height;

          select_r.emplace_back(SDL_FRect{l, t, 0.0f, line_height});
          // 参考图：箭头右边缘和文字之间留约 2px 空隙。
          select_dot.emplace_back(
              SDL_FPoint{l - size_ * 0.5f - 2.0f, t + size_ * 0.5f});
          break;
        }
        case u'i':
        case u'v':
        case u's': {
          size_t j = i + 2;
          std::u16string digits;
          while (j < str.size() && str[j] >= u'0' && str[j] <= u'9') {
            digits.push_back(str[j]);
            ++j;
          }
          bool full_tip = false;
          if (j < str.size() && str[j] == u':') {
            full_tip = true;
            ++j;
          }
          if (j < str.size() && str[j] == u'#') {
            ++j;
          }
          i = j - 1;
          if (digits.empty()) {
            break;
          }
          icon = nullptr;
          uint32_t item_value = 0;
          uint32_t skill_value = 0;
          if (d == u's') {
            skill_value = ParseId(digits);
            auto skill_id = PadId(digits, 7);
            auto* skill_node = SkillGameInstance::LoadSkiNode(skill_id);
            if (skill_node != nullptr) {
              auto* icon_node = skill_node->get_child(u"icon");
              if (icon_node != nullptr) {
                icon = WzResource::LoadTexture(icon_node);
              }
            }
          } else {
            item_value = ParseId(digits);
            auto item_id = PadId(digits, 8);
            wz::Node* node = nullptr;
            if (ItemGameInstance::CheckItem(item_id)) {
              node = ItemGameInstance::LoadItemInfo(item_id, 1);
            } else {
              node = EquipGameInstance::LoadEquipInfo(item_id);
            }
            if (node != nullptr) {
              auto* icon_node = node->get_child(u"icon");
              if (icon_node != nullptr) {
                icon = WzResource::LoadTexture(icon_node);
              }
            }
          }
          if (icon == nullptr) {
            break;
          }

          // 行高已在本行开始时确定为 32，这里直接底部对齐绘制
          SDL_FRect pos{
              static_cast<float>((int)l),
              static_cast<float>((int)(t + line_height - icon->h)),
              static_cast<float>(icon->w),
              static_cast<float>(icon->h),
          };
          if (should_show() && !dry_run) {
            Window::Render(icon, nullptr, &pos);
            if (pieces != nullptr) {
              RichPiece piece;
              piece.rect = pos;
              piece.item_id = item_value;
              piece.skill_id = skill_value;
              piece.full_tip = full_tip;
              piece.from_text = true;
              pieces->push_back(piece);
            }
          }

          l += static_cast<float>(icon->w);
          break;
        }
        case u'l': {
          finish_select_line();
          ++i;
          select = -1;
          in_option = false;
          LoadColor(base_color.r, base_color.g, base_color.b, base_color.a);
          break;
        }
        default:
          break;
      }
      continue;
    }

    // --- 普通字符 ---
    const float char_width = LoadCharW(c);
    const float char_height = line_height;

    if (is_blocked(l, t, char_width, char_height)) {
      if (!find_placement(char_width)) {
        if (!in_option)
          ++drawn;
        continue;
      }
      // 因障碍物移动后可能进入新行，重新探测行高
      if (l == x && !line_checked) {
        line_height =
            line_has_icon_from(i, l) ? kIconLineHeight : base_line_height;
        line_checked = true;
      }
    }

    if (l + char_width > right_edge) {
      newline();
      line_checked = false;
      // 换行后重新探测行高：从当前字符 i 开始，因为它要放到新行
      line_height =
          line_has_icon_from(i, l) ? kIconLineHeight : base_line_height;
      line_checked = true;
      if (is_blocked(l, t, char_width, char_height)) {
        if (!in_option)
          ++drawn;
        continue;
      }
    }

    const bool show = should_show();

    if (show) {
      if (!dry_run) {
        if (select >= 0 && selected == -1) {
          const SDL_FRect pos{l, t, char_width, char_height};
          if (SDL_PointInRectFloat(&Window::mouse_pos_, &pos)) {
            selected = select;
          }
        }
        // 文字按当前行高底部对齐：draw_char 的 y 为文字顶部
        const float draw_y = t + line_height - base_line_height;
        l += DrawChar(l, draw_y, c);
      } else {
        l += char_width;
      }
    } else {
      l += char_width;
    }

    if (!in_option)
      ++drawn;
  }

  // 文本末尾的选项可能没有 #l 结束标记，先把最后一行记下来。
  finish_select_line();

  // 对外每个选项仍返回一个矩形（键盘滚动要能看到整个选项），这里用
  // 该选项所有折行段拼出包围盒；下划线则逐行绘制。
  for (const auto& line : select_lines) {
    if (line.option < 0 ||
        line.option >= static_cast<int>(select_r.size())) {
      continue;
    }
    auto& rect = select_r[static_cast<size_t>(line.option)];
    const float right = line.rect.x + line.rect.w;
    rect.w = std::max(rect.w, right - rect.x);
    rect.h = std::max(rect.h, line.rect.y + line.rect.h - rect.y);
  }

  // 悬停：用整行选项的矩形判断（含箭头和行尾空白），任何选项都能命中。
  if (!dry_run && !typing) {
    for (const auto& line : select_lines) {
      const bool first_line = line.rect.x > x;
      SDL_FRect hit{
          line.rect.x - (first_line ? kBulletOffsetX : 0.0f),
          line.rect.y,
          line.rect.w + (first_line ? kBulletOffsetX : 0.0f),
          std::max(line.rect.h, base_line_height),
      };
      if (SDL_PointInRectFloat(&Window::mouse_pos_, &hit)) {
        selected = line.option;
        break;
      }
    }
  }

  // === 选择按钮（UtilDlgEx/dot0|dot1） ===
  const auto load_dot = [](bool active) -> SDL_Texture* {
    static const auto dot0 = WzResource::LoadTexture(
        WzResource::ui_->find(u"UtilDlgEx.img/UtilDlgEx/dot0"));
    static const auto dot1 = WzResource::LoadTexture(
        WzResource::ui_->find(u"UtilDlgEx.img/UtilDlgEx/dot1"));
    return active ? dot1 : dot0;
  };

  // dry_run（LoadRh 量高度）只计算排版，不能把选项箭头画出来；
  // 否则量文字时箭头会落在 (0,0) 附近，在 NPC 对话框左上角留下幽灵标识。
  if (!dry_run) {
    for (size_t i = 0; i < select_dot.size(); ++i) {
      const int idx = static_cast<int>(i);
      SDL_Texture* tex = load_dot(idx == selected || idx == default_select);
      const SDL_FRect pos{
          select_dot[i].x,
          select_dot[i].y,
          static_cast<float>(tex->w),
          static_cast<float>(tex->h),
      };
      Window::Render(tex, nullptr, &pos);
    }
  }

  // === 下划线 ===
  const auto draw_underline = [&](int idx, SDL_Color color, bool dashed) {
    if (idx < 0 || idx >= static_cast<int>(select_r.size()))
      return;
    SDL_SetRenderDrawColor(Window::renderer_, color.r, color.g, color.b,
                           color.a);
    for (const auto& line : select_lines) {
      if (line.option != idx) {
        continue;
      }
      const auto& r = line.rect;
      const float y1 = r.y + r.h;
      if (dashed) {
        DrawDashLine(r.x, y1, r.x + r.w, y1, kDashOn, kDashOff);
      } else {
        Window::DrawLine(r.x, y1, r.x + r.w, y1);
      }
    }
  };

  if (!dry_run) {
    draw_underline(default_select, kOptionColor, true);
    // 鼠标悬停任何选项都画实线（悬停在当前项上时实线会盖住虚线）。
    draw_underline(selected, kOptionColor, false);
  }

  // === 返回 ===
  DrawData r;
  r.height = t - y + line_height;
  r.select = selected;
  r.select_rects = std::move(select_r);
  return r;
}

Freetype::DrawData Freetype::DrawCstr(const std::u16string& str, float x,
                                      float y, float w, float h, bool dry_run) {
  DrawData d{.height = 0};
  if (str.empty())
    return d;

  // 行高
  float line_height = static_cast<float>(face_->size->metrics.height >> 6) * h;

  // 当前行
  std::u16string current_line;
  float line_width = 0.0f;
  float current_y = y;

  for (uint32_t i = 0; i < str.size(); i++) {
    char16_t c = str[i];

    // 处理换行符
    if (c == u'\n') {
      if (!current_line.empty()) {
        // 水平居中
        float mid_x = x + (w - line_width) / 2.0f;
        if (!dry_run) {
          DrawLine(current_line, mid_x, current_y);
        }
        current_line.clear();
        line_width = 0.0f;
      }
      current_y += line_height;
      continue;
    }

    // 获取字符宽度
    float char_width = static_cast<float>(LoadW({c}));

    // 检查是否需要换行（当前行已有内容且加上新字符会超出宽度）
    if (!current_line.empty() && line_width + char_width >= w) {
      // 绘制当前行（居中）
      auto dx = (w - line_width) / 2.0f;
      float mid_x = (int)x + (int)dx;
      if (!dry_run) {
        DrawLine(current_line, mid_x, current_y);
      }

      // 重置当前行
      current_line.clear();
      line_width = 0.0f;
      current_y += line_height;
    }

    // 添加字符到当前行
    current_line.push_back(c);
    line_width += char_width;
  }

  // 绘制最后一行（如果有内容）
  if (!current_line.empty()) {
    auto dx = (w - line_width) / 2.0f;
    float mid_x = (int)x + (int)dx;
    if (!dry_run) {
      DrawLine(current_line, mid_x, current_y);
    }
  }
  d.height = current_y - y;
  d.height += line_height;
  return d;
}

float Freetype::LoadRh(const std::u16string& str, float w, float h,
                       std::optional<SDL_FRect> obstacle) {
  return DrawRstr(str, 0, 0, w, h, obstacle, -1, true, INT32_MAX)
      .height;  // 添加 dryRun 参数
}

Freetype::DrawData Freetype::DrawRstr(const std::u16string& str, float x,
                                      float y, float w, float h,
                                      std::optional<SDL_FRect> obstacle) {
  return DrawRstr(str, x, y, w, h, obstacle, -1, false, INT32_MAX);
}

Freetype::DrawData Freetype::DrawRstr(const std::u16string& str, float x,
                                      float y, float w, float h,
                                      std::optional<SDL_FRect> obstacle,
                                      int default_select, bool dry_run,
                                      int visible_count) {
  return DrawRstr(str, x, y, w, h, obstacle, default_select, dry_run,
                  visible_count, nullptr);
}

}  // namespace sdlms
