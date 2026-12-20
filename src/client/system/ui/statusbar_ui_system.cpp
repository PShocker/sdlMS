#include "src/client/system/ui/statusbar_ui_system.h"

#include "src/client/game/game_chat.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/chat_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/pet_game_instance.h"
#include "src/client/system/input/keyboard_input_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/cash_shop_ui_system.h"
#include "src/client/system/ui/character_stat_ui_system.h"
#include "src/client/system/ui/chat_log_ui_system.h"
#include "src/client/system/ui/quick_slot_ui_system.h"
#include "src/client/system/ui/component/text_input.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/client/system/ui/equip_ui_system.h"
#include "src/client/system/ui/keybinding_ui_system.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system/ui/package_ui_system.h"
#include "src/client/system/ui/skill_ui_system.h"
#include "src/client/system/ui/statusbar_menu_ui_system.h"
#include "src/client/system/ui/tooltip_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/party_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/freetype/freetype.h"
#include "src/common/request/client_request.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_main.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <SDL3/SDL_scancode.h>
#include <wz/Node.h>
#include <wz/Property.h>

#include <algorithm>
#include <cstdio>
#include <array>
#include <cmath>
#include <cstdint>
#include <flat_map>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

namespace {

// 聊天目标下拉（maplegd ChatTargetMenu）：宽 82，head 5 + 每行 18 + tail 5，
// 直贴在目标按钮上方。只列已接通的 All / Party 两档。
constexpr float kChatTargetW = 82.0f;
constexpr float kChatTargetHead = 5.0f;
constexpr float kChatTargetRow = 18.0f;
constexpr int kChatTargetCount = 2;
// 聊天目标下拉两行文案读 sdlMS.wz（chatTarget/*），首次使用时读取。
const std::u16string* ChatTargetText() {
  static const std::u16string kText[kChatTargetCount] = {
      WzResource::LoadMSString(u"chatTarget/all", u"/To All(/s)"),
      WzResource::LoadMSString(u"chatTarget/party", u"/To Party(/p)")};
  return kText;
}
constexpr GameChatEnum kChatTargetValue[kChatTargetCount] = {
    GameChatEnum::kMap, GameChatEnum::kParty};

SDL_FRect ChatTargetButtonRect() {
  auto screen_w = CameraGameInstance::camera_.w;
  auto screen_h = CameraGameInstance::camera_.h;
  return {static_cast<float>((screen_w - 808) / 2) + 8.0f,
          static_cast<float>((screen_h - 73)) + 11.0f, 80.0f, 18.0f};
}

SDL_FRect ChatTargetMenuRect() {
  const SDL_FRect button = ChatTargetButtonRect();
  const float height =
      kChatTargetHead * 2.0f + kChatTargetRow * kChatTargetCount;
  return {button.x, button.y - height, kChatTargetW, height};
}

std::u16string GroupDigits(uint64_t value) {
  std::u16string digits;
  do {
    digits.push_back(static_cast<char16_t>(u'0' + value % 10));
    value /= 10;
  } while (value != 0);
  std::reverse(digits.begin(), digits.end());
  std::u16string out;
  for (size_t i = 0; i < digits.size(); ++i) {
    if (i > 0 && (digits.size() - i) % 3 == 0) {
      out.push_back(u',');
    }
    out.push_back(digits[i]);
  }
  return out;
}

SDL_FPoint LoadGaugeVector(const char16_t* path, SDL_FPoint fallback) {
  auto* node = WzResource::ui_->find(path);
  if (node == nullptr || node->type != wz::Type::Vector2D) {
    return fallback;
  }
  return WzResource::LoadFpoint(node);
}

}  // namespace

void StatusbarUiSystem::RenderHmAlert() {
  static auto backgrnd = WzResource::LoadTexture(
      WzResource::ui_->find(u"StatusBar.img/backgrnd2"));

  auto screen_w = CameraGameInstance::camera_.w;
  auto screen_h = CameraGameInstance::camera_.h;
  auto base_x = (screen_w - backgrnd->w) / 2;
  auto base_y = (screen_h - backgrnd->h);

  auto hp = CharacterStatGameInstance::GetHp();
  auto max_hp = CharacterStatGameInstance::GetHpMax();
  auto hp_percent_now = (float)hp / max_hp;
  static auto hp_percent = hp_percent_now;
  hp_percent = std::lerp(hp_percent, hp_percent_now, 0.05);
  auto diff = std::abs(hp_percent - hp_percent_now);
  if (diff < std::pow(10, -4)) {
    hp_percent = hp_percent_now;
  }
  if (hp_percent_now < hp_percent && hp_percent <= 0.3) {
    auto now = Window::dt_now_;
    auto sum = 5 * 130;
    auto offset = now % sum;  // 取余，得到周期内偏移
    auto i = offset / 130;
    auto node = WzResource::ui_->find(u"StatusBar.img/alertHP");
    node = node->get_child(std::to_string(i));
    auto icon = WzResource::LoadTexture(node);
    SDL_FRect pos_rect{
        base_x + 223,
        base_y + 54,
        static_cast<float>(icon->w),
        static_cast<float>(icon->h),
    };
    Window::Render(icon, nullptr, &pos_rect);
  }

  auto mp = CharacterStatGameInstance::GetMp();
  auto max_mp = CharacterStatGameInstance::GetMpMax();
  auto mp_percent_now = (float)mp / max_mp;
  static auto mp_percent = mp_percent_now;
  mp_percent = std::lerp(mp_percent, mp_percent_now, 0.05);
  diff = std::abs(mp_percent - mp_percent_now);
  if (diff < std::pow(10, -4)) {
    mp_percent = mp_percent_now;
  }
  if (mp_percent_now < mp_percent && mp_percent <= 0.3) {
    auto now = Window::dt_now_;
    auto sum = 5 * 130;
    auto offset = now % sum;  // 取余，得到周期内偏移
    auto i = offset / 130;
    auto node = WzResource::ui_->find(u"StatusBar.img/alertMP");
    node = node->get_child(std::to_string(i));
    auto icon = WzResource::LoadTexture(node);
    SDL_FRect pos_rect{
        base_x + 331,
        base_y + 54,
        static_cast<float>(icon->w),
        static_cast<float>(icon->h),
    };
    Window::Render(icon, nullptr, &pos_rect);
  }
}

void StatusbarUiSystem::RenderBackgrnd() {
  static auto backgrnd = WzResource::LoadTexture(
      WzResource::ui_->find(u"StatusBar.img/backgrnd2"));
  auto screen_w = CameraGameInstance::camera_.w;
  auto screen_h = CameraGameInstance::camera_.h;
  auto base_x = (screen_w - backgrnd->w) / 2;
  auto base_y = (screen_h - backgrnd->h);
  SDL_FRect pos_rect = {base_x, base_y, static_cast<float>(backgrnd->w),
                        static_cast<float>(backgrnd->h)};
  Window::Render(backgrnd, nullptr, &pos_rect);

  static auto backgrnd2 = WzResource::LoadTexture(
      WzResource::ui_->find(u"StatusBar.img/canvas:backgrnd1"));
  pos_rect = {base_x + 7, base_y + 9, static_cast<float>(backgrnd2->w),
              static_cast<float>(backgrnd2->h)};
  Window::Render(backgrnd2, nullptr, &pos_rect);
  static auto gauge_label = WzResource::LoadTexture(
      WzResource::ui_->find(u"StatusBar.img/canvas:gaugeLabel"));
  pos_rect = {base_x + 223, base_y + 40, static_cast<float>(gauge_label->w),
              static_cast<float>(gauge_label->h)};
  Window::Render(gauge_label, nullptr, &pos_rect);
}

