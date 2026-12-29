#include "src/client/system/ui/npc_dlg_ui_system.h"

#include "src/client/game/game_npc.h"
#include "src/client/game/game_quest.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/npc_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/quest_game_instance.h"
#include "src/client/game_instance/quest_check_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/game_instance/text_game_instance.h"
#include "src/client/system/input/keyboard_input_system.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/render/npc_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/client/system/ui/craft_ui_system.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system/ui/quest_alarm_ui_system.h"
#include "src/client/system/ui/quest_ui_system.h"
#include "src/client/system/ui/tooltip_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/script/script.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <SDL3/SDL_scancode.h>
#include <wz/Node.h>
#include <wz/Property.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

static std::u16string selected;

namespace {

// 文本区版式（与 RenderText / LoadWh 共用）。x/y 是对话框内相对坐标。
constexpr float kTextX = 163.0f;
constexpr float kTextY = 30.0f;
constexpr float kTextLayoutWidth = 330.0f;
constexpr float kTextDrawWidth = kTextLayoutWidth;
constexpr float kTextLineHeight = 1.3f;
constexpr float kMaxTextHeight = 240.0f;
constexpr float kScrollStep = 8.0f;
// White text panel: x 152..508.
constexpr float kWhitePanelRight = 508.0f;
constexpr float kScrollBarWidth = 15.0f;
constexpr float kScrollBarX = kWhitePanelRight - kScrollBarWidth;
// The text viewport and scroll bar end at the same y; the white panel ends
// there too.  Quest menu / reward rows keep an extra 42px for their content.
// Text viewport + scroll bar end at kTextY + visible height.  The white panel
// continues 25px below that for the Prev/Next row (same relative layout as
// maplegd's NpcDialog: 106 = 6px gap + 18px button + 1px + 25px panel padding,
// shifted by the 7px text_y difference between the two layouts).
constexpr float kHeightExtra = 113.0f;
constexpr float kQuestHeightExtra = 130.0f;
constexpr float kQuestContentExtra = kQuestHeightExtra - kHeightExtra;
constexpr float kInputHeightExtra = 130.0f;
constexpr float kInputWidth = 211.0f;
constexpr float kInputHeight = 14.0f;
constexpr int kMaxNumberDigits = 19;

std::u16string IdString(const std::u16string& digits, size_t width) {
  if (digits.size() >= width) {
    return digits;
  }
  return std::u16string(width - digits.size(), u'0') + digits;
}

std::u16string UIntString(uint32_t value) {
  auto text = std::to_string(value);
  return {text.begin(), text.end()};
}

std::u16string WidthIdString(uint32_t value, size_t width) {
  return IdString(UIntString(value), width);
}

bool AllDigits(const std::u16string& text) {
  return !text.empty() &&
         std::all_of(text.begin(), text.end(), [](char16_t c) {
           return c >= u'0' && c <= u'9';
         });
}

std::optional<int64_t> ParseNumber(const std::u16string& text) {
  if (text.empty()) {
    return 0;
  }
  uint64_t value = 0;
  for (char16_t c : text) {
    if (c < u'0' || c > u'9') {
      return std::nullopt;
    }
    const uint64_t digit = static_cast<uint64_t>(c - u'0');
    if (value > (static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) -
                 digit) /
                    10) {
      return static_cast<int64_t>(std::numeric_limits<int64_t>::max());
    }
    value = value * 10 + digit;
  }
  return static_cast<int64_t>(value);
}

bool IsYesNoDialog() {
  return NpcDlgUiSystem::type_ == NpcDlgUiSystem::NpcDlgEnum::kScript &&
         NpcDlgUiSystem::buttons_ == NpcDlgUiSystem::NpcDlgButton::kYesNo;
}

bool IsInputDialogType() {
  return NpcDlgUiSystem::type_ ==
             NpcDlgUiSystem::NpcDlgEnum::kAskText ||
         NpcDlgUiSystem::type_ == NpcDlgUiSystem::NpcDlgEnum::kAskNumber;
}

// 任务列表里那一行的完整文本："(Lv.10) 任务名 (Available)"
std::u16string QuestLabel(const std::u16string& quest_id,
                          const std::u16string& type) {
  auto* quest_node = QuestGameInstance::LoadQuestNode(quest_id);
  if (quest_node == nullptr) {
    return {};
  }
  auto* name_node = quest_node->find(u"QuestInfo/name");
  if (name_node == nullptr || name_node->type != wz::Type::String) {
    return {};
  }
  auto name = static_cast<wz::Property<std::u16string>*>(name_node)->get();
  auto lv = 0;
  if (auto* lv_node = quest_node->find(u"Check/0/lvmin")) {
    lv = static_cast<wz::Property<int>*>(lv_node)->get();
  }
  auto lv2 = std::to_string(lv);
  std::u16string lv3{lv2.begin(), lv2.end()};
  return u"(Lv." + lv3 + u") " + name + u" (" + type + u")";
}

// 运行 WZ 数据里指定名字的任务脚本。数据中引用了尚未实现的脚本名时返回 false，

// 让调用方退回普通的接任务／交任务流程，而不是抛 std::out_of_range 崩掉。

bool RunScript(const std::u16string& name) {
  auto& fns = Script::fns();
  auto it = fns.find(name);
  if (it == fns.end()) {
    return false;
  }
  it->second(nullptr);
  return true;
}

}  // namespace

void NpcDlgUiSystem::ResetPos() {
  auto wh = LoadWh();
  auto& camera = CameraGameInstance::camera_;
  pos_.x = (camera.w - wh.x) / 2;
  pos_.y = (camera.h - wh.y) / 2;
}

void NpcDlgUiSystem::RenderBackgrnd() {
  auto [w, h] = LoadWh();
  static auto t = WzResource::LoadTexture(
      WzResource::ui_->find(u"UtilDlgEx.img/UtilDlgEx/t"));
  static auto c = WzResource::LoadTexture(
      WzResource::ui_->find(u"UtilDlgEx.img/UtilDlgEx/c"));
  static auto s = WzResource::LoadTexture(
      WzResource::ui_->find(u"UtilDlgEx.img/UtilDlgEx/s"));
  // 素材（UtilDlgEx.img 的 t / c / s，均 529 宽）水平方向是均匀的：
  //   x 0..7    外框圆角
  //   x 8..151  NPC 头像区
  //   x 152..507 白色文本面板
  //   x 508..528 右侧外框
  // 所以加宽时只拉伸白色面板内部的纯净区域 [200, 470)，
  // 左边的头像区和右边的面板圆角/外框保持原样，否则会把面板边缘重复平铺。
  const auto draw9 = [](SDL_Texture* tex, float dx, float dy, float dw,
                        float dh) {
    constexpr float kLeftKeep = 200.0f;
    constexpr float kRightKeep = 470.0f;
    const float tw = static_cast<float>(tex->w);
    const float th = static_cast<float>(tex->h);
    const float left = std::min(kLeftKeep, tw);
    const float right = std::min(kRightKeep, tw);
    const float mid_src_w = std::max(0.0f, right - left);
    const float right_w = std::max(0.0f, tw - right);
    const float delta = std::max(0.0f, dw - tw);
    SDL_FRect src_l{0, 0, left, th};
    SDL_FRect dst_l{dx, dy, left, dh};
    Window::Render(tex, &src_l, &dst_l);
    if (mid_src_w > 0.0f) {
      SDL_FRect src_m{left, 0, mid_src_w, th};
      SDL_FRect dst_m{dx + left, dy, mid_src_w + delta, dh};
      Window::RenderTiled(tex, &src_m, 1, &dst_m);
    }
    if (right_w > 0.0f) {
      SDL_FRect src_r{tw - right_w, 0, right_w, th};
      SDL_FRect dst_r{dx + dw - right_w, dy, right_w, dh};
      Window::Render(tex, &src_r, &dst_r);
    }
  };
  draw9(t, pos_.x, pos_.y, w, static_cast<float>(t->h));
  draw9(c, pos_.x, pos_.y + t->h, w, h - t->h - s->h);
  draw9(s, pos_.x, pos_.y + h - s->h, w, static_cast<float>(s->h));
}

void NpcDlgUiSystem::RenderNpc() {
  auto [w, h] = LoadWh();
  GameNpc npc;
  npc.action = u"stand";
  npc.ani_index = 0;
  npc.id = npc_id_;
  static auto bar = WzResource::LoadTexture(
      WzResource::ui_->find(u"UtilDlgEx.img/UtilDlgEx/bar"));
  float portrait_h = 0.0f;
  if (auto* npc_node = NpcGameInstance::LoadLinkNpcNode(npc_id_);
      npc_node != nullptr) {
    auto* action = npc_node->get_child(u"stand");
    auto* frame = action == nullptr ? nullptr : action->get_child(u"0");
    if (frame != nullptr && frame->type == wz::Type::UOL) {
      frame = static_cast<wz::Property<wz::WzUOL>*>(frame)->get_uol();
    }
    if (frame != nullptr) {
      if (auto* texture = WzResource::LoadTexture(frame)) {
        portrait_h = static_cast<float>(texture->h);
      }
    }
  }
  // maplegd 的说话人固定版式：立绘按文本区垂直居中（扣掉 9px 名牌余量），
  // 立绘 + 名牌装不下时贴到窗口底部 71px 处。
  float bottom = pos_.y + h / 2;
  float tag_overlap = 4.0f;
  if (portrait_h > 0.0f) {
    if (portrait_h + static_cast<float>(bar->h) > speaker_height_) {
      bottom = pos_.y + h - 71.0f;
      tag_overlap = 1.0f;
    } else {
      bottom = pos_.y + kTextY +
               static_cast<float>(
                   static_cast<int>((speaker_height_ -
                                     (portrait_h + 9.0f)) /
                                    2.0f)) +
               portrait_h;
    }
  }
  const auto& camera = CameraGameInstance::camera_;
  npc.pos.x = camera.x + pos_.x + 80;
  npc.pos.y = camera.y + bottom;
  NpcRenderSystem::RenderNpc(npc);
  //   render bar
  const float tag_x = pos_.x + 80.0f - static_cast<float>(bar->w) / 2.0f;
  const float tag_y = bottom - tag_overlap;
  SDL_FRect pos_rect{
      tag_x,
      tag_y,
      static_cast<float>(bar->w),
      static_cast<float>(bar->h),
  };
  Window::Render(bar, nullptr, &pos_rect);
  Freetype::LoadSize(12);
  Freetype::LoadColor(255, 255, 255, 255);
  auto npc_name = CutToWidth(NpcGameInstance::LoadNpcText(npc.id, u"name"),
                             static_cast<float>(bar->w));
  const float name_w = Freetype::LoadW(npc_name);
  Freetype::DrawLine(
      npc_name,
      tag_x + std::floor((static_cast<float>(bar->w) - name_w) / 2.0f),
      tag_y);
}

