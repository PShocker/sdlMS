#include "src/client/system/ui/component/scroll.h"

#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/window/window.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>

#include <algorithm>
#include <cmath>
#include <flat_map>
#include <string>

namespace sdlms {

namespace {

// 一套滚动条素材的贴图（enabled 的 prev/next 三个状态、轨道、thumb，以及
// disabled 的 prev/next/轨道）。
struct ScrollArt {
  SDL_Texture* prev0 = nullptr;
  SDL_Texture* prev1 = nullptr;
  SDL_Texture* prev2 = nullptr;
  SDL_Texture* next0 = nullptr;
  SDL_Texture* next1 = nullptr;
  SDL_Texture* next2 = nullptr;
  SDL_Texture* base0 = nullptr;
  SDL_Texture* thumb0 = nullptr;
  SDL_Texture* thumb2 = nullptr;
  SDL_Texture* prev = nullptr;
  SDL_Texture* next = nullptr;
  SDL_Texture* base = nullptr;
};

SDL_Texture* LoadPart(const std::u16string& pieces,
                      const std::u16string& part) {
  auto* node = WzResource::ui_->find(pieces + u"/" + part);
  // LoadTexture 不接受 nullptr，缺件时返回空，调用方回退到默认素材。
  return node == nullptr ? nullptr : WzResource::LoadTexture(node);
}

// 按素材路径缓存；缺件（或镜像里根本没有这套素材）时回退默认
// Basic.img/VScr4，避免把 nullptr 贴图传给 Render。
const ScrollArt& Art(const std::u16string& pieces) {
  static std::flat_map<std::u16string, ScrollArt> cache;
  if (auto it = cache.find(pieces); it != cache.end()) {
    return it->second;
  }
  ScrollArt art;
  art.prev0 = LoadPart(pieces, u"enabled/prev0");
  art.prev1 = LoadPart(pieces, u"enabled/prev1");
  art.prev2 = LoadPart(pieces, u"enabled/prev2");
  art.next0 = LoadPart(pieces, u"enabled/next0");
  art.next1 = LoadPart(pieces, u"enabled/next1");
  art.next2 = LoadPart(pieces, u"enabled/next2");
  art.base0 = LoadPart(pieces, u"enabled/base");
  art.thumb0 = LoadPart(pieces, u"enabled/thumb0");
  art.thumb2 = LoadPart(pieces, u"enabled/thumb2");
  art.prev = LoadPart(pieces, u"disabled/prev");
  art.next = LoadPart(pieces, u"disabled/next");
  art.base = LoadPart(pieces, u"disabled/base");
  const bool complete = art.prev0 != nullptr && art.prev1 != nullptr &&
                        art.prev2 != nullptr && art.next0 != nullptr &&
                        art.next1 != nullptr && art.next2 != nullptr &&
                        art.base0 != nullptr && art.thumb0 != nullptr &&
                        art.thumb2 != nullptr && art.prev != nullptr &&
                        art.next != nullptr && art.base != nullptr;
  if (!complete && pieces != u"Basic.img/VScr4") {
    // 先解析默认素材，再插入本路径，避免递归插入使迭代器失效。
    return cache.emplace(pieces, Art(u"Basic.img/VScr4")).first->second;
  }
  return cache.emplace(pieces, art).first->second;
}

}  // namespace

void Scroll::Render() const {
  const float x = pos.x;
  const float y = pos.y;
  // 可滚动的最大首行：count - size。val 超出这个范围时（例如列表刚变短）
  // 只按最大值画，避免 thumb 跑到滚动条下界外面。
  const uint32_t max_val = count > size ? count - size : 0;
  const uint32_t cur = std::min(val, max_val);
  const auto& art = Art(pieces);
  if (art.prev == nullptr || art.next == nullptr || art.base == nullptr ||
      art.thumb0 == nullptr) {
    return;  // 素材缺失（例如镜像里没有这套滚动条）时不画，避免解空指针
  }
  auto* prev0 = art.prev0;
  auto* prev1 = art.prev1;
  auto* prev2 = art.prev2;
  auto* next0 = art.next0;
  auto* next1 = art.next1;
  auto* next2 = art.next2;
  auto* base0 = art.base0;
  auto* thumb0 = art.thumb0;
  auto* thumb2 = art.thumb2;
  auto* prev = art.prev;
  auto* next = art.next;
  auto* base = art.base;
  bool pre = true;
  bool nex = true;
  // 判断上按钮是否禁用
  SDL_FRect pos_rect{static_cast<float>((int)x), static_cast<float>((int)y),
                     static_cast<float>(prev->w), static_cast<float>(prev->h)};
  if (cur == 0) {
    // 禁用
    Window::Render(prev, nullptr, &pos_rect);
    pre = false;
  } else {
    SDL_Texture* pv;
    if (SDL_PointInRectFloat(&Window::mouse_pos_, &pos_rect) && top) {
      if (Window::mouse_state_ & SDL_BUTTON_LMASK) {
        pv = prev1;
      } else {
        pv = prev2;
      }
    } else {
      pv = prev0;
    }
    Window::Render(pv, nullptr, &pos_rect);
  }

  // 下按钮
  pos_rect = {static_cast<float>((int)x),
              static_cast<float>((int)y + length - next->h),
              static_cast<float>(next->w), static_cast<float>(next->h)};
  if (cur >= max_val) {
    Window::Render(next, nullptr, &pos_rect);
    nex = false;
  } else {
    SDL_Texture* nx;
    if (SDL_PointInRectFloat(&Window::mouse_pos_, &pos_rect) && top) {
      if (Window::mouse_state_ & SDL_BUTTON_LMASK) {
        nx = next1;
      } else {
        nx = next2;
      }
    } else {
      nx = next0;
    }
    Window::Render(nx, nullptr, &pos_rect);
  }
  // 滚动条
  pos_rect = {x, y + prev->h, static_cast<float>(base->w),
              static_cast<float>(length - prev->h - next->h)};
  if (pre == false && nex == false) {
    Window::RenderTiled(base, nullptr, 1, &pos_rect);
  } else {
    Window::RenderTiled(base0, nullptr, 1, &pos_rect);
    if (top && SDL_PointInRectFloat(&Window::mouse_pos_, &pos_rect)) {
      if (!CursorGameInstance::cursor_vscr_) {
        CursorGameInstance::cursor_vscr_ = true;
      }
    }
  }

  // thumb
  const float travel = std::max(
      0.0f, static_cast<float>(length - prev->h * 2 - thumb0->h));
  const float percent =
      max_val == 0 ? 0.0f : static_cast<float>(cur) / static_cast<float>(max_val);
  auto h = percent * travel;
  pos_rect = {static_cast<float>((int)x),
              static_cast<float>(int(y + prev->h + h)),
              static_cast<float>(thumb0->w), static_cast<float>(thumb0->h)};
  if (pre == true || nex == true) {
    if (SDL_PointInRectFloat(&Window::mouse_pos_, &pos_rect) && top) {
      Window::Render(thumb2, nullptr, &pos_rect);
    } else {
      Window::Render(thumb0, nullptr, &pos_rect);
    }
  }
}

uint32_t Scroll::Drag(SDL_FPoint mouse) const {
  if (!top) {
    return std::min(val, count > size ? count - size : 0);
  }
  // 拖动时只使用鼠标的 y，x 固定到滚动条上；y 限制在滚动条范围内。
  SDL_FPoint p = mouse;
  p.x = pos.x + 1.0f;
  p.y = std::clamp(p.y, pos.y, pos.y + static_cast<float>(length));
  return Click(p);
}

bool Scroll::InTrack(SDL_FPoint mouse) const {
  if (!top) {
    return false;
  }
  SDL_FRect track{
      pos.x,
      pos.y + 13.0f,
      15.0f,
      static_cast<float>(std::max(0, length - 26)),
  };
  return SDL_PointInRectFloat(&mouse, &track);
}

uint32_t Scroll::Click(SDL_FPoint mouse) const {
  const float x = pos.x;
  const float y = pos.y;
  // 最大首行：count - size。所有返回值都必须落在 [0, max_val] 内，
  // 否则列表会滚到下界之外（空白行 / thumb 跑出轨道）。
  const uint32_t max_val = count > size ? count - size : 0;
  const uint32_t cur = std::min(val, max_val);
  if (!top) {
    return cur;
  }
  SDL_FRect pos_rect{
      static_cast<float>((int)x),
      static_cast<float>((int)y),
      static_cast<float>(15),
      static_cast<float>(13),
  };
  if (SDL_PointInRectFloat(&mouse, &pos_rect)) {
    if (cur > 0) {
      return cur - 1;
    }
    return cur;
  }
  pos_rect = {
      static_cast<float>((int)x),
      static_cast<float>((int)y + length - 13),
      static_cast<float>(15),
      static_cast<float>(13),
  };
  if (SDL_PointInRectFloat(&mouse, &pos_rect)) {
    if (cur < max_val) {
      return cur + 1;
    }
    return cur;
  }
  pos_rect = {
      x,
      y + 13,
      static_cast<float>(15),
      static_cast<float>(length - 26),
  };
  if (SDL_PointInRectFloat(&mouse, &pos_rect)) {
    // 点击位置对应 thumb 的垂直中心。
    auto* thumb = Art(pieces).thumb0;
    const float thumb_h = thumb != nullptr ? thumb->h : 0.0f;
    const float travel = std::max(0.0f, pos_rect.h - thumb_h);
    const float dy = mouse.y - pos_rect.y - thumb_h * 0.5f;
    float percent = travel > 0.0f ? dy / travel : 0.0f;
    if (percent <= 0.02) {
      percent = 0;
    } else if (percent >= 0.98) {
      percent = 1;
    }
    auto page = static_cast<uint32_t>(
        std::lround(percent * static_cast<float>(max_val)));
    return std::min(page, max_val);
  }
  return cur;
}

}  // namespace sdlms
