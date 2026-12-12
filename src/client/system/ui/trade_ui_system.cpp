#include "src/client/system/ui/trade_ui_system.h"

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/text_game_instance.h"
#include "src/client/system/input/keyboard_input_system.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/render/character_render_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system/ui/package_ui_system.h"
#include "src/client/system/ui/component/scroll.h"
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

// 布局常量：全部取自 UI/Trade.img/TradingRoom 的 vector:* 数据
constexpr float kCellW = 39.0f;
constexpr float kCellH = 37.0f;
constexpr int kGridCols = 3;
constexpr int kGridRows = 3;

constexpr float kOtherGridX = 7.0f;
constexpr float kOtherGridY = 130.0f;
constexpr float kMyGridX = 170.0f;
constexpr float kMyGridY = 130.0f;
constexpr float kMyGridW = 113.0f;
constexpr float kMyGridH = 109.0f;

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
// 留言滚动条（WZ: vector:scrollBar_lt=(543,23), scrollBarLength=214）
constexpr float kScrollX = 543.0f;
constexpr float kScrollY = 23.0f;
constexpr int32_t kScrollLen = 214;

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

// std::string(UTF-8) -> std::u16string
std::u16string ToU16Str(const std::string& s) {
  std::u16string out;
  out.reserve(s.size());
  for (char c : s) {
    out.push_back(static_cast<char16_t>(static_cast<unsigned char>(c)));
  }
  return out;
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
    if (o.index >= vec.size() || vec[o.index]->id.empty()) {
      continue;
    }
    auto u = ToUnion(vec[o.index]);
    // 可堆叠物品：把本次交易数量写进 item_num
    if (auto* it = u.AsItem(); it != nullptr) {
      it->item_num = o.count;
    }
    ct.payload.push_back(u);
  }
  ClientRequest::SendToHost(ct);
}

// 鍙傝€冨浘閲岀殑涓夋潯闃查獥鎻愮ず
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
  Window::FillRect(&r);
  SDL_SetRenderDrawColor(Window::renderer_, 168, 196, 240, 255);
  Window::DrawRect(&r);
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
  const bool was_open = std::ranges::contains(System::render_systems_, &Render);
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  other_id_ = 0;
  // 交易期间 InputSystem::HandleActionInput 会直接丢弃按键事件，残留的方向键
  // 收不到 key-up；关闭时清空，避免人物一直朝某个方向走。
  KeyboardInputSystem::Reset();
  if (was_open) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
  }
}

void TradeUiSystem::Open() {
  const bool was_open = std::ranges::contains(System::render_systems_, &Render);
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
    my_locked_ = false;
    other_locked_ = false;
    waiting_ = false;
    partner_left_ = false;
    messages_.clear();
    chat_input_.text.clear();
    chat_input_.composition.clear();
    chat_input_.cur = 0;
    chat_input_.cur_next.reset();
    chat_input_.max_size = 60;
    chat_input_.font_size = 12;
    chat_input_.font_color = {20, 20, 20, 255};
    // 光标改成黑色，方便在白色输入框里看清
    chat_input_.cur_color = {0, 0, 0, 255};
    chat_input_.y_offset = -4;  // 素材输入条比 r 高，整体上移 4px 居中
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

    // 打开交易时清掉按键状态：交易期间按键事件被 InputSystem 丢弃，
    // 走路中打开交易后松开方向键不会收到 key-up，人物会一直朝那个方向走。
    KeyboardInputSystem::Reset();

    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
    if (!was_open) {
      AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
    }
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
  Window::Render(backgrnd, nullptr, &pos_rect);
}