UIComponents& NpcDlgUiSystem::GetComponent() {
  components_.clear();
  auto [w, h] = LoadWh();
  // 脚本对话的确认结果页只有 OK：不显示关闭按钮，也不允许 Esc 退回。
  // maplegd param 0x01 也要求不显示 End Chat。
  const bool script_result =
      (type_ == NpcDlgEnum::kScript && buttons_ == NpcDlgButton::kOk) ||
      (param_ & kParamNoEndChat) != 0;
  std::vector<wz::Node*> buttons_node;
  std::vector<SDL_FRect> buttons_rect;
  std::vector<Button::Callback> callbacks;
  if (!script_result) {
    buttons_node.push_back(
        WzResource::ui_->find(u"UtilDlgEx.img/UtilDlgEx/BtClose"));
    buttons_rect.push_back(SDL_FRect{10, h - 25, 85, 18});
    callbacks.push_back(EventButtonClose);
  }
  if (type_ == NpcDlgEnum::kScript) {
    if (buttons_ == NpcDlgButton::kYesNo) {
      buttons_node.push_back(
          WzResource::ui_->find(u"UtilDlgEx.img/UtilDlgEx/BtYes"));
      buttons_rect.push_back(SDL_FRect{w - 108, h - 25, 46, 18});
      callbacks.push_back(EventButtonYes);
      buttons_node.push_back(
          WzResource::ui_->find(u"UtilDlgEx.img/UtilDlgEx/BtNo"));
      buttons_rect.push_back(SDL_FRect{w - 56, h - 25, 46, 18});
      callbacks.push_back(EventButtonNo);
    } else {
      if (buttons_ == NpcDlgButton::kDefault) {
        if (index_ < max_index_) {
          buttons_node.push_back(
              WzResource::ui_->find(u"UtilDlgEx.img/UtilDlgEx/BtNext"));
          buttons_rect.push_back(SDL_FRect{w - 78, h - 77, 46, 18});
          callbacks.push_back(EventButtonNext);
        }
        if (index_ > 0) {
          buttons_node.push_back(
              WzResource::ui_->find(u"UtilDlgEx.img/UtilDlgEx/BtPrev"));
          buttons_rect.push_back(SDL_FRect{w - 128, h - 77, 46, 18});
          callbacks.push_back(EventButtonPrev);
        }
      }
      buttons_node.push_back(
          WzResource::ui_->find(u"UtilDlgEx.img/UtilDlgEx/BtOK"));
      buttons_rect.push_back(SDL_FRect{w - 56, h - 25, 46, 18});
      callbacks.push_back(EventButtonOk);
    }
  } else {
    if (index_ < max_index_) {
      buttons_node.push_back(
          WzResource::ui_->find(u"UtilDlgEx.img/UtilDlgEx/BtNext"));
      buttons_rect.push_back(SDL_FRect{w - 78, h - 77, 46, 18});
      callbacks.push_back(EventButtonNext);
    }
    if (index_ > 0) {
      buttons_node.push_back(
          WzResource::ui_->find(u"UtilDlgEx.img/UtilDlgEx/BtPrev"));
      buttons_rect.push_back(SDL_FRect{w - 128, h - 77, 46, 18});
      callbacks.push_back(EventButtonPrev);
    }
    if (index_ == max_index_ && cb_ == nullptr &&
        type_ == NpcDlgEnum::kQuestAvaliable) {
      buttons_node.push_back(WzResource::ui_->find(u"UIWindow.img/Quest/BtOK"));
      buttons_rect.push_back(SDL_FRect{w - 128, h - 25, 57, 17});
      callbacks.push_back(EventButtonQuestYes);
      buttons_node.push_back(WzResource::ui_->find(u"UIWindow.img/Quest/BtNo"));
      buttons_rect.push_back(SDL_FRect{w - 66, h - 25, 57, 17});
      callbacks.push_back(EventButtonQuestNo);
    } else if (type_ == NpcDlgEnum::kSelect) {
      // 选择页：右下角是 NEXT ▶（参考图），点击执行 cb_ 确认当前选项。
      if ((param_ & kParamNoMenuNext) == 0) {
        buttons_node.push_back(
            WzResource::ui_->find(u"UtilDlgEx.img/UtilDlgEx/BtNext"));
        buttons_rect.push_back(SDL_FRect{w - 78, h - 77, 46, 18});
        callbacks.push_back(EventButtonOk);
      }
    } else {
      buttons_node.push_back(
          WzResource::ui_->find(u"UtilDlgEx.img/UtilDlgEx/BtOK"));
      buttons_rect.push_back(SDL_FRect{w - 56, h - 25, 46, 18});
      callbacks.push_back(EventButtonOk);
    }
  }
  for (size_t i = 0; i < buttons_node.size(); ++i) {
    SDL_FRect rect = buttons_rect[i];
    rect.x += (int)pos_.x;
    rect.y += (int)pos_.y;
    components_.push_back(
        Button{.node = buttons_node[i],
               .rect = rect,
               .callback = callbacks[i],
               .enable = true,
               .focused = CursorGameInstance::cursor_ui_ == Render});
  }
  if (scrolled_) {
    const uint32_t page =
        static_cast<uint32_t>(std::max(1, static_cast<int>(visible_text_height_ /
                                                           kScrollStep)));
    Scroll scroll(static_cast<uint32_t>(std::clamp(scroll_step_, 0,
                                                   scroll_max_step_)),
                  static_cast<uint32_t>(scroll_max_step_) + page,
                  static_cast<int32_t>(visible_text_height_), page);
    scroll.pos = {std::floor(pos_.x + kScrollBarX),
                  std::floor(pos_.y + kTextY)};
    scroll.top = CursorGameInstance::cursor_ui_ == Render;
    components_.push_back(scroll);
  }
  // 键盘焦点：没有 keyFocused 素材时退回按钮的 mouseOver 状态，保证焦点可见。
  const auto order = FocusOrder();
  bool focused_still_visible = false;
  for (size_t i = 0; i < order.size(); ++i) {
    if (order[i] == focused_node_) {
      focused_still_visible = true;
      break;
    }
  }
  if (!focused_still_visible) {
    focused_node_ = nullptr;
  }
  for (auto& component : components_) {
    auto* button = std::get_if<Button>(&component);
    if (button == nullptr) {
      continue;
    }
    const bool key_focused = button->node != nullptr &&
                             button->node->find(u"keyFocused/0") != nullptr;
    button->selected = button->node == focused_node_ && !key_focused;
  }
  return components_;
}

std::vector<wz::Node*> NpcDlgUiSystem::FocusOrder() {
  std::vector<wz::Node*> order;
  const bool close_hidden =
      (type_ == NpcDlgEnum::kScript && buttons_ == NpcDlgButton::kOk) ||
      (param_ & kParamNoEndChat) != 0;
  const bool prev_shown = index_ > 0;
  const bool next_shown =
      type_ == NpcDlgEnum::kScript
          ? (buttons_ == NpcDlgButton::kDefault && index_ < max_index_)
          : (index_ < max_index_ ||
             (type_ == NpcDlgEnum::kSelect &&
              (param_ & kParamNoMenuNext) == 0));
  const bool ok_shown =
      (type_ == NpcDlgEnum::kScript &&
       buttons_ == NpcDlgButton::kDefault) ||
      (type_ != NpcDlgEnum::kScript && type_ != NpcDlgEnum::kSelect &&
       !(index_ == max_index_ && cb_ == nullptr &&
         type_ == NpcDlgEnum::kQuestAvaliable));
  const bool yes_no =
      type_ == NpcDlgEnum::kScript && buttons_ == NpcDlgButton::kYesNo;
  const bool quest_ok =
      type_ != NpcDlgEnum::kScript && index_ == max_index_ && cb_ == nullptr &&
      type_ == NpcDlgEnum::kQuestAvaliable;
  const bool select_next = type_ == NpcDlgEnum::kSelect &&
                           (param_ & kParamNoMenuNext) == 0;
  auto add = [&order](const char16_t* path) {
    if (auto* node = WzResource::ui_->find(path); node != nullptr) {
      order.push_back(node);
    }
  };
  if (type_ == NpcDlgEnum::kSelect) {
    if (!close_hidden) {
      add(u"UtilDlgEx.img/UtilDlgEx/BtClose");
    }
    if (select_next) {
      add(u"UtilDlgEx.img/UtilDlgEx/BtNext");
    }
    return order;
  }
  if (yes_no) {
    add(u"UtilDlgEx.img/UtilDlgEx/BtYes");
    add(u"UtilDlgEx.img/UtilDlgEx/BtNo");
  } else {
    if (prev_shown) {
      add(u"UtilDlgEx.img/UtilDlgEx/BtPrev");
    }
    if (next_shown) {
      add(u"UtilDlgEx.img/UtilDlgEx/BtNext");
    }
    if (ok_shown) {
      add(u"UtilDlgEx.img/UtilDlgEx/BtOK");
    }
    if (quest_ok) {
      add(u"UIWindow.img/Quest/BtOK");
      add(u"UIWindow.img/Quest/BtNo");
    }
  }
  if (!close_hidden) {
    add(u"UtilDlgEx.img/UtilDlgEx/BtClose");
  }
  return order;
}

