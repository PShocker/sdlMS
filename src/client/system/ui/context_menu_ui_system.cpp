#include "src/client/system/ui/context_menu_ui_system.h"
#include "src/client/system/ui/trade_ui_system.h"

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/friend_game_instance.h"
#include "src/client/game_instance/text_game_instance.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/character_info_ui_system.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/client/system/ui/maple_chat_ui_system.h"
#include "src/client/system/ui/player_shop_ui_system.h"
#include "src/client/system/ui/user_list_ui_system.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/freetype/freetype.h"
#include "src/common/request/client_request.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_main.h"

#include <SDL3/SDL_render.h>

#include <cstddef>

namespace sdlms {

SDL_FPoint ContextMenuUiSystem::LoadWh() {
  // 8 行：Info/Save/Whisper/Party/Trade/Friend/聊天邀请/摆摊。
  return {100, 138};
}

bool ContextMenuUiSystem::CursorIn() {
  bool r = false;
  auto& mouse = Window::mouse_pos_;
  auto [w, h] = LoadWh();
  SDL_FRect pos_rect{pos_.x + 3, pos_.y, w - 3, h};
  r = SDL_PointInRectFloat(&mouse, &pos_rect);
  return r;
}

void ContextMenuUiSystem::RenderBackgrnd() {
  auto [w, h] = LoadWh();
  static auto t2 = WzResource::LoadTexture(
      WzResource::ui_->find(u"ContextMenu.img/ContextMenu/t2"));
  SDL_FRect pos_rect{
      pos_.x,
      pos_.y,
      static_cast<float>(t2->w),
      static_cast<float>(t2->h),
  };
  SDL_RenderTexture(Window::renderer_, t2, nullptr, &pos_rect);
  static auto c = WzResource::LoadTexture(
      WzResource::ui_->find(u"ContextMenu.img/ContextMenu/c"));
  static auto s = WzResource::LoadTexture(
      WzResource::ui_->find(u"ContextMenu.img/ContextMenu/s"));
  pos_rect = {
      pos_.x + 3,
      pos_.y + t2->h,
      static_cast<float>(c->w),
      static_cast<float>(h - t2->h - s->h),
  };
  SDL_RenderTextureTiled(Window::renderer_, c, nullptr, 1, &pos_rect);

  pos_rect = {
      pos_.x + 3,
      pos_.y + h - s->h,
      static_cast<float>(s->w),
      static_cast<float>(s->h),
  };
  SDL_RenderTexture(Window::renderer_, s, nullptr, &pos_rect);
}


UIComponents& ContextMenuUiSystem::GetComponent() {
  const static std::array<Button::Callback, 8> kCallbacks = {
      EventButtonInfo,     EventButtonSave,   EventButtonWhisper,
      EventButtonParty,     EventButtonTrade,  EventButtonFriend,
      EventButtonMapleChat, EventButtonChat,
  };

  components_.clear();
  const static std::array buttons_nodes = {
      WzResource::ui_->find(u"ContextMenu.img/ContextMenu/BtInfo"),
      WzResource::ui_->find(u"ContextMenu.img/ContextMenu/BtSave"),
      WzResource::ui_->find(u"ContextMenu.img/ContextMenu/BtWhisper"),
      WzResource::ui_->find(u"ContextMenu.img/ContextMenu/BtParty"),
      WzResource::ui_->find(u"ContextMenu.img/ContextMenu/BtTrade"),
      WzResource::ui_->find(u"ContextMenu.img/ContextMenu/BtFriend"),
      WzResource::ui_->find(u"ContextMenu.img/ContextMenu/BtMapleChat"),
      // 摆摊行无专用贴图（BtMapleChat 已归位聊天邀请），自绘文字。
      static_cast<wz::Node*>(nullptr),
  };
  std::array buttons_rect = {
      SDL_FRect{pos_.x + 9, pos_.y + 6, 85, 14},
      SDL_FRect{pos_.x + 9, pos_.y + 22, 85, 14},
      SDL_FRect{pos_.x + 9, pos_.y + 38, 85, 14},
      SDL_FRect{pos_.x + 9, pos_.y + 54, 85, 14},
      SDL_FRect{pos_.x + 9, pos_.y + 70, 85, 14},
      SDL_FRect{pos_.x + 9, pos_.y + 86, 85, 14},
      SDL_FRect{pos_.x + 9, pos_.y + 102, 85, 14},
      SDL_FRect{pos_.x + 9, pos_.y + 118, 85, 14},
  };
  std::vector<bool> disable = {
      false, false, false, false, false, false, false, false,
  };
  for (size_t i = 0; i < buttons_nodes.size(); ++i) {
    SDL_FRect rect = buttons_rect[i];
    rect.x = (int)rect.x;
    rect.y = (int)rect.y;
    Button button{.node = buttons_nodes[i],
                  .rect = rect,
                  .enable = !disable[i],
                  .focused = true};
    components_.push_back(button);
    if (i < kCallbacks.size()) {
      std::get<Button>(components_.back()).callback = kCallbacks[i];
    }
  }
  return components_;
}


bool ContextMenuUiSystem::Render() {
  RenderBackgrnd();
  RenderUI();
  // 摆摊行（无贴图）：自绘 SHOP 文字，悬停高亮。
  {
    auto& comps = GetComponent();
    if (!comps.empty()) {
      auto* shop = std::get_if<Button>(&comps.back());
      if (shop != nullptr && shop->Hover()) {
        SDL_SetRenderDrawBlendMode(Window::renderer_, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(Window::renderer_, 70, 110, 180, 160);
        SDL_RenderFillRect(Window::renderer_, &shop->rect);
      }
      Freetype::LoadSize(10);
      Freetype::LoadAligned(true);
      Freetype::LoadColor(40, 40, 40, 255);
      Freetype::DrawLine(u"SHOP", pos_.x + 42, pos_.y + 121);
    }
  }
  return true;
}

void ContextMenuUiSystem::EventButtonInfo() {
  if (client_id_ == ServerMain::local_addr_) {
    // self
    CharacterInfoUiSystem::character_ = CharacterGameInstance::self_;
    CharacterInfoUiSystem::Close();
    CharacterInfoUiSystem::Open();
  } else if (CharacterGameInstance::others_.contains(client_id_)) {
    CharacterInfoUiSystem::character_ =
        CharacterGameInstance::others_[client_id_].g_character;
    CharacterInfoUiSystem::Close();
    CharacterInfoUiSystem::Open();
  } else {
    fbs::ClientCharacterInfoT ct;
    ct.payload = client_id_;
    ClientRequest::SendToHost(ct);
  }
}

void ContextMenuUiSystem::EventButtonSave() {
  auto name = client_name_;
  auto utf8_str = TextGameInstance::LoadU8str(name);
  SDL_SetClipboardText(utf8_str.c_str());
}

void ContextMenuUiSystem::EventButtonWhisper() {}

void ContextMenuUiSystem::EventButtonParty() {
  // 095：右键玩家 Party = 邀请入队（SendJoinPartyMsg，CP 145 step4）。
  if (client_id_ == ServerMain::local_addr_ || client_id_ == 0) {
    return;
  }
  fbs::ClientCharacterPartyT cp;
  cp.step = 0;
  cp.to_id = client_id_;
  ClientRequest::SendToHost(cp);
}

void ContextMenuUiSystem::EventButtonTrade() {
  fbs::ClientCharacterTradeT ct;
  ct.to_id = client_id_;
  ClientRequest::SendToHost(ct);
  // 095：发起方立刻弹出交易栏，等待对方接受
  auto it = CharacterGameInstance::others_.find(client_id_);
  if (it == CharacterGameInstance::others_.end()) {
    return;
  }
  TradeUiSystem::other_ = it->second.g_character;
  TradeUiSystem::other_id_ = client_id_;
  TradeUiSystem::Open();
  // Open() 会复位状态，所以等待标记必须在 Open() 之后再设。
  // 发起方无限等待：只有自己关掉交易栏或对方接受才结束。
  TradeUiSystem::waiting_ = true;
}

void ContextMenuUiSystem::EventButtonFriend() {
  // 好友标识使用人物唯一 id（高32位创建时间戳 + 低32位随机数）。
  uint64_t target_id = 0;
  std::u16string target_name;
  if (client_id_ == ServerMain::local_addr_) {
    target_id = CharacterGameInstance::self_.id;
    target_name = CharacterGameInstance::self_.name;
  } else if (CharacterGameInstance::others_.contains(client_id_)) {
    const auto& g = CharacterGameInstance::others_[client_id_].g_character;
    target_id = g.id;
    target_name = g.name;
  }
  if (target_id == 0 || target_id == CharacterGameInstance::self_.id) {
    return;
  }
  if (FriendGameInstance::Add(target_id, target_name)) {
    AudioGameInstance::PlayNow(u"UI.img/ScrollUp");
    // 加好后直接打开好友列表方便查看。
    UserListUiSystem::Open();
  }
}

void ContextMenuUiSystem::EventButtonMapleChat() {
  // 095：右键玩家 MapleChat = 邀请进入自己的聊天室（TryNew(0)+SendInviteMsg）。
  if (client_id_ == ServerMain::local_addr_ || client_id_ == 0) {
    return;
  }
  MapleChatUiSystem::InviteClient(client_id_);
}

void ContextMenuUiSystem::EventButtonChat() {
  // 摆摊入口（095：摆摊是 MiniRoom 的一种）：
  // 对自己 = 打开摆摊设置窗；对别人 = 请求进店浏览。
  PlayerShopUiSystem::OpenBrowse(client_id_);
}

bool ContextMenuUiSystem::EventUI(SDL_Event* event) {
  return DispatchButtonClick(GetComponent(), true);
}


void ContextMenuUiSystem::EventClose() {
  Close();
};

bool ContextMenuUiSystem::Event(SDL_Event* event) {
  bool r = true;
  switch (event->type) {
    case SDL_EVENT_KEY_DOWN: {
      auto scan_code = event->key.scancode;
      switch (scan_code) {
        case SDL_SCANCODE_ESCAPE: {
          AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
          EventClose();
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
      if (event->button.button == SDL_BUTTON_LEFT) {
        if (CursorGameInstance::cursor_ui_ == Render) {
          r = false;
        }
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        if (CursorGameInstance::cursor_ui_ == Render) {
          EventUI(event);
        }
      }
      EventClose();
      r = false;
      break;
    }
    default: {
      break;
    }
  }

  return r;
}
void ContextMenuUiSystem::Open() {
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
  }
}

void ContextMenuUiSystem::Close() {
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
}

}  // namespace sdlms
