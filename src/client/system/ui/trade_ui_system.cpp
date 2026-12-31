#include "src/client/system/ui/trade_ui_system.h"

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/text_game_instance.h"
#include "src/client/system/input/keyboard_input_system.h"
#include "src/client/system/input/input_system.h"
#include "src/client/system/logic/room_request_logic_system.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/render/character_render_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/component/scroll.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system/ui/package_ui_system.h"
#include "src/client/system/ui/tooltip_ui_system.h"
#include "src/client/system/ui/window_position_memory.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/freetype/freetype.h"
#include "src/common/request/client_request.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_render.h>
#include <wz/Node.h>
#include <wz/Property.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <optional>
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
// 交易格上限（maplegd ServerTrades.CELLS）
constexpr int kMaxCells = kGridCols * kGridRows;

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
constexpr int kChatMaxChars = 70;
// 留言滚动条（WZ: vector:scrollBar_lt=(543,23), scrollBarLength=214）
constexpr float kScrollX = 543.0f;
constexpr float kScrollY = 23.0f;
constexpr int32_t kScrollLen = 214;

constexpr float kEditX = 298.0f;
constexpr float kEditY = 250.0f;
constexpr float kEditW = 197.0f;
constexpr float kEditH = 19.0f;

// 窗口拖动条高度：按窗口顶部这一条窄边拖（maplegd TradeWindow.DRAG_HEIGHT）。
// 头顶 20px 里没有控件（第一个按钮在 y=48），所以拖拽不会和按钮抢点击。
constexpr float kDragHeight = 20.0f;
// tooltip 相对光标的偏移（和背包等窗口一致）
constexpr int kTooltipOffset = 15;

constexpr float kWarnX = 20.0f;
constexpr float kWarnY = 294.0f;
constexpr float kWarnW = 252.0f;
constexpr float kWarnH = 106.0f;

// 交易手续费：收币方按 5% 扣（maplegd
// ServerTrades.FEE_PERCENT，向下取整、无下限无档位， 与窗口里那段 "a 5% fee
// will be deducted" 的提示一致）。
constexpr uint64_t kFeePercent = 5;
// 按下 TRADE 之后等成交的上限：UDP 丢一个 step 4 就会永远等下去，兜底取消。
constexpr uint64_t kLockTimeoutMs = 15 * 1000;

uint64_t FeeOf(uint64_t amount) {
  return amount * kFeePercent / 100;
}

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

// 物品 id -> 背包页（与 PackageGameInstance::LoadItem 的分派一致）
int TabOfItemId(const std::u16string& id) {
  const auto type = ItemGameInstance::LoadItemType(id);
  if (type == u"Equip") {
    return static_cast<int>(ItemEnum::kEquip);
  }
  if (type == u"Consume") {
    return static_cast<int>(ItemEnum::kConsume);
  }
  if (type == u"Ins" || type == u"TamingMob") {
    return static_cast<int>(ItemEnum::kInstall);
  }
  if (type == u"Deco") {
    return static_cast<int>(ItemEnum::kDeco);
  }
  if (type == u"Cash" || type == u"Pet" || type == u"Special") {
    return static_cast<int>(ItemEnum::kCash);
  }
  return static_cast<int>(ItemEnum::kEtc);
}

std::polymorphic<GameItem> EmptyItem() {
  return std::polymorphic<GameItem>(GameItem{});
}

// 读 info/<key> 的整数（缺字段返回 0）
int ReadInfoInt(const std::u16string& id, const char16_t* key) {
  auto* info = ItemGameInstance::LoadItemInfo(id, 0);
  if (info == nullptr) {
    return 0;
  }
  auto* node = info->get_child(key);
  if (node == nullptr || node->type != wz::Type::Int) {
    return 0;
  }
  return static_cast<wz::Property<int>*>(node)->get();
}

// 一物一件（item.info/only）：只能持有一件的道具（maplegd is_tradable
// 之外的第二道闸）。
bool IsOnlyItem(const std::u16string& id) {
  return ReadInfoInt(id, u"only") != 0;
}

bool PackageHasItemId(const std::u16string& id) {
  for (auto& page : PackageGameInstance::data_) {
    for (auto& itm : page) {
      if (!itm->id.empty() && itm->id == id) {
        return true;
      }
    }
  }
  return false;
}

// 交易格里的物品对象 ->
// 网络包（带上卷轴与到期时间，过期道具不能过一手就变永久）
fbs::ItemUnionUnion ToUnion(std::polymorphic<GameItem>& item) {
  fbs::ItemUnionUnion u;
  if (item->id.empty()) {
    return u;
  }
  if (item->type == ItemEnum::kEquip) {
    fbs::EquipT et;
    et.equip_id = std::stoi(std::string{item->id.begin(), item->id.end()});
    et.expire = item->expire;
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
    it.item_num =
        static_cast<uint32_t>(std::max(1, ItemGameInstance::LoadItemNum(item)));
    it.expire = item->expire;
    u.Set(it);
  }
  return u;
}

// 网络包 -> 物品对象（与 ToUnion 对称）
std::polymorphic<GameItem> FromUnion(const fbs::ItemUnionUnion& u) {
  if (u.type == fbs::ItemUnion_Equip) {
    auto* et = u.AsEquip();
    if (et == nullptr) {
      return EmptyItem();
    }
    GameEquipItem e;
    e.id = Id8(static_cast<int>(et->equip_id));
    e.expire = et->expire;
    for (auto& sc : et->scroll) {
      if (sc != nullptr) {
        e.scroll.push_back({Id8(static_cast<int>(sc->scroll_id)), sc->success});
      }
    }
    return std::polymorphic<GameItem>(std::in_place_type<GameEquipItem>, e);
  }
  if (u.type == fbs::ItemUnion_Item) {
    auto* it = u.AsItem();
    if (it == nullptr) {
      return EmptyItem();
    }
    auto item = ItemGameInstance::LoadItem(Id8(static_cast<int>(it->item_id)),
                                           it->item_num);
    item->expire = it->expire;
    return item;
  }
  return EmptyItem();
}

// 目标页里找能容纳 num 个 id 的位置（不动真背包，只做可行性判断）
bool TrialPlace(std::vector<std::polymorphic<GameItem>>& page, int slot_count,
                const std::u16string& id, int num) {
  const int slot_max = std::max(1, ItemGameInstance::LoadSlotMax(id));
  const auto type = ItemGameInstance::LoadItemType(id);
  const bool stackable = type == u"Consume" || type == u"Etc" ||
                         type == u"Cash" || type == u"Pet" ||
                         type == u"Special";
  const int limit = std::min(slot_count, static_cast<int>(page.size()));
  if (!stackable) {
    for (int i = 0; i < limit; ++i) {
      if (page[i]->id.empty()) {
        page[i] = ItemGameInstance::LoadItem(id, 1);
        return true;
      }
    }
    return false;
  }
  int need = num;
  // 先并入同 id 未满的堆
  for (int i = 0; i < limit && need > 0; ++i) {
    if (page[i]->id != id) {
      continue;
    }
    const int have = ItemGameInstance::LoadItemNum(page[i]);
    const int add = std::clamp(slot_max - have, 0, need);
    if (add > 0) {
      ItemGameInstance::SetItemNum(page[i], have + add);
      need -= add;
    }
  }
  // 再占空格
  for (int i = 0; i < limit && need > 0; ++i) {
    if (!page[i]->id.empty()) {
      continue;
    }
    const int add = std::min(slot_max, need);
    page[i] = ItemGameInstance::LoadItem(id, static_cast<uint32_t>(add));
    need -= add;
  }
  return need <= 0;
}

