#include "src/client/system/ui/trade_ui_system.h"

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/render/character_render_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/freetype/freetype.h"
#include "src/common/request/client_request.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>

#include <algorithm>
#include <cmath>
#include <array>
#include <cstdint>
#include <format>
#include <ranges>
#include <string>
#include <vector>

namespace sdlms {

namespace {

// 布局全部取自 UI/Trade.img/TradingRoom 的 vector:* 节点（095 原始坐标）。
constexpr float kCellW = 39.0f;
constexpr float kCellH = 37.0f;
constexpr int kGridCols = 3;
constexpr int kGridRows = 3;

constexpr float kOtherGridX = 7.0f;
constexpr float kOtherGridY = 130.0f;
constexpr float kMyGridX = 170.0f;
constexpr float kMyGridY = 130.0f;

constexpr float kOtherAvatarX = 67.0f;
constexpr float kOtherAvatarY = 101.0f;
constexpr float kMyAvatarX = 229.0f;
constexpr float kMyAvatarY = 101.0f;

constexpr float kOtherNameX = 19.0f;
constexpr float kOtherNameY = 106.0f;
constexpr float kMyNameX = 184.0f;
constexpr float kMyNameY = 106.0f;
constexpr float kNameW = 89.0f;
constexpr float kNameH = 19.0f;

constexpr float kOtherMesoX = 8.0f;
constexpr float kOtherMesoY = 244.0f;
constexpr float kMyMesoX = 187.0f;
constexpr float kMyMesoY = 244.0f;
constexpr float kMesoW = 96.0f;
constexpr float kMesoH = 16.0f;

constexpr float kChatX = 297.0f;
constexpr float kChatY = 26.0f;
constexpr float kChatW = 240.0f;
constexpr float kChatH = 216.0f;
constexpr float kChatLineH = 16.0f;
constexpr int kChatMaxLines = 13;

constexpr float kEditX = 298.0f;
constexpr float kEditY = 250.0f;
constexpr float kEditW = 197.0f;
constexpr float kEditH = 19.0f;

constexpr float kWarnX = 20.0f;
constexpr float kWarnY = 294.0f;
constexpr float kWarnW = 252.0f;
constexpr float kWarnH = 106.0f;

std::u16string Id8(int v) {
  auto s = std::format("{:08d}", v);
  return {s.begin(), s.end()};
}

std::u16string ToU16(uint64_t v) {
  auto s = std::to_string(v);
  return {s.begin(), s.end()};
}

SDL_Texture* LoadItemIconById(const std::u16string& id) {
  auto type = ItemGameInstance::LoadItemType(id);
  if (type == u"Cash" || type == u"Consume" || type == u"Etc" ||
      type == u"Ins" || type == u"Pet") {
    auto* info = ItemGameInstance::LoadItemInfo(id, 0);
    if (info != nullptr) {
      for (const char16_t* key : {u"icon", u"iconRaw"}) {
        auto* c = info->get_child(key);
        if (c != nullptr && c->type == wz::Type::Canvas) {
          return WzResource::LoadTexture(c);
        }
      }
    }
  }
  auto* equip = EquipGameInstance::LoadEquipInfo(id);
  if (equip != nullptr) {
    auto* c = equip->get_child(u"icon");
    if (c != nullptr && c->type == wz::Type::Canvas) {
      return WzResource::LoadTexture(c);
    }
  }
  return nullptr;
}

fbs::ItemUnionUnion ToUnion(std::polymorphic<GameItem>& item) {
  fbs::ItemUnionUnion u;
  if (item->id.empty()) {
    return u;
  }
  if (item->type == ItemEnum::kEquip) {
    fbs::EquipT et;
    et.equip_id = std::stoi(std::string{item->id.begin(), item->id.end()});
    auto& eq = static_cast<GameEquipItem&>(*item);
    for (auto& sc : eq.scroll) {
      fbs::EquipScrollT est;
      est.scroll_id = std::stoi(std::string{sc.id.begin(), sc.id.end()});
      est.success = sc.success;
      et.scroll.push_back(std::make_unique<fbs::EquipScrollT>(est));
    }
    u.Set(et);
  } else {
    fbs::ItemT it;
    it.item_id = std::stoi(std::string{item->id.begin(), item->id.end()});
    it.item_num = ItemGameInstance::LoadItemNum(item);
    u.Set(it);
  }
  return u;
}

void SendOffer() {
  if (TradeUiSystem::other_id_ == 0) {
    return;
  }
  fbs::ClientCharacterTradeT ct;
  ct.to_id = TradeUiSystem::other_id_;
  ct.step = 10;
  ct.meso = TradeUiSystem::my_meso_;
  for (auto& o : TradeUiSystem::my_offers_) {
    auto& vec = PackageGameInstance::data_[o.tab];
    if (o.index < vec.size() && !vec[o.index]->id.empty()) {
      ct.payload.push_back(ToUnion(vec[o.index]));
    }
  }
  ClientRequest::SendToHost(ct);
}

// 参考图里的三条防骗提示
constexpr const char16_t* kWarningLines[] = {
    u"When trading mesos, beware of fraud.",
    u"Exchanging in-game assets or services",
    u"for cash, gift cards or physical goods",
    u"violates the EULA and may result in",
    u"a permanent ban. Resulting losses",
    u"cannot be restored.",
    u"Please be aware that a 5% fee",
    u"will be deducted from meso transactions.",
};

void DrawPlate(float x, float y, float w, float h) {
  SDL_FRect r{x, y, w, h};
  SDL_SetRenderDrawColor(Window::renderer_, 74, 106, 163, 255);
  SDL_RenderFillRect(Window::renderer_, &r);
  SDL_SetRenderDrawColor(Window::renderer_, 168, 196, 240, 255);
  SDL_RenderRect(Window::renderer_, &r);
}

}  // namespace

SDL_FPoint TradeUiSystem::LoadWh() {
  return SDL_FPoint{567, 422};
}

bool TradeUiSystem::CursorIn() {
  auto [w, h] = LoadWh();
  auto& mouse = Window::mouse_pos_;
  SDL_FRect pos_rect{pos_.x, pos_.y, w, h};
  return SDL_PointInRectFloat(&mouse, &pos_rect);
}

void TradeUiSystem::Close() {
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  other_id_ = 0;
}

void TradeUiSystem::Open() {
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    auto wh = LoadWh();
    auto& camera = CameraGameInstance::camera_;
    pos_.x = (camera.w - wh.x) / 2;
    pos_.y = (camera.h - wh.y) / 2;

    CharacterLogicSystem::RunStandAction(other_);
    CharacterLogicSystem::RunFaceAction(other_, u"default");
    other_.flip = 0;

    self_preview_ = CharacterGameInstance::self_;
    CharacterLogicSystem::RunStandAction(self_preview_);
    CharacterLogicSystem::RunFaceAction(self_preview_, u"default");
    self_preview_.flip = 0;

    my_offers_.clear();
    other_payload_.clear();
    my_meso_ = 0;
    other_meso_ = 0;
    messages_.clear();
    chat_input_.text.clear();
    chat_input_.composition.clear();
    chat_input_.cur = 0;
    chat_input_.cur_next.reset();
    chat_input_.max_size = 60;
    chat_input_.font_size = 12;
    chat_input_.font_color = {20, 20, 20, 255};
    chat_input_.active = false;
    chat_input_.disable = false;
    chat_input_.type.set(TextInput::kLetter);
    chat_input_.type.set(TextInput::kDigit);
    chat_input_.type.set(TextInput::kSymbol);
    chat_input_.type.set(TextInput::kIme);
    chat_input_.r = SDL_Rect{
        static_cast<int>(pos_.x + kEditX),
        static_cast<int>(pos_.y + kEditY),
        static_cast<int>(kEditW),
        static_cast<int>(kEditH),
    };

    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
  }
}

