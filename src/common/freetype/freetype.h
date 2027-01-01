#pragma once

#include <SDL3/SDL_pixels.h>
#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <ft2build.h>

#include <cstdint>
#include <flat_map>
#include <optional>
#include <string>
#include <vector>

#include FT_FREETYPE_H

namespace sdlms {

// One rich-text icon found while laying out a string (#i / #v item icons and
// #s skill icons).  NpcDlgUiSystem uses these rectangles for hover tooltips.
struct RichPiece {
  SDL_FRect rect = {};
  uint32_t item_id = 0;
  uint32_t skill_id = 0;
  bool full_tip = false;
  // True for an icon drawn inside DrawRstr's text (so it is clipped by the
  // scrolling text area); false for a dialog-drawn reward icon.
  bool from_text = false;
};

class Freetype {
  struct FreetypeCacheKey {
    char16_t c;
    uint8_t size;
    bool bold;

    auto operator<=>(const FreetypeCacheKey&) const = default;
  };

  struct FreetypeCacheValue {
    float advance;
    int32_t bearing_y;
    SDL_Texture* texture;
  };

 private:
  static inline FT_Library library_ = nullptr;
  static inline FT_Face face_ = nullptr;
  static inline uint8_t size_;
  static inline SDL_Color color_;
  static inline std::flat_map<FreetypeCacheKey, FreetypeCacheValue> cache_;

  static inline bool bold_;

  static float LoadCharW(const char16_t c);

  static float DrawChar(float x, float y, char16_t c);

  static void DrawDashLine(float x1, float y1, float x2, float y2,
                           float dash_len, float gap_len);

 public:
  static void Init();
  static void LoadSize(uint8_t i);
  static void LoadColor(uint8_t r, uint8_t g, uint8_t b, uint8_t a);
  static float LoadW(const std::u16string& str);
  static float LoadLh();
  // 当前字号的 ascender / descender（像素，descender 为正的距离）。
  // DrawLine 的 y 是行框顶部（基线在 y + LoadLh()），配合这两个值可以算出
  // 字体字面框的中心，把文字在给定矩形里垂直居中。
  static float LoadAscent();
  static float LoadDescent();

  static void LoadBold(bool r);

  static float LoadCh(const std::u16string& str, float w, float h);
  static float LoadRh(const std::u16string& str, float w, float h,
                      std::optional<SDL_FRect> obstacle);

  static void DrawLine(const std::u16string& str, float x, float y);

  static void DrawStr(const std::u16string& str, float x, float y, float w,
                      float h);
  struct DrawData {
    float height;
    int select;
    // 每个 #L 选项行在本次绘制坐标里的矩形，NpcDlgUiSystem 用它把键盘
    // 选中的菜单项滚进可视区（maplegd DialogTextView.get_scroll_to）。
    std::vector<SDL_FRect> select_rects;
  };
  static DrawData DrawRstr(const std::u16string& str, float x, float y, float w,
                           float h, std::optional<SDL_FRect> obstacle);
  static DrawData DrawRstr(const std::u16string& str, float x, float y, float w,
                           float h, std::optional<SDL_FRect> obstacle,
                           int default_select, bool dry_run, int visible_count);
  static DrawData DrawRstr(const std::u16string& str, float x, float y, float w,
                           float h, std::optional<SDL_FRect> obstacle,
                           int default_select, bool dry_run, int visible_count,
                           std::vector<RichPiece>* pieces);
  static DrawData DrawCstr(const std::u16string& str, float x, float y, float w,
                           float h, bool dry_run = false);
};

}  // namespace sdlms