void NpcDlgUiSystem::MoveFocus(int step) {
  auto order = FocusOrder();
  if (order.empty()) {
    focused_node_ = nullptr;
    return;
  }
  auto it = std::find(order.begin(), order.end(), focused_node_);
  int index = it == order.end() ? -1 : static_cast<int>(it - order.begin());
  if (index < 0) {
    index = step > 0 ? 0 : static_cast<int>(order.size()) - 1;
  } else {
    index = (index + step + static_cast<int>(order.size())) %
            static_cast<int>(order.size());
  }
  focused_node_ = order[static_cast<size_t>(index)];
}

void NpcDlgUiSystem::ActivateFocused() {
  if (focused_node_ == nullptr) {
    return;
  }
  auto& components = GetComponent();
  for (auto& component : components) {
    auto* button = std::get_if<Button>(&component);
    if (button == nullptr || button->node != focused_node_ ||
        !button->enable || button->callback == nullptr) {
      continue;
    }
    AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
    auto callback = button->callback;
    callback();
    return;
  }
}

void NpcDlgUiSystem::RenderFocusFrame() {
  if (focused_node_ == nullptr) {
    return;
  }
  for (auto& component : components_) {
    auto* button = std::get_if<Button>(&component);
    if (button == nullptr || button->node != focused_node_ ||
        button->node == nullptr) {
      continue;
    }
    auto* frame_node = button->node->find(u"keyFocused/0");
    if (frame_node == nullptr) {
      return;
    }
    auto* texture = WzResource::LoadTexture(frame_node);
    if (texture == nullptr) {
      return;
    }
    SDL_FRect dst{
        std::floor(button->rect.x +
                   (button->rect.w - static_cast<float>(texture->w)) / 2.0f),
        std::floor(button->rect.y +
                   (button->rect.h - static_cast<float>(texture->h)) / 2.0f),
        static_cast<float>(texture->w),
        static_cast<float>(texture->h),
    };
    Window::Render(texture, nullptr, &dst);
    return;
  }
}

std::u16string NpcDlgUiSystem::CutToWidth(const std::u16string& str,
                                          float max_w) {
  if (Freetype::LoadW(str) <= max_w) {
    return str;
  }
  const std::u16string ellipsis = u"...";
  const float ellipsis_w = Freetype::LoadW(ellipsis);
  std::u16string out = str;
  while (!out.empty() && Freetype::LoadW(out) + ellipsis_w > max_w) {
    out.pop_back();
  }
  return out + ellipsis;
}

bool NpcDlgUiSystem::IsInputDialog() {
  return IsInputDialogType();
}

void NpcDlgUiSystem::UpdateScrollLayout() {
  Freetype::LoadSize(12);
  text_height_ =
      Freetype::LoadRh(text_, kTextLayoutWidth, kTextLineHeight, std::nullopt);
  scrolled_ = !IsInputDialogType() && text_height_ > kMaxTextHeight &&
              static_cast<int>((text_height_ - kMaxTextHeight) / kScrollStep) >
                  1;
  visible_text_height_ = scrolled_ ? kMaxTextHeight : text_height_;
  scroll_max_step_ =
      scrolled_
          ? std::max(
                1, static_cast<int>((text_height_ - kMaxTextHeight) /
                                    kScrollStep))
          : 0;
  scroll_step_ = std::clamp(scroll_step_, 0, scroll_max_step_);
}

void NpcDlgUiSystem::PrepareInput() {
  if (!IsInputDialogType()) {
    return;
  }
  input_ = input_default_;
  const bool number = type_ == NpcDlgEnum::kAskNumber;
  int max_size = kMaxNumberDigits;
  if (!number) {
    max_size = input_max_ > 0 ? static_cast<int>(std::min<int64_t>(
                                    input_max_,
                                    std::numeric_limits<int>::max()))
                              : 256;
  }
  input_text_ = TextInput{};
  input_text_.max_size = max_size;
  input_text_.text = input_default_;
  if (static_cast<int>(input_text_.text.size()) > max_size) {
    input_text_.text.resize(static_cast<size_t>(max_size));
  }
  input_text_.font_color = {0, 0, 0, 255};
  input_text_.cur_color = {0, 0, 0, 255};
  input_text_.font_size = 12;
  input_text_.pos = {0, 0};
  input_text_.type.reset();
  if (number) {
    input_text_.type.set(TextInput::kDigit);
  } else {
    input_text_.type.set(TextInput::kDigit);
    input_text_.type.set(TextInput::kLetter);
    input_text_.type.set(TextInput::kSymbol);
    input_text_.type.set(TextInput::kIme);
  }
  input_text_.cur = 0;
  if (input_text_.text.empty()) {
    input_text_.cur_next = std::nullopt;
  } else {
    input_text_.cur_next = static_cast<int>(input_text_.text.size());
  }
  LoadWh();
  input_text_.r = SDL_Rect{
      static_cast<int>(pos_.x + kTextX + 2),
      static_cast<int>(pos_.y + kTextY + text_height_ + 5),
      static_cast<int>(kInputWidth),
      static_cast<int>(kInputHeight),
  };
  input_text_.Active();
}

void NpcDlgUiSystem::ShowInputNotice(const std::u16string& text) {
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
  NoticeUiSystem::notice_text_ = text;
  NoticeUiSystem::Open();
}

void NpcDlgUiSystem::SubmitInput() {
  if (type_ == NpcDlgEnum::kAskNumber) {
    if (!input_text_.text.empty() && !AllDigits(input_text_.text)) {
      ShowInputNotice(u"Only numbers are allowed.");
      return;
    }
    const auto value = ParseNumber(input_text_.text).value_or(0);
    if (value < input_min_) {
      ShowInputNotice(u"You must enter a value of\r\n" +
                      UIntString(static_cast<uint32_t>(
                          std::max<int64_t>(0, input_min_))) +
                      u" higher.");
      return;
    }
    if (value > input_max_) {
      ShowInputNotice(u"You cannot enter a value\r\nhigher than " +
                      UIntString(static_cast<uint32_t>(
                          std::max<int64_t>(0, input_max_))) +
                      u".");
      return;
    }
    auto text = std::to_string(value);
    input_ = {text.begin(), text.end()};
  } else {
    const auto length = static_cast<int64_t>(input_text_.text.size());
    if (length < input_min_) {
      ShowInputNotice(u"Please enter at least " +
                      UIntString(static_cast<uint32_t>(
                          std::max<int64_t>(0, input_min_))) +
                      u" characters.");
      return;
    }
    input_ = input_text_.text;
  }
  if (on_ok_) {
    auto callback = on_ok_;
    callback();
  } else {
    Close();
  }
}

std::u16string NpcDlgUiSystem::LoadInput() { return input_; }

void NpcDlgUiSystem::RenderInput() {
  if (!IsInputDialogType()) {
    return;
  }
  LoadWh();
  const int edit_x = static_cast<int>(pos_.x + kTextX + 2);
  const int edit_y =
      static_cast<int>(pos_.y + kTextY + text_height_ + 5);
  input_text_.r = SDL_Rect{edit_x, edit_y, static_cast<int>(kInputWidth),
                           static_cast<int>(kInputHeight)};
  input_text_.pos = {0, 0};
  SDL_SetRenderDrawColor(Window::renderer_, 0, 0, 0, 255);
  SDL_FRect border{
      static_cast<float>(edit_x - 3),
      static_cast<float>(edit_y - 3),
      kInputWidth + 3.0f,
      18.0f,
  };
  Window::FillRect(&border);
  SDL_SetRenderDrawColor(Window::renderer_, 255, 255, 255, 255);
  SDL_FRect fill{
      static_cast<float>(edit_x - 2),
      static_cast<float>(edit_y - 2),
      kInputWidth + 1.0f,
      16.0f,
  };
  Window::FillRect(&fill);
  input_text_.Render();
}

void NpcDlgUiSystem::RenderTip() {
  if (CursorGameInstance::cursor_ui_ != Render || text_pieces_.empty()) {
    return;
  }
  const auto& mouse = Window::mouse_pos_;
  const SDL_FRect text_area{
      pos_.x + kTextX,
      pos_.y + kTextY,
      kTextDrawWidth,
      scrolled_ ? visible_text_height_ : text_height_,
  };
  const bool in_text_area = SDL_PointInRectFloat(&mouse, &text_area);
  for (auto it = text_pieces_.rbegin(); it != text_pieces_.rend(); ++it) {
    const auto& piece = *it;
    if (piece.from_text && !in_text_area) {
      continue;
    }
    SDL_FRect hit = piece.rect;
    hit.w += 8.0f;
    if (!SDL_PointInRectFloat(&mouse, &hit)) {
      continue;
    }
    const float x = mouse.x + 20.0f;
    const float y = mouse.y + 20.0f;
    if (piece.item_id != 0) {
      const auto item_id = WidthIdString(piece.item_id, 8);
      if (piece.full_tip) {
        auto item = ItemGameInstance::CheckItem(item_id)
                        ? ItemGameInstance::LoadItem(item_id, 1)
                        : EquipGameInstance::LoadItem(item_id);
        if (item->type == ItemEnum::kEquip) {
          TooltipUiSystem::RenderEquip(static_cast<GameEquipItem&>(*item), x,
                                       y);
        } else if (item->type == ItemEnum::kDeco) {
          TooltipUiSystem::RenderDeco(static_cast<GameDecoItem&>(*item), x, y);
        } else {
          TooltipUiSystem::RenderItem(*item, x, y);
        }
      } else {
        auto name = ItemGameInstance::LoadItemText(item_id, u"name");
        if (name.empty()) {
          name = EquipGameInstance::LoadEquipName(item_id);
        }
        if (!name.empty()) {
          TooltipUiSystem::RenderStr(name, x, y);
        }
      }
    } else if (piece.skill_id != 0) {
      const auto skill_id = WidthIdString(piece.skill_id, 7);
      auto name = SkillGameInstance::LoadSkiName(skill_id).name;
      if (!name.empty()) {
        TooltipUiSystem::RenderStr(name, x, y);
      }
    }
    return;
  }
}