void TradeUiSystem::Toggle() {
  auto fn = &Render;
  if (std::ranges::contains(System::render_systems_, fn)) {
    Close();
  } else {
    Open();
  }
}

void TradeUiSystem::RenderBackgrnd() {
  static auto backgrnd = WzResource::LoadTexture(
      WzResource::ui_->find(u"Trade.img/TradingRoom/backgrnd"));
  SDL_FRect pos_rect{pos_.x, pos_.y, static_cast<float>(backgrnd->w),
                     static_cast<float>(backgrnd->h)};
  SDL_RenderTexture(Window::renderer_, backgrnd, nullptr, &pos_rect);
}

void TradeUiSystem::RenderGrids() {
  // 自己的物品
  for (int i = 0; i < static_cast<int>(my_offers_.size()) &&
                  i < kGridCols * kGridRows;
       ++i) {
    const auto& o = my_offers_[i];
    auto& vec = PackageGameInstance::data_[o.tab];
    if (o.index >= vec.size() || vec[o.index]->id.empty()) {
      continue;
    }
    auto* tex = LoadItemIconById(vec[o.index]->id);
    if (tex == nullptr) {
      continue;
    }
    float x = pos_.x + kMyGridX + (i % kGridCols) * kCellW;
    float y = pos_.y + kMyGridY + (i / kGridCols) * kCellH;
    SDL_FRect r{x + (kCellW - tex->w) / 2, y + (kCellH - tex->h) / 2,
                static_cast<float>(tex->w), static_cast<float>(tex->h)};
    SDL_RenderTexture(Window::renderer_, tex, nullptr, &r);
  }

  // 对方的物品
  for (int i = 0; i < static_cast<int>(other_payload_.size()) &&
                  i < kGridCols * kGridRows;
       ++i) {
    const auto& u = other_payload_[i];
    std::u16string id;
    if (u.type == fbs::ItemUnion_Item) {
      auto* it = u.AsItem();
      if (it != nullptr) {
        id = Id8(it->item_id);
      }
    } else if (u.type == fbs::ItemUnion_Equip) {
      auto* et = u.AsEquip();
      if (et != nullptr) {
        id = Id8(et->equip_id);
      }
    }
    if (id.empty()) {
      continue;
    }
    auto* tex = LoadItemIconById(id);
    if (tex == nullptr) {
      continue;
    }
    float x = pos_.x + kOtherGridX + (i % kGridCols) * kCellW;
    float y = pos_.y + kOtherGridY + (i / kGridCols) * kCellH;
    SDL_FRect r{x + (kCellW - tex->w) / 2, y + (kCellH - tex->h) / 2,
                static_cast<float>(tex->w), static_cast<float>(tex->h)};
    SDL_RenderTexture(Window::renderer_, tex, nullptr, &r);
  }
}
void TradeUiSystem::RenderAvatars() {
  auto& camera = CameraGameInstance::camera_;
  other_.pos.x = static_cast<float>(static_cast<int>(camera.x + pos_.x +
                                                     kOtherAvatarX));
  other_.pos.y =
      static_cast<float>(static_cast<int>(camera.y + pos_.y + kOtherAvatarY));
  CharacterRenderSystem::RenderCharacter(other_);
  self_preview_.pos.x = static_cast<float>(static_cast<int>(camera.x + pos_.x +
                                                           kMyAvatarX));
  self_preview_.pos.y = static_cast<float>(
      static_cast<int>(camera.y + pos_.y + kMyAvatarY));
  CharacterRenderSystem::RenderCharacter(self_preview_);
}