void StatusbarUiSystem::RenderGaugeText() {
  static auto backgrnd = WzResource::LoadTexture(
      WzResource::ui_->find(u"StatusBar.img/backgrnd2"));

  auto screen_w = CameraGameInstance::camera_.w;
  auto screen_h = CameraGameInstance::camera_.h;
  auto base_x = (screen_w - backgrnd->w) / 2;
  auto base_y = (screen_h - backgrnd->h);
  static auto num_node = WzResource::ui_->find(u"StatusBar.img/gauge/number");
  std::array<int32_t, 2> a = {
      CharacterStatGameInstance::GetHp(),
      CharacterStatGameInstance::GetMp(),
  };
  std::array<int32_t, 2> a2 = {
      CharacterStatGameInstance::GetHpMax(),
      CharacterStatGameInstance::GetMpMax(),
  };
  std::array<SDL_FPoint, 2> a3 = {
      SDL_FPoint{245, 42},
      SDL_FPoint{356, 42},
  };
  SDL_FRect pos_rect;
  for (auto i : {0, 1}) {
    auto l_bracket = WzResource::LoadTexture(num_node->get_child(u"["));
    auto r_bracket = WzResource::LoadTexture(num_node->get_child(u"]"));
    pos_rect = {base_x + a3[i].x, base_y + a3[i].y,
                static_cast<float>(l_bracket->w),
                static_cast<float>(l_bracket->h)};
    Window::Render(l_bracket, nullptr, &pos_rect);
    int32_t w = 6;
    a[i] = std::max(a[i], 0);
    auto num = std::to_string(a[i]);
    for (auto c : num) {
      pos_rect.x = base_x + w + a3[i].x;
      auto texture =
          WzResource::LoadTexture(num_node->get_child(std::string{c}));
      pos_rect.w = texture->w;
      pos_rect.h = texture->h;
      Window::Render(texture, nullptr, &pos_rect);
      w += 6;
    }
    auto texture = WzResource::LoadTexture(num_node->get_child(u"slash"));
    pos_rect.x = base_x + w + a3[i].x;
    pos_rect.w = texture->w;
    pos_rect.h = texture->h;
    Window::Render(texture, nullptr, &pos_rect);
    w += 6;

    num = std::to_string(a2[i]);
    for (auto c : num) {
      pos_rect.x = base_x + w + a3[i].x;
      auto texture =
          WzResource::LoadTexture(num_node->get_child(std::string{c}));
      pos_rect.w = texture->w;
      pos_rect.h = texture->h;
      Window::Render(texture, nullptr, &pos_rect);
      w += 6;
    }

    pos_rect.x = base_x + w + a3[i].x;
    pos_rect.w = r_bracket->w;
    pos_rect.h = r_bracket->h;
    Window::Render(r_bracket, nullptr, &pos_rect);
  }
  SDL_FPoint a4{473, 42};
  auto self_exp = CharacterStatGameInstance::GetExp();
  auto self_max_exp = CharacterStatGameInstance::GetExpMax();
  float self_exp_percent = (float)self_exp / self_max_exp;
  auto num = std::to_string(self_exp);
  int32_t w = 0;
  for (auto c : num) {
    pos_rect.x = base_x + w + a4.x;
    auto texture = WzResource::LoadTexture(num_node->get_child(std::string{c}));
    pos_rect.w = texture->w;
    pos_rect.h = texture->h;
    Window::Render(texture, nullptr, &pos_rect);
    w += 6;
  }
  auto l_bracket = WzResource::LoadTexture(num_node->get_child(u"["));
  auto r_bracket = WzResource::LoadTexture(num_node->get_child(u"]"));

  pos_rect.x += 8;
  Window::Render(l_bracket, nullptr, &pos_rect);

  auto exp_percent_num = std::format("{:.2f}", self_exp_percent * 100);
  for (auto c : exp_percent_num) {
    auto texture = WzResource::LoadTexture(num_node->get_child(std::string{c}));
    pos_rect.x += 6;
    pos_rect.w = texture->w;
    pos_rect.h = texture->h;
    Window::Render(texture, nullptr, &pos_rect);
  }
  auto percent_texture = WzResource::LoadTexture(num_node->get_child(u"%"));
  pos_rect.x += 6;
  pos_rect.w = percent_texture->w;
  pos_rect.h = percent_texture->h;
  Window::Render(percent_texture, nullptr, &pos_rect);

  pos_rect.x += 8;
  pos_rect.w = r_bracket->w;
  pos_rect.h = r_bracket->h;
  Window::Render(r_bracket, nullptr, &pos_rect);
}

void StatusbarUiSystem::RenderExpTooltip() {
  if (CursorGameInstance::cursor_ui_ != &StatusbarUiSystem::Render) {
    return;
  }
  static auto backgrnd = WzResource::LoadTexture(
      WzResource::ui_->find(u"StatusBar.img/backgrnd2"));
  if (backgrnd == nullptr) {
    return;
  }
  const float base_x =
      (CameraGameInstance::camera_.w - backgrnd->w) / 2.0f;
  const float base_y = CameraGameInstance::camera_.h - backgrnd->h;
  static const SDL_FPoint lt = LoadGaugeVector(
      u"StatusBar.img/gauge/vector:ExpGaugeLeftTop", {444.0f, 55.0f});
  static const SDL_FPoint rb = LoadGaugeVector(
      u"StatusBar.img/gauge/vector:ExpGaugeRightBottom", {561.0f, 71.0f});
  const SDL_FRect hover{base_x + lt.x, base_y + lt.y, rb.x - lt.x,
                        rb.y - lt.y};
  if (!SDL_PointInRectFloat(&Window::mouse_pos_, &hover)) {
    return;
  }
  const uint64_t exp = CharacterStatGameInstance::GetExp();
  uint64_t needed = CharacterStatGameInstance::GetExpMax();
  if (needed == UINT64_MAX) {
    needed = 0;
  }
  const uint64_t shown = needed > 0 ? std::min(exp, needed - 1) : exp;
  const std::u16string text =
      u"EXP: " + GroupDigits(shown) + u" / " + GroupDigits(needed);
  TooltipUiSystem::RenderStr(text, Window::mouse_pos_.x + 20.0f,
                             Window::mouse_pos_.y);
}