void NpcDlgUiSystem::RenderText() {
  auto dt = Window::dt_now_ - time_;
  // 鼠标点击�?time_ 会被设成 UINT64_MAX（立即显示全部文字）�?
  // 这里不能直接做无符号减法，否�?visible_count 会下溢�?
  int visible_count = std::numeric_limits<int>::max();
  if (time_ != UINT64_MAX) {
    visible_count = static_cast<int>(dt * 0.05);
  }
  switch (type_) {
    case NpcDlgEnum::kQuest:
    case NpcDlgEnum::kQuestAvaliable:
    case NpcDlgEnum::kQuestComplete:
    case NpcDlgEnum::kQuestYes:
    case NpcDlgEnum::kQuestNo:
    case NpcDlgEnum::kQuestStopItem:
    case NpcDlgEnum::kQuestStopLost:
    case NpcDlgEnum::kQuestStopMob:
    case NpcDlgEnum::kQuestStopNpc:
    case NpcDlgEnum::kTalk:
    case NpcDlgEnum::kScript:
    case NpcDlgEnum::kAskText:
    case NpcDlgEnum::kAskNumber:
    case NpcDlgEnum::kSelect: {
      Freetype::LoadSize(12);
      Freetype::LoadColor(0, 0, 0, 255);
      text_pieces_.clear();
      const float scroll =
          scrolled_
              ? static_cast<float>(scroll_step_) * kScrollStep
              : 0.0f;
      SDL_Rect clip{
          static_cast<int>(std::floor(pos_.x + kTextX)),
          static_cast<int>(std::floor(pos_.y + kTextY)),
          static_cast<int>(kTextDrawWidth),
          static_cast<int>(std::max(1.0f, visible_text_height_)),
      };
      if (scrolled_) {
        SDL_SetRenderClipRect(Window::renderer_, &clip);
      }
      select_mouse_ =
          Freetype::DrawRstr(text_, pos_.x + kTextX,
                             pos_.y + kTextY - scroll, kTextDrawWidth,
                             kTextLineHeight, std::nullopt, select_, false,
                             visible_count, &text_pieces_)
              .select;
      if (scrolled_) {
        SDL_SetRenderClipRect(Window::renderer_, nullptr);
      }
      break;
    }
    default: {
      break;
    }
  }
}

void NpcDlgUiSystem::RenderList() {
  if (type_ != NpcDlgEnum::kQuest) {
    return;
  }
  if (index_ != 0) {
    return;
  }
  auto [w, h] = LoadWh();
  static auto t0 = WzResource::LoadTexture(
      WzResource::ui_->find(u"UtilDlgEx.img/UtilDlgEx/list0"));
  static auto t1 = WzResource::LoadTexture(
      WzResource::ui_->find(u"UtilDlgEx.img/UtilDlgEx/list1"));
  static auto t2 = WzResource::LoadTexture(
      WzResource::ui_->find(u"UtilDlgEx.img/UtilDlgEx/list3"));
  auto avaliable_quest = NpcGameInstance::LoadAvaliableQuest(npc_id_);
  auto progress_quest = NpcGameInstance::LoadProgressQuest(npc_id_);
  auto progress_complete_quest =
      NpcGameInstance::LoadProgressCompleteQuest(npc_id_);
  std::ranges::sort(progress_quest);
  std::ranges::sort(progress_complete_quest);
  std::vector<std::u16string> result;
  std::ranges::set_difference(progress_quest, progress_complete_quest,
                              std::back_inserter(result));
  progress_quest = result;
  const auto& mouse_pos = Window::mouse_pos_;
  selected = u"";
  Freetype::LoadSize(12);
  Freetype::LoadColor(128, 0, 128, 255);
  auto lh = Freetype::LoadLh();
  // 行盒高度和「select」选项列表（Freetype::DrawRstr）保持一致：文字顶对齐、
  // 基线落在盒内 lh 处，下划线压在盒底（= 基线往下 0.3×lh，和 select 一样）。
  // 原来是行距 = lh、下划线画在 text_y + lh，正好压在基线上，贴着字底、还会
  // 穿过 g/p/y 这些下伸部分。
  const float row_h = lh * kTextLineHeight;
  const auto render_q = [&](SDL_Texture* t, std::vector<std::u16string>& q,
                            float& y, std::u16string type) {
    if (q.empty()) {
      return;
    }
    SDL_FRect pos_rect{
        static_cast<float>((int)pos_.x + 165),
        (int)pos_.y + y,
        static_cast<float>(t->w),
        static_cast<float>(t->h),
    };
    Window::Render(t, nullptr, &pos_rect);
    y += 20;
    for (int i = 0; i < q.size(); i++) {
      auto name = QuestLabel(q[i], type);
      const auto text_x = pos_rect.x + 12;
      const float text_y = pos_.y + y;
      // 单行绘制：对话框会按最长的一行自动加宽，不再折行。
      Freetype::DrawLine(name, text_x, text_y);
      const float text_w = Freetype::LoadW(name);
      SDL_FRect r{
          text_x,
          text_y,
          text_w,
          row_h,
      };
      if (SDL_PointInRectFloat(&mouse_pos, &r)) {
        SDL_SetRenderDrawColor(Window::renderer_, 128, 0, 128, 255);
        Window::DrawLine(text_x, text_y + row_h, text_x + text_w,
                       text_y + row_h);
        selected = q[i];
      }
      y += row_h;
    }
    y += 12;
  };
  auto y = (scrolled_ ? visible_text_height_
                      : Freetype::LoadCh(text_, 330, 1.3)) +
           40;
  render_q(t2, progress_complete_quest, y,
           WzResource::LoadMSString(u"questStatusComplete", u"Complete"));
  render_q(t1, avaliable_quest, y,
           WzResource::LoadMSString(u"questStatusAvailable", u"Avaliable"));
  render_q(t0, progress_quest, y,
           WzResource::LoadMSString(u"questStatusProgress", u"Progress"));
  // script
  y += 10;
  script_id_ = u"";
  static auto t_etc = WzResource::LoadTexture(
      WzResource::ui_->find(u"UtilDlgEx.img/UtilDlgEx/list2"));
  auto scp_id = NpcGameInstance::LoadNpcScript(npc_id_);
  if (!scp_id.empty()) {
    SDL_FRect pos_rect{
        static_cast<float>((int)pos_.x + 165),
        (int)pos_.y + y,
        static_cast<float>(t_etc->w),
        static_cast<float>(t_etc->h),
    };
    Window::Render(t_etc, nullptr, &pos_rect);
    auto text_x = pos_rect.x + 12;
    auto text_y = pos_rect.y + 16;
    std::u16string str;
    str = u"(" + scp_id + u")" +
          WzResource::LoadMSString(u"talkTo", u"  Talk to ") +
          NpcGameInstance::LoadNpcText(npc_id_, u"name");
    Freetype::DrawLine(str, text_x, text_y);
    const float text_w = Freetype::LoadW(str);
    SDL_FRect r{
        text_x,
        text_y,
        text_w,
        row_h,
    };
    if (SDL_PointInRectFloat(&mouse_pos, &r)) {
      SDL_SetRenderDrawColor(Window::renderer_, 128, 0, 128, 255);
      Window::DrawLine(text_x, text_y + row_h, text_x + text_w,
                     text_y + row_h);
      script_id_ = scp_id;
    }
  }
}

void NpcDlgUiSystem::RenderObtain() {
  if (type_ != NpcDlgEnum::kQuestComplete) {
    return;
  }
  if (index_ != max_index_) {
    return;
  }
  static auto t =
      WzResource::LoadTexture(WzResource::ui_->find(u"QuestIcon.img/4/0"));
  auto y = (scrolled_ ? visible_text_height_
                      : Freetype::LoadRh(text_, 330, 1.3, std::nullopt)) +
           40;
  SDL_FRect pos_rect{
      static_cast<float>((int)pos_.x + 165),
      (int)pos_.y + y,
      static_cast<float>(t->w),
      static_cast<float>(t->h),
  };
  Window::Render(t, nullptr, &pos_rect);
  pos_rect.y += 20;
  if (act_exp_ != 0) {
    static auto t2 =
        WzResource::LoadTexture(WzResource::ui_->find(u"QuestIcon.img/8/0"));
    pos_rect.w = t2->w;
    pos_rect.h = t2->h;
    Window::Render(t2, nullptr, &pos_rect);
    Freetype::LoadSize(12);
    Freetype::LoadColor(0, 0, 0, 255);
    auto num = TextGameInstance::FormatWithCommas(act_exp_);
    auto text = TextGameInstance::LoadU16str(num.c_str()) +
                WzResource::LoadMSString(u"expSuffix", u"  EXP");
    Freetype::DrawLine(text, pos_rect.x + 22, pos_rect.y);
    pos_rect.y += t2->h + 8;
  }
  if (act_meso_ != 0) {
    static auto t3 =
        WzResource::LoadTexture(WzResource::ui_->find(u"QuestIcon.img/7/0"));
    pos_rect.y += 3;
    pos_rect.w = t3->w;
    pos_rect.h = t3->h;
    Window::Render(t3, nullptr, &pos_rect);
    Freetype::LoadSize(12);
    Freetype::LoadColor(0, 0, 0, 255);
    std::string num;
    if (act_meso_ < 0) {
      num = "-" + TextGameInstance::FormatWithCommas(
                      static_cast<uint64_t>(-static_cast<int64_t>(act_meso_)));
    } else {
      num = TextGameInstance::FormatWithCommas(
          static_cast<uint64_t>(act_meso_));
    }
    auto text = TextGameInstance::LoadU16str(num.c_str()) +
                WzResource::LoadMSString(u"mesoSuffix", u"  Meso");
    Freetype::DrawLine(text, pos_rect.x + 22, pos_rect.y);
    pos_rect.y += t3->h + 8;
  }
  if (!act_random_item_.empty()) {
    static auto t =
        WzResource::LoadTexture(WzResource::ui_->find(u"QuestIcon.img/5/0"));
    pos_rect.w = t->w;
    pos_rect.h = t->h;
    Window::Render(t, nullptr, &pos_rect);
    std::u16string name =
        WzResource::LoadMSString(u"randomItem", u"Random Item");
    Freetype::DrawLine(name, pos_rect.x + t->w + 4, pos_rect.y + t->h - 18);
    pos_rect.y += t->h + 8;
  }
  if (!act_item_.empty()) {
    for (auto [k, v] : act_item_) {
      if (v <= 0) {
        continue;
      }
      SDL_Texture* t;
      std::u16string name;
      if (ItemGameInstance::CheckItem(k)) {
        auto info = ItemGameInstance::LoadItemInfo(k, 0);
        t = WzResource::LoadTexture(info->get_child(u"icon"));
        name = ItemGameInstance::LoadItemText(k, u"name");
      } else {
        auto info = EquipGameInstance::LoadEquipInfo(k);
        t = WzResource::LoadTexture(info->get_child(u"icon"));
        name = EquipGameInstance::LoadEquipName(k);
      }
      pos_rect.w = t->w;
      pos_rect.h = t->h;
      Window::Render(t, nullptr, &pos_rect);
      if (auto id = ParseNumber(k); id.has_value()) {
        RichPiece piece;
        piece.rect = pos_rect;
        piece.item_id = static_cast<uint32_t>(*id);
        text_pieces_.push_back(piece);
      }
      Freetype::LoadSize(12);
      Freetype::LoadColor(0, 0, 0, 255);
      auto tmp = std::to_string(v);
      name = name + u" x" + std::u16string{tmp.begin(), tmp.end()};
      Freetype::DrawLine(name, pos_rect.x + t->w + 4, pos_rect.y + t->h - 18);
      pos_rect.y += t->h + 8;
    }
  }
}