void TradeUiSystem::RenderNames() {
  Freetype::LoadAligned(true);
  Freetype::LoadSize(12);
  Freetype::LoadColor(255, 255, 255, 255);
  // 名牌底是 backgrnd 自带的，这里只写名字：
  // 水平居中（整数）+ 垂直居中（12px 字形顶部约在 y+4，减掉后正好居中）
  auto draw_centered = [&](const std::u16string& name, float plate_x,
                           float plate_y, float plate_w, float plate_h) {
    const float w = Freetype::LoadW(name);
    Freetype::DrawLine(
        name, std::round(plate_x + (plate_w - w) / 2.0f),
        std::round(plate_y + (plate_h - 12.0f) / 2.0f - 4.0f));
  };
  draw_centered(other_.name, pos_.x + kOtherNameX, pos_.y + kOtherNameY, kNameW,
                kNameH);
  draw_centered(CharacterGameInstance::self_.name, pos_.x + kMyNameX,
                pos_.y + kMyNameY, kNameW, kNameH);
}
void TradeUiSystem::RenderMeso() {
  Freetype::LoadAligned(false);
  Freetype::LoadSize(12);
  Freetype::LoadColor(30, 30, 30, 255);
  // 12px 字：字形顶部约在 DrawLine 的 y+4，所以居中要减掉这 4px
  const float text_y =
      pos_.y + kOtherMesoY + (kMesoH - 12.0f) / 2.0f - 4.0f;
  // 对方的金币框：数字靠左（金币图标在右边，backgrnd 自带）
  {
    auto t = ToU16(other_meso_);
    Freetype::DrawLine(t, std::round(pos_.x + kOtherMesoX + 8),
                       std::round(text_y));
  }
  // 自己的金币框：数字靠右（金币图标在左边）
  {
    auto t = ToU16(my_meso_);
    Freetype::DrawLine(t,
                       std::round(pos_.x + kMyMesoX + kMesoW - 8 -
                                  Freetype::LoadW(t)),
                       std::round(text_y));
  }
}
void TradeUiSystem::RenderWarning() {
  static auto icon = WzResource::LoadTexture(
      WzResource::ui_->find(u"Trade.img/TradeWarning/icon"));
  Freetype::LoadAligned(false);
  Freetype::LoadSize(12);
  float y = pos_.y + kWarnY + 3;
  for (const char16_t* line : kWarningLines) {
    if (icon != nullptr) {
      SDL_FRect r{pos_.x + kWarnX + 6, y, static_cast<float>(icon->w),
                  static_cast<float>(icon->h)};
      SDL_RenderTexture(Window::renderer_, icon, nullptr, &r);
    }
    Freetype::LoadColor(40, 40, 40, 255);
    Freetype::DrawLine(line, pos_.x + kWarnX + 6 + (icon ? icon->w + 5 : 12), y);
    y += 12;
  }
}
void TradeUiSystem::SendSay() {
  if (chat_input_.text.empty() || other_id_ == 0) {
    chat_input_.text.clear();
    chat_input_.composition.clear();
    chat_input_.cur = 0;
    chat_input_.cur_next.reset();
    return;
  }
  fbs::ClientCharacterTradeT ct;
  ct.to_id = other_id_;
  ct.step = 11;
  ct.msg = {chat_input_.text.begin(), chat_input_.text.end()};
  ClientRequest::SendToHost(ct);
  messages_.push_back(CharacterGameInstance::self_.name + u" : " +
                      chat_input_.text);
  chat_input_.text.clear();
  chat_input_.composition.clear();
  chat_input_.cur = 0;
  chat_input_.cur_next.reset();
}

