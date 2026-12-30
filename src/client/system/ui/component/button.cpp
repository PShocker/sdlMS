#include "src/client/system/ui/component/button.h"

#include "src/client/window/window.h"
#include "src/common/wz/wz_resource.h"

#include <string>

namespace sdlms {

void Button::Move(float dx, float dy) {
  rect.x += dx;
  rect.y += dy;
}

bool Button::Hover() {
  mouse_over = false;
  if (enable && focused) {
    SDL_FRect hit = rect;
    mouse_over = SDL_PointInRectFloat(&Window::mouse_pos_, &hit);
  }
  return mouse_over;
}

void Button::Render() {
  if (node == nullptr) {
    return;
  }
  std::u16string state = u"normal";
  if (!enable) {
    state = u"disabled";
  } else if (Hover()) {
    state =
        (Window::mouse_state_ & SDL_BUTTON_LMASK) ? u"pressed" : u"mouseOver";
  } else if (selected) {
    // maplegd 的子菜单用 mouseOver 外观表示键盘当前选中项。
    state = u"mouseOver";
  }
  auto* texture_node = node->find(state + u"/0");
  bool disabled_fallback = false;
  if (texture_node == nullptr && state == u"disabled") {
    // 部分按钮没有 disabled/0，用 normal/0 灰度显示。
    texture_node = node->find(u"normal/0");
    disabled_fallback = true;
  }
  if (texture_node == nullptr) {
    // 覆盖用的 UI 素材可能缺某个状态（如 mouseOver），退回 normal。
    texture_node = node->find(u"normal/0");
  }
  if (texture_node == nullptr) {
    return;
  }
  SDL_Texture* texture = WzResource::LoadTexture(texture_node);
  if (texture == nullptr) {
    return;
  }
  // 本地化 StatusBar 底栏按钮的素材以 4x 超采样保存，最终仍按 rect 的
  // 73x34 逻辑尺寸显示；显式使用线性采样让高分辨率字形平滑缩回 1x。
  SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR);
  if (disabled_fallback) {
    SDL_SetTextureColorMod(texture, 128, 128, 128);
  }
  SDL_SetTextureAlphaMod(texture, alpha);
  SDL_FRect dst = rect;
  Window::Render(texture, nullptr, &dst);
  SDL_SetTextureColorMod(texture, 255, 255, 255);
  SDL_SetTextureAlphaMod(texture, 255);}


}  // namespace sdlms