bool NpcDlgUiSystem::Render() {
  RenderBackgrnd();
  RenderNpc();
  RenderText();
  RenderList();
  RenderObtain();
  RenderInput();
  RenderUI();
  RenderFocusFrame();
  RenderTip();
  return true;
}

SDL_FPoint NpcDlgUiSystem::LoadWh() {
  Freetype::LoadSize(12);
  UpdateScrollLayout();
  speaker_height_ = visible_text_height_;
  // 对话/任务/脚本文字放不下时把对话框加宽（最宽 900）。
  float need_w = 529.0f;
  auto h = visible_text_height_ +
           (IsInputDialogType() ? kInputHeightExtra : kHeightExtra);
  if (type_ == NpcDlgEnum::kQuest && index_ == 0) {
    h += kQuestContentExtra;
    auto avaliable_quest = NpcGameInstance::LoadAvaliableQuest(npc_id_);
    auto progress_quest = NpcGameInstance::LoadProgressQuest(npc_id_);
    auto progress_complete_quest =
        NpcGameInstance::LoadProgressCompleteQuest(npc_id_);
    std::ranges::sort(progress_quest);
    std::ranges::sort(progress_complete_quest);
    std::vector<std::u16string> result;
    std::ranges::set_difference(progress_quest, progress_complete_quest,
                                std::back_inserter(result));
    progress_quest = result;
    Freetype::LoadSize(12);
    auto lh = Freetype::LoadLh();
    // 与 RenderList 一致的行盒高度（见那边的 row_h：和 select 的行盒对齐）。
    const float row_h = lh * kTextLineHeight;
    // 文本列从对话框左边 177px 开始，逐行取最长的一行算出需要的宽度。
    // 文本起点 165 + 12 缩进；白色面板右边缘在对话框右边 - 22px，
    // 所以需要：width >= 177 + 文字宽 + 22 + 10（内边距）。
    constexpr float kTextLeft = 177.0f;
    constexpr float kTextPad = 32.0f;
    const auto quest_w = [&](const std::vector<std::u16string>& v,
                             const char16_t* type) {
      for (const auto& id : v) {
        need_w = std::max(
            need_w, kTextLeft + Freetype::LoadW(QuestLabel(id, type)) + kTextPad);
      }
    };
    const auto available_text =
        WzResource::LoadMSString(u"questStatusAvailable", u"Avaliable");
    const auto progress_text =
        WzResource::LoadMSString(u"questStatusProgress", u"Progress");
    const auto complete_text =
        WzResource::LoadMSString(u"questStatusComplete", u"Complete");
    quest_w(avaliable_quest, available_text.c_str());
    quest_w(progress_quest, progress_text.c_str());
    quest_w(progress_complete_quest, complete_text.c_str());
    float list_height = 0.0f;
    for (const auto& v :
         {avaliable_quest, progress_quest, progress_complete_quest}) {
      if (!v.empty()) {
        h += v.size() * row_h;
        h += 18;
        // RenderList: header +20, each line row_h, then 12px gap.
        list_height += 20.0f + static_cast<float>(v.size()) * row_h + 12.0f;
      }
    }
    auto scp_id = NpcGameInstance::LoadNpcScript(npc_id_);
    if (!scp_id.empty()) {
      h += 36;
      // RenderList: 10px gap, 23x16 list2 header, text at +16 with row_h.
      list_height += 10.0f + 16.0f + row_h;
      std::u16string str =
          u"(" + scp_id + u")" +
          WzResource::LoadMSString(u"talkTo", u"  Talk to ") +
          NpcGameInstance::LoadNpcText(npc_id_, u"name");
      need_w =
          std::max(need_w, kTextLeft + Freetype::LoadW(str) + kTextPad);
    }
    if (list_height > 0.0f) {
      const float list_start =
          (scrolled_ ? visible_text_height_
                     : Freetype::LoadCh(text_, kTextLayoutWidth,
                                        kTextLineHeight)) +
          10.0f;
      speaker_height_ = list_start + list_height;
    }
  } else if (type_ == NpcDlgEnum::kQuestComplete && index_ == max_index_) {
    h += kQuestContentExtra;
    float reward_height = 20.0f;  // 奖励标题图标 + 20px 行高
    if (act_exp_ != 0) {
      h += 22;
      reward_height += 18.0f + 8.0f;
    }
    if (!act_random_item_.empty()) {
      h += 27;
      reward_height += 27.0f + 8.0f;
    }
    for (auto [k, v] : act_item_) {
      if (v > 0) {
        h += 32;
        reward_height += 32.0f;
      }
    }
    if (act_meso_ != 0) {
      h += 22;
      reward_height += 3.0f + 17.0f + 8.0f;
    }
    const float reward_start =
        (scrolled_ ? visible_text_height_
                   : Freetype::LoadRh(text_, kTextLayoutWidth,
                                      kTextLineHeight, std::nullopt)) +
        10.0f;
    speaker_height_ = reward_start + reward_height;
  }
  h = std::max((int)h, 190);
  return {std::min(need_w, 900.0f), h};
}

void NpcDlgUiSystem::Open() {
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    scroll_step_ = 0;
    focused_node_ = nullptr;
    ResetPos();
    if (IsInputDialogType()) {
      PrepareInput();
    }
    KeyboardInputSystem::Reset();
    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
  }
}

void NpcDlgUiSystem::Close() {
  input_text_.Close();
  focused_node_ = nullptr;
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  // 选择页回调跟着窗口一起清掉：否则 ESC 关掉职业分支菜单后，下一次任意
  // 脚本页按 OK 会命中残留的 cb_，直接把职业改掉。
  cb_ = nullptr;
}

int8_t NpcDlgUiSystem::LoadSelect() {
  // 选项页当前选中项：优先鼠标悬停的选项（RenderText 时更新），
  // 没有悬停（select_mouse_ 为 -1）时退回键盘选择的 select_。
  return select_mouse_ != -1 ? select_mouse_ : select_;
}

void NpcDlgUiSystem::Toggle() {
  auto fn = &Render;
  if (std::ranges::contains(System::render_systems_, fn)) {
    Close();
  } else {
    Open();
  }
}

void NpcDlgUiSystem::EventButtonClose() {
  // 脚本结果页是不可回退的确认页：只能点 OK 继续。
  if (type_ == NpcDlgEnum::kScript && buttons_ == NpcDlgButton::kOk) {
    return;
  }
  Close();
}

void NpcDlgUiSystem::EventButtonYes() {
  if (type_ != NpcDlgEnum::kScript) {
    return;
  }
  if (on_yes_) {
    on_yes_();
  } else {
    Close();
  }
}

void NpcDlgUiSystem::EventButtonNo() {
  if (type_ != NpcDlgEnum::kScript) {
    return;
  }
  if (on_no_) {
    on_no_();
  } else {
    Close();
  }
}

bool NpcDlgUiSystem::SettleAct() {
  auto back_meso = PackageGameInstance::meso_;
  auto back_data = PackageGameInstance::data_;
  auto back_fame = CharacterGameInstance::self_.fame;
  if (!act_random_item_.empty()) {
    auto& r = RandomGameInstance::gen_;
    std::uniform_int_distribution<int> dist(0, act_random_item_.size() - 1);
    auto it = act_random_item_.begin();
    std::advance(it, dist(r));
    act_item_.insert(*it);
  }
  for (auto [k, v] : act_item_) {
    if (v > 0) {
      std::polymorphic<GameItem> item;
      if (ItemGameInstance::CheckItem(k)) {
        item = ItemGameInstance::LoadItem(k, v);
      } else {
        item = EquipGameInstance::LoadItem(k);
      }
      if (!PackageGameInstance::AddNewItem(item)) {
        NoticeUiSystem::OpenNoSpace(item->type);
        PackageGameInstance::meso_ = back_meso;
        PackageGameInstance::data_ = back_data;
        CharacterGameInstance::self_.fame = back_fame;
        return false;
      }
    } else {
      auto item = PackageGameInstance::LoadItem(k);
      ItemGameInstance::DecItemNum(*item, -v);
    }
  }
  if (act_meso_ >= 0) {
    PackageGameInstance::AddMeso(static_cast<uint32_t>(act_meso_));
  } else {
    const auto cost = static_cast<uint64_t>(-static_cast<int64_t>(act_meso_));
    PackageGameInstance::meso_ -= std::min(PackageGameInstance::meso_, cost);
  }
  CharacterStatGameInstance::AddExp(act_exp_);
  // Act/<idx>/pop：095 CQuest::LoadReward 的人气奖励。
  CharacterGameInstance::self_.fame += act_pop_;
  // 人气是角色数据的一部分，改完要让同地图玩家收到新的 CharacterT，
  // 否则别人的角色信息面板一直是旧人气。
  if (act_pop_ != 0) {
    CharacterLogicSystem::cct_.map_id = SceneSystemInstance::map_id_;
  }
  // Act/<idx>/skill：095 的 learnSkill，只升不降。
  if (!act_skill_.empty()) {
    for (auto [ski_id, lv] : act_skill_) {
      auto tmp = std::to_string(ski_id);
      std::u16string ski_str{tmp.begin(), tmp.end()};
      const int max_lv = SkillGameInstance::LoadSkiMaxLvl(ski_str);
      // 副职业技能（Skill.wz/9200.img/skill/9200xxxx，例如 80008 奖励的
      // 92000000 锻造）只有 common/invisible，没有 level 表，LoadSkiMaxLvl
      // 返回 0。以前用 std::min(lv, max_lv) 夹成 0，导致制作任务交完后技能
      // 永远授不出去（副职业打不开）。没有 level 表时直接按奖励等级授予。
      const int target = max_lv > 0 ? std::min<int>(lv, max_lv) : lv;
      const bool was_learned = JobSkillGameInstance::LoadSkiLevel(ski_str) > 0;
      if (target > JobSkillGameInstance::LoadSkiLevel(ski_str)) {
        JobSkillGameInstance::skill_point_[ski_id] =
            static_cast<uint8_t>(target);
      }
      // 副职业技能第一次授予：播解锁特效 + 音效（maplegd crafting_client.gd
      // on_skills_changed：play_basic_effect(CraftingUnlock, CraftingUnlock)）。
      if (!was_learned && ski_id >= 92000000 && ski_id <= 92050000 &&
          JobSkillGameInstance::LoadSkiLevel(ski_str) > 0) {
        CraftUiSystem::PlayCraftEffect(u"BasicEff.img/CraftingUnlock",
                                       u"Game.img/CraftingUnlock");
      }
    }
    // 被动技能等级变化后重算属性。
    CharacterStatGameInstance::Update();
  }
  return true;
}