void StatusbarUiSystem::RenderCharacterStat() {
  static auto backgrnd = WzResource::LoadTexture(
      WzResource::ui_->find(u"StatusBar.img/backgrnd2"));

  auto screen_w = CameraGameInstance::camera_.w;
  auto screen_h = CameraGameInstance::camera_.h;
  auto base_x = (screen_w - backgrnd->w) / 2;
  auto base_y = (screen_h - backgrnd->h);

  static auto gauge_hp = WzResource::LoadTexture(
      WzResource::ui_->find(u"StatusBar.img/gauge/layer:gaugeHp"));

  static auto gray = WzResource::LoadTexture(
      WzResource::ui_->find(u"StatusBar.img/gauge/canvas:gaugeBack"));

  auto hp = CharacterStatGameInstance::GetHp();
  auto max_hp = CharacterStatGameInstance::GetHpMax();
  auto hp_percent_now = (float)hp / max_hp;
  static auto hp_percent = hp_percent_now;
  SDL_FRect pos_rect;
  pos_rect = {
      base_x + 224,
      base_y + 56,
      static_cast<float>(gauge_hp->w),
      static_cast<float>(gray->h),
  };
  Window::Render(gray, nullptr, &pos_rect);

  hp_percent = std::lerp(hp_percent, hp_percent_now, 0.05);
  SDL_FRect src_rect{
      0,
      0,
      static_cast<float>(gauge_hp->w * hp_percent),
      static_cast<float>(gauge_hp->h),
  };
  pos_rect = {
      base_x + 224,
      base_y + 56,
      static_cast<float>(src_rect.w),
      static_cast<float>(gauge_hp->h),
  };
  Window::Render(gauge_hp, &src_rect, &pos_rect);

  auto mp = CharacterStatGameInstance::GetMp();
  auto max_mp = CharacterStatGameInstance::GetMpMax();
  auto mp_percent_now = (float)mp / max_mp;
  static auto mp_percent = mp_percent_now;
  static auto gauge_mp = WzResource::LoadTexture(
      WzResource::ui_->find(u"StatusBar.img/gauge/layer:gaugeMp"));
  pos_rect = {
      base_x + 332,
      base_y + 56,
      static_cast<float>(gauge_mp->w),
      static_cast<float>(gray->h),
  };
  Window::Render(gray, nullptr, &pos_rect);

  mp_percent = std::lerp(mp_percent, mp_percent_now, 0.05f);
  if (std::abs(mp_percent - mp_percent_now) < std::pow(10, -4)) {
    mp_percent = mp_percent_now;
  }

  src_rect = {
      0,
      0,
      static_cast<float>(gauge_mp->w * mp_percent),
      static_cast<float>(gauge_mp->h),
  };

  pos_rect = {base_x + 332, base_y + 56, static_cast<float>(src_rect.w),
              static_cast<float>(gauge_mp->h)};
  Window::Render(gauge_mp, &src_rect, &pos_rect);

  static auto gauge_exp = WzResource::LoadTexture(
      WzResource::ui_->find(u"StatusBar.img/gauge/layer:gaugeExp"));
  auto exp = CharacterStatGameInstance::GetExp();
  auto max_exp = CharacterStatGameInstance::GetExpMax();
  auto exp_percent_now = std::min(1.0f, (float)exp / max_exp);
  static auto exp_percent = exp_percent_now;
  pos_rect = {
      base_x + 445,
      base_y + 56,
      static_cast<float>(gauge_exp->w),
      static_cast<float>(gray->h),
  };
  Window::Render(gray, nullptr, &pos_rect);

  exp_percent = std::lerp(exp_percent, exp_percent_now, 0.05f);
  if (std::abs(exp_percent - exp_percent_now) < std::pow(10, -4)) {
    exp_percent = exp_percent_now;
  }
  exp_percent = std::min(1.0f, exp_percent);

  src_rect = {
      0,
      0,
      static_cast<float>(gauge_exp->w * exp_percent),
      static_cast<float>(gauge_exp->h),
  };

  pos_rect = {base_x + 445, base_y + 56, static_cast<float>(src_rect.w),
              static_cast<float>(gauge_exp->h)};
  Window::Render(gauge_exp, nullptr, &pos_rect);

  static auto gauge_cover = WzResource::LoadTexture(
      WzResource::ui_->find(u"StatusBar.img/layer:gaugeCover"));
  pos_rect = {base_x + 223, base_y + 55, static_cast<float>(gauge_cover->w),
              static_cast<float>(gauge_cover->h)};
  Window::Render(gauge_cover, nullptr, &pos_rect);

  // job
  auto job_name =
      JobSkillGameInstance::LoadJobName(CharacterGameInstance::self_.job);
  Freetype::LoadSize(12);
  Freetype::LoadColor(255, 255, 255, 255);
  Freetype::DrawLine(job_name, base_x + 88, base_y + 36);
  // name
  const auto& self = CharacterGameInstance::self_;
  auto& self_name = self.name;
  Freetype::LoadSize(12);
  Freetype::LoadColor(255, 255, 255, 255);
  Freetype::DrawLine(self_name, base_x + 88, base_y + 52);

  // level：数字取自 Basic.img/LevelNo（与 maplegd 一致；095 的
  // StatusBar.img/lvNumber 与它是同一套 11x13 字形，只是挂在不同 img 下）。
  static auto lv_number = WzResource::ui_->find(u"Basic.img/LevelNo");
  auto level = self.level;
  auto level_str = std::to_string(level);
  pos_rect.x = base_x + 44;
  pos_rect.y = base_y + 49;
  int32_t w = 0;
  int digits = level == 0 ? 1 : static_cast<int>(std::log10(level)) + 1;
  pos_rect.x += (36 - digits * 12) / (digits + 1);
  for (auto c : level_str) {
    auto t = WzResource::LoadTexture(lv_number->get_child(std::string{c}));
    pos_rect.x += w;
    pos_rect.w = t->w;
    pos_rect.h = t->h;
    Window::Render(t, nullptr, &pos_rect);
    w = 12;
  }

  RenderGaugeText();
}


UIComponents& StatusbarUiSystem::GetComponent() {
  const static std::array<Button::Callback, 11> kCallbacks = {
      EventButtonCashshop,  EventButtonMenu,    EventButtonShortcut,
      EventButtonMailbox,   EventButtonEquip,   EventButtonInven,
      EventButtonStat,      EventButtonSkill,   EventButtonKeybind,
      EventButtonQuickslot, EventButtonChatlog,
  };

  components_.clear();
  static auto cash_shop =
      WzResource::ui_->find(u"StatusBar.img/button:CashShop");
  static auto menu = WzResource::ui_->find(u"StatusBar.img/button:Menu");
  static auto shortcut =
      WzResource::ui_->find(u"StatusBar.img/button:Shortcut");
  static auto mailbox = WzResource::ui_->find(u"StatusBar.img/button:Mailbox");
  static auto equip = WzResource::ui_->find(u"StatusBar.img/button:Equip");
  static auto inven = WzResource::ui_->find(u"StatusBar.img/button:Inven");
  static auto stat = WzResource::ui_->find(u"StatusBar.img/button:Stat");
  static auto skill = WzResource::ui_->find(u"StatusBar.img/button:Skill");
  static auto key = WzResource::ui_->find(u"StatusBar.img/button:Key");
  static auto quick_slot =
      WzResource::ui_->find(u"StatusBar.img/button:QuickSlot");
  static auto quick_slot_d =
      WzResource::ui_->find(u"StatusBar.img/button:QuickSlotD");
  static auto chat_log_min =
      WzResource::ui_->find(u"StatusBar.img/button:ChatLogMin");

  std::array buttons_node = {
      cash_shop,     //
      menu,          //
      shortcut,      //
      mailbox,       //
      equip,         //
      inven,         //
      stat,          //
      skill,         //
      key,           //
      // 快捷栏显示时是 QuickSlot（点了收起），收起时换成 QuickSlotD（点了展开）。
      QuickSlotUiSystem::shown_ ? quick_slot : quick_slot_d,  //
      chat_log_min,  //
  };
  const static std::array buttons_rect = {
      SDL_FRect{578, 38, 73, 34},  // CashShop
      SDL_FRect{652, 38, 73, 34},  // Menu
      SDL_FRect{726, 38, 73, 34},  // Shortcut
      SDL_FRect{578, 11, 22, 19},  // Mailbox
      SDL_FRect{621, 10, 28, 20},  // Equip
      SDL_FRect{651, 10, 28, 20},  // Inven
      SDL_FRect{681, 10, 28, 20},  // Stat StatUp
      SDL_FRect{711, 10, 28, 20},  // Skill SkillUp
      SDL_FRect{741, 10, 28, 20},  // Key
      SDL_FRect{771, 10, 28, 20},  // QuickSlot QuickSlotD
      SDL_FRect{539, 14, 12, 12},  // ChatLogMin ChatLogMax
  };

  auto screen_w = CameraGameInstance::camera_.w;
  auto screen_h = CameraGameInstance::camera_.h;
  auto base_x = (screen_w - 808) / 2;
  auto base_y = (screen_h - 73);

  for (size_t i = 0; i < buttons_node.size(); ++i) {
    SDL_FRect rect = buttons_rect[i];
    rect.x += base_x;
    rect.y += base_y;
    Button button{.node = buttons_node[i],
                  .rect = rect,
                  .enable = true,
                  .focused = CursorGameInstance::cursor_ui_ == Render &&
                             !CursorGameInstance::modal_overlay_};
    components_.push_back(button);
    if (i < kCallbacks.size()) {
      std::get<Button>(components_.back()).callback = kCallbacks[i];
    }
  }
  return components_;
}


