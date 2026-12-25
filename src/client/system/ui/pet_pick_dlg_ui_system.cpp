#include "src/client/system/ui/pet_pick_dlg_ui_system.h"

#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/npc_game_instance.h"
#include "src/client/system/input/keyboard_input_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <wz/Node.h>

#include <algorithm>
#include <optional>
#include <string>

namespace sdlms {

namespace {

// UI/UtilDlgEx.img/UtilDlgEx_Pet/* 的路径前缀。
constexpr char16_t kRoot[] = u"UtilDlgEx.img/UtilDlgEx_Pet/";
// 说话 NPC（maplegd pet_pick_dialog.gd:19 SPEAKER）。
constexpr char16_t kSpeakerNpc[] = u"9010000";
// 095 实测（UI.wz）与 maplegd 常量的默认值，WZ 读不到时用。
constexpr SDL_FPoint kPetFeet{216.0f, 214.0f};
constexpr SDL_FPoint kNameCenter{211.0f, 221.0f};
constexpr SDL_FPoint kLevelCenter{182.0f, 241.0f};
constexpr SDL_FPoint kClosenessCenter{275.0f, 241.0f};
// maplegd NPC_FEET 是「beauty 对话框的位置按本图 npcOffset(5,-10) 抬 10px」的
// 假定值，095 的图里没有直接坐标，照抄它。
constexpr SDL_FPoint kNpcFeet{53.0f, 113.0f};
constexpr SDL_FPoint kTextLt{110.0f, 24.0f};
constexpr SDL_FPoint kTextRb{392.0f, 127.0f};
// 文本相对 textbox_lt 再下移（maplegd TEXT_SHIFT）。
constexpr float kTextShiftY = 7.0f;
// UtilDlgEx_Pet 的提示、宠物名、等级和亲密度统一 12 号字。
constexpr uint8_t kFontSize = 12;

// 按帧的 origin 把精灵的脚放在 [param feet]（屏幕坐标）。
SDL_FRect FeetRect(SDL_FPoint feet, wz::Node* frame, SDL_Texture* texture) {
  SDL_FPoint origin{0.0f, 0.0f};
  if (frame != nullptr) {
    if (auto* node = frame->get_child(u"origin"); node != nullptr) {
      origin = WzResource::LoadFpoint(node);
    }
  }
  return SDL_FRect{feet.x - origin.x, feet.y - origin.y,
                   static_cast<float>(texture->w),
                   static_cast<float>(texture->h)};
}

}  // namespace

SDL_FPoint PetPickDlgUiSystem::LayoutVec(const char16_t* key,
                                         SDL_FPoint fallback) {
  auto* node = WzResource::ui_->find(std::u16string(kRoot) + key);
  if (node == nullptr) {
    return fallback;
  }
  return WzResource::LoadFpoint(node);
}

void PetPickDlgUiSystem::LoadLayout() {
  // 素材里的坐标是固定的，开框时读一次就够；渲染路径不再每帧查 WZ。
  text_lt_ = LayoutVec(u"textbox_lt", kTextLt);
  text_rb_ = LayoutVec(u"textbox_rb", kTextRb);
  pet_feet_ = LayoutVec(u"vector:pet", kPetFeet);
  name_center_ = LayoutVec(u"vector:name", kNameCenter);
  level_center_ = LayoutVec(u"vector:level", kLevelCenter);
  closeness_center_ = LayoutVec(u"vector:closeness", kClosenessCenter);
}

bool PetPickDlgUiSystem::IsOpen() {
  return std::ranges::contains(System::render_systems_, &Render);
}

bool PetPickDlgUiSystem::CursorIn() {
  SDL_FRect pos_rect{pos_.x, pos_.y, win_w_, win_h_};
  return SDL_PointInRectFloat(&Window::mouse_pos_, &pos_rect);
}

bool PetPickDlgUiSystem::Open(
    const std::u16string& skill_item_id,
    std::vector<PetGameInstance::PetSkillCandidate> cands,
    PickCallback on_pick) {
  if (IsOpen() || cands.empty()) {
    return false;
  }
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it == System::render_systems_.end()) {
    return false;
  }
  cands_ = std::move(cands);
  index_ = 0;
  on_pick_ = std::move(on_pick);

  // maplegd SKILL_TEXT（SP 2514）：把 %s 换成道具名。
  prompt_ = WzResource::LoadMSString(
      u"petpick/t0",
      u"Please select the pet you'd like to use the %s scroll on using the "
      u"left-right buttons.");
  const auto item_name = ItemGameInstance::LoadItemText(skill_item_id, u"name");
  if (const size_t placeholder = prompt_.find(u"%s");
      placeholder != std::u16string::npos) {
    prompt_.replace(placeholder, 2, item_name);
  }