bool NpcDlgUiSystem::FinishQuest() {
  // 脚本接管了交任务流程，这里自己结算 Act 奖励并把任务标记完成。
  if (quest_id_.empty() ||
      !QuestGameInstance::progress_quests_.contains(quest_id_)) {
    return false;
  }
  act_meso_ = QuestGameInstance::LoadQuestActMeso(quest_id_);
  act_item_ = QuestGameInstance::LoadQuestActItem(quest_id_);
  act_exp_ = QuestGameInstance::LoadQuestActExp(quest_id_);
  act_random_item_ = QuestGameInstance::LoadQuestActRandomItem(quest_id_);
  act_pop_ = QuestGameInstance::LoadQuestActPop(quest_id_);
  act_skill_ = QuestGameInstance::LoadQuestActSkill(quest_id_);
  if (!SettleAct()) {
    Close();
    return false;
  }
  // 参考 095 / Maple.GD：交任务后如果 Act 里有 nextQuest，直接把下一环的
  // 接取对话弹出来（二转链 20002 交完立刻接 20003、拿到资格证明）。
  // StartNextQuest 自己会完成当前任务并打开下一环的 EventList。
  if (StartNextQuest()) {
    return true;
  }
  QuestGameInstance::CompleteQuest(quest_id_);
  QuestAlarmUiSystem::CompleteQuest(quest_id_);
  QuestUiSystem::CompleteQuest(quest_id_);
  return true;
}

void NpcDlgUiSystem::EventButtonOk() {
  if (IsInputDialogType()) {
    SubmitInput();
    return;
  }
  if (type_ == NpcDlgEnum::kScript) {
    if (on_ok_) {
      on_ok_();
    } else {
      Close();
    }
    return;
  }
  // 选项列表（例如二转职业选择）用 OK 确认当前选项
  if (type_ == NpcDlgEnum::kSelect) {
    if (cb_) {
      InvokeCallback();
      return;
    }
    // 没有脚本回调的 ask 问答：OK 同样确认当前选项。
    ConfirmSelect();
    return;
  }
  // ask 答错后的提示页：OK 回到问题页重新选择。
  if (type_ == NpcDlgEnum::kTalk && select_retry_) {
    select_retry_ = false;
    type_ = NpcDlgEnum::kSelect;
    text_ = select_text_;
    select_ = 0;
    select_mouse_ = -1;
    index_ = 0;
    max_index_ = 0;
    time_ = Window::dt_now_;
    return;
  }
  // OK 直接确认/关闭，不再先翻页�?
  if (type_ == NpcDlgEnum::kQuestComplete) {
    // 095：结算前重新校验交任务需求（对话期间物品可能变化），
    // 不满足则先不结算，玩家可再次对话。
    if (!QuestGameInstance::CheckCompleteDemand(quest_id_).empty()) {
      Close();
      return;
    }
    if (!SettleAct()) {
      Close();
      return;
    }
    if (StartNextQuest()) {
      return;
    }
    QuestGameInstance::CompleteQuest(quest_id_);
    QuestAlarmUiSystem::CompleteQuest(quest_id_);
    QuestUiSystem::CompleteQuest(quest_id_);
    auto quest_node = QuestGameInstance::LoadQuestNode(quest_id_);
    if (auto n = quest_node->find(u"Say/" + quest_index_ + u"/yes/0");
        n != nullptr) {
      // 奖励已结算，这里只显示完成对白；改为 kQuestYes�?
      // 避免下一�?OK 又进�?kQuestComplete 重复发奖励�?
      type_ = NpcDlgEnum::kQuestYes;
      time_ = Window::dt_now_;
      text_ = TextGameInstance::LoadRstr(n);
      index_ = 0;
      max_index_ = n->children_count() - 1;
      return;
    }
  }
  Close();
}

void NpcDlgUiSystem::InvokeCallback() {
  if (!cb_) {
    return;
  }
  // 脚本回调通常会先 Close() 再打开下一个窗口，Close() 会清空 cb_。
  // 直接调用 cb_() 会让 std::function 在回调执行期间析构捕获对象；
  // 例如美容结果框的 npc_id 会变成空串，导致结果框不显示说话 NPC。
  // 这里持有一份回调的局部副本，保证闭包活到回调返回。
  auto callback = cb_;
  callback();
}

void NpcDlgUiSystem::EventButtonUpdate() {
  if (cb_) {
    InvokeCallback();
    ResetPos();
    return;
  }
  if (!script_id_.empty()) {
    RunScript(script_id_);
    ResetPos();
    return;
  }
  if (quest_id_.empty()) {
    return;
  }
  // 根据 type 决定后缀，统一拼接路径
  std::u16string suffix;
  const bool is_stop_page =
      type_ == NpcDlgEnum::kQuestStopItem ||
      type_ == NpcDlgEnum::kQuestStopMob ||
      type_ == NpcDlgEnum::kQuestStopLost ||
      type_ == NpcDlgEnum::kQuestStopNpc;
  if (is_stop_page && !stop_say_path_.empty()) {
    // CheckCompleteDemand 选出的专项失败对白（stop/level 等）。
    suffix = u"/" + stop_say_path_;
  } else {
    switch (type_) {
    case NpcDlgEnum::kQuestComplete:
    case NpcDlgEnum::kQuest:
      suffix = u"";
      break;
    case NpcDlgEnum::kQuestYes:
      suffix = u"/yes";
      break;
    case NpcDlgEnum::kQuestNo:
      suffix = u"/no";
      break;
    case NpcDlgEnum::kQuestStopItem:
      suffix = u"/item";
      break;
    case NpcDlgEnum::kQuestStopMob:
      suffix = u"/mob";
      break;
    case NpcDlgEnum::kQuestStopLost:
      suffix = u"/lost";
      break;
    case NpcDlgEnum::kQuestStopNpc:
      suffix = u"/npc";
      break;
    default:
      suffix = u"";
    }
  }
  auto node = QuestGameInstance::LoadQuestNode(quest_id_);
  if (node) {
    node = node->find(u"Say/" + quest_index_ + suffix);
  }
  if (node != nullptr) {
    if (auto* page = node->get_child(std::to_string(index_));
        page != nullptr) {
      text_ = TextGameInstance::LoadRstr(page);
    }
  }
  ResetPos();
  time_ = Window::dt_now_;
}

void NpcDlgUiSystem::EventButtonPrev() {
  // 首页没有上一页：095 SayNormal 里 v4 < 0 直接结束对话，
  // 这里保持对话框不关闭、文本不变，避免取到空节点。
  if (index_ <= 0) {
    return;
  }
  selected = u"";
  --index_;
  EventButtonUpdate();
}

void NpcDlgUiSystem::EventButtonNext() {
  switch (type_) {
    case NpcDlgEnum::kSelect: {
      if (cb_) {
        InvokeCallback();
        return;
      }
      ConfirmSelect();
      break;
    }
    default: {
      selected = u"";
      ++index_;
      EventButtonUpdate();
      break;
    }
  }
}