void StatusbarUiSystem::RenderChat() {
  auto screen_w = CameraGameInstance::camera_.w;
  auto screen_h = CameraGameInstance::camera_.h;
  auto base_x = (screen_w - 808) / 2;
  auto base_y = (screen_h - 73);
  if (chat_type_.has_value()) {
    static auto target_select =
        WzResource::ui_->find(u"StatusBar.img/chat/button:ChatTargetSelect");
    // 按钮位置 = normal 画布 origin 取负：maplegd 的 ChatTargetSelect 在 (8,11)。
    SDL_FRect pos_rect{8 + base_x, 11 + base_y, 80, 18};
    Button{.node = target_select,
           .rect = pos_rect,
           .focused = CursorGameInstance::cursor_ui_ == Render &&
                      !CursorGameInstance::modal_overlay_}
        .Render();
    Freetype::LoadSize(12);
    Freetype::LoadColor(255, 255, 255, 255);
    auto s = LoadChatType();
    auto w = Freetype::LoadW(s);
    Freetype::DrawLine(s, pos_rect.x + 40 - w / 2, pos_rect.y);

    chat_.Render();
  } else {
    static auto chat_background = WzResource::LoadTexture(
        WzResource::ui_->find(u"StatusBar.img/chat/canvas:chatbackgrnd2"));
    SDL_FRect pos_rect = {
        base_x + 7,
        base_y + 8,
        static_cast<float>(chat_background->w),
        static_cast<float>(chat_background->h),
    };
    Window::Render(chat_background, nullptr, &pos_rect);
  }
}

void StatusbarUiSystem::RenderBackChat() {
  auto it =
      std::ranges::find(System::render_systems_, &ChatLogUiSystem::Render);
  if (it != System::render_systems_.end()) {
    return;
  }
  if (ChatGameInstance::chats_.empty()) {
    return;
  }
  auto back = ChatGameInstance::chats_.back();
  // 聊天条的文字格子：maplegd 的 chat/vector:chatlog_lt (20,12)～chatlog_rb
  // (520,12)；字号按界面习惯用 12。DrawLine 的 y 是行盒顶部（字形约 +5），
  // 所以 y 取 10。颜色跟聊天类型走（私聊绿、组队粉红、其余白）。
  Freetype::LoadSize(12);
  // 系统提示（095 CHATLOG_ADD type 7）没有发送者，不带“名字:”前缀。
  auto str = back.type == GameChatEnum::kSystem
                 ? back.text
                 : back.owner + u":" + back.text;
  auto screen_w = CameraGameInstance::camera_.w;
  auto screen_h = CameraGameInstance::camera_.h;
  auto base_x = (screen_w - 808) / 2;
  auto base_y = (screen_h - 73);
  const GameChatColor color = ChatColor(back.type);
  Freetype::LoadColor(color.r, color.g, color.b, 255);
  auto w = Freetype::LoadW(str);
  bool point = false;
  while (w > 500) {
    str.pop_back();
    w = Freetype::LoadW(str);
    point = true;
  }
  if (point) {
    str = str + u"...";
  }
  Freetype::DrawLine(str, base_x + 20, base_y + 10);
}

void StatusbarUiSystem::RenderChatTargetMenu() {
  if (!chat_target_menu_) {
    return;
  }
  const SDL_FRect menu = ChatTargetMenuRect();
  static auto head = WzResource::LoadTexture(
      WzResource::ui_->find(u"StatusBar.img/chat/targetSelect/head"));
  static auto body = WzResource::LoadTexture(
      WzResource::ui_->find(u"StatusBar.img/chat/targetSelect/body"));
  static auto tail = WzResource::LoadTexture(
      WzResource::ui_->find(u"StatusBar.img/chat/targetSelect/tail"));
  auto draw = [](SDL_Texture* texture, float x, float y) {
    if (texture == nullptr) {
      return;
    }
    SDL_FRect rect{x, y, static_cast<float>(texture->w),
                   static_cast<float>(texture->h)};
    Window::Render(texture, nullptr, &rect);
  };
  draw(head, menu.x, menu.y);
  for (int i = 0; i < kChatTargetCount; ++i) {
    draw(body, menu.x, menu.y + kChatTargetHead + kChatTargetRow * i);
  }
  draw(tail, menu.x,
       menu.y + kChatTargetHead + kChatTargetRow * kChatTargetCount);
  Freetype::LoadSize(12);
  Freetype::LoadColor(255, 255, 255, 255);
  const std::u16string* target_text = ChatTargetText();
  for (int i = 0; i < kChatTargetCount; ++i) {
    // maplegd 的文字格在行顶 +4；DrawLine 的 y 是行盒顶部（字形约 +5）。
    Freetype::DrawLine(target_text[i], menu.x + 4.0f,
                       menu.y + kChatTargetHead + kChatTargetRow * i + 2.0f);
  }
}

bool StatusbarUiSystem::Render() {
  ChatGameInstance::Trim();
  if (Window::picture_mode_) {
    return true;
  }
  RenderBackgrnd();
  RenderChat();
  RenderUI();
  RenderCharacterStat();
  RenderHmAlert();
  RenderBackChat();
  RenderChatTargetMenu();
  return true;
}

SDL_FPoint StatusbarUiSystem::LoadWh() {
  return {808, 73};
}

bool StatusbarUiSystem::CursorIn() {
  auto wh = LoadWh();
  auto screen_w = CameraGameInstance::camera_.w;
  auto screen_h = CameraGameInstance::camera_.h;
  auto base_x = (screen_w - wh.x) / 2;
  auto base_y = (screen_h - wh.y);
  SDL_FRect pos_rect = {base_x, base_y, wh.x, wh.y};
  return SDL_PointInRectFloat(&Window::mouse_pos_, &pos_rect);
}

void StatusbarUiSystem::EventButtonCashshop() {
  // 打开/关闭现金商店覆盖层（参考 095 CCashShop：ESC 或按钮退出）。
  // 进店前置条件：攻击动作或 alert（受击硬直）期间不允许进入，弹 NoticeUI 说明；
  // 已经打开时随时可以关。
  if (!CashShopUiSystem::IsOpen()) {
    const bool attacking =
        CharacterLogicSystem::LoadActionType(CharacterGameInstance::self_) ==
        CharacterLogicSystem::ActionEnum::kAttack;
    if (attacking || CharacterLogicSystem::IsAlert()) {
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
      NoticeUiSystem::notice_text_ =
          WzResource::GetLanguage() == WzLanguage::kEnglish
              ? WzResource::LoadMSString(
                    u"statusbar2/t0",
                    u"You cannot enter the Cash Shop during battle.")
              : WzResource::LoadMSString(u"statusbar/t0",
                                         u"战斗或受击状态下无法进入现金商店。");
      NoticeUiSystem::Open();
      return;
    }
  }
  CashShopUiSystem::Toggle();
  return;
}

