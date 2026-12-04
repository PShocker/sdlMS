#include "src/client/system/ui/popup_tip_ui_system.h"


#include "src/client/game_instance/camera_game_instance.h"

#include "src/client/game_instance/audio_game_instance.h"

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


#include <string>


namespace sdlms {

namespace {

// FadeYesNo 确认框（173x44）位于状态栏上方居中，坐标沿用 095 CUIFadeYesNo。
// 交易邀请与五子棋请求（悔棋/求和）共用。
SDL_FPoint FadeYesBoxPos() {
  auto& camera = CameraGameInstance::camera_;
  // 095 CUIFadeYesNo::CreatePartyInvite：
  //   v21.x = 389; v21.y = -113; Origin_LB
  // 即左边缘 x=389、底边距屏幕底部 113px。
  return {389.0f, static_cast<float>(camera.h - 113 - 44)};
}

// 组队邀请（参考图）：气泡 236 宽，右边缘在屏幕宽度 73.5% 处，
// 底边距屏幕底部 113px（095 CreatePartyInvite: y = -113, Origin_LB）。
constexpr float kPartyPopH = 44.0f;

SDL_FPoint PartyPopPos(int slot = 0) {
  auto& camera = CameraGameInstance::camera_;
  // 参考图：气泡不拉伸（原始 173x44），底部尾巴尖贴在状态栏灰色邮箱图标上。
  // 状态栏布局（见 StatusbarUiSystem）：808 宽居中，Mailbox 相对 (578,11,22,19)。
  // backgrnd0 的尾巴尖在素材坐标 (160, 43)。
  const float base_x = (camera.w - 808) / 2.0f;
  const float base_y = camera.h - 73.0f;
  const float mailbox_cx = base_x + 578.0f + 11.0f;
  const float mailbox_top = base_y + 11.0f;
  // 多个邀请同时存在时往上叠，避免互相覆盖
  return {mailbox_cx - 160.0f,
          mailbox_top - kPartyPopH - static_cast<float>(slot) * (kPartyPopH + 2.0f)};
}

SDL_FRect PartyOkRect(int slot = 0) {
  auto p = PartyPopPos(slot);
  return {p.x + 154, p.y + 4, 12, 12};
}

SDL_FRect PartyCancelRect(int slot = 0) {
  auto p = PartyPopPos(slot);
  return {p.x + 154, p.y + 18, 12, 12};
}

SDL_FRect FadeYesOkRect(SDL_FPoint p) {
  return {p.x + 136, p.y + 7, 12, 12};
}

SDL_FRect FadeYesCancelRect(SDL_FPoint p) {
  return {p.x + 136, p.y + 20, 12, 12};
}

}  // namespace


void PopupTipUiSystem::RenderBackgrnd(GamePopupTip& t) {

  SDL_Texture* te = nullptr;

  SDL_Texture* i = nullptr;

  SDL_FPoint icon_pos{0, 0};

  switch (t.type) {
    // 组队邀请（095 CUIFadeYesNo CreatePartyInvite）：蓝色底 + 橙色加号图标
    case PopupTipEnums::kParty: {
      auto p = PartyPopPos(t.slot);
      static auto party_bg = WzResource::LoadTexture(
          WzResource::ui_->find(u"FadeYesNo.img/FadeYesNo/backgrnd0"));
      static auto party_icon = WzResource::LoadTexture(
          WzResource::ui_->find(u"FadeYesNo.img/FadeYesNo/icon1"));
      if (party_bg != nullptr) {
        // 不拉伸，按素材原始 173x44 绘制
        SDL_SetTextureAlphaMod(party_bg, static_cast<uint8_t>(t.alpha));
        SDL_FRect r{p.x, p.y, static_cast<float>(party_bg->w),
                    static_cast<float>(party_bg->h)};
        SDL_RenderTexture(Window::renderer_, party_bg, nullptr, &r);
      }
      if (party_icon != nullptr) {
        const float icon_y =
            p.y + (kPartyPopH - static_cast<float>(party_icon->h)) / 2.0f;
        SDL_FRect r{p.x + 8.0f, icon_y, static_cast<float>(party_icon->w),
                    static_cast<float>(party_icon->h)};
        SDL_SetTextureAlphaMod(party_icon, static_cast<uint8_t>(t.alpha));
        SDL_RenderTexture(Window::renderer_, party_icon, nullptr, &r);
      }
      return;
    }

    // 好友请求：和组队邀请同一套气泡位置，图标换成 icon5
    case PopupTipEnums::kFriendRequest: {
      auto p = PartyPopPos(t.slot);
      static auto friend_bg = WzResource::LoadTexture(
          WzResource::ui_->find(u"FadeYesNo.img/FadeYesNo/backgrnd0"));
      static auto friend_icon = WzResource::LoadTexture(
          WzResource::ui_->find(u"FadeYesNo.img/FadeYesNo/icon1"));
      if (friend_bg != nullptr) {
        SDL_SetTextureAlphaMod(friend_bg, static_cast<uint8_t>(t.alpha));
        SDL_FRect r{p.x, p.y, static_cast<float>(friend_bg->w),
                    static_cast<float>(friend_bg->h)};
        SDL_RenderTexture(Window::renderer_, friend_bg, nullptr, &r);
      }
      if (friend_icon != nullptr) {
        const float icon_y =
            p.y + (kPartyPopH - static_cast<float>(friend_icon->h)) / 2.0f;
        SDL_FRect r{p.x + 8.0f, icon_y, static_cast<float>(friend_icon->w),
                    static_cast<float>(friend_icon->h)};
        SDL_SetTextureAlphaMod(friend_icon, static_cast<uint8_t>(t.alpha));
        SDL_RenderTexture(Window::renderer_, friend_icon, nullptr, &r);
      }
      return;
    }

    // 交易邀请：和组队邀请同一套蓝色气泡（backgrnd0 + icon2 红色指针图标）
    case PopupTipEnums::kTrade: {
      auto p = PartyPopPos(t.slot);
      static auto trade_bg = WzResource::LoadTexture(
          WzResource::ui_->find(u"FadeYesNo.img/FadeYesNo/backgrnd0"));
      static auto trade_icon = WzResource::LoadTexture(
          WzResource::ui_->find(u"FadeYesNo.img/FadeYesNo/icon2"));
      if (trade_bg != nullptr) {
        SDL_SetTextureAlphaMod(trade_bg, static_cast<uint8_t>(t.alpha));
        SDL_FRect r{p.x, p.y, static_cast<float>(trade_bg->w),
                    static_cast<float>(trade_bg->h)};
        SDL_RenderTexture(Window::renderer_, trade_bg, nullptr, &r);
      }
      if (trade_icon != nullptr) {
        const float icon_y =
            p.y + (kPartyPopH - static_cast<float>(trade_icon->h)) / 2.0f;
        SDL_SetTextureAlphaMod(trade_icon, static_cast<uint8_t>(t.alpha));
        SDL_FRect r{p.x + 8.0f, icon_y, static_cast<float>(trade_icon->w),
                    static_cast<float>(trade_icon->h)};
        SDL_RenderTexture(Window::renderer_, trade_icon, nullptr, &r);
      }
      return;
    }

    case PopupTipEnums::kMinigame:
    case PopupTipEnums::kMapleChat:
    case PopupTipEnums::kFriendAdd: {
      auto p = FadeYesBoxPos();
      static auto bg = WzResource::LoadTexture(
          WzResource::ui_->find(u"FadeYesNo.img/FadeYesNo/backgrnd3"));
      SDL_FRect r{p.x, p.y, static_cast<float>(bg->w),
                  static_cast<float>(bg->h)};
      SDL_SetTextureAlphaMod(bg, static_cast<uint8_t>(t.alpha));
      SDL_RenderTexture(Window::renderer_, bg, nullptr, &r);
      return;
    }

    case PopupTipEnums::kQuest: {
      static auto texture = WzResource::LoadTexture(

          WzResource::ui_->find(u"FadeYesNo.img/FadeYesNo/backgrnd3"));

      static auto icon = WzResource::LoadTexture(

          WzResource::ui_->find(u"FadeYesNo.img/FadeYesNo/icon6"));

      te = texture;

      i = icon;

      icon_pos = {-10, -12};

      break;
    }

    // 好友上线：纯通知，复用任务提示的底板与图标（无按钮）。
    case PopupTipEnums::kFriendOnline: {
      static auto texture = WzResource::LoadTexture(
          WzResource::ui_->find(u"FadeYesNo.img/FadeYesNo/backgrnd3"));

      static auto icon = WzResource::LoadTexture(
          WzResource::ui_->find(u"FadeYesNo.img/FadeYesNo/icon6"));

      te = texture;

      i = icon;

      icon_pos = {-10, -12};

      break;
    }
  }

  auto screen_w = CameraGameInstance::camera_.w;

  auto screen_h = CameraGameInstance::camera_.h;

  auto x = pos_.x + (screen_w - 808) / 2;

  auto y = pos_.y + (screen_h - 73);


  SDL_FRect pos_rect{

      x,

      y,

      static_cast<float>(te->w),

      static_cast<float>(te->h),

  };

  SDL_SetTextureAlphaMod(te, t.alpha);

  SDL_RenderTexture(Window::renderer_, te, nullptr, &pos_rect);


  if (i != nullptr) {
    pos_rect.x -= icon_pos.x;

    pos_rect.y -= icon_pos.y;

    pos_rect.w = i->w;

    pos_rect.h = i->h;

    SDL_SetTextureAlphaMod(i, t.alpha);

    SDL_RenderTexture(Window::renderer_, i, nullptr, &pos_rect);
  }
}


void PopupTipUiSystem::RenderText(GamePopupTip& t) {
  auto screen_w = CameraGameInstance::camera_.w;

  auto screen_h = CameraGameInstance::camera_.h;

  auto x = pos_.x + (screen_w - 808) / 2;

  auto y = pos_.y + (screen_h - 73);


  switch (t.type) {
    case PopupTipEnums::kQuest: {
      auto quest_id = std::any_cast<std::u16string>(t.data);

      auto node = QuestGameInstance::LoadQuestNode(quest_id);

      node = node->find(u"QuestInfo/name");

      auto name = static_cast<wz::Property<std::u16string>*>(node)->get();

      if (name.size() > 17) {
        name = name.substr(0, 17) + u"...";
      }

      Freetype::LoadSize(12);

      Freetype::LoadColor(255, 255, 255, t.alpha);

      Freetype::LoadAligned(true);

      Freetype::DrawLine(name, x + 28, y + 3);


      name = WzResource::LoadMSString(u"questComplete", u"Quest Complete!");

      Freetype::DrawLine(name, x + 28, y + 16);

      break;
    }

    case PopupTipEnums::kTrade: {
      auto p = PartyPopPos(t.slot);
      auto* player = std::any_cast<fbs::PlayerT>(&t.data);
      if (player != nullptr && player->character != nullptr) {
        std::u16string name{player->character->name.begin(),
                            player->character->name.end()};
        Freetype::LoadSize(12);
        Freetype::LoadColor(255, 255, 255, t.alpha);
        Freetype::LoadAligned(true);
        Freetype::DrawLine(WzResource::LoadMSString(u"popupTradeRequestFrom"),
                           p.x + 28.0f, p.y + 1.0f);
        Freetype::DrawLine(name + u".", p.x + 28.0f, p.y + 15.0f);
      }
      break;
    }

    // 好友上线：095 "XXX has logged in."
    case PopupTipEnums::kFriendOnline: {
      auto* name = std::any_cast<std::u16string>(&t.data);
      if (name != nullptr) {
        Freetype::LoadSize(12);
        Freetype::LoadColor(255, 255, 255, t.alpha);
        Freetype::LoadAligned(true);
        auto text = *name + WzResource::LoadMSString(u"friendOnlineSuffix");
        Freetype::DrawLine(text, x + 28, y + 9);
      }
      break;
    }

    // 五子棋请求（095 OnRetreatRequest / OnTieRequest）。
    case PopupTipEnums::kMinigame: {
      auto p = FadeYesBoxPos();
      auto* req = std::any_cast<GameOmokRequestTip>(&t.data);
      if (req != nullptr && req->player.character != nullptr) {
        std::u16string name{req->player.character->name.begin(),
                            req->player.character->name.end()};
        // 弹框只有 173x44，右侧 136..148 是 O/X 按钮：名字和请求分两行画，
        // 否则长名字会压到按钮上。
        Freetype::LoadSize(11);
        Freetype::LoadColor(255, 255, 255, t.alpha);
        Freetype::LoadAligned(true);
        Freetype::DrawLine(name, p.x + 14, p.y + 7);
        const auto request_text = WzResource::LoadMSString(
            req->kind == 6 ? u"popupMinigameUndo" : u"popupMinigameDraw");
        Freetype::DrawLine(request_text, p.x + 14, p.y + 21);
      }
      break;
    }
    // 组队邀请（095 CUIFadeYesNo CreatePartyInvite）：文字在加号图标右侧
    case PopupTipEnums::kParty: {
      auto p = PartyPopPos(t.slot);
      auto* player = std::any_cast<fbs::PlayerT>(&t.data);
      if (player != nullptr && player->character != nullptr) {
        std::u16string name{player->character->name.begin(),
                            player->character->name.end()};
        Freetype::LoadSize(12);
        Freetype::LoadColor(255, 255, 255, t.alpha);
        Freetype::LoadAligned(true);
        Freetype::DrawLine(WzResource::LoadMSString(u"popupPartyInviteFrom"),
                           p.x + 28.0f, p.y + 1.0f);
        Freetype::DrawLine(name + u".", p.x + 28.0f, p.y + 15.0f);
      }
      break;
    }
    // 好友请求：和组队邀请同一个气泡位置，文字用请求方名字
    case PopupTipEnums::kFriendRequest: {
      auto p = PartyPopPos(t.slot);
      auto* player = std::any_cast<fbs::PlayerT>(&t.data);
      if (player != nullptr && player->character != nullptr) {
        std::u16string name{player->character->name.begin(),
                            player->character->name.end()};
        Freetype::LoadSize(12);
        Freetype::LoadColor(255, 255, 255, t.alpha);
        Freetype::LoadAligned(true);
        Freetype::DrawLine(WzResource::LoadMSString(u"popupFriendRequestFrom"),
                           p.x + 28.0f, p.y + 1.0f);
        Freetype::DrawLine(name + u".", p.x + 28.0f, p.y + 15.0f);
      }
      break;
    }
    // MapleChat 聊天邀请（095 String[797]：'%s'玩家邀请你聊天。是否同意？）。
    case PopupTipEnums::kMapleChat:
    case PopupTipEnums::kFriendAdd: {
      auto p = FadeYesBoxPos();
      auto* inv = std::any_cast<GameMapleChatInviteTip>(&t.data);
      if (inv != nullptr && inv->player.character != nullptr) {
        std::u16string name{inv->player.character->name.begin(),
                            inv->player.character->name.end()};
        Freetype::LoadSize(11);
        Freetype::LoadColor(255, 255, 255, t.alpha);
        Freetype::LoadAligned(true);
        Freetype::DrawLine(
            name + WzResource::LoadMSString(u"popupChatInviteSuffix"), p.x + 14,
            p.y + 16);
      }
      break;
    }
  }
}


void PopupTipUiSystem::RenderButton(GamePopupTip& t) {
  // 构建按钮列表

  std::vector<wz::Node*> nodes = {};

  std::vector<SDL_FRect> rects = {};

  switch (t.type) {
    // 组队邀请：按钮跟着加宽后的气泡走（贴在气泡右侧）
    case PopupTipEnums::kParty:
    case PopupTipEnums::kFriendRequest: {
      auto draw_party_btn = [&](const char16_t* base, SDL_FRect r) {
        bool hover = SDL_PointInRectFloat(&Window::mouse_pos_, &r);
        std::u16string path =
            std::u16string(base) + (hover ? u"/mouseOver/0" : u"/normal/0");
        auto* node = WzResource::ui_->find(path);
        if (node == nullptr) {
          return;
        }
        auto* tex = WzResource::LoadTexture(node);
        SDL_SetTextureAlphaMod(tex, static_cast<uint8_t>(t.alpha));
        SDL_FRect rr{r.x, r.y, static_cast<float>(tex->w),
                     static_cast<float>(tex->h)};
        SDL_RenderTexture(Window::renderer_, tex, nullptr, &rr);
      };
      draw_party_btn(u"FadeYesNo.img/FadeYesNo/BtOK", PartyOkRect(t.slot));
      draw_party_btn(u"FadeYesNo.img/FadeYesNo/BtCancel",
                     PartyCancelRect(t.slot));
      return;
    }

    // 交易邀请按钮：和组队邀请一样的位置（PartyOkRect / PartyCancelRect）
    case PopupTipEnums::kTrade: {
      auto draw_btn = [&](const char16_t* base, SDL_FRect r) {
        bool hover = SDL_PointInRectFloat(&Window::mouse_pos_, &r);
        std::u16string path =
            std::u16string(base) + (hover ? u"/mouseOver/0" : u"/normal/0");
        auto* node = WzResource::ui_->find(path);
        if (node == nullptr) {
          return;
        }
        auto* tex = WzResource::LoadTexture(node);
        SDL_SetTextureAlphaMod(tex, static_cast<uint8_t>(t.alpha));
        SDL_FRect rr{r.x, r.y, static_cast<float>(tex->w),
                     static_cast<float>(tex->h)};
        SDL_RenderTexture(Window::renderer_, tex, nullptr, &rr);
      };
      draw_btn(u"FadeYesNo.img/FadeYesNo/BtOK", PartyOkRect(t.slot));
      draw_btn(u"FadeYesNo.img/FadeYesNo/BtCancel", PartyCancelRect(t.slot));
      return;
    }

    case PopupTipEnums::kMinigame:
    case PopupTipEnums::kMapleChat:
    case PopupTipEnums::kFriendAdd: {
      auto p = FadeYesBoxPos();
      auto draw_btn = [&](const char16_t* base, SDL_FRect r) {
        bool hover = SDL_PointInRectFloat(&Window::mouse_pos_, &r);
        std::u16string path =
            std::u16string(base) + (hover ? u"/mouseOver/0" : u"/normal/0");
        auto* node = WzResource::ui_->find(path);
        if (node == nullptr) {
          return;
        }
        auto* tex = WzResource::LoadTexture(node);
        SDL_SetTextureAlphaMod(tex, static_cast<uint8_t>(t.alpha));
        SDL_FRect rr{r.x, r.y, static_cast<float>(tex->w),
                     static_cast<float>(tex->h)};
        SDL_RenderTexture(Window::renderer_, tex, nullptr, &rr);
      };
      draw_btn(u"FadeYesNo.img/FadeYesNo/BtOK", FadeYesOkRect(p));
      draw_btn(u"FadeYesNo.img/FadeYesNo/BtCancel", FadeYesCancelRect(p));
      return;
    }

    case PopupTipEnums::kQuest: {
      break;
    }

    // 好友上线：纯通知，不画按钮。
    case PopupTipEnums::kFriendOnline: {
      break;
    }
  }

  // 渲染所有按�?
  bool mouse_down = Window::mouse_state_ & SDL_BUTTON_LMASK;

  bool cursor_on_ui = CursorGameInstance::cursor_ui_ == Render;

  bool modal_blocked = CursorGameInstance::modal_overlay_;


  for (size_t i = 0; i < nodes.size(); ++i) {
    SDL_FRect rect = {

        rects[i].x + (int)pos_.x,

        rects[i].y + (int)pos_.y,

        rects[i].w,

        rects[i].h,

    };


    std::u16string state = u"normal";

    if (cursor_on_ui && !modal_blocked &&

        SDL_PointInRectFloat(&Window::mouse_pos_, &rect)) {
      state = mouse_down ? u"pressed" : u"mouseOver";
    }

    auto texture = WzResource::LoadTexture(nodes[i]->find((state + u"/0")));

    SDL_RenderTexture(Window::renderer_, texture, nullptr, &rect);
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
    const float dir = (t.destroy < now) ? -1.0f : 1.0f;

    t.alpha = std::clamp(t.alpha + dir * dt, 0.0f, 255.0f);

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
    fbs::ClientCharacterPartyT cp;
    cp.step = accept ? 1 : 2;
    cp.to_id = player->client_id;
    ClientRequest::SendToHost(cp);
  }
  std::erase_if(PopupTipGameInstance::data_,
                [&t](const auto& tip) { return &t == &tip; });
}


void PopupTipUiSystem::EventButtonTrade(GamePopupTip& t) {
  auto* player = std::any_cast<fbs::PlayerT>(&t.data);
  if (player != nullptr && player->client_id != 0) {
    fbs::ClientCharacterTradeT ct;
    ct.to_id = player->client_id;
    ct.step = 1;  // 接受交易
    ClientRequest::SendToHost(ct);
  }
  std::erase_if(PopupTipGameInstance::data_,
                [&t](const auto& tip) { return &t == &tip; });
}


// 五子棋请求答复：OK 同意（095 OnRetreatResult / OnTieResult）。
void PopupTipUiSystem::EventButtonOmok(GamePopupTip& t, uint8_t accept) {
  auto* req = std::any_cast<GameOmokRequestTip>(&t.data);
  if (req != nullptr && req->player.client_id != 0) {
    fbs::ClientCharacterMinigameT m;
    m.step = static_cast<uint8_t>(req->kind + 1);  // 7=悔棋答复 / 9=求和答复
    m.x = accept;
    ClientRequest::SendToHost(m);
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
      fbs::ClientCharacterMessengerT m;
      m.step = 5;
      m.to_id = inv->player.client_id;
      ClientRequest::SendToHost(m);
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

    case PopupTipEnums::kMinigame: {
      EventButtonOmok(t, 1);

      break;
    }

    case PopupTipEnums::kParty: {
      EventButtonParty(t, 1);

      break;
    }

    case PopupTipEnums::kFriendRequest: {
      // 同意好友请求：把请求方的网络 client_id 发回服务端
      auto* rp = std::any_cast<fbs::PlayerT>(&t.data);
      if (rp != nullptr && rp->client_id != 0) {
        fbs::ClientFriendT cf;
        cf.step = 1;
        cf.to_id = rp->client_id;
        ClientRequest::SendToHost(cf);
        AudioGameInstance::PlayNow(u"UI.img/ScrollUp");
      }
      // 处理完立刻移除气泡，否则会一直挂在屏幕上重复点击
      std::erase_if(PopupTipGameInstance::data_,
                    [&t](const auto& tip) { return &t == &tip; });
      break;
    }

    case PopupTipEnums::kMapleChat:
    case PopupTipEnums::kFriendAdd: {
      EventButtonMapleChat(t, 1);

      break;
    }

    case PopupTipEnums::kQuest: {
      break;
    }

    // 好友上线：没有按钮，不做处理。
    case PopupTipEnums::kFriendOnline: {
      break;
    }
  }
}


void PopupTipUiSystem::EventButtonCancel(GamePopupTip& t) {
  // 交易邀请被拒绝：告诉发起方关窗
  if (t.type == PopupTipEnums::kTrade) {
    auto* player = std::any_cast<fbs::PlayerT>(&t.data);
    if (player != nullptr && player->client_id != 0) {
      fbs::ClientCharacterTradeT ct;
      ct.to_id = player->client_id;
      ct.step = 9;
      ClientRequest::SendToHost(ct);
    }
  }
  auto& data = PopupTipGameInstance::data_;

  // 注意要按引用捕获：按值捕获会拿到副本，地址永远不等于容器里的元素，
  // 结果就是点了 X 也删不掉提示（交易邀请拒绝无效就是这个原因）。
  std::erase_if(data, [&t](const auto& tip) { return &t == &tip; });
}


bool PopupTipUiSystem::EventUI(SDL_Event* event) {
  auto screen_w = CameraGameInstance::camera_.w;

  auto screen_h = CameraGameInstance::camera_.h;

  auto base_x = (screen_w - 808) / 2;

  auto base_y = (screen_h - 73);


  std::vector<SDL_FRect> buttons_rect;

  std::vector<void (*)(GamePopupTip&)> fns = {

      EventButtonOk,

      EventButtonCancel,

  };


  for (int i = 0; i < PopupTipGameInstance::data_.size(); i++) {
    auto& t = PopupTipGameInstance::data_[i];

    switch (t.type) {
      case PopupTipEnums::kTrade: {
        SDL_FRect ok = PartyOkRect(t.slot);
        SDL_FRect cancel = PartyCancelRect(t.slot);
        if (SDL_PointInRectFloat(&Window::mouse_pos_, &ok)) {
          EventButtonTrade(t);  // 接受
          return true;
        }
        if (SDL_PointInRectFloat(&Window::mouse_pos_, &cancel)) {
          EventButtonCancel(t);  // 拒绝
          return true;
        }
        break;
      }
      case PopupTipEnums::kMinigame: {
        auto p = FadeYesBoxPos();
        SDL_FRect ok = FadeYesOkRect(p);
        SDL_FRect cancel = FadeYesCancelRect(p);
        if (SDL_PointInRectFloat(&Window::mouse_pos_, &ok)) {
          EventButtonOmok(t, 1);  // 同意
          return true;
        }
        if (SDL_PointInRectFloat(&Window::mouse_pos_, &cancel)) {
          EventButtonOmok(t, 0);  // 拒绝
          return true;
        }
        break;
      }
      case PopupTipEnums::kParty:
      case PopupTipEnums::kFriendRequest: {
        SDL_FRect ok = PartyOkRect(t.slot);
        std::fprintf(stderr,
                     "[pop] type=%d slot=%d mouse=(%.0f,%.0f) ok=(%.0f,%.0f,%.0f,%.0f)\n",
                     (int)t.type, t.slot, Window::mouse_pos_.x,
                     Window::mouse_pos_.y, ok.x, ok.y, ok.w, ok.h);
        SDL_FRect cancel = PartyCancelRect(t.slot);
        if (SDL_PointInRectFloat(&Window::mouse_pos_, &ok)) {
          EventButtonOk(t);  // 接受
          return true;
        }
        if (SDL_PointInRectFloat(&Window::mouse_pos_, &cancel)) {
          EventButtonCancel(t);  // 拒绝
          return true;
        }
        break;
      }
      case PopupTipEnums::kMapleChat:
    case PopupTipEnums::kFriendAdd: {
        auto p = FadeYesBoxPos();
        SDL_FRect ok = FadeYesOkRect(p);
        SDL_FRect cancel = FadeYesCancelRect(p);
        if (SDL_PointInRectFloat(&Window::mouse_pos_, &ok)) {
          EventButtonMapleChat(t, 1);  // 进房
          return true;
        }
        if (SDL_PointInRectFloat(&Window::mouse_pos_, &cancel)) {
          EventButtonMapleChat(t, 0);  // 拒绝
          return true;
        }
        break;
      }

case PopupTipEnums::kQuest: {
      break;
    }

    // 好友上线：纯通知，不画按钮。
    case PopupTipEnums::kFriendOnline: {
      break;
    }
  }

    for (size_t i = 0; i < buttons_rect.size(); ++i) {
      auto pos_rect = buttons_rect[i];

      pos_rect.x += base_x;

      pos_rect.y += base_y;

      if (SDL_PointInRectFloat(&Window::mouse_pos_, &pos_rect)) {
        fns[i](t);

        return true;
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