// 095 CQuest::AskQuestion 的客户端实现：
//   Say/<idx>/0            问题文本（含 #L0#..#Ln# 选项）
//   Say/<idx>/stop/<n>/answer  正确选项（1-based，各组相同）
//   Say/<idx>/stop/<n>/<sel>   第 n 次答错、选中 sel 时的提示
// 答对进入 Say/<idx>/1 并结算，答错显示提示后可重新选择。
void NpcDlgUiSystem::ConfirmSelect() {
  auto* qnode = QuestGameInstance::LoadQuestNode(quest_id_);
  if (qnode == nullptr) {
    return;
  }
  auto* say = qnode->find(u"Say/" + quest_index_);
  if (say == nullptr) {
    return;
  }
  auto st = select_;
  if (select_mouse_ != -1) {
    st = select_mouse_;
  }
  // 正确选项：从 stop/<n>/answer 取第一组（1-based）。
  int answer = 0;
  auto* stop = say->get_child(u"stop");
  if (stop != nullptr) {
    for (auto [k, v] : *stop->get_children()) {
      if (v.empty() || v[0] == nullptr) {
        continue;
      }
      if (auto* a = v[0]->get_child(u"answer");
          a != nullptr && a->type == wz::Type::Int) {
        answer = static_cast<wz::Property<int>*>(a)->get();
        break;
      }
    }
  }
  if (answer > 0 && answer - 1 == st) {
    // 答对：显示 Say/<idx>/1（下一项对白）并进入奖励结算页。
    auto* next = say->get_child(u"1");
    type_ = NpcDlgEnum::kQuestComplete;
    if (next != nullptr) {
      text_ = TextGameInstance::LoadRstr(next);
    }
    time_ = Window::dt_now_;
    index_ = 0;
    max_index_ = 0;
    select_retry_ = false;
    select_attempt_ = 0;
    act_meso_ = QuestGameInstance::LoadQuestActMeso(quest_id_);
    act_item_ = QuestGameInstance::LoadQuestActItem(quest_id_);
    act_exp_ = QuestGameInstance::LoadQuestActExp(quest_id_);
    act_random_item_ = QuestGameInstance::LoadQuestActRandomItem(quest_id_);
    act_pop_ = QuestGameInstance::LoadQuestActPop(quest_id_);
    act_skill_ = QuestGameInstance::LoadQuestActSkill(quest_id_);
    return;
  }
  // 答错：Say/<idx>/stop/<attempt>/<sel>，没有对应提示时退回第 0 组。
  wz::Node* page = nullptr;
  if (stop != nullptr) {
    if (auto* g = stop->get_child(std::to_string(select_attempt_));
        g != nullptr) {
      page = g->get_child(std::to_string(st));
    }
    if (page == nullptr) {
      if (auto* g0 = stop->get_child(u"0"); g0 != nullptr) {
        page = g0->get_child(std::to_string(st));
      }
    }
  }
  if (page != nullptr) {
    type_ = NpcDlgEnum::kTalk;
    text_ = TextGameInstance::LoadRstr(page);
    time_ = Window::dt_now_;
    select_retry_ = true;
    ++select_attempt_;
    index_ = 0;
    max_index_ = 0;
    return;
  }
  // 没有提示对白：直接把问题页文本作为反馈，保持可重选。
  text_ = select_text_;
  time_ = Window::dt_now_;
  select_retry_ = true;
  ++select_attempt_;
  index_ = 0;
  max_index_ = 0;
}

void NpcDlgUiSystem::EventList() {
  if (type_ != NpcDlgEnum::kQuest) {
    return;
  }
  if (index_ != 0) {
    return;
  }
  if (type_ == NpcDlgEnum::kQuest && !script_id_.empty()) {
    RunScript(script_id_);
    return;
  }
  if (selected.empty()) {
    return;
  }
  // 点击任务列表条目：播放列表点击音
  AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
  script_id_ = u"";
  stop_say_path_ = u"";
  select_retry_ = false;
  select_attempt_ = 0;
  quest_id_ = selected;
  auto progress = QuestGameInstance::LoadQuestProgress(selected);
  auto tmp = std::to_string(progress);
  quest_index_ = {tmp.begin(), tmp.end()};
  auto progress_complete = NpcGameInstance::LoadProgressCompleteQuest(npc_id_);
  wz::Node* node = nullptr;
  if (std::ranges::contains(progress_complete, quest_id_)) {
    // 待完�?
    node = QuestGameInstance::LoadQuestNode(quest_id_);
    if (auto n = node->find(u"Check/" + quest_index_ + u"/endscript");
        n != nullptr) {
      auto spt = static_cast<wz::Property<std::u16string>*>(n)->get();
      // 脚本未实现时退回普通的交任务流程（下面的对白与奖励结算照旧）。
      if (RunScript(spt)) {
        script_id_ = spt;
        return;
      }
    }
    if (node->find(u"Say/" + quest_index_ + u"/ask")) {
      if (auto* q_page = node->find(u"Say/" + quest_index_ + u"/0");
          q_page != nullptr) {
        text_ = TextGameInstance::LoadRstr(q_page);
      }
      type_ = NpcDlgEnum::kSelect;
      select_ = 0;
      max_select_ = -1;
      for (size_t i = 0; i + 1 < text_.size(); ++i) {
        if (text_[i] == u'#' && text_[i + 1] == u'L') {
          ++max_select_;
          i = i + 3;
        }
      }
      auto n = node->find(u"Say/" + quest_index_);
      auto m = n->children;
      m.erase(u"ask");
      m.erase(u"stop");
      index_ = 0;
      max_index_ = m.size() - 1;
      time_ = Window::dt_now_;
      select_mouse_ = -1;
      // ask 问答状态：记录问题页文本，答错次数从 0 起。
      select_text_ = text_;
      select_attempt_ = 0;
      select_retry_ = false;
      return;
    }
    type_ = NpcDlgEnum::kQuestComplete;
    node = node->find(u"Say/" + quest_index_);
    auto child = node->children;
    child.erase(u"yes");
    child.erase(u"no");
    child.erase(u"stop");
    child.erase(u"lost");
    max_index_ = child.size() - 1;
    act_meso_ = QuestGameInstance::LoadQuestActMeso(quest_id_);
    act_item_ = QuestGameInstance::LoadQuestActItem(quest_id_);
    act_exp_ = QuestGameInstance::LoadQuestActExp(quest_id_);
    act_random_item_ = QuestGameInstance::LoadQuestActRandomItem(quest_id_);
    act_pop_ = QuestGameInstance::LoadQuestActPop(quest_id_);
    act_skill_ = QuestGameInstance::LoadQuestActSkill(quest_id_);
    if (max_index_ == -1) {
      // 没有完成对白页时直接结算；有对白/奖励展示时不要跳过�?
      max_index_ = 0;
      index_ = max_index_;
      EventButtonOk();
      return;
    }
  } else if (QuestGameInstance::progress_quests_.contains(quest_id_)) {
    // 判断是否是进行中的任�?
    auto& q = QuestGameInstance::progress_quests_.at(quest_id_);
    // 二转试炼还没达标：直接送回试炼场继续，而不是只提示任务未完成。
    if (QuestGameInstance::EnterJobTestArena(quest_id_)) {
      Close();
      return;
    }
    // 095 CQuestMan::CheckCompleteDemand：按 level → item → mob 返回
    // 第一个不满足的原因，再用 Say/<idx>/stop/<reason> 作为提示对白。
    // 任务物品完全丢失时优先用 Say/<idx>/lost（095 OnCompleteQuestFailed）。
    auto reason = QuestGameInstance::CheckCompleteDemand(quest_id_);
    node = QuestGameInstance::LoadQuestNode(selected);
    auto* say = node != nullptr ? node->find(u"Say/" + quest_index_) : nullptr;
    stop_say_path_ = u"";
    if (!reason.empty()) {
      const auto pick = [&](const std::u16string& path) -> wz::Node* {
        return say != nullptr ? say->find(path) : nullptr;
      };
      if (pick(u"stop/" + reason) != nullptr) {
        stop_say_path_ = u"stop/" + reason;
      } else if (reason == u"item" && pick(u"lost") != nullptr) {
        stop_say_path_ = u"lost";
      } else if (pick(u"stop/default") != nullptr) {
        stop_say_path_ = u"stop/default";
      } else if (!q.item_bool && pick(u"stop/item") != nullptr) {
        stop_say_path_ = u"stop/item";
      } else if (!q.mob_bool && pick(u"stop/mob") != nullptr) {
        stop_say_path_ = u"stop/mob";
      } else if (pick(u"stop/npc") != nullptr) {
        stop_say_path_ = u"stop/npc";
      }
    }
    if (!stop_say_path_.empty()) {
      type_ = NpcDlgEnum::kQuestStopItem;
      // stop_say_path_ 可能是两级路径（stop/level），必须用 find。
      node = say != nullptr ? say->find(stop_say_path_) : nullptr;
      if (node == nullptr) {
        stop_say_path_ = u"";
      }
    }
    if (stop_say_path_.empty()) {
      if (!q.item_bool) {
        type_ = NpcDlgEnum::kQuestStopItem;
        node = QuestGameInstance::LoadQuestNode(selected);
        node = node->find(u"Say/" + quest_index_ + u"/stop/item");
      } else if (!q.mob_bool) {
        type_ = NpcDlgEnum::kQuestStopMob;
        node = QuestGameInstance::LoadQuestNode(selected);
        node = node->find(u"Say/" + quest_index_ + u"/stop/mob");
      } else {
        type_ = NpcDlgEnum::kQuestStopNpc;
        node = QuestGameInstance::LoadQuestNode(selected);
        node = node->find(u"Say/" + quest_index_ + u"/stop/npc");
      }
    }
    if (node) {
      max_index_ = node->children_count() - 1;
    }
  } else {
    type_ = NpcDlgEnum::kQuestAvaliable;
    node = QuestGameInstance::LoadQuestNode(selected);
    if (auto n = node->find(u"Check/0/startscript"); n != nullptr) {
      auto spt = static_cast<wz::Property<std::u16string>*>(n)->get();
      // 脚本未实现时退回普通的接任务对白。
      if (RunScript(spt)) {
        script_id_ = spt;
        return;
      }
    }
    node = node->find(u"Say/" + quest_index_);
    auto child = node->children;
    child.erase(u"yes");
    child.erase(u"no");
    child.erase(u"stop");
    child.erase(u"lost");
    max_index_ = child.size() - 1;
  }
  if (node != nullptr && node->get_child(u"0")) {
    index_ = 0;
    text_ = TextGameInstance::LoadRstr(node->get_child(u"0"));
    time_ = Window::dt_now_;
    ResetPos();
  }
}