bool TradeUiSystem::Render() {
  RenderBackgrnd();
  RenderAvatars();
  RenderNames();
  RenderGrids();
  RenderMeso();

  // 留言
  Freetype::LoadAligned(false);
  Freetype::LoadSize(12);
  Freetype::LoadColor(30, 30, 30, 255);
  {
    const int count = static_cast<int>(messages_.size());
    const int first = std::max(0, count - kChatMaxLines);
    for (int i = first; i < count; ++i) {
      Freetype::DrawLine(messages_[i], pos_.x + kChatX + 2,
                         pos_.y + kChatY + 4 +
                             static_cast<float>(i - first) * kChatLineH);
    }
  }
  chat_input_.Render();

  RenderUI();
  return true;
}
UIComponents& TradeUiSystem::GetComponent() {
  components_.clear();

  // 用素材自身尺寸排版，避免拉伸后看起来“歪”。
  auto add_btn = [&](wz::Node* node, Button::Callback cb, float cx, float cy,
                     bool center_x) {
    if (node == nullptr) {
      return;
    }
    auto* tex_node = node->find(u"normal/0");
    if (tex_node == nullptr) {
      return;
    }
    auto* tex = WzResource::LoadTexture(tex_node);
    if (tex == nullptr) {
      return;
    }
    // 整数坐标渲染，避免半像素导致按钮发虚/错位
    float x = std::round(pos_.x + cx);
    float y = std::round(pos_.y + cy);
    SDL_FRect rect{x, y, static_cast<float>(tex->w),
                   static_cast<float>(tex->h)};
    if (center_x) {
      rect.x = std::round(rect.x - rect.w / 2.0f);
    }
    rect.y = std::round(rect.y);
    Button button{.node = node, .rect = rect, .enable = true,
                  .focused = CursorIn()};
    button.callback = cb;
    components_.push_back(button);
  };

  // TRADE / CANCEL：同一竖直中心线（参考图里两按钮居中对齐）
  add_btn(WzResource::ui_->find(u"Trade.img/TradingRoom/button:trade"),
          EventButtonTrade, 149, 40, true);
  add_btn(WzResource::ui_->find(u"Trade.img/TradingRoom/button:reset"),
          EventButtonReset, 149, 65, true);

  // 金币按钮：backgrnd 里已经画了金币图标，这里只留热区在输入行下方
  {
    SDL_FRect coin{pos_.x + 188, pos_.y + 244, 18, 16};
    Button button{.node = nullptr, .rect = coin, .enable = true,
                  .focused = CursorIn()};
    button.callback = EventButtonCoin;
    components_.push_back(button);
  }

  // 输入框右侧的 ENTER 发送按钮（用 WZ 素材）
  add_btn(WzResource::ui_->find(u"Trade.img/TradingRoom/button:enter"),
          EventButtonSay, 508, 250, false);

  return components_;
}
void TradeUiSystem::EventButtonTrade() {
  if (other_id_ == 0) {
    return;
  }
  fbs::ClientCharacterTradeT ct;
  ct.to_id = other_id_;
  ct.step = 2;  // 确认/锁定
  ClientRequest::SendToHost(ct);
}