void StatusbarUiSystem::EventButtonMenu() {
  StatusbarMenuUiSystem::menu_type_ = StatusbarMenuUiSystem::MenuEnums::kMenu;
  StatusbarMenuUiSystem::Toggle();
  return;
}

void StatusbarUiSystem::EventButtonShortcut() {
  StatusbarMenuUiSystem::menu_type_ =
      StatusbarMenuUiSystem::MenuEnums::kShortcut;
  StatusbarMenuUiSystem::Toggle();
  return;
}

void StatusbarUiSystem::EventButtonMailbox() {
  return;
}

void StatusbarUiSystem::EventButtonEquip() {
  EquipUiSystem::Toggle();
  return;
}

void StatusbarUiSystem::EventButtonInven() {
  PackageUiSystem::Toggle();
  return;
}

void StatusbarUiSystem::EventButtonStat() {
  CharacterStatUiSystem::Toggle();
  return;
}

void StatusbarUiSystem::EventButtonSkill() {
  SkillUiSystem::Toggle();
  return;
}

void StatusbarUiSystem::EventButtonKeybind() {
  KeybindingUiSystem::Toggle();
  return;
}

void StatusbarUiSystem::EventButtonQuickslot() {
  // maplegd：状态栏的 QuickSlot 按钮显示/隐藏快捷栏（hideAnimDuration 滑动）。
  QuickSlotUiSystem::Toggle();
  return;
}

void StatusbarUiSystem::EventButtonChatlog() {
  ChatLogUiSystem::Toggle();
  if (chat_type_.has_value()) {
    chat_type_ = std::nullopt;
  } else {
    chat_type_ = GameChatEnum::kMap;
  }
  return;
}

std::u16string StatusbarUiSystem::LoadChatType() {
  switch (chat_type_.value()) {
    case GameChatEnum::kMap: {
      return WzResource::LoadMSString(u"chatType/all", u"All");
    }
    case GameChatEnum::kWhisper: {
      return WzResource::LoadMSString(u"chatType/whisper", u"Whisper");
    }
    case GameChatEnum::kParty: {
      return WzResource::LoadMSString(u"chatType/party", u"Party");
    }
    case GameChatEnum::kGuild: {
      return WzResource::LoadMSString(u"chatType/guild", u"Guild");
    }
    case GameChatEnum::kSystem: {
      // 系统提示并进 All 频道，聊天目标选择里不会单独出现。
      return WzResource::LoadMSString(u"chatType/all", u"All");
    }
  }
  return u"";
}

bool StatusbarUiSystem::EventUI(SDL_Event* event) {
  return DispatchButtonClick(GetComponent(), true);
}

bool StatusbarUiSystem::HitChatTargetButton(float x, float y) {
  SDL_FPoint mouse{x, y};
  const SDL_FRect button = ChatTargetButtonRect();
  return SDL_PointInRectFloat(&mouse, &button);
}

void StatusbarUiSystem::SetChatTarget(GameChatEnum target) {
  chat_target_ = target;
  chat_type_ = target;
  AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
}

void StatusbarUiSystem::PushSystemChat(const std::u16string& text) {
  GameChat chat{};
  chat.type = GameChatEnum::kSystem;
  chat.text = text;
  chat.time = Window::dt_time_;
  ChatGameInstance::chats_.push_back(std::move(chat));
}

bool StatusbarUiSystem::EventChatTargetMenu(SDL_Event* event) {
  switch (event->type) {
    case SDL_EVENT_KEY_DOWN: {
      // maplegd：Esc / Enter 关掉菜单，其余按键也被菜单吃掉。
      const auto scan = event->key.scancode;
      if (scan == SDL_SCANCODE_ESCAPE || scan == SDL_SCANCODE_RETURN) {
        chat_target_menu_ = false;
      }
      return true;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (event->button.button != SDL_BUTTON_LEFT) {
        return true;
      }
      chat_target_menu_ = false;
      SDL_FPoint mouse{event->button.x, event->button.y};
      const SDL_FRect menu = ChatTargetMenuRect();
      if (SDL_PointInRectFloat(&mouse, &menu)) {
        const int row = static_cast<int>(
            (mouse.y - (menu.y + kChatTargetHead)) / kChatTargetRow);
        if (row >= 0 && row < kChatTargetCount) {
          SetChatTarget(kChatTargetValue[row]);
        }
      }
      return true;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      return true;
    }
    case SDL_EVENT_TEXT_INPUT:
    case SDL_EVENT_TEXT_EDITING: {
      // 菜单开着的时候不往输入框里打字（maplegd 的菜单同样吃掉按键）。
      return true;
    }
    default: {
      return false;
    }
  }
}


void StatusbarUiSystem::EventMotionBtAudio(SDL_Event* event) {
  static int8_t bt_audio = -1;
  int8_t bt_in = static_cast<int8_t>(ButtonHoverIndex(GetComponent()));
  if (bt_in != -1 && bt_audio != bt_in) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseOver");
  }
  bt_audio = bt_in;
}

bool StatusbarUiSystem::Event(SDL_Event* event) {
  // 目标下拉是模态的：开着时先给它处理，按键不再落到输入框/游戏。
  if (chat_target_menu_ && EventChatTargetMenu(event)) {
    return false;
  }
  // 打字时点“All/Party”按钮：开关目标下拉，别把输入焦点让出去。
  if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
      event->button.button == SDL_BUTTON_LEFT && chat_type_.has_value() &&
      HitChatTargetButton(event->button.x, event->button.y)) {
    chat_target_menu_ = !chat_target_menu_;
    AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
    return false;
  }
  auto cr = chat_.Event(event);
  bool r = true;
  switch (event->type) {
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        if (CursorGameInstance::cursor_ui_ == Render) {
          EventUI(event);
          r = false;
        }
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        std::erase(System::event_systems_, KeyboardInputSystem::Event);
        if (cr) {
          // close input
          System::event_systems_.push_back(KeyboardInputSystem::Event);
        } else {
          // 点进聊天框开始打字：键盘系统被摘掉后，之前按着的方向键收不到
          // key-up，退出聊天会让人物一直朝那个方向走；先清掉按键状态。
          KeyboardInputSystem::Reset();
        }
        r = false;
      }
      break;
    }
    case SDL_EVENT_KEY_DOWN: {
      auto scan_code = event->key.scancode;
      switch (scan_code) {
        case SDL_SCANCODE_F9: {
          // 开发用：依次释放各职业组队增益（验证 buff 同步）
          DebugCastNextPartyBuff();
          break;
        }
        case SDL_SCANCODE_F10: {
          // 开发用：依次释放各职业主动技能（自动换武器）
          DebugCastNextSkill();
          break;
        }
        case SDL_SCANCODE_F11: {
          // 开发用：身边生成一只蜗牛，用于测试攻击技能
          DebugSpawnMob(100100);
          break;
        }
        case SDL_SCANCODE_RETURN: {
          std::erase(System::event_systems_, KeyboardInputSystem::Event);
          ChatLogUiSystem::Toggle();
          if (chat_type_.has_value()) {
            const std::u16string line = chat_.text;
            // maplegd ChatInput._submit：斜杠命令（含本地调试命令）也会进历史。
            if (!line.empty()) {
              RememberChat(line);
            }
            // 聊天目标切换指令：/p /party /a /all（只换目标，输入框留着继续打）。
            if (line == u"/p" || line == u"/party") {
              SetChatTarget(GameChatEnum::kParty);
              chat_.text.clear();
              chat_.cur = 0;
              r = false;
              break;
            }
            if (line == u"/a" || line == u"/all") {
              SetChatTarget(GameChatEnum::kMap);
              chat_.text.clear();
              chat_.cur = 0;
              r = false;
              break;
            }
            EventChatSend();
            chat_type_ = std::nullopt;
            chat_target_menu_ = false;
            chat_.Close();
            System::event_systems_.push_back(KeyboardInputSystem::Event);
          } else {
            // 沿用上一次选的目标（maplegd 的 target 跨开合保留）。
            chat_type_ = chat_target_;
            chat_.Active();
            chat_history_idx_ = chat_history_.size();
            KeyboardInputSystem::Reset();
          }
          r = false;
          break;
        }
        case SDL_SCANCODE_UP: {
          if (chat_.active) {
            BrowseChatHistory(-1);
            r = false;
          }
          break;
        }
        case SDL_SCANCODE_DOWN: {
          if (chat_.active) {
            BrowseChatHistory(1);
            r = false;
          }
          break;
        }
        case SDL_SCANCODE_TAB: {
          // maplegd ChatInput：Tab 在可选的聊天目标间循环（没队伍时跳过 Party）。
          if (chat_.active && PartyGameInstance::data_.has_value()) {
            SetChatTarget(chat_type_.value_or(GameChatEnum::kMap) ==
                                  GameChatEnum::kParty
                              ? GameChatEnum::kMap
                              : GameChatEnum::kParty);
            r = false;
          }
          break;
        }
        default: {
          break;
        }
      }
      break;
    }
    case SDL_EVENT_KEY_UP: {
      auto scan_code = event->key.scancode;
      switch (scan_code) {
        case SDL_SCANCODE_RETURN: {
          break;
        }
        default: {
          break;
        }
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      EventMotionBtAudio(event);
      break;
    }
    default: {
      break;
    }
  }

  return r;
}

