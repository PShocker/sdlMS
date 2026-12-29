#include "src/client/system/ui/popup_tip_ui_system.h"

#include "src/client/system/logic/room_request_logic_system.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/popup_tip_game_instance.h"
#include "src/client/game_instance/quest_game_instance.h"
#include "src/client/system/ui/maple_chat_ui_system.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/freetype/freetype.h"
#include "src/common/request/client_request.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>

#include <wz/Node.h>
#include <wz/Property.h>

#include <cmath>
#include <string>

namespace sdlms {

namespace {

// 提示气泡的几何全部取自 maplegd RequestNotice / QuestCompleteNotice
// （UI/FadeYesNo.img，173x44 的 backgrnd0 / backgrnd3）：
//   左上角 = (floor(W/2), H) + (23, -98) - (0, 49 * 已在显示的条数)
//   第 1 行 (29, 5)、第 2 行 (29, 18)，12px 白字
//   OK (154, 7) / Cancel (154, 21)，各 12x12
constexpr float kNoticeOffsetX = 23.0f;
constexpr float kNoticeOffsetY = -98.0f;
// 44 高的气泡 + 5px 间距
constexpr float kNoticeStep = 49.0f;
constexpr SDL_FPoint kLine1At{29.0f, 5.0f};
constexpr SDL_FPoint kLine2At{29.0f, 18.0f};
constexpr SDL_FPoint kOkAt{154.0f, 7.0f};
constexpr SDL_FPoint kCancelAt{154.0f, 21.0f};
constexpr float kBtnSize = 12.0f;
// 文字可用宽度：173 - 起点 29 - 右边距 5
constexpr float kBubbleTextW = 139.0f;

// 气泡左上角：第 open 条提示（0 = 最下面那条）。
SDL_FPoint NoticePos(int open) {
  auto& camera = CameraGameInstance::camera_;
  return {std::floor(camera.w / 2.0f) + kNoticeOffsetX,
          camera.h + kNoticeOffsetY - kNoticeStep * static_cast<float>(open)};
}

SDL_FRect NoticeBtnRect(int open, SDL_FPoint at) {
  const auto p = NoticePos(open);
  return {p.x + at.x, p.y + at.y, kBtnSize, kBtnSize};
}

// 这条提示在栈里的序号（maplegd FadeNoticeStack._count_fade_notices：
// 数的是"已经显示着的淡出提示"，新的一条在最上面）。
int StackIndex(const GamePopupTip& t) {
  const auto& data = PopupTipGameInstance::data_;
  for (size_t i = 0; i < data.size(); ++i) {
    if (&data[i] == &t) {
      return static_cast<int>(i);
    }
  }
  return 0;
}

// 图标的落点：maplegd 用 -origin；缺 origin（或 origin 为 0,0）时用 fallback。
SDL_FPoint IconAt(wz::Node* canvas, SDL_FPoint fallback) {
  if (canvas == nullptr) {
    return fallback;
  }
  auto* origin = canvas->get_child(u"origin");
  if (origin == nullptr) {
    return fallback;
  }
  const auto p = WzResource::LoadFpoint(origin);
  if (p.x == 0.0f && p.y == 0.0f) {
    return fallback;
  }
  return {-p.x, -p.y};
}

// 气泡里的文字按像素宽度截断，超出部分用 "..." 代替。
std::u16string FitText(std::u16string s, float max_w) {
  Freetype::LoadSize(12);
  if (max_w <= 0.0f) {
    return s;
  }
  if (static_cast<float>(Freetype::LoadW(s)) <= max_w) {
    return s;
  }
  while (!s.empty() &&
         static_cast<float>(Freetype::LoadW(s + u"...")) > max_w) {
    s.pop_back();
  }
  return s.empty() ? std::u16string(u"...") : s + u"...";
}

// 画一张 UI 画布（按素材原始尺寸，不拉伸）
void DrawCanvas(wz::Node* node, SDL_FPoint p, float alpha) {
  if (node == nullptr) {
    return;
  }
  auto* tex = WzResource::LoadTexture(node);
  if (tex == nullptr) {
    return;
  }
  SDL_SetTextureAlphaMod(tex, static_cast<uint8_t>(alpha));
  SDL_FRect r{p.x, p.y, static_cast<float>(tex->w), static_cast<float>(tex->h)};
  Window::Render(tex, nullptr, &r);
}

// 画 O / X 按钮（有 hover 态）
void DrawButton(const char16_t* base, SDL_FRect r, float alpha) {
  // 模态窗（NPC 对话框/Esc 菜单…）打开时提示条在后层，按钮不该 hover 起来。
  const bool hover = !CursorGameInstance::modal_overlay_ &&
                     SDL_PointInRectFloat(&Window::mouse_pos_, &r);
  const std::u16string path =
      std::u16string(base) + (hover ? u"/mouseOver/0" : u"/normal/0");
  auto* node = WzResource::ui_->find(path);
  if (node == nullptr) {
    return;
  }
  auto* tex = WzResource::LoadTexture(node);
  if (tex == nullptr) {
    return;
  }
  SDL_SetTextureAlphaMod(tex, static_cast<uint8_t>(alpha));
  SDL_FRect rr{r.x, r.y, static_cast<float>(tex->w), static_cast<float>(tex->h)};
  Window::Render(tex, nullptr, &rr);
}

constexpr const char16_t* kBackgrnd0 = u"FadeYesNo.img/FadeYesNo/backgrnd0";
constexpr const char16_t* kBackgrnd3 = u"FadeYesNo.img/FadeYesNo/backgrnd3";
constexpr const char16_t* kIcon1 = u"FadeYesNo.img/FadeYesNo/icon1";
constexpr const char16_t* kIcon2 = u"FadeYesNo.img/FadeYesNo/icon2";
constexpr const char16_t* kIcon6 = u"FadeYesNo.img/FadeYesNo/icon6";
constexpr const char16_t* kBtOk = u"FadeYesNo.img/FadeYesNo/BtOK";
constexpr const char16_t* kBtCancel = u"FadeYesNo.img/FadeYesNo/BtCancel";

}  // namespace

void PopupTipUiSystem::RenderBackgrnd(GamePopupTip& t) {
  const int open = StackIndex(t);
  const auto p = NoticePos(open);

  switch (t.type) {
    // 组队邀请：backgrnd0 + icon1（maplegd RequestNotice.PARTY_ICON）
    case PopupTipEnums::kParty: {
      DrawCanvas(WzResource::ui_->find(kBackgrnd0), p, t.alpha);
      auto* icon_node = WzResource::ui_->find(kIcon1);
      const auto at = IconAt(icon_node, {9.0f, 12.0f});
      DrawCanvas(icon_node, {p.x + at.x, p.y + at.y}, t.alpha);
      return;
    }
    // 交易邀请：backgrnd0 + icon2（trade_client.gd 的 INVITE_ICON）
    case PopupTipEnums::kTrade: {
      DrawCanvas(WzResource::ui_->find(kBackgrnd0), p, t.alpha);
      auto* icon_node = WzResource::ui_->find(kIcon2);
      const auto at = IconAt(icon_node, {9.0f, 12.0f});
      DrawCanvas(icon_node, {p.x + at.x, p.y + at.y}, t.alpha);
      return;
    }
    // MapleChat 邀请：maplegd 同样是普通请求提示（backgrnd0 + icon2）
    case PopupTipEnums::kMapleChat: {
      DrawCanvas(WzResource::ui_->find(kBackgrnd0), p, t.alpha);
      auto* icon_node = WzResource::ui_->find(kIcon2);
      const auto at = IconAt(icon_node, {9.0f, 12.0f});
      DrawCanvas(icon_node, {p.x + at.x, p.y + at.y}, t.alpha);
      return;
    }
    // 任务完成：backgrnd3 + icon6（maplegd QuestCompleteNotice）
    case PopupTipEnums::kQuest: {
      DrawCanvas(WzResource::ui_->find(kBackgrnd3), p, t.alpha);
      auto* icon_node = WzResource::ui_->find(kIcon6);
      const auto at = IconAt(icon_node, {10.0f, 12.0f});
      DrawCanvas(icon_node, {p.x + at.x, p.y + at.y}, t.alpha);
      return;
    }
  }
}

void PopupTipUiSystem::RenderText(GamePopupTip& t) {
  const auto p = NoticePos(StackIndex(t));
  std::u16string line1;
  std::u16string line2;
  SDL_FPoint at = p;

  switch (t.type) {
    // 任务完成：任务名 + "Quest Complete!"（SP 1088）
    case PopupTipEnums::kQuest: {
      auto quest_id = std::any_cast<std::u16string>(t.data);
      auto* node = QuestGameInstance::LoadQuestNode(quest_id);
      if (node == nullptr) {
        return;
      }
      node = node->find(u"QuestInfo/name");
      if (node == nullptr) {
        return;
      }
      line1 = static_cast<wz::Property<std::u16string>*>(node)->get();
      line2 = WzResource::LoadMSString(u"questComplete", u"Quest Complete!");
      break;
    }
    // 组队邀请："Party invite from" + "%s."
    case PopupTipEnums::kParty: {
      auto* player = std::any_cast<fbs::PlayerT>(&t.data);
      if (player == nullptr || player->character == nullptr) {
        return;
      }
      line1 = WzResource::LoadMSString(u"popupPartyInviteFrom");
      line2 = std::u16string{player->character->name.begin(),
                             player->character->name.end()} +
              u".";
      break;
    }
    // 交易邀请："Trade request from" + "%s."
    case PopupTipEnums::kTrade: {
      auto* inv = std::any_cast<GameTradeInviteTip>(&t.data);
      if (inv == nullptr || inv->player.character == nullptr) {
        return;
      }
      line1 = WzResource::LoadMSString(u"popupTradeRequestFrom");
      line2 = std::u16string{inv->player.character->name.begin(),
                             inv->player.character->name.end()} +
              u".";
      break;
    }
    // MapleChat 邀请："Chat invite from" + "%s."
    case PopupTipEnums::kMapleChat: {
      auto* inv = std::any_cast<GameMapleChatInviteTip>(&t.data);
      if (inv == nullptr || inv->player.character == nullptr) {
        return;
      }
      line1 = WzResource::LoadMSString(u"popupChatInviteFrom",
                                       u"Chat invite from");
      line2 = std::u16string{inv->player.character->name.begin(),
                             inv->player.character->name.end()} +
              u".";
      break;
    }
  }

  Freetype::LoadSize(12);
  Freetype::LoadColor(255, 255, 255, t.alpha);
  Freetype::DrawLine(FitText(std::move(line1), kBubbleTextW), at.x + kLine1At.x,
                     at.y + kLine1At.y);
  Freetype::DrawLine(FitText(std::move(line2), kBubbleTextW), at.x + kLine2At.x,
                     at.y + kLine2At.y);
}

void PopupTipUiSystem::RenderButton(GamePopupTip& t) {
  // 只有需要答复的提示才有 O / X；位置统一 (154,7) / (154,21)
  switch (t.type) {
    case PopupTipEnums::kParty:
    case PopupTipEnums::kTrade:
    case PopupTipEnums::kMapleChat: {
      const int open = StackIndex(t);
      DrawButton(kBtOk, NoticeBtnRect(open, kOkAt), t.alpha);
      DrawButton(kBtCancel, NoticeBtnRect(open, kCancelAt), t.alpha);
      return;
    }
    case PopupTipEnums::kQuest: {
      return;  // 任务完成提示没有按钮
    }
  }
}

void PopupTipUiSystem::Destroy() {
  auto& data = PopupTipGameInstance::data_;
  const auto now = Window::dt_now_;
  std::erase_if(data, [now](const GamePopupTip& t) {
    return t.destroy < now && t.alpha == 0.0f;
  });
}

bool PopupTipUiSystem::Render() {
  auto& data = PopupTipGameInstance::data_;
  const auto now = Window::dt_now_;
  const auto dt = Window::delta_time_;

  for (auto& t : data) {
    // maplegd：淡入 1 秒、淡出 1 秒（modulate.a 0..1 对应这里的 0..255）
    const float dir = (t.destroy < now) ? -1.0f : 1.0f;
    t.alpha = std::clamp(t.alpha + dir * dt * (255.0f / 1000.0f), 0.0f, 255.0f);
    RenderBackgrnd(t);
    RenderText(t);
    RenderButton(t);
  }

  Destroy();
  return true;
}

void PopupTipUiSystem::EventButtonParty(GamePopupTip& t, uint8_t accept) {
  // 接受/拒绝组队邀请（095 CP 145 step 3；拒绝本地忽略，这里回执邀请人）。
  auto* player = std::any_cast<fbs::PlayerT>(&t.data);
  if (player != nullptr && player->client_id != 0) {
    RoomRequestLogicSystem::SendParty(accept ? 1 : 2, player->client_id);
  }
  std::erase_if(PopupTipGameInstance::data_,
                [&t](const auto& tip) { return &t == &tip; });
}

void PopupTipUiSystem::EventButtonTrade(GamePopupTip& t) {
  // 接受交易：把服务端下发的交易单号原样回传（服务端只认自己发过的那一单）
  auto* inv = std::any_cast<GameTradeInviteTip>(&t.data);
  if (inv != nullptr && inv->player.client_id != 0) {
    fbs::ClientCharacterTradeT ct;
    ct.to_id = inv->player.client_id;
    ct.trade_id = inv->trade_id;
    ct.step = 1;  // 接受交易
    ClientRequest::SendToHost(ct);
  }
  std::erase_if(PopupTipGameInstance::data_,
                [&t](const auto& tip) { return &t == &tip; });
}

// MapleChat 聊天邀请答复（095 FadeYesNo → TryNew(SN) / CP 143 step5）。
void PopupTipUiSystem::EventButtonMapleChat(GamePopupTip& t, uint8_t accept) {
  auto* inv = std::any_cast<GameMapleChatInviteTip>(&t.data);
  if (inv != nullptr && inv->player.client_id != 0) {
    if (accept) {
      MapleChatUiSystem::JoinRoom(inv->sn);
    } else {
      RoomRequestLogicSystem::SendMessenger(5, inv->player.client_id);
    }
  }
  std::erase_if(PopupTipGameInstance::data_,
                [&t](const auto& tip) { return &t == &tip; });
}

void PopupTipUiSystem::EventButtonOk(GamePopupTip& t) {
  switch (t.type) {
    case PopupTipEnums::kTrade: {
      EventButtonTrade(t);
      break;
    }
    case PopupTipEnums::kParty: {
      EventButtonParty(t, 1);
      break;
    }
    case PopupTipEnums::kMapleChat: {
      EventButtonMapleChat(t, 1);
      break;
    }
    case PopupTipEnums::kQuest: {
      break;
    }
  }
}

void PopupTipUiSystem::EventButtonCancel(GamePopupTip& t) {
  switch (t.type) {
    case PopupTipEnums::kTrade: {
      // 拒绝交易：带上单号回执发起方
      auto* inv = std::any_cast<GameTradeInviteTip>(&t.data);
      if (inv != nullptr && inv->player.client_id != 0) {
        fbs::ClientCharacterTradeT ct;
        ct.to_id = inv->player.client_id;
        ct.trade_id = inv->trade_id;
        ct.step = 9;
        ClientRequest::SendToHost(ct);
      }
      break;
    }
    case PopupTipEnums::kParty: {
      EventButtonParty(t, 0);
      return;
    }
    case PopupTipEnums::kMapleChat: {
      EventButtonMapleChat(t, 0);
      return;
    }
    case PopupTipEnums::kQuest: {
      return;
    }
  }
  std::erase_if(PopupTipGameInstance::data_,
                [&t](const auto& tip) { return &t == &tip; });
}

bool PopupTipUiSystem::EventUI(SDL_Event* event) {
  (void)event;
  for (auto& t : PopupTipGameInstance::data_) {
    switch (t.type) {
      case PopupTipEnums::kParty:
      case PopupTipEnums::kTrade:
      case PopupTipEnums::kMapleChat: {
        const int open = StackIndex(t);
        const auto ok = NoticeBtnRect(open, kOkAt);
        const auto cancel = NoticeBtnRect(open, kCancelAt);
        if (SDL_PointInRectFloat(&Window::mouse_pos_, &ok)) {
          EventButtonOk(t);
          return true;
        }
        if (SDL_PointInRectFloat(&Window::mouse_pos_, &cancel)) {
          EventButtonCancel(t);
          return true;
        }
        break;
      }
      case PopupTipEnums::kQuest: {
        break;
      }
    }
  }
  return false;
}

bool PopupTipUiSystem::Event(SDL_Event* event) {
  bool r = true;
  switch (event->type) {
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        r = !EventUI(event);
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