void TradeUiSystem::EventButtonReset() {
  my_offers_.clear();
  my_meso_ = 0;
  SendOffer();
}

void TradeUiSystem::EventButtonCoin() {
  my_meso_ = std::min<uint64_t>(my_meso_ + 1000, PackageGameInstance::meso_);
  SendOffer();
}

void TradeUiSystem::EventButtonNoop() {}

void TradeUiSystem::EventButtonSay() {
  SendSay();
}

void TradeUiSystem::EventButtonClose() {
  if (other_id_ != 0) {
    fbs::ClientCharacterTradeT ct;
    ct.to_id = other_id_;
    ct.step = 3;  // 取消交易
    ClientRequest::SendToHost(ct);
  }
  Close();
}

void TradeUiSystem::ApplyTrade() {
  // 移除自己放出的物品
  for (auto& o : my_offers_) {
    if (o.tab >= PackageGameInstance::data_.size()) {
      continue;
    }
    auto& vec = PackageGameInstance::data_[o.tab];
    if (o.index < vec.size()) {
      vec[o.index]->id.clear();
    }
  }
  // 加入对方给出的物品
  for (auto& u : other_payload_) {
    if (u.type == fbs::ItemUnion_Equip) {
      auto* et = u.AsEquip();
      if (et == nullptr) {
        continue;
      }
      GameEquipItem e;
      e.id = Id8(et->equip_id);
      for (auto& sc : et->scroll) {
        if (sc != nullptr) {
          e.scroll.push_back({Id8(sc->scroll_id), sc->success});
        }
      }
      std::polymorphic<GameItem> item(std::in_place_type<GameEquipItem>, e);
      PackageGameInstance::AddItem(item);
    } else if (u.type == fbs::ItemUnion_Item) {
      auto* it = u.AsItem();
      if (it == nullptr) {
        continue;
      }
      auto item = ItemGameInstance::LoadItem(Id8(it->item_id), it->item_num);
      PackageGameInstance::AddItem(item);
    }
  }
  my_offers_.clear();
  other_payload_.clear();
  // 金币结算
  if (my_meso_ > 0 && PackageGameInstance::meso_ >= my_meso_) {
    PackageGameInstance::meso_ -= my_meso_;
  }
  PackageGameInstance::meso_ += other_meso_;
  my_meso_ = 0;
  other_meso_ = 0;
}