void StatusbarUiSystem::DebugCastNextPartyBuff() {
  struct DebugBuff {
    const char16_t* job;
    const char16_t* skill;
  };
  static const DebugBuff kBuffs[] = {
      {u"110", u"1101004"},  // 剑客 Rage
      {u"230", u"2301003"},  // 牧师 Bless
      {u"210", u"2101000"},  // 火毒 Meditation
      {u"220", u"2201000"},  // 冰雷 Meditation
      {u"410", u"4101001"},  // 刺客 Haste
      {u"420", u"4201001"},  // 侠盗 Haste
  };
  static size_t index = 0;
  const auto& b = kBuffs[index % std::size(kBuffs)];
  ++index;

  CharacterGameInstance::self_.job = b.job;
  // 补 1 级技能，否则 LoadSkiLevel 为 0 → time 取不到 → buff 只有 1 秒
  const uint32_t ski_id =
      static_cast<uint32_t>(std::stoul(std::string(b.skill, b.skill + 7)));
  JobSkillGameInstance::skill_point_[ski_id] = 1;
  auto& skills = SkillGameInstance::Skis();
  if (!skills.contains(b.skill) || !skills[b.skill].use) {
    return;
  }
  auto& ski = skills[b.skill];
  ski.use(0, 1);
}

void StatusbarUiSystem::DebugCastNextSkill() {
  struct Step {
    uint32_t weapon;  // 0 = 不改武器
    uint32_t skill;
  };
  static const Step kSteps[] = {
      {1302000, 1001000},  // 战士 Iron Body
      {1302000, 1001001},  // 战士 Power Strike
      {1302000, 1001002},  // 战士 Slash Blast
      {1402000, 1101004},  // 剑客 Rage
      {1402000, 1101005},  // 剑客 Rush
      {1302000, 1201004},  // 页游
      {1302000, 1201005},
      {1432000, 1301004},  // 枪战 Iron Will
      {1432000, 1301005},  // 枪战 Rush
      {1402000, 1111000},  // 十字军 Combo
      {1402000, 1111003},
      {1372000, 2001002},  // 法师 Energy Bolt
      {1372000, 2101000},  // 火毒 Meditation
      {1372000, 2101002},  // 火毒 Slow
      {1372000, 2101001},
      {1372000, 2201000},  // 冰雷 Meditation
      {1372000, 2201002},  // 冰雷 Slow
      {1372000, 2301000},  // 牧师 Teleport
      {1372000, 2301001},  // 牧师 Heal
      {1372000, 2301003},  // 牧师 Bless
      {1372000, 2301004},  // 牧师 Holy Arrow
      {1452000, 3001000},  // 弓手 Focus
      {1452000, 3001002},  // 弓手 Double Shot
      {1452000, 3101001},  // 猎人
      {1452000, 3101003},
      {1462000, 3201001},  // 弩手
      {1462000, 3201003},
      {1332000, 4001001},  // 盗贼 Dark Sight
      {1332000, 4001000},
      {1472000, 4101000},  // 刺客
      {1472000, 4101001},  // 刺客 Haste
      {1472000, 4101002},  // 刺客 Drain
      {1332000, 4201000},  // 侠盗
      {1332000, 4201001},  // 侠盗 Haste
      {1332000, 4201002},  // 侠盗 Steal
      {1332000, 4201003},  // 侠盗 Savage Blow
      {1332000, 4211001},
      {1332000, 4211004},
      {1472000, 4111004},  // 隐士
      {1472000, 4111005},
  };
  static size_t index = 0;
  const size_t step_no = index % std::size(kSteps);
  const auto& step = kSteps[step_no];
  ++index;
  if (step.weapon != 0) {
    DebugSetWeapon(step.weapon);
  }
  const size_t buffs_before = SkillGameInstance::ski_.size();
  DebugCastSkill(step.skill);
  const size_t buffs_after = SkillGameInstance::ski_.size();

  // 记录结果：buff 技能看 buff 数变化，攻击技能看第一只怪的血量
  std::string mob_info = "-";
  if (!MobGameInstance::data_.empty()) {
    const auto& mob = MobGameInstance::data_.begin()->second.mob;
    mob_info = std::string(mob.id.begin(), mob.id.end()) +
               "(hp " + std::to_string(mob.hp) + "/" +
               std::to_string(mob.max_hp) + ")";
  }
  fprintf(stderr,
          "[skill] step=%zu weapon=%u skill=%u buffs=%zu->%zu mob=%s\n",
          step_no, step.weapon, step.skill, buffs_before, buffs_after,
          mob_info.c_str());
}

void StatusbarUiSystem::DebugCastSkill(uint32_t id) {
  auto tmp = std::format("{:07d}", id);
  std::u16string ski_id{tmp.begin(), tmp.end()};
  auto& skills = SkillGameInstance::Skis();
  if (!skills.contains(ski_id) || !skills[ski_id].use) {
    return;
  }
  skills[ski_id].use(0, 1);
}