void TradeUiSystem::RenderGrids() {
  // (comment restored)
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
    Window::Render(tex, nullptr, &r);
    // 数量渲染直接用背包那套（Basic.img/ItemNo 数字贴图）
    if (o.count > 1) {
      PackageUiSystem::RenderNumber(o.count, static_cast<int>(x) + 1,
                                    static_cast<int>(y) + 20);
    }
  }

  // 对方的物品格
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
    Window::Render(tex, nullptr, &r);
    // 对方格子也显示数量（数字样式与背包一致）
    if (u.type == fbs::ItemUnion_Item) {
      if (auto* it = u.AsItem(); it != nullptr && it->item_num > 1) {
        PackageUiSystem::RenderNumber(it->item_num,
                                      static_cast<int>(x) + 1,
                                      static_cast<int>(y) + 20);
      }
    }
  }

  // 对方确认了：对方的格子也盖一层白色遮罩（双方都能看到确认状态）
  if (other_locked_) {
    SDL_FRect o{pos_.x + kOtherGridX, pos_.y + kOtherGridY, kMyGridW,
                kMyGridH};
    SDL_SetRenderDrawBlendMode(Window::renderer_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(Window::renderer_, 255, 255, 255, 165);
    Window::FillRect(&o);
    SDL_SetRenderDrawBlendMode(Window::renderer_, SDL_BLENDMODE_NONE);
  }
  // 095：点 TRADE 确认后，自己的物品格盖一层半透明白色遮罩
  if (my_locked_) {
    SDL_FRect r{pos_.x + kMyGridX, pos_.y + kMyGridY, kMyGridW, kMyGridH};
    SDL_SetRenderDrawBlendMode(Window::renderer_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(Window::renderer_, 255, 255, 255, 165);
    Window::FillRect(&r);
    SDL_SetRenderDrawBlendMode(Window::renderer_, SDL_BLENDMODE_NONE);
  }
  }
void TradeUiSystem::RenderAvatars() {
  auto& camera = CameraGameInstance::camera_;
  // (comment restored)
if (waiting_ || partner_left_) {
    auto& cam2 = CameraGameInstance::camera_;
    self_preview_.pos.x = static_cast<float>(
        static_cast<int>(cam2.x + pos_.x + kMyAvatarX));
    self_preview_.pos.y = static_cast<float>(
        static_cast<int>(cam2.y + pos_.y + kMyAvatarY));
    CharacterRenderSystem::RenderCharacter(self_preview_);
    return;
  }
  // 左边（对方）的人物翻转朝向右边，和 095 交易窗一致
  other_.flip = 1;
  other_.pos.x = static_cast<float>(static_cast<int>(camera.x + pos_.x +
                                                     kOtherAvatarX));
  other_.pos.y =
      static_cast<float>(static_cast<int>(camera.y + pos_.y + kOtherAvatarY));
  CharacterRenderSystem::RenderCharacter(other_);
  // 自己朝左（不翻转）
  self_preview_.flip = 0;
  self_preview_.pos.x = static_cast<float>(static_cast<int>(camera.x + pos_.x +
                                                           kMyAvatarX));
  self_preview_.pos.y = static_cast<float>(
      static_cast<int>(camera.y + pos_.y + kMyAvatarY));
  CharacterRenderSystem::RenderCharacter(self_preview_);
}

void TradeUiSystem::RenderNames() {
  Freetype::LoadSize(12);
  Freetype::LoadColor(255, 255, 255, 255);
  // (comment restored)
auto draw_centered = [&](const std::u16string& name, float plate_x,
                           float plate_y, float plate_w, float plate_h) {
    const float w = Freetype::LoadW(name);
    Freetype::DrawLine(
        name, std::round(plate_x + (plate_w - w) / 2.0f),
        std::round(plate_y + (plate_h - 12.0f) / 2.0f - 4.0f));
  };
  //
  if (waiting_ || partner_left_) {
    // (comment restored)
SDL_FRect plate{pos_.x + kOtherNameX, pos_.y + kOtherNameY, kNameW,
                    kNameH};
    SDL_SetRenderDrawColor(Window::renderer_, 225, 223, 213, 255);
    Window::FillRect(&plate);
  } else {
    draw_centered(other_.name, pos_.x + kOtherNameX, pos_.y + kOtherNameY,
                  kNameW, kNameH);
  }
  draw_centered(CharacterGameInstance::self_.name, pos_.x + kMyNameX,
                pos_.y + kMyNameY, kNameW, kNameH);
}
void TradeUiSystem::RenderMeso() {
  //
  Freetype::LoadSize(12);
  Freetype::LoadColor(30, 30, 30, 255);
  //
  const float text_y =
      std::round(pos_.y + kOtherMesoY + (kMesoH - 12.0f) / 2.0f - 4.0f);
  // (restored)
{
    // 金币显示用千位分隔，规则和背包一致
    auto t = ToU16Str(TextGameInstance::FormatWithCommas(other_meso_));
    Freetype::DrawLine(t,
                       std::round(pos_.x + kOtherMesoX + kMesoW - 8 -
                                  Freetype::LoadW(t)),
                       text_y);
  }
  {
    auto t = ToU16Str(TextGameInstance::FormatWithCommas(my_meso_));
    Freetype::DrawLine(t,
                       std::round(pos_.x + kMyMesoX + kMesoW - 8 -
                                  Freetype::LoadW(t)),
                       text_y);
  }
}
void TradeUiSystem::RenderWarning() {
  static auto icon = WzResource::LoadTexture(
      WzResource::ui_->find(u"Trade.img/TradeWarning/icon"));
  Freetype::LoadSize(12);
  float y = pos_.y + kWarnY + 3;
  for (const char16_t* line : kWarningLines) {
    if (icon != nullptr) {
      SDL_FRect r{pos_.x + kWarnX + 6, y, static_cast<float>(icon->w),
                  static_cast<float>(icon->h)};
      Window::Render(icon, nullptr, &r);
    }
    Freetype::LoadColor(40, 40, 40, 255);
    Freetype::DrawLine(line, pos_.x + kWarnX + 6 + (icon ? icon->w + 5 : 12), y);
    y += 12;
  }
}
void TradeUiSystem::RenderChatScroll() {
  const int total = static_cast<int>(messages_.size());
  const int max_scroll = std::max(0, total - kChatMaxLines);
  Scroll scroll(static_cast<uint32_t>(max_scroll - chat_scroll_),
                static_cast<uint32_t>(std::max(total, kChatMaxLines)),
                kScrollLen, static_cast<uint32_t>(kChatMaxLines));
  scroll.pos = {std::floor(pos_.x + kScrollX), std::floor(pos_.y + kScrollY)};
  scroll.top = CursorGameInstance::cursor_ui_ == Render;
  scroll.Render();
}

void TradeUiSystem::OpenTradeCount(uint8_t tab, uint32_t index,
                                   int max_num) {
  if (max_num <= 0) {
    return;
  }
  NoticeUiSystem::Close();
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kStorageCount;
  NoticeUiSystem::notice_text_ =
      WzResource::LoadMSString(u"tradeEnterCountPrefix") +
      ToU16(static_cast<uint64_t>(max_num)) +
      WzResource::LoadMSString(u"tradeEnterCountSuffix");
  NoticeUiSystem::number_value_ = static_cast<uint64_t>(max_num);
  NoticeUiSystem::on_confirm_ = [tab, index, max_num] {
    const uint64_t v = NoticeUiSystem::LoadInputNumber();
    const uint32_t cnt =
        static_cast<uint32_t>(std::clamp<uint64_t>(v, 1, max_num));
    my_offers_.push_back({tab, index, cnt});
    AudioGameInstance::PlayNow(u"UI.img/DragEnd");
    SendOffer();
  };
  NoticeUiSystem::Open();
}

bool TradeUiSystem::OfferPackageItem(uint8_t tab, uint32_t index) {
  if (my_locked_ || other_id_ == 0) {
    return false;
  }
  if (tab >= PackageGameInstance::data_.size()) {
    return false;
  }
  auto& vec = PackageGameInstance::data_[tab];
  if (index >= vec.size() || vec[index]->id.empty()) {
    return false;
  }
  // 同一个背包格子只能放进交易格一次。
  const bool dup = std::ranges::any_of(
      my_offers_, [tab, index](const TradeOffer& o) {
        return o.tab == tab && o.index == index;
      });
  if (dup) {
    return false;
  }
  const auto& id = vec[index]->id;
  if (ItemGameInstance::IsTradeBlockItem(id)) {
    CursorGameInstance::cursor_hand_ = std::nullopt;
    NoticeUiSystem::Close();
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ =
        WzResource::LoadMSString(u"tradeBlockItem");
    NoticeUiSystem::Open();
    return false;
  }
  int num = ItemGameInstance::LoadItemNum(vec[index]);
  std::u16string sid = id;
  while (!sid.empty() && sid.front() == u'0') {
    sid.erase(sid.begin());
  }
  const bool whole = sid.starts_with(u"207");
  if (num <= 1 || whole) {
    my_offers_.push_back(
        {tab, index, static_cast<uint32_t>(num > 0 ? num : 1)});
    AudioGameInstance::PlayNow(u"UI.img/DragEnd");
    SendOffer();
    return true;
  }
  OpenTradeCount(tab, index, num);
  return true;
}

void TradeUiSystem::EventMesoInput() {
  if (my_locked_) {
    return;
  }
  // 095：点金币图标弹出输入框，键入金额
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kStorageCount;
  NoticeUiSystem::notice_text_ = WzResource::LoadMSString(u"tradeEnterMeso");
  NoticeUiSystem::number_value_ = my_meso_;
  NoticeUiSystem::on_confirm_ = [] {
    const uint64_t v = NoticeUiSystem::LoadInputNumber();
    my_meso_ = std::min<uint64_t>(v, PackageGameInstance::meso_);
    SendOffer();
  };
  NoticeUiSystem::Open();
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
  chat_scroll_ = std::max(0, static_cast<int>(messages_.size()) - kChatMaxLines);
  chat_input_.text.clear();
  chat_input_.composition.clear();
  chat_input_.cur = 0;
  chat_input_.cur_next.reset();
}

bool TradeUiSystem::ChatFocused() {
  return IsOpen() && chat_input_.active;
}

bool TradeUiSystem::IsOpen() {
  return std::ranges::contains(System::render_systems_, &Render);
}

bool TradeUiSystem::Render() {
  RenderBackgrnd();
  RenderAvatars();
  RenderNames();
  RenderGrids();
  RenderMeso();

  //
  Freetype::LoadSize(12);
  Freetype::LoadColor(30, 30, 30, 255);
  {
    const int total = static_cast<int>(messages_.size());
    const int max_scroll = std::max(0, total - kChatMaxLines);
    chat_scroll_ = std::clamp(chat_scroll_, 0, max_scroll);
    for (int i = 0; i < kChatMaxLines && chat_scroll_ + i < total; ++i) {
      Freetype::DrawLine(messages_[chat_scroll_ + i], pos_.x + kChatX + 2,
                         pos_.y + kChatY + 4 +
                             static_cast<float>(i) * kChatLineH);
    }
  }
  // (comment restored)
if (waiting_) {
    Freetype::LoadSize(12);
    Freetype::LoadColor(120, 120, 120, 255);
    Freetype::DrawLine(WzResource::LoadMSString(u"tradeWaiting"),
                       std::round(pos_.x + kChatX + 2.0f),
                       std::round(pos_.y + kChatY + 4.0f));
  }
  RenderChatScroll();
  chat_input_.Render();

  RenderUI();
  return true;
}
UIComponents& TradeUiSystem::GetComponent() {
  components_.clear();

  // (comment restored)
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
    // 鏁存暟鍧愭爣娓叉煋锛岄伩鍏嶅崐鍍忕礌瀵艰嚧鎸夐挳鍙戣櫄/閿欎綅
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

  // 鍧愭爣鐩存帴鏉ヨ嚜 WZ锛歜utton 鐨?origin 鏄?negated 浣嶇疆
  //   button:trade  origin(-116,-48)  -> (116,48)
  //   button:reset  origin(-116,-70)  -> (116,70)
  //   button:coin   origin(-151,-243) -> (151,243)
  //   button:enter  origin(-500,-251) -> (500,251)
  //
  {
    auto* trade_node =
        WzResource::ui_->find(u"Trade.img/TradingRoom/button:trade");
    add_btn(trade_node, EventButtonTrade, 116, 48, false);
    if (!components_.empty()) {
      auto* b = std::get_if<Button>(&components_.back());
      if (b != nullptr) {
        b->enable = !my_locked_;
      }
    }
  }
  add_btn(WzResource::ui_->find(u"Trade.img/TradingRoom/button:reset"),
          EventButtonReset, 116, 70, false);

  // 金币图标（WZ: button:coin origin(-151,-243) -> 151,243）：
  // 整块按钮都能点，弹出输入金币的 NoticeUi（不再直接 +1000）
  {
    float cw = 18.0f;
    float ch = 16.0f;
    if (auto* node = WzResource::ui_->find(u"Trade.img/TradingRoom/button:coin")) {
      if (auto* tex_node = node->find(u"normal/0")) {
        if (auto* tex = WzResource::LoadTexture(tex_node)) {
          cw = static_cast<float>(tex->w);
          ch = static_cast<float>(tex->h);
        }
      }
    }
    SDL_FRect coin{std::floor(pos_.x + 151.0f), std::floor(pos_.y + 243.0f),
                   cw, ch};
    Button button{.node = nullptr, .rect = coin, .enable = !my_locked_,
                  .focused = CursorIn()};
    button.callback = EventMesoInput;
    components_.push_back(button);
  }

  // (restored)
add_btn(WzResource::ui_->find(u"Trade.img/TradingRoom/button:enter"),
          EventButtonSay, 500, 251, false);

  return components_;
}
void TradeUiSystem::EventButtonTrade() {
  if (other_id_ == 0 || my_locked_) {
    return;
  }
  // 点 TRADE 先弹 NoticeUi 确认，确认后才锁定并进入白色遮罩状态
  NoticeUiSystem::Close();
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
  NoticeUiSystem::notice_text_ = WzResource::LoadMSString(u"tradeConfirm");
  NoticeUiSystem::on_confirm_ = [] {
    TradeUiSystem::my_locked_ = true;
    fbs::ClientCharacterTradeT ct;
    ct.to_id = TradeUiSystem::other_id_;
    ct.step = 2;  // 确认/锁定
    ClientRequest::SendToHost(ct);
  };
  NoticeUiSystem::Open();
}



void TradeUiSystem::EventButtonReset() {
  // 095锛欳ANCEL = 鍙栨秷鏁寸瑪浜ゆ槗锛堥€氱煡瀵规柟锛屽弻鏂瑰脊鎻愮ず鍚庡叧绐楋級
  if (other_id_ != 0) {
    fbs::ClientCharacterTradeT ct;
    ct.to_id = other_id_;
    ct.step = 3;
    ClientRequest::SendToHost(ct);
  }
  my_offers_.clear();
  my_meso_ = 0;
  waiting_ = false;
  //
  Close();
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
  EventButtonReset();
}

void TradeUiSystem::ApplyTrade() {
  // 移除自己放出的物品
  for (auto& o : my_offers_) {
    if (o.tab >= PackageGameInstance::data_.size()) {
      continue;
    }
    auto& vec = PackageGameInstance::data_[o.tab];
    if (o.index >= vec.size() || vec[o.index]->id.empty()) {
      continue;
    }
    // 只扣掉本次交易的数量，剩下的留在背包里
    const int have = ItemGameInstance::LoadItemNum(vec[o.index]);
    if (o.count >= static_cast<uint32_t>(have)) {
      vec[o.index]->id.clear();
    } else {
      ItemGameInstance::DecItemNum(vec[o.index], static_cast<int>(o.count));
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
  my_locked_ = false;
  // 095：交易成功提示
  NoticeUiSystem::Close();
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
  NoticeUiSystem::notice_text_ = WzResource::LoadMSString(u"tradeSuccess");
  NoticeUiSystem::Open();
  // 閲戝竵缁撶畻
  if (my_meso_ > 0 && PackageGameInstance::meso_ >= my_meso_) {
    PackageGameInstance::meso_ -= my_meso_;
  }
  // 095：金币上限 int32，交易收入封顶。
  PackageGameInstance::meso_ =
      std::min(PackageGameInstance::meso_ + other_meso_, kMesoMax);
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
    case SDL_EVENT_MOUSE_WHEEL: {
      const SDL_FPoint mouse{event->wheel.mouse_x, event->wheel.mouse_y};
      const SDL_FRect chat{pos_.x + kChatX, pos_.y + kChatY, kChatW, kChatH};
      if (SDL_PointInRectFloat(&mouse, &chat)) {
        const int total = static_cast<int>(messages_.size());
        const int max_scroll = std::max(0, total - kChatMaxLines);
        chat_scroll_ = std::clamp(chat_scroll_ - (event->wheel.y > 0 ? 1 : -1),
                                  0, max_scroll);
        return true;
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      if (chat_drag_) {
        const int total = static_cast<int>(messages_.size());
        const int max_scroll = std::max(0, total - kChatMaxLines);
        const float dy = event->motion.y - chat_drag_y0_;
        const float rows_per_px =
            static_cast<float>(max_scroll) / static_cast<float>(kScrollLen);
        chat_scroll_ = std::clamp(
            chat_drag_scroll0_ - static_cast<int>(dy * rows_per_px), 0,
            max_scroll);
        return true;
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (chat_drag_) {
        chat_drag_ = false;
        return true;
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (event->button.button == SDL_BUTTON_LEFT && CursorIn()) {
        const SDL_FPoint mouse{event->button.x, event->button.y};
        // 点金币栏（数字框）不做任何事：只有点金币图标才弹输入框
        const SDL_FRect my_meso{pos_.x + kMyMesoX, pos_.y + kMyMesoY, kMesoW,
                                kMesoH};
        if (SDL_PointInRectFloat(&mouse, &my_meso)) {
          return true;
        }
        // 点留言滚动条 → 翻页 / 开始拖动
        const SDL_FRect track{pos_.x + kScrollX, pos_.y + kScrollY, 15.0f,
                              static_cast<float>(kScrollLen)};
        if (SDL_PointInRectFloat(&mouse, &track)) {
          const int total = static_cast<int>(messages_.size());
          const int max_scroll = std::max(0, total - kChatMaxLines);
          Scroll scroll(static_cast<uint32_t>(max_scroll - chat_scroll_),
                        static_cast<uint32_t>(std::max(total, kChatMaxLines)),
                        kScrollLen, static_cast<uint32_t>(kChatMaxLines));
          scroll.pos = {std::floor(pos_.x + kScrollX),
                        std::floor(pos_.y + kScrollY)};
          // 分页（参考背包）：
          //  · 点上/下箭头 → 翻 1 行
          //  · 点滑块上方/下方 → 翻一页（kChatMaxLines 行）
          //  · 点/拖滑块本身 → 定位并进入拖动
          const float rel = (mouse.y - track.y) / track.h;
          const bool on_arrow_up = rel < 0.02f;
          const bool on_arrow_down = rel > 0.98f;
          const int thumb_rows = std::max(1, kChatMaxLines);
          const int thumb_h = std::max(
              8, static_cast<int>(static_cast<float>(kScrollLen) *
                                  std::min(1.0f, static_cast<float>(kChatMaxLines) /
                                                     std::max(1, total))));
          const float thumb_top =
              static_cast<float>(kScrollY) +
              (max_scroll == 0 ? 0.0f
                               : static_cast<float>(kScrollLen - thumb_h) *
                                     static_cast<float>(chat_scroll_) /
                                     static_cast<float>(max_scroll));
          // thumb_top is measured from pos_.y (it already includes kScrollY).
          const float rel_y = mouse.y - pos_.y;
          if (on_arrow_up) {
            chat_scroll_ = std::clamp(chat_scroll_ - 1, 0, max_scroll);
          } else if (on_arrow_down) {
            chat_scroll_ = std::clamp(chat_scroll_ + 1, 0, max_scroll);
          } else if (rel_y < thumb_top &&
                     thumb_top > 0.0f) {
            // 滑块上方：上翻一页
            chat_scroll_ = std::clamp(chat_scroll_ - thumb_rows, 0, max_scroll);
          } else if (rel_y > thumb_top + static_cast<float>(thumb_h)) {
            // 滑块下方：下翻一页
            chat_scroll_ = std::clamp(chat_scroll_ + thumb_rows, 0, max_scroll);
          } else {
            const uint32_t page = scroll.Click(mouse);
            chat_scroll_ = std::clamp(max_scroll - static_cast<int>(page), 0,
                                      max_scroll);
            chat_drag_ = true;
            chat_drag_scroll0_ = chat_scroll_;
            chat_drag_y0_ = mouse.y;
          }
          return true;
        }
        // 点留言输入框 → 聚焦；点窗口别处 → 失焦
        const SDL_FRect edit{pos_.x + kEditX, pos_.y + kEditY, kEditW, kEditH};
        chat_input_.active = SDL_PointInRectFloat(&mouse, &edit);
        if (chat_input_.active) {
          return true;
        }
        // 已确认（锁定）后不能再改报价，但按钮仍要能点（CANCEL 必须可用）
        const int grid_count = my_locked_ ? 0 : kGridCols * kGridRows;
        // 点自己的格子：有物品就拿回手里，没物品且手里有背包物品就放进去
        for (int i = 0; i < grid_count; ++i) {
          SDL_FRect cell{pos_.x + kMyGridX + (i % kGridCols) * kCellW,
                         pos_.y + kMyGridY + (i / kGridCols) * kCellH, kCellW,
                         kCellH};
          if (!SDL_PointInRectFloat(&mouse, &cell)) {
            continue;
          }
          if (i < static_cast<int>(my_offers_.size())) {
            // 交易格里的物品不能再被选取/取回，点了也没反应
            return true;
          }
          if (!CursorGameInstance::cursor_hand_.has_value()) {
            return true;
          }
          {
            const auto hand = CursorGameInstance::cursor_hand_.value();
            if (hand.type == CursorGameInstance::CursorHandType::kPackage) {
              auto& pvec = PackageGameInstance::data_[hand.val];
              if (hand.sub_val >= pvec.size() || pvec[hand.sub_val]->id.empty()) {
                CursorGameInstance::cursor_hand_.reset();
                return true;
              }
              const int num = ItemGameInstance::LoadItemNum(pvec[hand.sub_val]);
              // 同一个背包格子只能放进交易格一次（不允许多次重复放同一物品）
              const bool dup = std::ranges::any_of(
                  my_offers_, [&](const TradeOffer& o) {
                    return o.tab == hand.val && o.index == hand.sub_val;
                  });
              if (dup) {
                // 同一件物品已经在交易格里了：直接丢弃这次拖拽（不播放不存在的音效）
                CursorGameInstance::cursor_hand_.reset();
                return true;
              }
              // 095 IsTradeBlockItem/IsQuestItem：封印与任务道具不能交易。
              if (ItemGameInstance::IsTradeBlockItem(pvec[hand.sub_val]->id)) {
                CursorGameInstance::cursor_hand_.reset();
                NoticeUiSystem::Close();
                NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
                NoticeUiSystem::notice_text_ =
                    WzResource::LoadMSString(u"tradeBlockItem");
                NoticeUiSystem::Open();
                return true;
              }
              // 飞镖当作整体交易：整组直接进交易格，不填数量。
              // 物品 id 可能是 "2070000" / "02070000" 等，先去掉前导 0 再判断。
              std::u16string sid = pvec[hand.sub_val]->id;
              while (!sid.empty() && sid.front() == u'0') {
                sid.erase(sid.begin());
              }
              const bool whole = sid.starts_with(u"207");
              CursorGameInstance::cursor_hand_.reset();
              if (num <= 1 || whole) {
                my_offers_.push_back(
                    {static_cast<uint8_t>(hand.val),
                     static_cast<uint32_t>(hand.sub_val),
                     static_cast<uint32_t>(num > 0 ? num : 1)});
                AudioGameInstance::PlayNow(u"UI.img/DragEnd");
                SendOffer();
              } else {
                // 可堆叠物品：先确认/输入交易数量
                OpenTradeCount(static_cast<uint8_t>(hand.val),
                               static_cast<uint32_t>(hand.sub_val), num);
              }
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
  // 返回 true 让事件链继续：AppEvent 里遇到 false 会 break，
  // 交易窗口开着时会把后面的 I（背包）等热键一起吃掉。
  return true;
}

}  // namespace sdlms