bool TradeUiSystem::EventUI(SDL_Event* event) {
  return DispatchButtonClick(GetComponent(), true);
}

bool TradeUiSystem::Event(SDL_Event* event) {
  switch (event->type) {
    case SDL_EVENT_TEXT_INPUT: {
      if (chat_input_.active) {
        chat_input_.Event(event);
        return true;
      }
      break;
    }
    case SDL_EVENT_KEY_DOWN: {
      if (event->key.scancode == SDL_SCANCODE_ESCAPE) {
        EventButtonClose();
        return true;
      }
      if (event->key.scancode == SDL_SCANCODE_RETURN) {
        if (chat_input_.active) {
          SendSay();
        } else {
          chat_input_.active = true;
        }
        return true;
      }
      if (chat_input_.active) {
        chat_input_.Event(event);
        return true;
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (event->button.button == SDL_BUTTON_LEFT && CursorIn()) {
        const SDL_FPoint mouse{event->button.x, event->button.y};
        // 点留言输入框 → 聚焦；点窗口别处 → 失焦
        const SDL_FRect edit{pos_.x + kEditX, pos_.y + kEditY, kEditW, kEditH};
        chat_input_.active = SDL_PointInRectFloat(&mouse, &edit);
        if (chat_input_.active) {
          return true;
        }
        // 点自己的格子：有物品就拿回手里，没物品且手里有背包物品就放进去
        for (int i = 0; i < kGridCols * kGridRows; ++i) {
          SDL_FRect cell{pos_.x + kMyGridX + (i % kGridCols) * kCellW,
                         pos_.y + kMyGridY + (i / kGridCols) * kCellH, kCellW,
                         kCellH};
          if (!SDL_PointInRectFloat(&mouse, &cell)) {
            continue;
          }
          if (i < static_cast<int>(my_offers_.size())) {
            // 取回
            auto& o = my_offers_[i];
            if (!CursorGameInstance::cursor_hand_.has_value()) {
              CursorGameInstance::cursor_hand_ = {
                  .type = CursorGameInstance::CursorHandType::kPackage,
                  .val = o.tab,
                  .sub_val = o.index,
              };
              AudioGameInstance::PlayNow(u"UI.img/DragStart");
            }
            my_offers_.erase(my_offers_.begin() + i);
            SendOffer();
          } else if (CursorGameInstance::cursor_hand_.has_value()) {
            const auto& hand = CursorGameInstance::cursor_hand_.value();
            if (hand.type == CursorGameInstance::CursorHandType::kPackage) {
              my_offers_.push_back({static_cast<uint8_t>(hand.val),
                                    static_cast<uint32_t>(hand.sub_val)});
              CursorGameInstance::cursor_hand_.reset();
              AudioGameInstance::PlayNow(u"UI.img/DragEnd");
              SendOffer();
            }
          }
          return true;
        }
        EventUI(event);
        return true;
      }
      break;
    }
    default: {
      break;
    }
  }
  return false;
}

}  // namespace sdlms