void StatusbarUiSystem::DebugSetWeapon(uint32_t equip_id) {
  // 只覆盖武器“类型”判定（技能前置用），不替换实际装备，
  // 否则 avatar 数据里没有这把武器的贴图，绘制时会 flat_map::at 抛异常。
  // 传 0~99 时直接当 WeaponType 用（不查装备数据，测试更稳）。
  if (equip_id < 100) {
    EquipGameInstance::debug_weapon_type_ = static_cast<int>(equip_id);
    return;
  }
  auto tmp = std::format("{:08d}", equip_id);
  std::u16string id{tmp.begin(), tmp.end()};
  // 装备 id 前 5 位即武器大类（30 单手剑 / 33 短刀 / 37 短杖 / 38 长杖 /
  // 40 双手剑 / 43 枪 / 45 弓 / 46 弩 / 47 拳套），据此同时覆盖 type 和 enum。
  const int weapon_enum = static_cast<int>((equip_id / 10000) % 100);
  EquipGameInstance::debug_weapon_enum_ = weapon_enum;

  int weapon_type = 0;
  if (weapon_enum >= 30 && weapon_enum <= 34) {
    weapon_type = 1;  // 单手剑/斧/钝器/短刀
  } else if (weapon_enum >= 40 && weapon_enum <= 42) {
    weapon_type = 5;  // 双手剑/斧/钝器
  } else if (weapon_enum == 43 || weapon_enum == 44) {
    weapon_type = 2;  // 枪/矛
  } else if (weapon_enum == 45) {
    weapon_type = 3;  // 弓
  } else if (weapon_enum == 46) {
    weapon_type = 4;  // 弩
  } else if (weapon_enum == 37 || weapon_enum == 38) {
    weapon_type = 6;  // 短杖/长杖
  } else if (weapon_enum == 47) {
    weapon_type = 7;  // 拳套
  }
  EquipGameInstance::debug_weapon_type_ = weapon_type;
}

void StatusbarUiSystem::DebugSpawnMob(uint32_t mob_id) {
  auto& g = CharacterGameInstance::self_;
  fbs::ClientCreateMobT ccm;
  ccm.map_id = SceneSystemInstance::map_id_;
  ccm.mobs.emplace_back(std::make_unique<fbs::MobT>());
  auto& mob = ccm.mobs.back();
  mob->mob_id = static_cast<int32_t>(mob_id);
  mob->state = std::make_unique<fbs::LifeStateT>(fbs::LifeStateT{
      .x = g.pos.x + 60.0f,
      .y = g.pos.y,
      .action_animate = true,
      .page = g.page,
      .fh = static_cast<int16_t>(CharacterLogicSystem::self_fh_),
  });
  ClientRequest::SendToHost(ccm);
}

void StatusbarUiSystem::EventChatSend() {
  if (chat_.text == u"") {
    return;
  }

  auto send_chat = [](fbs::ChatEnum type, const std::u16string& to_name,
                      const std::u16string& msg) {
    fbs::ClientCharacterChatT cct;
    cct.map_id = SceneSystemInstance::map_id_;
    cct.payload = std::make_unique<fbs::CharacterChatT>();
    cct.payload->type = type;
    cct.payload->payload = {msg.begin(), msg.end()};
    cct.payload->to_name = {to_name.begin(), to_name.end()};
    ClientRequest::SendToHost(cct);
  };

  // 095 私聊：/w 名字 内容
  // ===== 开发用指令（仅本地，不走网络）=====
  //   /job 110            切换职业（如 100/110/230/410...）
  //   /lv 120             切换人物等级（1～200），并重置 AP
  //   /skill 1101004 20   学习/设置技能等级
  //   /cast 1101004       直接释放技能（等价于点技能）
  // 调试：/item 2000000 100  给自己发可堆叠物品（测试交易数量输入）
  if (chat_.text.starts_with(u"/item ")) {
    auto arg = chat_.text.substr(6);
    std::u16string id;
    std::u16string num;
    bool second = false;
    for (char16_t c : arg) {
      if (c == u' ') {
        second = true;
        continue;
      }
      (second ? num : id).push_back(c);
    }
    if (id.size() == 7 && !num.empty()) {
      uint32_t n = 0;
      for (char16_t c : num) {
        if (c < u'0' || c > u'9') {
          n = 0;
          break;
        }
        n = n * 10 + (c - u'0');
      }
      if (n > 0) {
        auto item = ItemGameInstance::LoadItem(id, n);
        PackageGameInstance::AddItem(item);
      }
    }
    Reset();
    return;
  }
  if (chat_.text.starts_with(u"/job ")) {
    auto arg = chat_.text.substr(5);
    if (arg.size() == 3 &&
        std::all_of(arg.begin(), arg.end(),
                    [](char16_t c) { return c >= u'0' && c <= u'9'; })) {
      CharacterGameInstance::self_.job = arg;
      JobSkillGameInstance::RecalculateRemainSp();
    }
    Reset();
    return;
  }
  if (chat_.text.starts_with(u"/lv ")) {
    auto arg = chat_.text.substr(4);
    if (!arg.empty() &&
        std::all_of(arg.begin(), arg.end(),
                    [](char16_t c) { return c >= u'0' && c <= u'9'; })) {
      try {
        const int level = std::clamp(
            std::stoi(std::string(arg.begin(), arg.end())), 1, 200);
        CharacterGameInstance::self_.level = level;
        // 手动改等级不经过正常升级流程，AP 仍停在旧等级；把已分配 AP
        // 全部还回，并按新等级重算总 AP（与 AP 重置卷轴同一语义）。
        CharacterStatGameInstance::ResetAp();
        JobSkillGameInstance::RecalculateRemainSp();
      } catch (...) {
      }
    }
    Reset();
    return;
  }
  if (chat_.text.starts_with(u"/skill ")) {
    auto rest = chat_.text.substr(7);
    auto space = rest.find(u' ');
    if (space != std::u16string::npos) {
      auto id = rest.substr(0, space);
      auto lv_text = rest.substr(space + 1);
      if (id.size() == 7 &&
          std::all_of(id.begin(), id.end(),
                      [](char16_t c) { return c >= u'0' && c <= u'9'; }) &&
          !lv_text.empty()) {
        try {
          const int lv = std::clamp(
              std::stoi(std::string(lv_text.begin(), lv_text.end())), 0, 30);
          const uint32_t ski = static_cast<uint32_t>(
              std::stoi(std::string(id.begin(), id.end())));
          JobSkillGameInstance::skill_point_[ski] = static_cast<uint8_t>(lv);
          JobSkillGameInstance::RecalculateRemainSp();
        } catch (...) {
        }
      }
    }
    Reset();
    return;
  }
  // 开发用：/buffcast 依次释放 6 个职业的组队增益（自动切职业、跳过前置条件）
  if (chat_.text.starts_with(u"/buffcast")) {
    DebugCastNextPartyBuff();
    Reset();
    return;
  }
  if (chat_.text.starts_with(u"/cast ")) {
    auto id = chat_.text.substr(6);
    if (id.size() == 7) {
      // 未学过的技能按 1 级处理，方便测试
      const uint32_t ski = static_cast<uint32_t>(
          std::stoul(std::string(id.begin() + 3, id.end())));
      if (JobSkillGameInstance::LoadSkiLevel(id) == 0) {
        JobSkillGameInstance::skill_point_[ski] = 1;
      }
      CharacterLogicSystem::RunSkill(CharacterGameInstance::self_, id);
    }
    Reset();
    return;
  }

  if (chat_.text.starts_with(u"/w ")) {
    auto rest = chat_.text.substr(3);
    auto space = rest.find(u' ');
    if (space != std::u16string::npos) {
      auto name = rest.substr(0, space);
      auto msg = rest.substr(space + 1);
      if (!name.empty() && !msg.empty()) {
        send_chat(fbs::ChatEnum_WHISPER, name, msg);
      }
    }
    Reset();
    return;
  }

  // 095 组队邀请：/invite 名字（同图玩家）
  if (chat_.text.starts_with(u"/invite ")) {
    auto name = chat_.text.substr(8);
    for (const auto& [id, other] : CharacterGameInstance::others_) {
      if (other.g_character.name == name) {
        fbs::ClientCharacterPartyT cp;
        cp.step = 0;
        cp.to_id = id;
        ClientRequest::SendToHost(cp);
        break;
      }
    }
    Reset();
    return;
  }

  // /give <道具 id>：给自己发道具。装备给 1 件；非装备给一个满堆（info/slotMax）。
  if (chat_.text.starts_with(u"/give ")) {
    std::u16string arg = chat_.text.substr(6);
    while (!arg.empty() && (arg.front() == u' ' || arg.front() == u'\u3000')) {
      arg.erase(arg.begin());
    }
    while (!arg.empty() && (arg.back() == u' ' || arg.back() == u'\u3000')) {
      arg.pop_back();
    }
    auto say = [](const std::u16string& s) {
      ChatGameInstance::chats_.push_back({
          .type = GameChatEnum::kSystem,
          .owner = u"",
          .text = s,
      });
    };
    if (arg.empty() || arg.size() > 8 ||
        !std::all_of(arg.begin(), arg.end(),
                     [](char16_t c) { return c >= u'0' && c <= u'9'; })) {
      say(WzResource::LoadMSString(u"statusbar/t1",
                                   u"- 用法：/give <道具ID>（8 位以内数字）"));
      Reset();
      return;
    }
    std::u16string id = arg;
    if (id.size() < 8) {
      id.insert(0, 8 - id.size(), u'0');
    }
    if (id == u"00000000") {
      say(WzResource::LoadMSString(u"statusbar/t2", u"- /give 不能给金币。"));
      Reset();
      return;
    }
    if (!ItemGameInstance::HasItemData(id)) {
      say(WzResource::LoadMSString(u"statusbar/t3", u"- 没有这个道具：") + id);
      Reset();
      return;
    }
    auto give = [&id, &say](std::polymorphic<GameItem> item) {
      auto name = ItemGameInstance::CheckItem(id)
                      ? ItemGameInstance::LoadItemText(id, u"name")
                      : EquipGameInstance::LoadEquipName(id);
      if (name.empty()) {
        name = id;
      }
      // 先记下数量：AddNewItem 会把源 item 的堆叠数扣到 0（甚至清空类型），
      // 之后再读就会出现“给了 200 个却提示 x1”。
      int count = ItemGameInstance::LoadItemNum(item);
      if (count <= 0) {
        count = 1;
      }
      if (!PackageGameInstance::AddNewItem(item).has_value()) {
        say(WzResource::LoadMSString(u"statusbar/t4", u"- 背包已满，放不下 ") +
            name + WzResource::LoadMSString(u"statusbar/t5", u"。"));
        return;
      }
      auto num_str = std::to_string(count);
      say(WzResource::LoadMSString(u"statusbar/t6", u"- 已获得 ") + name +
          u" x" + std::u16string{num_str.begin(), num_str.end()});
    };
    if (EquipGameInstance::CheckEquip(id)) {
      // 装备只给 1 件（属性由装备实例自己按 WZ 生成）。
      give(EquipGameInstance::LoadItem(id));
    } else {
      // 非装备给一个满堆：info/slotMax（没有该字段时 LoadSlotMax 默认 200）。
      give(ItemGameInstance::LoadItem(
          id,
          static_cast<uint32_t>(std::max(1, ItemGameInstance::LoadSlotMax(id)))));
    }
    Reset();
    return;
  }

  // 095
  // CPet::ParseCommand：聊天框里输入宠物命令时由宠物响应，不再当作聊天发出。
  // /pet <台词>（maplegd PetClient.run_command，宠物等级 15 以上）要排在
  // 命令解析前面：它不是 interact 里的命令，而是让宠物复述一句话。
  if (PetGameInstance::RunSpeakCommand(chat_.text)) {
    Reset();
    return;
  }
  if (PetGameInstance::RunCommand(chat_.text)) {
    Reset();
    return;
  }

  // 组队聊天：目标选了 Party 时发给队伍（服务器按队伍转发，跨地图也能收到）。
  const bool to_party = chat_target_ == GameChatEnum::kParty;
  if (to_party) {
    if (!PartyGameInstance::data_.has_value()) {
      PushSystemChat(WzResource::LoadMSString(
          u"statusbar2/t2", u"You have yet to join a party."));
      Reset();
      return;
    }
    bool others_online = false;
    for (const auto& member : PartyGameInstance::data_->members) {
      if (member.online && member.player.client_id != ServerMain::local_addr_) {
        others_online = true;
        break;
      }
    }
    // maplegd PartyClient.send_chat：没有别的在线队员时只在本地提示。
    if (!others_online) {
      PushSystemChat(WzResource::LoadMSString(
          u"statusbar2/t3",
          u"Either the party doesn't exist or no member of your party is "
          u"logged on."));
      Reset();
      return;
    }
  }
  fbs::ClientCharacterChatT cct;
  cct.map_id = SceneSystemInstance::map_id_;
  cct.payload = std::make_unique<fbs::CharacterChatT>();
  cct.payload->type = to_party ? fbs::ChatEnum_PARTY : fbs::ChatEnum_MAP;
  cct.payload->payload = {chat_.text.begin(), chat_.text.end()};
  ClientRequest::SendToHost(cct);
  Reset();
}