  if (auto* bg = WzResource::LoadTexture(
          WzResource::ui_->find(std::u16string(kRoot) + u"backgrnd"));
      bg != nullptr) {
    win_w_ = static_cast<float>(bg->w);
    win_h_ = static_cast<float>(bg->h);
  }
  auto& camera = CameraGameInstance::camera_;
  pos_.x = static_cast<float>((camera.w - win_w_) / 2);
  pos_.y = static_cast<float>((camera.h - win_h_) / 2);
  LoadLayout();

  System::render_systems_.insert(it, Render);
  System::event_systems_.insert(System::event_systems_.begin(), Event);
  // 模态框：吃掉键盘事件，先把按键状态清掉（否则按键按下时开的框关掉后
  // 人物会一直朝那个方向走，同 PetNameDlgUiSystem 的处理）。
  KeyboardInputSystem::Reset();
  std::erase(System::event_systems_, KeyboardInputSystem::Event);
  return true;
}

void PetPickDlgUiSystem::RestoreKeyboard() {
  // 插回原位，不能 push_back（KeyboardInputSystem::Event 对所有事件都返回
  // false，挪到队尾会让排在它后面的系统收不到事件）。
  KeyboardInputSystem::Restore();
}

void PetPickDlgUiSystem::Close() {
  RestoreKeyboard();
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  cands_.clear();
  on_pick_ = nullptr;
  prompt_.clear();
  index_ = 0;
}

void PetPickDlgUiSystem::Step(int delta) {
  if (cands_.size() <= 1) {
    return;
  }
  const int count = static_cast<int>(cands_.size());
  const int next = ((static_cast<int>(index_) + delta) % count + count) % count;
  index_ = static_cast<size_t>(next);
}

void PetPickDlgUiSystem::Answer(bool picked) {
  // 回调通常接着开提示窗/扣道具，这里先关窗再调用（同 NpcDlgUiSystem 的做法）。
  auto callback = std::move(on_pick_);
  const bool valid = picked && index_ < cands_.size();
  const std::u16string pet_item_id = valid ? cands_[index_].item_id : u"";
  const uint32_t pet_serial = valid ? cands_[index_].serial : 0;
  Close();
  if (callback) {
    callback(pet_item_id, pet_serial);
  }
}

void PetPickDlgUiSystem::EventPrev() { Step(-1); }

void PetPickDlgUiSystem::EventNext() { Step(1); }

void PetPickDlgUiSystem::EventOk() { Answer(true); }

void PetPickDlgUiSystem::EventCancel() { Answer(false); }

UIComponents& PetPickDlgUiSystem::GetComponent() {
  components_.clear();
  auto add_button = [](const char16_t* name, void (*callback)(), bool enable) {
    const std::u16string path = std::u16string(kRoot) + name;
    auto* node = WzResource::ui_->find(path);
    if (node == nullptr) {
      return;
    }
    auto* normal = node->find(u"normal/0");
    if (normal == nullptr) {
      return;
    }
    auto* texture = WzResource::LoadTexture(normal);
    if (texture == nullptr) {
      return;
    }
    // 按钮在对话框里的位置写在画布的 origin 上（负数），取反即左上角。
    SDL_FPoint origin{0.0f, 0.0f};
    if (auto* origin_node = normal->get_child(u"origin");
        origin_node != nullptr) {
      origin = WzResource::LoadFpoint(origin_node);
    }
    components_.push_back(Button{
        .node = node,
        .rect = SDL_FRect{pos_.x - origin.x, pos_.y - origin.y,
                          static_cast<float>(texture->w),
                          static_cast<float>(texture->h)},
        .callback = callback,
        .enable = enable,
        .focused = CursorGameInstance::cursor_ui_ == Render,
    });
  };
  // Prev/Next 始终显示；只有一只宠物时置灰，不能点击。
  const bool has_multiple = cands_.size() > 1;
  add_button(u"BtPrev", EventPrev, has_multiple);
  add_button(u"BtNext", EventNext, has_multiple);
  add_button(u"BtOK", EventOk, true);
  add_button(u"BtCancel", EventCancel, true);
  return components_;
}

void PetPickDlgUiSystem::EventUI(SDL_Event* event) {
  (void)event;
  DispatchButtonClick(GetComponent(), true);
}

void PetPickDlgUiSystem::RenderBackgrnd() {
  // 只缓存**成功**加载的结果：一次失败不会让窗口永久空白（WzResource 自己
  // 按节点缓存贴图，失败重试很便宜）。
  static SDL_Texture* bg = nullptr;
  if (bg == nullptr) {
    bg = WzResource::LoadTexture(WzResource::ui_->find(std::u16string(kRoot) +
                                                      u"backgrnd"));
  }
  if (bg == nullptr) {
    return;
  }
  SDL_FRect rect{pos_.x, pos_.y, static_cast<float>(bg->w),
                 static_cast<float>(bg->h)};
  Window::Render(bg, nullptr, &rect);
}