void NpcDlgUiSystem::EventButtonQuestYes() {
  // 095 CQuestMan::CheckStartDemand：接任务前做完整校验（等级/职业/前置任务/
  // 技能/道具/人气/时间窗/循环任务池）。不通过就不发任务，直接关窗。
  int32_t npc_num = 0;
  try {
    npc_num = std::stoi(std::string{npc_id_.begin(), npc_id_.end()});
  } catch (...) {
    npc_num = 0;
  }
  if (QuestCheckInstance::CheckStart(quest_id_, npc_num) !=
      QuestCheckInstance::kStartOk) {
    Close();
    return;
  }
  if (!script_id_.empty()) {
    index_++;
    RunScript(script_id_);
    return;
  }
  // 起始任务道具由 QuestGameInstance::AcceptQuest -> GrantAcceptActItems 统一
  // 发放（Act/0/item）。原来这里自己又发了一次（走 LoadQuestStartItem），
  // 那个函数现在恒返回空表，所以这段循环已经永远不会执行 —— 满格的
  // OpenNoSpace 也跟着成了死代码，接任务道具放不下时玩家看不到任何提示。
  // 这里删掉死代码，改成直接看 AcceptQuest 的返回值。
  // 接任务只改变任务状态，不发 Act/1 的完成奖励。
  if (!QuestGameInstance::AcceptQuest(quest_id_)) {
    // 起始道具放不下：AcceptQuest 已经回滚并弹了「格子空间不足」提示，
    // 任务也没接成，直接把对话框关掉。
    Close();
    return;
  }
  QuestAlarmUiSystem::AcceptQuest(quest_id_);
  static wz::Node* yes_node;
  yes_node = QuestGameInstance::LoadQuestNode(quest_id_);
  yes_node = yes_node->find(u"Say/" + quest_index_ + u"/yes");
  if (yes_node == nullptr) {
    Close();
    return;
  } else {
    type_ = NpcDlgEnum::kQuestYes;
    index_ = 0;
    max_index_ = yes_node->children_count() - 1;
    auto node = yes_node->get_child(u"0");
    text_ = TextGameInstance::LoadRstr(node);
    time_ = Window::dt_now_;
  }
}

void NpcDlgUiSystem::EventButtonQuestNo() {
  static wz::Node* no_node;
  no_node = QuestGameInstance::LoadQuestNode(quest_id_);
  no_node = no_node->find(u"Say/" + quest_index_ + u"/no");
  if (no_node == nullptr) {
    Close();
    return;
  } else {
    type_ = NpcDlgEnum::kQuestNo;
    index_ = 0;
    max_index_ = no_node->children_count() - 1;
    auto node = no_node->get_child(u"0");
    text_ = TextGameInstance::LoadRstr(node);
    time_ = Window::dt_now_;
  }
}

bool NpcDlgUiSystem::EventUI(SDL_Event* event) {
  auto& components = GetComponent();
  for (auto& component : components) {
    auto* scroll = std::get_if<Scroll>(&component);
    if (scroll == nullptr) {
      continue;
    }
    SDL_FRect area{scroll->pos.x, scroll->pos.y, 15.0f,
                   static_cast<float>(scroll->length)};
    if (SDL_PointInRectFloat(&Window::mouse_pos_, &area)) {
      const uint32_t page = scroll->Click();
      scroll_step_ = std::clamp<int32_t>(static_cast<int32_t>(page), 0,
                                         scroll_max_step_);
      return true;
    }
  }
  return DispatchButtonClick(components, true);
}

bool NpcDlgUiSystem::CursorIn() {
  auto [w, h] = LoadWh();
  auto& mouse = Window::mouse_pos_;
  SDL_FRect pos_rect{pos_.x, pos_.y, w, h};
  return SDL_PointInRectFloat(&mouse, &pos_rect);
}

void NpcDlgUiSystem::EventMotionBtAudio(SDL_Event* event) {
  static int8_t bt_audio = -1;
  int8_t bt_in = static_cast<int8_t>(ButtonHoverIndex(GetComponent()));
  if (bt_in != -1 && bt_audio != bt_in) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseOver");
  }
  bt_audio = bt_in;
}

bool NpcDlgUiSystem::Event(SDL_Event* event) {
  static int vscroll_drag = -1;
  bool r = false;
  switch (event->type) {
    case SDL_EVENT_TEXT_INPUT:
    case SDL_EVENT_TEXT_EDITING: {
      if (IsInputDialogType()) {
        input_text_.Event(event);
      }
      return false;
    }
    case SDL_EVENT_KEY_DOWN: {
      auto scan_code = event->key.scancode;
      if (IsInputDialogType()) {
        if (scan_code == SDL_SCANCODE_RETURN ||
            scan_code == SDL_SCANCODE_KP_ENTER) {
          if (!event->key.repeat) {
            EventButtonOk();
          }
          return false;
        }
        if (scan_code == SDL_SCANCODE_ESCAPE) {
          if (!event->key.repeat) {
            AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
            EventButtonClose();
          }
          return false;
        }
        input_text_.Event(event);
        return false;
      }
      if (event->key.repeat) {
        return false;
      }
      switch (scan_code) {
        case SDL_SCANCODE_UP: {
          if (type_ == NpcDlgEnum::kSelect) {
            select_--;
            select_ = std::max((int8_t)0, select_);
          } else if (scrolled_) {
            scroll_step_ = std::max(0, scroll_step_ - 1);
          }
          break;
        }
        case SDL_SCANCODE_DOWN: {
          if (type_ == NpcDlgEnum::kSelect) {
            select_++;
            select_ = std::min(select_, max_select_);
          } else if (scrolled_) {
            scroll_step_ = std::min(scroll_max_step_, scroll_step_ + 1);
          }
          break;
        }
        case SDL_SCANCODE_LEFT: {
          MoveFocus(-1);
          break;
        }
        case SDL_SCANCODE_RIGHT: {
          MoveFocus(1);
          break;
        }
        case SDL_SCANCODE_Y: {
          if (IsYesNoDialog()) {
            EventButtonYes();
          }
          break;
        }
        case SDL_SCANCODE_N: {
          if (IsYesNoDialog()) {
            EventButtonNo();
          }
          break;
        }
        case SDL_SCANCODE_ESCAPE: {
          if (type_ == NpcDlgEnum::kScript &&
              buttons_ == NpcDlgButton::kOk) {
            return false;
          }
          AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
          EventButtonClose();
          return false;
          break;
        }
        case SDL_SCANCODE_RETURN:
        case SDL_SCANCODE_KP_ENTER: {
          if (focused_node_ != nullptr) {
            ActivateFocused();
            return false;
          }
          if (type_ == NpcDlgEnum::kScript) {
            if (buttons_ == NpcDlgButton::kOk) {
              EventButtonOk();
            } else if (buttons_ == NpcDlgButton::kYesNo) {
              EventButtonYes();
            } else if (index_ < max_index_) {
              EventButtonNext();
            } else {
              EventButtonClose();
            }
            return false;
          }
          if (index_ < max_index_) {
            EventButtonNext();
            return false;
          }
          if (index_ == max_index_ && cb_ == nullptr &&
              type_ == NpcDlgEnum::kQuestAvaliable) {
            EventButtonQuestYes();
            return false;
          }
          if (type_ == NpcDlgEnum::kSelect) {
            EventButtonNext();
            return false;
          }
          // ask 答错提示页：回车回到问题页重新选择。
          if (type_ == NpcDlgEnum::kTalk && select_retry_) {
            EventButtonOk();
            return false;
          }
          if (type_ == NpcDlgEnum::kQuestComplete) {
            EventButtonOk();
            return false;
          }
          EventButtonClose();
          return false;
          break;
        }
        default: {
          break;
        }
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (event->button.button == SDL_BUTTON_RIGHT && IsInputDialogType()) {
        input_text_.Event(event);
      }
      if (event->button.button == SDL_BUTTON_LEFT) {
        if (CursorGameInstance::cursor_ui_ == Render) {
          time_ = UINT64_MAX;
          if (IsInputDialogType()) {
            const SDL_Point point{
                static_cast<int>(Window::mouse_pos_.x),
                static_cast<int>(Window::mouse_pos_.y),
            };
            if (SDL_PointInRect(&point, &input_text_.r)) {
              input_text_.Event(event);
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
          time_ = UINT64_MAX;
          EventList();
          EventUI(event);
          if (type_ == NpcDlgEnum::kSelect && select_mouse_ >= 0) {
            // 鼠标点选同步到 select_，脚本回调里读到的才是鼠标选中的项
            select_ = select_mouse_;
            // 文本选择项确认音
            EventButtonNext();
          }
        }
        vscroll_drag = -1;
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      if (vscroll_drag >= 0) {
        uint32_t val = static_cast<uint32_t>(std::max(0, scroll_step_));
        if (DispatchScrollDragMove(GetComponent(), vscroll_drag,
                                   {event->motion.x, event->motion.y}, val)) {
          scroll_step_ = std::clamp<int32_t>(static_cast<int32_t>(val), 0,
                                             scroll_max_step_);
        }
      }
      if (IsInputDialogType()) {
        input_text_.Event(event);
      }
      EventMotionBtAudio(event);
      break;
    }
    case SDL_EVENT_MOUSE_WHEEL: {
      if (!scrolled_ || CursorGameInstance::cursor_ui_ != Render) {
        break;
      }
      const auto& mouse = Window::mouse_pos_;
      const SDL_FRect area{
          pos_.x + 155.0f,
          pos_.y + kTextY,
          kTextDrawWidth + 12.0f,
          visible_text_height_,
      };
      if (!SDL_PointInRectFloat(&mouse, &area)) {
        break;
      }
      if (event->wheel.integer_y > 0) {
        scroll_step_ = std::max(0, scroll_step_ - 1);
      } else if (event->wheel.integer_y < 0) {
        scroll_step_ = std::min(scroll_max_step_, scroll_step_ + 1);
      }
      break;
    }
    default: {
      break;
    }
  }
  return r;
}

bool NpcDlgUiSystem::StartNextQuest() {
  auto node = QuestGameInstance::LoadQuestNode(quest_id_);
  if (auto n = node->find(u"Act/" + quest_index_ + u"/nextQuest");
      n != nullptr) {
    const auto current_quest = quest_id_;
    QuestGameInstance::CompleteQuest(current_quest);
    QuestAlarmUiSystem::CompleteQuest(current_quest);
    QuestUiSystem::CompleteQuest(current_quest);
    auto nq = static_cast<wz::Property<int>*>(n)->get();
    auto tmp = std::to_string(nq);
    selected = std::u16string{tmp.begin(), tmp.end()} + u".img";
    script_id_ = u"";
    index_ = 0;
    type_ = NpcDlgEnum::kQuest;
    EventList();
    return true;
  }
  return false;
}

}  // namespace sdlms