void StatusbarUiSystem::RememberChat(const std::u16string& line) {
  // maplegd ChatInput.HISTORY_SIZE = 8；连续重复的行不重复记。
  constexpr size_t kHistorySize = 8;
  if (line.empty()) {
    chat_history_idx_ = chat_history_.size();
    return;
  }
  if (chat_history_.empty() || chat_history_.back() != line) {
    chat_history_.push_back(line);
    if (chat_history_.size() > kHistorySize) {
      chat_history_.erase(chat_history_.begin());
    }
  }
  chat_history_idx_ = chat_history_.size();
}

void StatusbarUiSystem::BrowseChatHistory(int step) {
  if (chat_history_.empty()) {
    return;
  }
  const int size = static_cast<int>(chat_history_.size());
  const int index = std::clamp(
      static_cast<int>(chat_history_idx_) + step, 0, size);
  chat_history_idx_ = static_cast<size_t>(index);
  if (chat_history_idx_ < chat_history_.size()) {
    chat_.text = chat_history_[chat_history_idx_];
  } else {
    chat_.text.clear();
  }
  chat_.cur = static_cast<int>(chat_.text.size());
  chat_.composition.clear();
}

void StatusbarUiSystem::Reset() {
  auto screen_w = CameraGameInstance::camera_.w;
  auto screen_h = CameraGameInstance::camera_.h;
  auto base_x = (screen_w - 808) / 2;
  auto base_y = (screen_h - 73);
  chat_ = {
      .max_size = 80,
      .text = u"",
      .composition = {},
      .disable = false,
      .active = false,
      .r =
          SDL_Rect{
              // 输入文字区：maplegd 的 chat/vector:chatedit_lt (93,13) 到
              // chatedit_rb (513,27)；字号跟聊天条统一用 12。
              static_cast<int>(base_x + 93),
              static_cast<int>(base_y + 13),
              420,
              14,
          },
      // TextInput 默认把文字再偏移 (5,5)；这里直接用 maplegd 的格子坐标。
      .pos = {0.0f, 0.0f},
      .font_color = {0, 0, 0, 255},
      .cur_color = {0, 0, 0, 255},
      .font_size = 12,
  };
  chat_.type.set(TextInput::kIme);
  chat_type_ = std::nullopt;
  chat_target_menu_ = false;
}

void StatusbarUiSystem::ResetForCharacter() {
  Reset();
  chat_history_.clear();
  chat_history_idx_ = 0;
  chat_target_ = GameChatEnum::kMap;
}

}  // namespace sdlms