void PetPickDlgUiSystem::RenderSpeaker() {
  // 说话 NPC 的 stand 首帧整局游戏都不变，解析一次即可（帧节点为空时每帧重试，
  // 免得 NPC 数据晚到时永久画不出来）。
  static wz::Node* frame = nullptr;
  static SDL_Texture* texture = nullptr;
  if (frame == nullptr) {
    auto* npc = NpcGameInstance::LoadLinkNpcNode(kSpeakerNpc);
    // find 自己会解 UOL（095 的 stand/0 可能是指针），不用再手动跟。
    frame = npc == nullptr ? nullptr : npc->find(u"stand/0");
    texture = frame == nullptr ? nullptr : WzResource::LoadTexture(frame);
  }
  if (frame == nullptr || texture == nullptr) {
    return;
  }
  SDL_FRect dst = FeetRect({pos_.x + kNpcFeet.x, pos_.y + kNpcFeet.y}, frame,
                           texture);
  Window::Render(texture, nullptr, &dst);
}

void PetPickDlgUiSystem::RenderText() {
  const float x = pos_.x + text_lt_.x;
  const float y = pos_.y + text_lt_.y + kTextShiftY;
  const float w = text_rb_.x - text_lt_.x;
  const float h = text_rb_.y - text_lt_.y - kTextShiftY;
  if (w <= 0.0f || h <= 0.0f) {
    return;
  }
  Freetype::LoadSize(kFontSize);
  Freetype::LoadColor(0, 0, 0, 255);
  Freetype::DrawRstr(prompt_, x, y, w, h, std::nullopt);
}

void PetPickDlgUiSystem::RenderPet() {
  if (index_ >= cands_.size()) {
    return;
  }
  const auto& c = cands_[index_];
  // 按种类缓存：翻页时同一个 kind 只查一次 WZ（find 自己解 UOL）。
  static std::u16string kind;
  static wz::Node* frame = nullptr;
  static SDL_Texture* texture = nullptr;
  if (kind != c.kind_id || frame == nullptr) {
    kind = c.kind_id;
    frame = WzResource::item_->find(u"Pet/" + kind + u".img/stand0/0");
    texture = frame == nullptr ? nullptr : WzResource::LoadTexture(frame);
  }
  if (frame == nullptr || texture == nullptr) {
    return;
  }
  SDL_FRect dst = FeetRect({pos_.x + pet_feet_.x, pos_.y + pet_feet_.y}, frame,
                           texture);
  Window::Render(texture, nullptr, &dst);
}

void PetPickDlgUiSystem::RenderCounters() {
  if (index_ >= cands_.size()) {
    return;
  }
  const auto& c = cands_[index_];
  auto draw_centered = [](const std::u16string& text, SDL_FPoint center,
                          uint8_t r, uint8_t g, uint8_t b) {
    Freetype::LoadSize(kFontSize);
    Freetype::LoadColor(r, g, b, 255);
    const float w = Freetype::LoadW(text);
    Freetype::DrawLine(text, center.x - w / 2.0f, center.y);
  };
  draw_centered(c.name, {pos_.x + name_center_.x, pos_.y + name_center_.y}, 255,
                255, 255);
  const auto level_text = std::to_string(c.level);
  draw_centered(std::u16string(level_text.begin(), level_text.end()),
                {pos_.x + level_center_.x, pos_.y + level_center_.y}, 0, 0, 0);
  const auto closeness = std::to_string(c.closeness);
  draw_centered(std::u16string(closeness.begin(), closeness.end()),
                {pos_.x + closeness_center_.x, pos_.y + closeness_center_.y},
                0, 0, 0);
}

bool PetPickDlgUiSystem::Render() {
  RenderBackgrnd();
  RenderSpeaker();
  RenderText();
  RenderPet();
  RenderCounters();
  RenderUI();
  return true;
}

bool PetPickDlgUiSystem::Event(SDL_Event* event) {
  switch (event->type) {
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (event->button.button == SDL_BUTTON_LEFT &&
          CursorGameInstance::cursor_ui_ == Render) {
        EventUI(event);
      }
      break;
    }
    case SDL_EVENT_KEY_DOWN: {
      switch (event->key.scancode) {
        case SDL_SCANCODE_ESCAPE:
          EventCancel();
          break;
        // maplegd 只绑了 Cancel，按钮才是翻页；这里顺手让左右方向键也能翻
        // （模态框期间键盘事件不外传，不会带着人物走）。
        case SDL_SCANCODE_LEFT:
          Step(-1);
          break;
        case SDL_SCANCODE_RIGHT:
          Step(1);
          break;
        default:
          break;
      }
      break;
    }
    default: {
      break;
    }
  }
  return false;  // 模态窗：事件不向下层透传
}

}  // namespace sdlms
