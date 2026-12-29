#include "src/client/system/ui/buff_ui_system.h"

#include "src/client/game/game_item_buff.h"
#include "src/client/game/game_skill.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/tooltip_ui_system.h"
#include "src/client/system_instance/fade_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <wz/Node.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace sdlms {

static std::optional<GameSkill> mouse_ski;
static std::optional<GameItemBuff> mouse_item;

namespace {

// 图标格 32x32（maplegd buff_tray.gd ICON_SIZE）。
constexpr float kIconSize = 32.0f;
// 图标透明度 210/255；剩余时间掉到 3 秒以内时在 210↔64 之间闪（maplegd 只在
// 跨过 3 秒那一刻开始闪，这里简化为「剩余不足 3 秒就闪」）。
constexpr int kIconAlpha = 210;
constexpr int kBlinkAlpha = 64;
constexpr int64_t kBlinkFromMs = 3000;
constexpr int64_t kBlinkPeriodMs = 500;
// 剩余时间显示：>=60 秒显示整分钟，5~59 秒显示整秒，<5 秒不显示。
constexpr int64_t kTextFromMs = 5000;

int AlphaFor(int64_t left) {
  if (left < 0 || left > kBlinkFromMs) {
    return kIconAlpha;
  }
  const double phase =
      static_cast<double>(Window::dt_now_ % kBlinkPeriodMs) / kBlinkPeriodMs;
  return static_cast<int>(std::lround(kIconAlpha +
                                      (kBlinkAlpha - kIconAlpha) * phase));
}

SDL_Texture* LoadDigit(wz::Node* digits, char digit) {
  if (digits == nullptr) {
    return nullptr;
  }
  auto* node = digits->get_child(std::string{digit});
  return node == nullptr ? nullptr : WzResource::LoadTexture(node);
}

// 从左到右逐字形画一串数字（maplegd _show_minutes）。
void DrawDigits(wz::Node* digits, const std::string& text, float x, float y) {
  for (auto c : text) {
    auto* t = LoadDigit(digits, c);
    if (t == nullptr) {
      return;
    }
    SDL_FRect dst{x, y, static_cast<float>(t->w), static_cast<float>(t->h)};
    Window::Render(t, nullptr, &dst);
    x += static_cast<float>(t->w);
  }
}

}  // namespace

// 冷却遮罩：SkillIcon.img/CoolTime 的帧（0 = 最黑，14 = 几乎透明）；
// * 快捷栏（maplegd key_slot.gd）：按“已过去比例”取帧，扇形随时间缩小；
// * buff 栏（maplegd buff_tray.gd）：按“剩余比例”取帧，遮罩随快到期变深。
void BuffUiSystem::RenderCoolTime(int64_t left, int64_t length, float x,
                                  float y, bool quick_slot) {
  if (left < 0 || length <= 0) {
    return;
  }
  static auto* cool_time = WzResource::ui_->find(u"SkillIcon.img/CoolTime");
  if (cool_time == nullptr) {
    return;
  }
  // 数据里只有 0..14 帧（15 缺），所以都夹到 14。
  int64_t frame = 0;
  if (quick_slot) {
    const int64_t elapsed = std::max<int64_t>(length - left, 0);
    frame = std::clamp<int64_t>(elapsed * 15 / length, 0, 14);
  } else {
    const int64_t step = std::max<int64_t>(length / 16, 1);
    frame = std::min<int64_t>(left / step, 14);
  }
  auto* node = cool_time->get_child(std::to_string(frame));
  if (node == nullptr) {
    return;
  }
  auto* tex = WzResource::LoadTexture(node);
  SDL_FRect dst{x, y, static_cast<float>(tex->w), static_cast<float>(tex->h)};
  Window::Render(tex, nullptr, &dst);
}