// 能不能把把 payload + meso 全收下（maplegd _check_receive）。
// 失败时 `no_space_type` 填上"放不下的那一页"，调用方据此弹对应页签的
// 「格子空间不足」；金币超上限 / 一物一件重复这类失败不填，仍走通用文案。
bool CanReceive(const std::vector<fbs::ItemUnionUnion>& payload,
                uint64_t meso, std::optional<ItemEnum>* no_space_type) {
  if (PackageGameInstance::meso_ + meso > kMesoMax) {
    return false;
  }
  auto trial = PackageGameInstance::data_;  // polymorphic 值语义：深拷贝
  std::vector<std::u16string> seen;
  for (const auto& u : payload) {
    auto item = FromUnion(u);
    if (item->id.empty()) {
      continue;
    }
    if (IsOnlyItem(item->id)) {
      if (PackageHasItemId(item->id) || std::ranges::contains(seen, item->id)) {
        return false;
      }
    }
    seen.push_back(item->id);
    const int tab = TabOfItemId(item->id);
    const int num = std::max(1, ItemGameInstance::LoadItemNum(item));
    if (!TrialPlace(trial[tab], PackageGameInstance::GetSlotCount(tab),
                    item->id, num)) {
      if (no_space_type != nullptr) {
        *no_space_type = static_cast<ItemEnum>(tab);
      }
      return false;
    }
  }
  return true;
}

void ShowNotice(const std::u16string& text, bool close_trade) {
  NoticeUiSystem::Close();
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
  NoticeUiSystem::close_trade_with_notice_ = close_trade;
  NoticeUiSystem::notice_text_ = text;
  NoticeUiSystem::Open();
}

void PlayClick() {
  AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
}

// 成交时把一件收到的物品放进去：先按正常规则，放不下再往隐藏格塞，绝不丢件。
void LandItem(std::polymorphic<GameItem>& item) {
  if (item->id.empty()) {
    return;
  }
  if (PackageGameInstance::AddItem(item).has_value()) {
    return;
  }
  const int tab = TabOfItemId(item->id);
  for (auto& slot : PackageGameInstance::data_[tab]) {
    if (slot->id.empty()) {
      slot = item;
      return;
    }
  }
  for (auto& page : PackageGameInstance::data_) {
    for (auto& slot : page) {
      if (slot->id.empty()) {
        slot = item;
        return;
      }
    }
  }
}

// 把一件物品放回玩家手里：优先原槽位，其次正常入包，最后塞隐藏格。
void PutBack(std::polymorphic<GameItem>& item, uint8_t src_tab,
             uint32_t src_index) {
  if (item->id.empty()) {
    return;
  }
  if (src_tab < PackageGameInstance::data_.size()) {
    auto& vec = PackageGameInstance::data_[src_tab];
    if (src_index < vec.size() && vec[src_index]->id.empty()) {
      vec[src_index] = item;
      return;
    }
  }
  LandItem(item);
}

// 参考图里的三条防骗提示（文案在 sdlMS.wz 的 trade2/*，首次使用时读取）
constexpr size_t kWarningLineCount = 8;

const std::u16string* WarningLines() {
  static const std::u16string kLines[] = {
      WzResource::LoadMSString(u"trade2/t0",
                               u"When trading mesos, beware of fraud."),
      WzResource::LoadMSString(u"trade2/t1",
                               u"Exchanging in-game assets or services"),
      WzResource::LoadMSString(u"trade2/t2",
                               u"for cash, gift cards or physical goods"),
      WzResource::LoadMSString(u"trade2/t3",
                               u"violates the EULA and may result in"),
      WzResource::LoadMSString(u"trade2/t4",
                               u"a permanent ban. Resulting losses"),
      WzResource::LoadMSString(u"trade2/t5", u"cannot be restored."),
      WzResource::LoadMSString(u"trade2/t6", u"Please be aware that a 5% fee"),
      WzResource::LoadMSString(u"trade2/t7",
                               u"will be deducted from meso transactions."),
  };
  return kLines;
}

}  // namespace

SDL_FPoint TradeUiSystem::LoadWh() {
  return SDL_FPoint{567, 422};
}

bool TradeUiSystem::CursorIn() {
  auto [w, h] = LoadWh();
  auto& mouse = Window::mouse_pos_;
  SDL_FRect pos_rect{pos_.x, pos_.y, w, h};
  if (!SDL_PointInRectFloat(&mouse, &pos_rect)) {
    return false;
  }
  // maplegd TradeWindow._has_point：警告区右下那块是透空的（不在窗口的处理
  // 范围内），鼠标要能穿过去点到压在下面的背包等窗口，并把它们抬到最上面。
  // 之前这里按整块 567×422 算，交易窗开着就把下面的窗口全挡住了。
  if (mouse.x - pos_.x >= kWarnX + kWarnW - 1.0f &&
      mouse.y - pos_.y >= kWarnY) {
    return false;
  }
  return true;
}

void TradeUiSystem::CloseVisual() {
  const bool was_open = std::ranges::contains(System::render_systems_, &Render);
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  // 关窗时还停在留言框里：结束输入法会话，别把 IME 留在开着的状态。
  chat_input_.Close();
  if (was_open) {
    // 交易窗口不是模态框：它只锁「人物输入」，关窗时把锁还回去（其它界面
    // 一直是能用的，这里不用动）。
    InputSystem::UnlockCharacterInput();
  }
  other_id_ = 0;
  trade_id_ = 0;
  seq_ = 0;
  waiting_ = false;
  partner_joined_ = false;
  partner_left_ = false;
  my_locked_ = false;
  other_locked_ = false;
  lock_time_ = 0;
  open_map_id_ = 0;
  settled_ = false;
  drag_ = std::nullopt;
  // 交易期间 InputSystem::HandleActionInput 会直接丢弃按键事件，残留的方向键
  // 收不到 key-up；关闭时清空，避免人物一直朝某个方向走。
  KeyboardInputSystem::Reset();
  if (was_open) {
    PlayClick();
  }
}

void TradeUiSystem::Close() {
  // 关窗 = 这单作废：押在交易里的东西全部还回去（离身模型的回滚点）。
  ReturnOffers();
  pending_return_ = false;
  pending_until_ = 0;
  self_cancel_ = false;
  CloseVisual();
}

