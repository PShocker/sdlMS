#include "src/client/system/ui/quest_progress_notice_ui_system.h"

#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/quest_game_instance.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_render.h>
#include <wz/Node.h>
#include <wz/Property.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace sdlms {

std::array<QuestProgressNoticeUiSystem::Slot,
           QuestProgressNoticeUiSystem::kSlots>
    QuestProgressNoticeUiSystem::slots_{};

namespace {

// maplegd QuestProgressNotices 的版式常量。
constexpr float kFirstCenterY = 150.0f;
constexpr float kSlotStep = 20.0f;
constexpr float kTextDrop = 1.0f;
constexpr uint64_t kFadeMs = 3000;
constexpr uint8_t kFontSize = 15;

std::u16string IntText(int value) {
  const auto s = std::to_string(value);
  return {s.begin(), s.end()};
}

// maplegd 的 FORMAT = "%s %d / %d"。
std::u16string NoticeLine(const std::u16string& name, int count, int needed) {
  return name + u" " + IntText(count) + u" / " + IntText(needed);
}

}  // namespace

bool QuestProgressNoticeUiSystem::ScreenMessageDisabled(
    const std::u16string& quest_id) {
  auto* node = QuestGameInstance::LoadQuestNode(quest_id);
  auto* info = node == nullptr ? nullptr : node->get_child(u"QuestInfo");
  auto* flag =
      info == nullptr ? nullptr : info->get_child(u"disableScreenMessage");
  return flag != nullptr && flag->type == wz::Type::Int &&
         static_cast<wz::Property<int32_t>*>(flag)->get() != 0;
}

void QuestProgressNoticeUiSystem::ShowMob(const std::u16string& quest_id,
                                          const std::u16string& mob_id,
                                          int count, int needed) {
  // maplegd _show_mob_progress：count 或 needed 为 0 的不显示。
  if (count <= 0 || needed <= 0 || ScreenMessageDisabled(quest_id)) {
    return;
  }
  const auto name = MobGameInstance::LoadMobName(mob_id);
  Show(quest_id + u":m" + mob_id, true, NoticeLine(name, count, needed), u"");
}

void QuestProgressNoticeUiSystem::ShowItem(const std::u16string& quest_id,
                                           const std::u16string& item_id,
                                           int count, int needed) {
  if (needed <= 0 || ScreenMessageDisabled(quest_id)) {
    return;
  }
  auto name = ItemGameInstance::LoadItemText(item_id, u"name");
  Show(quest_id + u":i" + item_id, false, NoticeLine(name, count, needed),
       item_id);
}

void QuestProgressNoticeUiSystem::Show(const std::u16string& key, bool is_mob,
                                       std::u16string text,
                                       const std::u16string& icon_id) {
  const uint64_t now = Window::dt_now_;
  int chosen = -1;
  for (int i = 0; i < kSlots; ++i) {
    const auto& slot = slots_[static_cast<size_t>(i)];
    // 同一个 (任务, 怪) 在槽位还活着时一直复用；同一个 (任务, 道具) 只有
    // 3 秒内才复用——maplegd _show 的规则。
    if (slot.key == key &&
        (is_mob || now - slot.shown_ms < kFadeMs)) {
      chosen = i;
      break;
    }
  }
  if (chosen < 0) {
    for (int i = 0; i < kSlots; ++i) {
      const auto& slot = slots_[static_cast<size_t>(i)];
      if (slot.key.empty() || now - slot.shown_ms >= kFadeMs) {
        chosen = i;
        break;
      }
    }
  }
  if (chosen < 0) {
    return;  // 5 个槽都占着：丢掉这条
  }
  Slot& slot = slots_[static_cast<size_t>(chosen)];
  slot.key = key;
  slot.is_mob = is_mob;
  slot.shown_ms = now;
  slot.text = std::move(text);
  slot.icon_id = icon_id;
}

void QuestProgressNoticeUiSystem::Clear() { slots_ = {}; }

bool QuestProgressNoticeUiSystem::Render() {
  bool has_any = false;
  for (const auto& slot : slots_) {
    if (!slot.key.empty()) {
      has_any = true;
      break;
    }
  }
  if (!has_any) {
    return true;
  }

  const uint64_t now = Window::dt_now_;
  const float screen_w = CameraGameInstance::camera_.w;
  Freetype::LoadSize(kFontSize);
  Freetype::LoadBold(true);
  for (int i = 0; i < kSlots; ++i) {
    Slot& slot = slots_[static_cast<size_t>(i)];
    if (slot.key.empty()) {
      continue;
    }
    const uint64_t elapsed = now >= slot.shown_ms ? now - slot.shown_ms : 0;
    if (elapsed >= kFadeMs) {
      slot = Slot{};
      continue;
    }
    const auto alpha =
        static_cast<uint8_t>((255 * (kFadeMs - elapsed)) / kFadeMs);

    SDL_Texture* icon = nullptr;
    if (!slot.icon_id.empty()) {
      auto* info = ItemGameInstance::LoadItemInfo(slot.icon_id, 0);
      auto* icon_node =
          info == nullptr ? nullptr : info->get_child(u"iconRaw");
      if (icon_node == nullptr && info != nullptr) {
        icon_node = info->get_child(u"icon");
      }
      if (icon_node != nullptr) {
        icon = WzResource::LoadTexture(icon_node);
      }
    }
    const float text_w = Freetype::LoadW(slot.text);
    const float text_h = Freetype::LoadLh();
    const float icon_w = icon == nullptr ? 0.0f : static_cast<float>(icon->w);
    const float icon_h = icon == nullptr ? 0.0f : static_cast<float>(icon->h);
    const float block_w = icon_w + text_w;
    const float block_h = std::max(icon_h, text_h);
    const float center_y = kFirstCenterY - kSlotStep * static_cast<float>(i);
    const float left = std::floor((screen_w - block_w) / 2.0f);
    const float top = std::floor(center_y - block_h / 2.0f);
    if (icon != nullptr) {
      SDL_FRect rect{left, top + std::ceil((block_h - icon_h) / 2.0f), icon_w,
                     icon_h};
      SDL_SetTextureAlphaMod(icon, alpha);
      Window::Render(icon, nullptr, &rect);
      SDL_SetTextureAlphaMod(icon, 255);
    }
    const float text_x = left + icon_w;
    const float text_y =
        top + std::ceil((block_h - text_h) / 2.0f) + kTextDrop;
    // 1px 黑描边，只上下左右四个方向（maplegd: no diagonals），和文字同 alpha。
    Freetype::LoadColor(0, 0, 0, alpha);
    Freetype::DrawLine(slot.text, text_x - 1.0f, text_y);
    Freetype::DrawLine(slot.text, text_x + 1.0f, text_y);
    Freetype::DrawLine(slot.text, text_x, text_y - 1.0f);
    Freetype::DrawLine(slot.text, text_x, text_y + 1.0f);
    Freetype::LoadColor(0xFF, 0xC6, 0x00, alpha);
    Freetype::DrawLine(slot.text, text_x, text_y);
  }
  Freetype::LoadBold(false);
  Freetype::LoadColor(255, 255, 255, 255);
  return true;
}

}  // namespace sdlms