// 剩余时间（maplegd _show_minutes / _show_seconds）：整分钟用 Basic.img/ItemNo
// 从 (0, 20) 起贴；整秒用 QuickSlot.img/skillCooldownNumber/2，一位数字居中、
// 两位数字居中且单位数压进十位数 2px（黄色字样）。
void BuffUiSystem::RenderLeftTime(int64_t left, float x, float y,
                                  bool quick_slot) {
  if (left >= 60000) {
    static auto* minutes = WzResource::ui_->find(u"Basic.img/ItemNo");
    const std::string text =
        std::to_string(std::min<int64_t>(left / 60000, 9998));
    if (quick_slot) {
      // maplegd KeySlot：整分钟右对齐到槽右上角 (MINUTES_RIGHT, MINUTES_TOP)。
      float w = 0.0f;
      for (char c : text) {
        auto* t = LoadDigit(minutes, c);
        if (t == nullptr) {
          return;
        }
        w += static_cast<float>(t->w);
      }
      DrawDigits(minutes, text, x + 31.0f - w, y + 1.0f);
      return;
    }
    DrawDigits(minutes, text, x, y + 20);
    return;
  }
  // buff 栏 5 秒以下不再显示数字（maplegd TEXT_FROM_MS）；快捷栏一直显示到
  // 最后一秒（maplegd KeySlot：<60 秒都按整秒显示）。
  if (!quick_slot && left < kTextFromMs) {
    return;
  }
  if (left < 1000) {
    return;
  }
  static auto* digits =
      WzResource::ui_->find(u"QuickSlot.img/skillCooldownNumber/2");
  if (digits == nullptr) {
    return;
  }
  const std::string text = std::to_string(left / 1000);
  if (text.size() == 1) {
    auto* t = LoadDigit(digits, text[0]);
    if (t == nullptr) {
      return;
    }
    SDL_FRect dst{x + (kIconSize - t->w) / 2, y + (kIconSize - t->h) / 2,
                  static_cast<float>(t->w), static_cast<float>(t->h)};
    Window::Render(t, nullptr, &dst);
    return;
  }
  auto* tens = LoadDigit(digits, text[0]);
  auto* units = LoadDigit(digits, text[1]);
  if (tens == nullptr || units == nullptr) {
    return;
  }
  const float dx = (kIconSize - (tens->w + units->w)) / 2 + 1;
  const float dy = (kIconSize - tens->h) / 2 + 1;
  SDL_FRect dst{x + dx, y + dy, static_cast<float>(tens->w),
                static_cast<float>(tens->h)};
  Window::Render(tens, nullptr, &dst);
  dst.x = x + dx + tens->w - 2;  // 单位数压进十位数 2px
  dst.w = static_cast<float>(units->w);
  dst.h = static_cast<float>(units->h);
  Window::Render(units, nullptr, &dst);
}

void BuffUiSystem::RenderUi(GameSkill& sk, float x, float y) {
  auto id = sk.id;
  auto ski_node = SkillGameInstance::LoadSkiNode(id);
  if (ski_node == nullptr) {
    return;
  }
  auto* icon_node = ski_node->get_child(u"icon");
  if (icon_node == nullptr) {
    return;
  }
  auto icon = WzResource::LoadTexture(icon_node);
  if (icon == nullptr) {
    return;
  }
  const int64_t left = sk.destroy - Window::dt_now_;
  SDL_FRect pos_rect{
      x,
      y,
      static_cast<float>(icon->w),
      static_cast<float>(icon->h),
  };
  SDL_SetTextureAlphaMod(icon, static_cast<Uint8>(AlphaFor(left)));
  Window::Render(icon, NULL, &pos_rect);
  SDL_SetTextureAlphaMod(icon, 255);
  auto& mouse_pos = Window::mouse_pos_;
  if (SDL_PointInRectFloat(&mouse_pos, &pos_rect)) {
    mouse_ski = sk;
  }
  if (sk.duration != 0) {
    RenderCoolTime(left, static_cast<int64_t>(sk.duration), x, y);
    RenderLeftTime(left, x, y);
  }
}