void TradeUiSystem::Open() {
  const bool was_open = std::ranges::contains(System::render_systems_, &Render);
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    auto wh = LoadWh();
    auto& camera = CameraGameInstance::camera_;
    // 位置只在本次运行内记住（不落盘）：拖过位置再打开回到上次的位置，
    // 第一次打开放在屏幕正中。
    if (auto last = WindowPositionMemory::Load(&Render, wh.x, wh.y)) {
      pos_ = *last;
    } else {
      pos_.x = (camera.w - wh.x) / 2;
      pos_.y = (camera.h - wh.y) / 2;
    }

    CharacterLogicSystem::ResetUiPreview(other_);
    CharacterLogicSystem::RunStandAction(other_);
    other_.flip = 0;

    self_preview_ = CharacterGameInstance::self_;
    CharacterLogicSystem::ResetUiPreview(self_preview_);
    CharacterLogicSystem::RunStandAction(self_preview_);
    self_preview_.flip = 0;

    // Open() 也可能直接盖掉一单还没关干净的交易：先把东西还回去再清状态。
    pending_return_ = false;
    pending_until_ = 0;
    self_cancel_ = false;
    ReturnOffers();
    SetOtherPayload({});
    other_meso_ = 0;
    my_locked_ = false;
    other_locked_ = false;
    lock_time_ = 0;
    other_locked_ = false;
    waiting_ = false;
    partner_joined_ = false;
    partner_left_ = false;
    settled_ = false;
    seq_ = 0;
    open_map_id_ = SceneSystemInstance::map_id_;
    messages_.clear();
    chat_scroll_ = 0;
    chat_drag_ = false;
    chat_input_.text.clear();
    chat_input_.composition.clear();
    chat_input_.cur = 0;
    chat_input_.cur_next.reset();
    chat_input_.max_size = kChatMaxChars;
    chat_input_.font_size = 12;
    chat_input_.font_color = {20, 20, 20, 255};
    // 光标改成黑色，方便在白色输入框里看清
    chat_input_.cur_color = {0, 0, 0, 255};
    chat_input_.y_offset = -4;  // 素材输入条比 r 高，整体上移 4px 居中
    chat_input_.Close();
    chat_input_.disable = false;
    // 和状态栏 / 聊天室的输入框一样只开 IME：Active() 会调 SDL_StartTextInput，
    // 字符（含中文）走 SDL 的 TEXT_INPUT；同时开 kLetter 等会让按键兜底再插一遍。
    chat_input_.type.reset();
    chat_input_.type.set(TextInput::kIme);
    UpdateChatInputRect();

    // 打开交易时清掉按键状态：交易期间按键事件被 InputSystem 丢弃，
    // 走路中打开交易后松开方向键不会收到 key-up，人物会一直朝那个方向走。
    KeyboardInputSystem::Reset();

    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
    if (!was_open) {
      // 交易窗口**不是**模态框（不设 modal_overlay_，其它窗口/热键照常能用），
      // 它只把人物的键盘/鼠标指令锁住。
      InputSystem::LockCharacterInput();
      PlayClick();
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

bool TradeUiSystem::IsOpen() {
  return std::ranges::contains(System::render_systems_, &Render);
}

bool TradeUiSystem::ChatFocused() {
  return IsOpen() && chat_input_.active;
}

bool TradeUiSystem::CanOffer() {
  // maplegd TradeWindow.can_offer：对方在场 + 自己没按过 TRADE。
  // 邀请还没被接受的阶段（waiting_）不算"在场"，否则报价会在服务端建对时被清空。
  return IsOpen() && partner_joined_ && !partner_left_ && other_id_ != 0 &&
         !my_locked_;
}

void TradeUiSystem::RenderBackgrnd() {
  static auto backgrnd = WzResource::LoadTexture(
      WzResource::ui_->find(u"Trade.img/TradingRoom/backgrnd"));
  SDL_FRect pos_rect{pos_.x, pos_.y, static_cast<float>(backgrnd->w),
                     static_cast<float>(backgrnd->h)};
  Window::Render(backgrnd, nullptr, &pos_rect);
}

void TradeUiSystem::RenderGrids() {
  // 自己的物品格：直接画交易格里那份离身持有的物品（和背包已经没有关系了）
  for (int i = 0; i < static_cast<int>(my_offers_.size()) && i < kMaxCells;
       ++i) {
    auto& o = my_offers_[i];
    if (o.item->id.empty()) {
      continue;
    }
    auto* tex = LoadItemIconById(o.item->id);
    if (tex == nullptr) {
      continue;
    }
    float x = pos_.x + kMyGridX + (i % kGridCols) * kCellW;
    float y = pos_.y + kMyGridY + (i / kGridCols) * kCellH;
    SDL_FRect r{x + (kCellW - tex->w) / 2, y + (kCellH - tex->h) / 2,
                static_cast<float>(tex->w), static_cast<float>(tex->h)};
    Window::Render(tex, nullptr, &r);
    // 数量渲染直接用背包那套（Basic.img/ItemNo 数字贴图）
    const int num = ItemGameInstance::LoadItemNum(o.item);
    if (num > 1) {
      PackageUiSystem::RenderNumber(num, static_cast<int>(x) + 1,
                                    static_cast<int>(y) + 20);
    }
  }

  // 对方的物品格
  for (int i = 0; i < static_cast<int>(other_payload_.size()) && i < kMaxCells;
       ++i) {
    const auto& u = other_payload_[i];
    std::u16string id;
    uint32_t num = 1;
    if (u.type == fbs::ItemUnion_Item) {
      auto* it = u.AsItem();
      if (it != nullptr) {
        id = Id8(static_cast<int>(it->item_id));
        num = it->item_num;
      }
    } else if (u.type == fbs::ItemUnion_Equip) {
      auto* et = u.AsEquip();
      if (et != nullptr) {
        id = Id8(static_cast<int>(et->equip_id));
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
    if (num > 1) {
      PackageUiSystem::RenderNumber(num, static_cast<int>(x) + 1,
                                    static_cast<int>(y) + 20);
    }
  }

  // 对方确认了：对方的格子也盖一层白色遮罩（双方都能看到确认状态）
  if (other_locked_) {
    SDL_FRect o{pos_.x + kOtherGridX, pos_.y + kOtherGridY, kMyGridW, kMyGridH};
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
  if (waiting_ || partner_left_) {
    // 对方还没进来 / 已经走了：只画自己
    self_preview_.pos.x =
        static_cast<float>(static_cast<int>(camera.x + pos_.x + kMyAvatarX));
    self_preview_.pos.y =
        static_cast<float>(static_cast<int>(camera.y + pos_.y + kMyAvatarY));
    CharacterRenderSystem::RenderCharacter(self_preview_);
    return;
  }
  // 左边（对方）的人物翻转朝向右边，和 095 交易窗一致
  other_.flip = 1;
  other_.pos.x =
      static_cast<float>(static_cast<int>(camera.x + pos_.x + kOtherAvatarX));
  other_.pos.y =
      static_cast<float>(static_cast<int>(camera.y + pos_.y + kOtherAvatarY));
  CharacterRenderSystem::RenderCharacter(other_);
  // 自己朝左（不翻转）
  self_preview_.flip = 0;
  self_preview_.pos.x =
      static_cast<float>(static_cast<int>(camera.x + pos_.x + kMyAvatarX));
  self_preview_.pos.y =
      static_cast<float>(static_cast<int>(camera.y + pos_.y + kMyAvatarY));
  CharacterRenderSystem::RenderCharacter(self_preview_);
}

void TradeUiSystem::RenderNames() {
  Freetype::LoadSize(12);
  Freetype::LoadColor(255, 255, 255, 255);
  auto draw_centered = [&](const std::u16string& name, float plate_x,
                           float plate_y, float plate_w, float plate_h) {
    const float w = Freetype::LoadW(name);
    Freetype::DrawLine(
        name, std::round(plate_x + (plate_w - w) / 2.0f),
        std::round(plate_y + (plate_h - 12.0f) / 2.0f - 4.0f));
  };
  if (waiting_ || partner_left_) {
    // 对方缺席：只画名牌底板，不写字
    SDL_FRect plate{pos_.x + kOtherNameX, pos_.y + kOtherNameY, kNameW, kNameH};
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
  Freetype::LoadSize(12);
  Freetype::LoadColor(30, 30, 30, 255);
  const float text_y =
      std::round(pos_.y + kOtherMesoY + (kMesoH - 12.0f) / 2.0f - 4.0f);
  {
    // 金币显示用千位分隔，规则和背包一致
    auto t = TextGameInstance::LoadU16str(
        TextGameInstance::FormatWithCommas(other_meso_).c_str());
    Freetype::DrawLine(
        t, std::round(pos_.x + kOtherMesoX + kMesoW - 8 - Freetype::LoadW(t)),
        text_y);
  }
  {
    auto t = TextGameInstance::LoadU16str(
        TextGameInstance::FormatWithCommas(my_meso_).c_str());
    Freetype::DrawLine(
        t, std::round(pos_.x + kMyMesoX + kMesoW - 8 - Freetype::LoadW(t)),
        text_y);
  }
}

void TradeUiSystem::RenderWarning() {
  static auto icon = WzResource::LoadTexture(
      WzResource::ui_->find(u"Trade.img/TradeWarning/icon"));
  Freetype::LoadSize(12);
  float y = pos_.y + kWarnY + 3;
  const std::u16string* warning_lines = WarningLines();
  for (size_t i = 0; i < kWarningLineCount; ++i) {
    const std::u16string& line = warning_lines[i];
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
  chat_scroll_ = std::clamp(chat_scroll_, 0, max_scroll);
  // Scroll 的 val 就是第一行可见行（0 = 最旧）。之前传的是
  // max_scroll - chat_scroll_（反的），画出来的拇指和聊天内容对不上。
  Scroll scroll(static_cast<uint32_t>(chat_scroll_),
                static_cast<uint32_t>(std::max(total, kChatMaxLines)),
                kScrollLen, static_cast<uint32_t>(kChatMaxLines));
  scroll.pos = {std::floor(pos_.x + kScrollX), std::floor(pos_.y + kScrollY)};
  scroll.top = CursorGameInstance::cursor_ui_ == Render;
  scroll.Render();
}

// ---------------------------------------------------------------- 报价（离身）

std::u16string TradeUiSystem::DecodeChat(const std::string& utf8) {
  return TextGameInstance::LoadU16str(utf8.c_str());
}

void TradeUiSystem::PushChatMessage(const std::u16string& name,
                                    const std::u16string& text) {
  // 折行宽度按 12px 字号量（和 Render 里聊天文字同一档），右边留 6px：
  // 聊天栏是 kChatX..kChatX+kChatW，文字起点还要 +2 缩进，再往右就是滚动条。
  Freetype::LoadSize(12);
  const float max_w = kChatW - 6.0f;
  const std::u16string full =
      name.empty() ? text : name + u" : " + text;
  std::u16string line;
  for (const char16_t c : full) {
    if (c == u'\n') {
      messages_.push_back(line);
      line.clear();
      continue;
    }
    // 逐字加进来量整行宽度（Freetype::LoadCharW 是私有的，LoadW 有宽度缓存，
    // 一条留言百来个字也就几千次查表）。
    // line 为空时不判宽：单个超宽字符也得放下，否则会丢掉或被卡死。
    if (!line.empty() && Freetype::LoadW(line + c) > max_w) {
      messages_.push_back(line);
      line.clear();
    }
    line.push_back(c);
  }
  if (!line.empty()) {
    messages_.push_back(line);
  }
  // 折行后一条留言可能占好几行：不跟到底的话，对方发来的长留言会整个藏在
  // 可见区下面（滚动位置还停在上一屏），看起来像"没收到"。
  chat_scroll_ = std::max(0, static_cast<int>(messages_.size()) - kChatMaxLines);
}

std::string TradeUiSystem::EncodeChat(const std::u16string& text) {
  return TextGameInstance::LoadU8str(text);
}

void TradeUiSystem::SetOtherPayload(
    std::vector<fbs::ItemUnionUnion>&& payload) {
  other_payload_ = std::move(payload);
  // 不做解码：对方每改一次报价都会走到这里，整份列表解一遍纯属浪费
  //（decode 要查 WZ）。真正需要道具对象（画 tooltip、成交落地）时才按件解，
  // 见 OtherItem()。
  other_items_.clear();
}

TradeUiSystem::OfferItemPtr TradeUiSystem::OtherItem(size_t index) {
  if (index >= other_payload_.size()) {
    return nullptr;
  }
  if (other_items_.size() < other_payload_.size()) {
    other_items_.resize(other_payload_.size());
  }
  auto& slot = other_items_[index];
  if (!slot.has_value()) {
    // 还没解过：解一次并缓存（成交落地和 tooltip 共用这一份）。
    slot = FromUnion(other_payload_[index]);
  }
  return (*slot)->id.empty() ? nullptr : &(*slot);
}

void TradeUiSystem::SendOffer() {
  if (other_id_ == 0) {
    return;
  }
  fbs::ClientCharacterTradeT ct;
  ct.to_id = other_id_;
  ct.trade_id = trade_id_;
  ct.step = 10;
  ct.meso = my_meso_;
  ct.seq = ++seq_;
  for (auto& o : my_offers_) {
    if (o.item->id.empty()) {
      continue;
    }
    ct.payload.push_back(ToUnion(o.item));
  }
  // 走统一出口：编号 + 没等到服务端回执就同号重发（seq 不变）。
  RoomRequestLogicSystem::SendTrade(ct);
}

void TradeUiSystem::ReturnOffers() {
  for (auto& o : my_offers_) {
    std::polymorphic<GameItem> item = o.item;
    PutBack(item, o.src_tab, o.src_index);
  }
  my_offers_.clear();
  // 金币原样还回钱包：这是自己的钱，允许回到上限以上（maplegd _return_all）
  if (my_meso_ > 0) {
    PackageGameInstance::meso_ += my_meso_;
    my_meso_ = 0;
  }
}

bool TradeUiSystem::TakeOffer(uint8_t tab, uint32_t index, uint32_t count) {
  if (!CanOffer()) {
    return false;
  }
  if (static_cast<int>(my_offers_.size()) >= kMaxCells) {
    return false;  // 3x3 满格（maplegd the_tenth_item_finds_no_cell）
  }
  if (tab >= PackageGameInstance::data_.size()) {
    return false;
  }
  auto& vec = PackageGameInstance::data_[tab];
  if (index >= vec.size() || vec[index]->id.empty()) {
    return false;
  }
  auto& src = vec[index];
  const int have = std::max(1, ItemGameInstance::LoadItemNum(src));
  const bool whole = static_cast<ItemEnum>(tab) == ItemEnum::kEquip ||
                     static_cast<ItemEnum>(tab) == ItemEnum::kDeco ||
                     static_cast<ItemEnum>(tab) == ItemEnum::kInstall ||
                     have <= 1 || ItemGameInstance::IsRechargeable(src->id) ||
                     count >= static_cast<uint32_t>(have);

  TradeOffer offer;
  offer.src_tab = tab;
  offer.src_index = index;
  offer.item = src;  // 拷一份
  if (whole) {
    ItemGameInstance::SetItemNum(offer.item, have);
    src = EmptyItem();  // 整格摘走
  } else {
    ItemGameInstance::SetItemNum(offer.item, static_cast<int>(count));
    ItemGameInstance::DecItemNum(src, static_cast<int>(count));
  }
  my_offers_.push_back(std::move(offer));
  AudioGameInstance::PlayNow(u"UI.img/DragEnd");
  SendOffer();
  return true;
}

void TradeUiSystem::SetMesoOffer(uint64_t want) {
  if (!CanOffer()) {
    return;
  }
  // 先把上一次报价还回钱包，再按新数额扣（离身：钱包里的钱才是"手上的钱"）
  PackageGameInstance::meso_ += my_meso_;
  my_meso_ = 0;
  const uint64_t amount =
      std::min<uint64_t>({want, PackageGameInstance::meso_, kMesoMax});
  PackageGameInstance::meso_ -= amount;
  my_meso_ = amount;
  SendOffer();
}

void TradeUiSystem::OpenTradeCount(uint8_t tab, uint32_t index, int max_num) {
  if (max_num <= 0) {
    return;
  }
  NoticeUiSystem::Close();
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kStorageCount;
  NoticeUiSystem::close_trade_with_notice_ = false;
  NoticeUiSystem::notice_text_ =
      WzResource::LoadMSString(u"tradeEnterCountPrefix") +
      ToU16(static_cast<uint64_t>(max_num)) +
      WzResource::LoadMSString(u"tradeEnterCountSuffix");
  NoticeUiSystem::number_value_ = static_cast<uint64_t>(max_num);
  NoticeUiSystem::on_confirm_ = [tab, index, max_num] {
    // 对话框挂着的这段时间里交易可能已经结束/换人：落地前再查一遍
    if (!TradeUiSystem::CanOffer()) {
      return;
    }
    const uint64_t v = NoticeUiSystem::LoadInputNumber();
    const uint32_t cnt =
        static_cast<uint32_t>(std::clamp<uint64_t>(v, 1, max_num));
    TradeUiSystem::TakeOffer(tab, index, cnt);
  };
  NoticeUiSystem::Open();
}

bool TradeUiSystem::OfferPackageItem(uint8_t tab, uint32_t index) {
  if (!CanOffer()) {
    return false;
  }
  if (tab >= PackageGameInstance::data_.size()) {
    return false;
  }
  auto& vec = PackageGameInstance::data_[tab];
  if (index >= vec.size() || vec[index]->id.empty()) {
    return false;
  }
  if (static_cast<int>(my_offers_.size()) >= kMaxCells) {
    ShowNotice(
        WzResource::LoadMSString(u"tradeCellFull", u"Trade window is full."),
        false);
    return false;
  }
  const auto& id = vec[index]->id;
  if (ItemGameInstance::IsTradeBlockItem(id)) {
    CursorGameInstance::cursor_hand_ = std::nullopt;
    ShowNotice(WzResource::LoadMSString(u"tradeBlockItem"), false);
    return false;
  }
  const int num = std::max(1, ItemGameInstance::LoadItemNum(vec[index]));
  // 飞镖/子弹（207xxxx/233xxxx）当整体交易：整组直接进交易格，不填数量。
  const bool whole = ItemGameInstance::IsRechargeable(id);
  if (num <= 1 || whole) {
    return TakeOffer(tab, index, static_cast<uint32_t>(num));
  }
  OpenTradeCount(tab, index, num);
  return true;
}

void TradeUiSystem::EventMesoInput() {
  if (!CanOffer()) {
    return;
  }
  // 095：点金币图标弹出输入框，键入金额（默认填当前已押的数额，0 = 没押）
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kStorageCount;
  NoticeUiSystem::close_trade_with_notice_ = false;
  NoticeUiSystem::notice_text_ = WzResource::LoadMSString(u"tradeEnterMeso");
  NoticeUiSystem::number_value_ = my_meso_;
  NoticeUiSystem::on_confirm_ = [] {
    if (!TradeUiSystem::CanOffer()) {
      return;
    }
    TradeUiSystem::SetMesoOffer(NoticeUiSystem::LoadInputNumber());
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
  const std::u16string text = chat_input_.text;
  fbs::ClientCharacterTradeT ct;
  ct.to_id = other_id_;
  ct.trade_id = trade_id_;
  ct.seq = ++seq_;
  ct.step = 11;
  // 留言走 UTF-8（逐字节截断会把中文/韩文变成乱码）
  ct.msg = EncodeChat(text);
  ClientRequest::SendToHost(ct);
  // PushChatMessage 会按栏宽折行并把滚动位置跟到底部。
  PushChatMessage(CharacterGameInstance::self_.name, text);
  chat_input_.text.clear();
  chat_input_.composition.clear();
  chat_input_.cur = 0;
  chat_input_.cur_next.reset();
}

std::u16string TradeUiSystem::RefusalText(uint8_t reason,
                                          const fbs::PlayerT* player) {
  std::u16string who;
  if (player != nullptr && player->character != nullptr) {
    who.assign(player->character->name.begin(), player->character->name.end());
  }
  auto with_name = [&who](std::u16string pattern) {
    const auto pos = pattern.find(u"%s");
    if (pos == std::u16string::npos) {
      return pattern;
    }
    pattern.replace(pos, 2, who);
    return pattern;
  };
  switch (reason) {
    case 1: {  // kReasonNotFound
      return WzResource::LoadMSString(u"tradeNotFound",
                                      u"Unable to find the character.");
    }
    case 2: {  // kReasonBusy
      return with_name(WzResource::LoadMSString(
          u"tradeBusy", u"'%s' is doing something else right now."));
    }
    case 4: {  // kReasonNotAccepting
      return with_name(WzResource::LoadMSString(
          u"tradeNotAccepting",
          u"'%s' is currently not accepting any invitation."));
    }
    case 5: {  // kReasonLater
      return WzResource::LoadMSString(u"tradeInviteLater",
                                      u"Please invite later.");
    }
    default: {  // kReasonDeclined
      return WzResource::LoadMSString(u"tradeRejected");
    }
  }
}

// ---------------------------------------------------------------- 结算

void TradeUiSystem::ApplyTrade(uint64_t trade_id) {
  // 幂等 + 归属校验：UDP 可能重复/迟到送达，没有这两道闸就会重复加物品。
  // pending_return_ = 自己已经按了取消、但还在宽限期内：这时仍然照常结算，
  // 因为服务端已经按"成交"把同一份报价发给了对方（见 CancelAndClose）。
  const bool reconciling =
      pending_return_ && trade_id != 0 && trade_id == trade_id_;
  if ((!IsOpen() && !reconciling) || settled_) {
    return;
  }
  if (trade_id != 0 && trade_id_ != 0 && trade_id != trade_id_) {
    return;
  }
  settled_ = true;
  pending_return_ = false;
  // 收币方按 5% 手续费结算（出币方全额支出，差额销毁）。
  const uint64_t received_meso = other_meso_ - FeeOf(other_meso_);
  // 这一步**不做"失败就不成交"**：服务端已经把成交决定发出去了，对方那一份
  // 的 step 4
  // 里带着我的报价，它会照常落地。此时我若拒收，我的东西既回了我的包、
  // 又进了对方的包 =
  // 复制。空间/一物一件/金币上限一律在确认前（EventButtonTrade）
  // 预检拦下，这里只负责"能塞就塞，绝不丢件"。
  for (size_t i = 0; i < other_payload_.size(); ++i) {
    auto* item = OtherItem(i);
    if (item == nullptr) {
      continue;
    }
    LandItem(*item);
  }
  PackageGameInstance::meso_ =
      std::min<uint64_t>(PackageGameInstance::meso_ + received_meso, kMesoMax);
  my_offers_.clear();
  other_payload_.clear();
  other_items_.clear();
  my_meso_ = 0;
  other_meso_ = 0;
  my_locked_ = false;
  other_locked_ = false;
  // 095：交易成功提示
  ShowNotice(WzResource::LoadMSString(u"tradeSuccess"), false);
  Close();
}

void TradeUiSystem::CancelAndClose() {
  if (other_id_ != 0) {
    fbs::ClientCharacterTradeT ct;
    ct.to_id = other_id_;
    ct.trade_id = trade_id_;
    ct.seq = ++seq_;
    ct.step = 3;
    ClientRequest::SendToHost(ct);
  }
  // 先不把押金还回去：取消包和"对方成交"包在 UDP 上可能交叉，
  // 若这里就退还，对方那边又照常收下我的报价 → 复制。
  // 等服务端对这条取消的回执（step 5，见 server_trade_instance 的 case 3）：
  // 收到就立刻退（HandleServer case 5），不用等宽限期；回执丢了才由
  // Run() 的 1.5 秒兜底把东西还回来。
  const bool hold = !my_offers_.empty() || my_meso_ > 0;
  const uint64_t keep_trade_id = trade_id_;
  CloseVisual();
  self_cancel_ = true;
  pending_until_ = Window::dt_now_ + 1500;
  // 单号留到宽限期结束：服务端回执/重复事件靠它去重（见 HandleServer 的
  // event_seq 检查）。
  trade_id_ = keep_trade_id;
  if (hold) {
    pending_return_ = true;
  } else {
    ReturnOffers();
  }
}

void TradeUiSystem::CloseOnPartnerCancel() {
  // 已经结算完（step 4 先到、取消后到）：什么都别做，东西已经落地了。
  if (settled_) {
    return;
  }
  // 这是服务端发来的取消通知（step 5）：服务端已经把房间撤了，不会再成交。
  // 押金直接退回，不用再等宽限期（之前要白等 1.5 秒，感觉东西回来得很慢）。
  const uint64_t keep_trade_id = trade_id_;
  CloseVisual();
  ReturnOffers();
  pending_return_ = false;
  self_cancel_ = false;
  // 单号留到宽限期结束：这段时间里重复/迟到的 step 4 / step 5 还要靠它
  // 走 HandleServer 的 event_seq 去重，不能被当成新事件再弹一次提示。
  trade_id_ = keep_trade_id;
  pending_until_ = Window::dt_now_ + 1500;
}

void TradeUiSystem::RunGuards() {
  // 死亡 / 换图：095 与 maplegd 都是直接关房（on_left_map / dying）
  if (CharacterStatGameInstance::GetHp() <= 0 ||
      (open_map_id_ != 0 && SceneSystemInstance::map_id_ != open_map_id_)) {
    CancelAndClose();
    return;
  }
  // 对方已经不在本图（走了/掉线）：交易不再成立
  if (partner_joined_ && !partner_left_ && other_id_ != 0 &&
      !CharacterGameInstance::others_.contains(other_id_)) {
    CancelAndClose();
    return;
  }
  // 按下 TRADE 后长时间等不到成交（step 4 丢包）：兜底取消，别把人永久锁住
  if (my_locked_ && lock_time_ != 0 &&
      Window::dt_now_ > lock_time_ + kLockTimeoutMs) {
    CancelAndClose();
    return;
  }
  // 发出去的邀请一直没有回执（OPENED / REFUSED 都丢了）：服务端那边邀请 30 秒
  // 就过期了，客户端照着收掉窗口，别让它一直悬着。
  if (waiting_ && waiting_until_ != 0 &&
      Window::dt_now_ > waiting_until_) {
    waiting_ = false;
    waiting_until_ = 0;
    CancelAndClose();
    return;
  }
}

// ---------------------------------------------------------------- 渲染/交互

bool TradeUiSystem::Run() {
  const uint64_t now = Window::dt_now_;
  // 取消后的宽限期到了：服务端回执一直没来，把押金退回去并清掉等待状态。
  if (pending_until_ != 0 && now > pending_until_) {
    pending_until_ = 0;
    self_cancel_ = false;
    if (pending_return_) {
      pending_return_ = false;
      ReturnOffers();
    }
    trade_id_ = 0;
  }
  if (IsOpen()) {
    RunGuards();
  }
  return true;
}

bool TradeUiSystem::Render() {
  RenderBackgrnd();
  RenderAvatars();
  RenderNames();
  RenderGrids();
  RenderMeso();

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
  // tooltip 画在最上层（压在窗口、按钮之上）
  RenderTooltip();
  return true;
}

void TradeUiSystem::RenderTooltip() {
  // 只在这扇窗是光标下最上层时显示（别把提示框画到别的窗口上）
  if (CursorGameInstance::cursor_ui_ != Render) {
    return;
  }
  if (CursorGameInstance::cursor_hand_.has_value()) {
    return;  // 手里抓着东西时不显示（图标已经跟着光标走，和背包一致）
  }
  const auto& mouse = Window::mouse_pos_;
  const SDL_FPoint show{mouse.x + kTooltipOffset, mouse.y + kTooltipOffset};

  // 自己的交易格
  for (int i = 0; i < static_cast<int>(my_offers_.size()) && i < kMaxCells;
       ++i) {
    SDL_FRect cell{pos_.x + kMyGridX + (i % kGridCols) * kCellW,
                   pos_.y + kMyGridY + (i / kGridCols) * kCellH, kCellW, kCellH};
    if (!SDL_PointInRectFloat(&mouse, &cell)) {
      continue;
    }
    auto& item = my_offers_[i].item;
    if (item->id.empty()) {
      return;
    }
    if (item->type == ItemEnum::kEquip) {
      TooltipUiSystem::RenderEquip(static_cast<GameEquipItem&>(*item), show.x,
                                   show.y);
    } else if (item->type == ItemEnum::kDeco) {
      TooltipUiSystem::RenderDeco(static_cast<GameDecoItem&>(*item), show.x,
                                  show.y);
    } else {
      TooltipUiSystem::RenderItem(*item, show.x, show.y);
    }
    return;
  }

  // 对方的交易格
  for (int i = 0; i < static_cast<int>(other_payload_.size()) && i < kMaxCells;
       ++i) {
    SDL_FRect cell{pos_.x + kOtherGridX + (i % kGridCols) * kCellW,
                   pos_.y + kOtherGridY + (i / kGridCols) * kCellH, kCellW,
                   kCellH};
    if (!SDL_PointInRectFloat(&mouse, &cell)) {
      continue;
    }
    auto* item = OtherItem(static_cast<size_t>(i));
    if (item == nullptr) {
      return;
    }
    if ((*item)->type == ItemEnum::kEquip) {
      TooltipUiSystem::RenderEquip(static_cast<GameEquipItem&>(**item), show.x,
                                   show.y);
    } else {
      TooltipUiSystem::RenderItem(**item, show.x, show.y);
    }
    return;
  }
}

void TradeUiSystem::UpdateChatInputRect() {
  chat_input_.r = SDL_Rect{
      static_cast<int>(pos_.x + kEditX),
      static_cast<int>(pos_.y + kEditY),
      static_cast<int>(kEditW),
      static_cast<int>(kEditH),
  };
  // 窗口拖动后输入法候选框也要跟着走。
  if (chat_input_.active) {
    SDL_SetTextInputArea(SDL_GetKeyboardFocus(), &chat_input_.r, 0);
  }
}

void TradeUiSystem::EventDragStart(SDL_Event* event) {
  const auto wh = LoadWh();
  const SDL_FRect strip{pos_.x, pos_.y, wh.x, kDragHeight};
  SDL_FPoint mouse{event->button.x, event->button.y};
  if (SDL_PointInRectFloat(&mouse, &strip)) {
    drag_ = {pos_.x - event->button.x, pos_.y - event->button.y};
  }
}

void TradeUiSystem::EventTop() {
  // 和背包等窗口一样：把渲染和事件都挪到「光标渲染之前 / 事件链最前」，
  // 也就是最上层。交易窗不是模态框，谁被点到谁上来。
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it == System::render_systems_.end()) {
    // 该场景没有光标渲染（正常走不到：交易窗只在游戏场景里开），兜底放队尾，
    // 至少不会把窗口从渲染表里弄丢。
    System::render_systems_.push_back(Render);
  } else {
    System::render_systems_.insert(it, Render);
  }
  System::event_systems_.insert(System::event_systems_.begin(), Event);
}

void TradeUiSystem::EventDragEnd() {
  drag_ = std::nullopt;
}

void TradeUiSystem::EventDragMove(SDL_Event* event) {
  if (!drag_.has_value()) {
    return;
  }
  const auto [w, h] = LoadWh();
  pos_ = WindowPositionMemory::Drag(
      &Render, {event->motion.x + drag_->x, event->motion.y + drag_->y}, w, h);
  WindowPositionMemory::Save(&Render, pos_);
  // 输入框的命中矩形是跟着窗口位置算的，拖完要重算（否则聚焦/光标会错位）
  UpdateChatInputRect();
}

UIComponents& TradeUiSystem::GetComponent() {
  components_.clear();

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

  // 坐标直接来自 WZ：button 的 origin 是 negated 位置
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
        // 对方还没进来 / 已经走了 / 自己按过：都不给点（maplegd
        // _refresh_buttons）
        b->enable = CanOffer();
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
    if (auto* node =
            WzResource::ui_->find(u"Trade.img/TradingRoom/button:coin")) {
      if (auto* tex_node = node->find(u"normal/0")) {
        if (auto* tex = WzResource::LoadTexture(tex_node)) {
          cw = static_cast<float>(tex->w);
          ch = static_cast<float>(tex->h);
        }
      }
    }
    SDL_FRect coin{std::floor(pos_.x + 151.0f), std::floor(pos_.y + 243.0f), cw,
                   ch};
    Button button{.node = nullptr,
                  .rect = coin,
                  .enable = CanOffer(),
                  .focused = CursorIn()};
    button.callback = EventMesoInput;
    components_.push_back(button);
  }

  add_btn(WzResource::ui_->find(u"Trade.img/TradingRoom/button:enter"),
          EventButtonSay, 500, 251, false);

  return components_;
}

void TradeUiSystem::EventButtonTrade() {
  if (!CanOffer()) {
    return;
  }
  // 点 TRADE 先弹通用 Yes/No 确认（kConfirm：它不会连带关掉交易窗，
  // 用 kShopNotice 的话 NoticeUiSystem::Close 会把整扇窗一起收掉）。
  NoticeUiSystem::Close();
  NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kConfirm;
  NoticeUiSystem::close_trade_with_notice_ = false;
  NoticeUiSystem::notice_text_ = WzResource::LoadMSString(u"tradeConfirm");
  NoticeUiSystem::on_confirm_ = [] {
    if (!TradeUiSystem::CanOffer()) {
      return;
    }
    // 按下确认之前先自检：背包放不下对方的报价 / 一物一件 / 金币超上限时
    // 干脆不确认（免得成交时把自己的东西白送出去）。
    const uint64_t recv =
        TradeUiSystem::other_meso_ - FeeOf(TradeUiSystem::other_meso_);
    std::optional<ItemEnum> no_space_type;
    if (!CanReceive(TradeUiSystem::other_payload_, recv, &no_space_type)) {
      if (no_space_type.has_value()) {
        // 格子放不下对方的报价：弹那一页的「格子空间不足」，不再用含糊的
        // 「目前无法进行交易」——那条文案同时盖着金币超上限和一物一件，
        // 玩家看不出到底是哪一种。确认窗已经被 EventButtonShopRecharge
        // 关掉了，这里 OpenNoSpace 会重新开一个提示窗，交易栏保持开着。
        NoticeUiSystem::OpenNoSpace(no_space_type.value());
      } else {
        ShowNotice(WzResource::LoadMSString(u"tradeCannotReceive",
                                            u"You cannot make the trade now."),
                   false);
      }
      return;
    }
    TradeUiSystem::my_locked_ = true;
    TradeUiSystem::lock_time_ = Window::dt_now_;
    fbs::ClientCharacterTradeT ct;
    ct.to_id = TradeUiSystem::other_id_;
    ct.trade_id = TradeUiSystem::trade_id_;
    ct.seq = ++TradeUiSystem::seq_;
    ct.step = 2;  // 确认/锁定
    // 走统一出口：编号 + 没等到服务端回执（step 2 回显）就同号重发。
    RoomRequestLogicSystem::SendTrade(ct);
  };
  NoticeUiSystem::Open();
}

void TradeUiSystem::EventButtonReset() {
  // 095：CANCEL = 取消整笔交易（通知对方，双方弹提示后关窗）
  CancelAndClose();
}

void TradeUiSystem::EventButtonNoop() {}

void TradeUiSystem::EventButtonSay() {
  SendSay();
}

void TradeUiSystem::EventButtonClose() {
  EventButtonReset();
}

bool TradeUiSystem::EventUI(SDL_Event* event) {
  (void)event;
  return DispatchButtonClick(GetComponent(), true);
}

bool TradeUiSystem::Event(SDL_Event* event) {
  switch (event->type) {
    case SDL_EVENT_TEXT_INPUT:
    case SDL_EVENT_TEXT_EDITING: {
      if (chat_input_.active) {
        chat_input_.Event(event);
        // 已由留言框吃下：别再让状态栏聊天等别的输入框也收到同一段文字。
        return false;
      }
      break;
    }
    case SDL_EVENT_KEY_DOWN: {
      if (event->key.scancode == SDL_SCANCODE_ESCAPE) {
        // 正在留言框里打字：ESC 只是退出输入，别一按就把整笔交易取消掉。
        if (chat_input_.active) {
          chat_input_.Close();
          chat_input_.composition.clear();
          return false;
        }
        // 关掉交易窗，并且**停住事件链**（返回 false）：交易窗不是模态框，
        // 不能把它吃掉的 ESC 再传给其它窗口（否则背包也会跟着关、ESC 菜单
        // 还会一起弹出来）。
        EventButtonClose();
        return false;
      }
      if (event->key.scancode == SDL_SCANCODE_RETURN ||
          event->key.scancode == SDL_SCANCODE_KP_ENTER) {
        if (chat_input_.active) {
          SendSay();
          return false;
        }
        // 只有交易窗是光标所在的那扇窗时才抢 Enter 去聚焦留言框；不在自己身上
        // 就让给别的处理器（状态栏的场景聊天等）。
        if (CursorGameInstance::cursor_ui_ == Render) {
          chat_input_.Active();
          return false;
        }
        break;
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
      const SDL_FRect bar{pos_.x + kScrollX, pos_.y + kScrollY, 15.0f,
                          static_cast<float>(kScrollLen)};
      // 光标在聊天记录上，或者直接悬在滚动条上滚轮都算；同时只在自己是
      // 光标下最上层窗口时处理（别越权去滚被别的窗口盖住的聊天）。
      if (CursorGameInstance::cursor_ui_ == Render &&
          (SDL_PointInRectFloat(&mouse, &chat) ||
           SDL_PointInRectFloat(&mouse, &bar))) {
        const int total = static_cast<int>(messages_.size());
        const int max_scroll = std::max(0, total - kChatMaxLines);
        // 3.2.12+ 的 integer_y 是整格滚动量；没有时退回 y 的符号。
        const float wheel = event->wheel.integer_y != 0
                                ? static_cast<float>(event->wheel.integer_y)
                                : event->wheel.y;
        if (wheel != 0.0f) {
          // 向上滚 = 看更早的行（chat_scroll_ 是首行下标）。
          const int step = wheel > 0 ? -1 : 1;
          chat_scroll_ = std::clamp(chat_scroll_ + step, 0, max_scroll);
          return true;
        }
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      // 拖窗口（顶部那条窄边）
      EventDragMove(event);
      if (chat_drag_) {
        const int total = static_cast<int>(messages_.size());
        const int max_scroll = std::max(0, total - kChatMaxLines);
        // 按 Scroll 自己的几何拖（和画出来的拇指一致）；之前用的
        // max_scroll / kScrollLen 取整后经常是 0，拖了半天也不动。
        Scroll scroll(static_cast<uint32_t>(chat_scroll_),
                      static_cast<uint32_t>(std::max(total, kChatMaxLines)),
                      kScrollLen, static_cast<uint32_t>(kChatMaxLines));
        scroll.pos = {std::floor(pos_.x + kScrollX),
                      std::floor(pos_.y + kScrollY)};
        scroll.top = true;
        chat_scroll_ = std::clamp(
            static_cast<int>(scroll.Drag(
                SDL_FPoint{event->motion.x, event->motion.y})),
            0, max_scroll);
        return true;
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      EventDragEnd();
      if (chat_drag_) {
        chat_drag_ = false;
        return true;
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (event->button.button == SDL_BUTTON_RIGHT && chat_input_.active) {
        chat_input_.Event(event);
        if (TextInput::ContextMenuIsOpen()) return false;
        break;
      }
      if (event->button.button == SDL_BUTTON_LEFT && CursorIn()) {
        const SDL_FPoint mouse{event->button.x, event->button.y};
        // 点窗口就把它抬到最上面（和其它窗口一样：不是模态框，别人点一下也能
        // 盖过它，它被点到就回到最前）。
        EventTop();
        // 按窗口顶部那条窄边拖窗口（maplegd TradeWindow.DRAG_HEIGHT）。
        // 拖拽的判定要放在最前面：这条区域里没有别的控件。
        EventDragStart(event);
        if (drag_.has_value()) {
          return true;
        }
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
          chat_scroll_ = std::clamp(chat_scroll_, 0, max_scroll);
          Scroll scroll(static_cast<uint32_t>(chat_scroll_),
                        static_cast<uint32_t>(std::max(total, kChatMaxLines)),
                        kScrollLen, static_cast<uint32_t>(kChatMaxLines));
          scroll.pos = {std::floor(pos_.x + kScrollX),
                        std::floor(pos_.y + kScrollY)};
          // 用 Scroll 自己的命中：上/下箭头翻一行，轨道按拇指位置跳转。
          // 之前手算的 thumb_top 和真正画出来的拇指是反的，而且没置
          // top=true 的 Scroll::Click 直接原样返回当前页 → 点了没反应。
          scroll.top = true;
          chat_scroll_ = std::clamp(static_cast<int>(scroll.Click(mouse)), 0,
                                    max_scroll);
          if (scroll.InTrack(mouse)) {
            chat_drag_ = true;
          }
          return true;
        }
        // 点留言输入框 → 聚焦；点窗口别处 → 失焦
        const SDL_FRect edit{pos_.x + kEditX, pos_.y + kEditY, kEditW, kEditH};
        if (SDL_PointInRectFloat(&mouse, &edit)) {
          // 走 Active()（SDL_StartTextInput + 输入法区域），中文才能上屏；
          // 再让 TextInput 自己按点击位置放置光标。
          Window::mouse_pos_ = mouse;
          chat_input_.Active();
          chat_input_.Event(event);
          // 消费这次点击：状态栏聊天框的 TextInput 会把「点在外面」的按下
          // 当成失焦并 SDL_StopTextInput，接着往下传就会把我们刚打开的
          // 输入法立刻关掉（字一个都打不进去）。
          return false;
        }
        if (chat_input_.active) {
          chat_input_.Close();
        }
        // 自己的 3x3 物品格：
        //  · 有物品 → **不能单件取回**（放进去就只能靠取消整笔交易拿回来）
        //  · 空格 → 手里抓着背包物品就放进去
        for (int i = 0; i < kMaxCells; ++i) {
          SDL_FRect cell{pos_.x + kMyGridX + (i % kGridCols) * kCellW,
                         pos_.y + kMyGridY + (i / kGridCols) * kCellH, kCellW,
                         kCellH};
          if (!SDL_PointInRectFloat(&mouse, &cell)) {
            continue;
          }
          if (i < static_cast<int>(my_offers_.size())) {
            // 已放进去的道具不再允许取回（点它没反应）。
            return true;
          }
          if (!CanOffer() || !CursorGameInstance::cursor_hand_.has_value()) {
            return true;
          }
          const auto hand = CursorGameInstance::cursor_hand_.value();
          if (hand.type != CursorGameInstance::CursorHandType::kPackage) {
            return true;
          }
          CursorGameInstance::cursor_hand_.reset();
          OfferPackageItem(static_cast<uint8_t>(hand.val),
                           static_cast<uint32_t>(hand.sub_val));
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