void BuffUiSystem::RenderUi(GameItemBuff& gb, float x, float y) {
  // 道具 buff：BuffIcon.img/IconBase/0 垫底，道具 iconRaw 居中贴上去
  // （maplegd _compose_item_icon）。
  static auto* base_node = WzResource::ui_->find(u"BuffIcon.img/IconBase/0");
  const int64_t left = gb.destroy - Window::dt_now_;
  const auto alpha = static_cast<Uint8>(AlphaFor(left));
  if (base_node != nullptr) {
    auto* base = WzResource::LoadTexture(base_node);
    SDL_FRect base_rect{x, y, static_cast<float>(base->w),
                        static_cast<float>(base->h)};
    SDL_SetTextureAlphaMod(base, alpha);
    Window::Render(base, NULL, &base_rect);
    SDL_SetTextureAlphaMod(base, 255);
  }
  auto info = ItemGameInstance::LoadItemInfo(gb.id, 0);
  auto* icon_node = info == nullptr ? nullptr : info->get_child(u"iconRaw");
  if (icon_node == nullptr && info != nullptr) {
    icon_node = info->get_child(u"icon");
  }
  auto* icon =
      icon_node == nullptr ? nullptr : WzResource::LoadTexture(icon_node);
  SDL_FRect pos_rect{x, y, kIconSize, kIconSize};
  if (icon != nullptr) {
    pos_rect.w = static_cast<float>(icon->w);
    pos_rect.h = static_cast<float>(icon->h);
    pos_rect.x = x + std::max(0.0f, (kIconSize - pos_rect.w) / 2);
    pos_rect.y = y + std::max(0.0f, (kIconSize - pos_rect.h) / 2);
    SDL_SetTextureAlphaMod(icon, alpha);
    Window::Render(icon, NULL, &pos_rect);
    SDL_SetTextureAlphaMod(icon, 255);
  }
  SDL_FRect hit{x, y, kIconSize, kIconSize};
  auto& mouse_pos = Window::mouse_pos_;
  if (SDL_PointInRectFloat(&mouse_pos, &hit)) {
    mouse_item = gb;
  }
  if (gb.destroy) {
    RenderCoolTime(left, static_cast<int64_t>(gb.duration), x, y);
    RenderLeftTime(left, x, y);
  }
}

bool BuffUiSystem::RenderUiInfo() {
  if (!mouse_ski.has_value()) {
    return true;
  }
  // 有模态窗（NPC 对话框/Esc 菜单…）压在 buff 栏上面时不出技能提示：
  // cursor_ui_ 只在光标落在模态窗内时非空，光标停在右上角的 buff 图标上
  // 仍然会漏出来。
  if (CursorGameInstance::modal_overlay_) {
    return true;
  }
  if (CursorGameInstance::cursor_ui_ != nullptr) {
    return true;
  }
  auto ski = mouse_ski.value();
  // 宽度固定330
  const auto w = 390;
  auto& mouse_pos = Window::mouse_pos_;
  const auto& camera = CameraGameInstance::camera_;
  auto x = 0;
  if (mouse_pos.x + w <= camera.w) {
    x = mouse_pos.x;
  } else {
    x = camera.w - w;
  }
  TooltipUiSystem::RenderSkill(ski.id, ski.lv, x, mouse_pos.y);
  return true;
}

void BuffUiSystem::RenderUi() {
  // ski buff
  const auto& camera = CameraGameInstance::camera_;
  for (uint32_t i = 0; i < SkillGameInstance::ski_.size(); i++) {
    auto col = i % 5;
    auto row = i / 5;
    auto x = camera.w - 32 - col * 32;
    auto y = row * 32;
    RenderUi(SkillGameInstance::ski_[i], x, y);
  }
  auto ski_size = SkillGameInstance::ski_.size();
  for (uint32_t i = 0; i < ItemGameInstance::buff_.size(); i++) {
    auto col = (i + ski_size) % 5;
    auto row = (i + ski_size) / 5;
    auto x = camera.w - 32 - col * 32;
    auto y = row * 32;
    RenderUi(ItemGameInstance::buff_[i], x, y);
  }
}

void BuffUiSystem::EventMotion(SDL_Event* event) {
  auto& sys = System::render_systems_;
  std::erase(sys, RenderUiInfo);
  auto it = std::ranges::find(sys, &CursorRenderSystem::Render);
  if (it != sys.end()) {
    sys.insert(it, RenderUiInfo);
  }
}

bool BuffUiSystem::Render() {
  mouse_ski = std::nullopt;
  mouse_item = std::nullopt;
  RenderUi();
  return true;
}

bool BuffUiSystem::Event(SDL_Event* event) {
  switch (event->type) {
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (event->button.button == SDL_BUTTON_RIGHT) {
        if (CursorGameInstance::cursor_ui_ == nullptr) {
          if (mouse_ski.has_value()) {
            mouse_ski->end();
          }
          if (mouse_item.has_value()) {
            ItemGameInstance::UnuseBuffItem(mouse_item->id);
          }
        }
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      EventMotion(event);
      break;
    }
    default: {
      break;
    }
  }

  return true;
}

}  // namespace sdlms
