#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system/logic/room_request_logic_system.h"

#include "src/client/game/game_shop.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/drop_game_instance.h"
#include "src/client/game_instance/foothold_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/map_info_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/shop_game_instance.h"
#include "src/client/game_instance/text_game_instance.h"
#include "src/client/system/input/keyboard_input_system.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/logic/cursor_logic_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/component/text_input.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/client/system/ui/package_ui_system.h"
#include "src/client/system/ui/shop_ui_system.h"
#include "src/client/system/ui/trade_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/freetype/freetype.h"
#include "src/common/request/client_request.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <wz/Node.h>
#include <wz/Property.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace sdlms {

namespace {

// Robust integer parse for text-input driven numbers (never throws).
int SafeInt(const std::u16string& text) {
  if (text.empty()) {
    return 0;
  }
  try {
    return std::stoi(std::string{text.begin(), text.end()});
  } catch (...) {
    return 0;
  }
}

// 带输入框的那一档提示：底板是 Notice2（高 119），其余是 Notice1（高 116）。
// RenderBackgrnd / LoadWh / RenderInput / EventInput 以前各抄了一份 case 表。
bool IsInputNotice(NoticeUiSystem::NoticeEnum type) {
  switch (type) {
    case NoticeUiSystem::NoticeEnum::kApInc:
    case NoticeUiSystem::NoticeEnum::kShopbuySellMul:
    case NoticeUiSystem::NoticeEnum::kShopbuyMul:
    case NoticeUiSystem::NoticeEnum::kThrowMul:
    case NoticeUiSystem::NoticeEnum::kShopPrice:
    case NoticeUiSystem::NoticeEnum::kStorageCount:
      return true;
    default:
      return false;
  }
}

// 和 PetNameDlgUiSystem 的 Notice2 输入框保持同一套版面。
constexpr float kInputWinW = 266.0f;
constexpr float kInputWinH = 119.0f;
constexpr float kPromptX = 20.0f;
constexpr float kPromptY = 20.0f;
constexpr float kPromptLineHeight = 18.0f;
constexpr float kPromptWrapWidth = 222.0f;
constexpr float kEditX = 21.0f;
constexpr float kEditFromBottom = 75.0f;
constexpr float kEditW = 222.0f;
constexpr float kEditH = 20.0f;

// 按 maplegd NamePromptDialog 的规则在空格处折行；中文等没有空格的文字
// 不会拆开。显式换行（\r\n / \n）保留。
std::vector<std::u16string> WrapPrompt(const std::u16string& text) {
  Freetype::LoadSize(12);
  std::vector<std::u16string> lines;
  auto append_paragraph = [&](const std::u16string& paragraph) {
    std::u16string line;
    size_t p = 0;
    while (p <= paragraph.size()) {
      const size_t space = paragraph.find(u' ', p);
      const std::u16string word =
          paragraph.substr(p, space == std::u16string::npos
                                  ? std::u16string::npos
                                  : space - p);
      const std::u16string candidate =
          line.empty() ? word : line + u" " + word;
      if (!line.empty() && Freetype::LoadW(candidate) > kPromptWrapWidth) {
        lines.push_back(line);
        line = word;
      } else {
        line = candidate;
      }
      if (space == std::u16string::npos) {
        break;
      }
      p = space + 1;
    }
    lines.push_back(line);
  };

  size_t start = 0;
  while (true) {
    const size_t e = text.find_first_of(u"\r\n", start);
    if (e == std::u16string::npos) {
      append_paragraph(text.substr(start));
      break;
    }
    append_paragraph(text.substr(start, e - start));
    start = e + 1;
    if (text[e] == u'\r' && start < text.size() && text[start] == u'\n') {
      ++start;
    }
  }
  if (lines.empty()) {
    lines.push_back(u"");
  }
  return lines;
}

// 读一条 095 提示文案；缺这个键就返回空串（原来只 LoadMSNode 就解引用）。
std::u16string NoticeText(const char16_t* key) {
  return WzResource::LoadMSString(key);
}

}  // namespace

void NoticeUiSystem::RenderBackgrnd() {
  auto* node =
      WzResource::ui_->find(IsInputNotice(type_) ? u"PopupWindow.img/Notice2"
                                                 : u"PopupWindow.img/Notice1");
  auto [w, h] = LoadWh();
  auto t = WzResource::LoadTexture(node->get_child(u"t"));
  SDL_FRect pos_rect{
      pos_.x,
      pos_.y,
      static_cast<float>(t->w),
      static_cast<float>(t->h),
  };
  Window::Render(t, nullptr, &pos_rect);
  auto c = WzResource::LoadTexture(node->get_child(u"c"));
  auto s = WzResource::LoadTexture(node->get_child(u"s"));
  pos_rect = {
      pos_.x,
      pos_.y + t->h,
      static_cast<float>(c->w),
      static_cast<float>(h - t->h - s->h),
  };
  Window::RenderTiled(c, nullptr, 1, &pos_rect);
  pos_rect = {
      pos_.x,
      pos_.y + h - s->h,
      static_cast<float>(s->w),
      static_cast<float>(s->h),
  };
  Window::Render(s, nullptr, &pos_rect);
}

UIComponents& NoticeUiSystem::GetComponent() {
  components_.clear();
  // 所有 Notice 都是「OK + Cancel」两个按钮，位置只跟底板尺寸走。
  auto [w, h] = LoadWh();
  const std::array<wz::Node*, 2> buttons_node = {
      WzResource::ui_->find(u"Basic.img/BtOK2"),
      WzResource::ui_->find(u"Basic.img/BtCancel2"),
  };
  const std::array<SDL_FRect, 2> buttons_rect = {
      SDL_FRect{w - 105, h - 30, 47, 18},
      SDL_FRect{w - 55, h - 30, 47, 18},
  };
  // 右边那个按钮绝大多数情况就是关窗，只有「丢东西」和「悔棋」两组例外。
  std::function<void()> ok = Close;
  std::function<void()> cancel = Close;
  switch (type_) {
    case NoticeEnum::kShopbuy:
    case NoticeEnum::kShopbuyMul: {
      ok = EventButtonShopbuy;
      break;
    }
    case NoticeEnum::kShopbuySell:
    case NoticeEnum::kShopbuySellMul: {
      ok = EventButtonShopbuySell;
      break;
    }
    case NoticeEnum::kApInc: {
      ok = EventButtonApInc;
      break;
    }
#ifndef NDEBUG
    case NoticeEnum::kWorldmapTeleport: {
      ok = EventButtonWorldmapTeleport;
      break;
    }
#endif
    case NoticeEnum::kEquipNoAbility:
    case NoticeEnum::kCannotChangeEquip: {
      ok = EventButtonEquipNoAp;
      cancel = EventButtonEquipNoAp;
      break;
    }
    case NoticeEnum::kThrowMul: {
      ok = EventButtonThrowMul;
      cancel = EventButtonThrowClose;
      break;
    }
    case NoticeEnum::kQuestGiveup: {
      ok = EventButtonQuestGiveup;
      break;
    }
    case NoticeEnum::kShopRecharge:
    case NoticeEnum::kShopPrice:
    case NoticeEnum::kShopNotice:
    case NoticeEnum::kStorageCount:
    case NoticeEnum::kConfirm: {
      // 数字输入 / 通用确认：OK 走 on_confirm_（与充值确认同模式），Cancel
      // 丢弃。
      ok = EventButtonShopRecharge;
      break;
    }
    case NoticeEnum::kMinigameUndo: {
      ok = EventButtonMinigameUndoAccept;
      cancel = EventButtonMinigameUndoReject;
      break;
    }
    default: {
      // 其余（含 kMinigameNotice）：两个按钮都只是关窗。
      break;
    }
  }
  for (size_t i = 0; i < buttons_node.size(); ++i) {
    SDL_FRect rect = buttons_rect[i];
    rect.x += (int)pos_.x;
    rect.y += (int)pos_.y;
    Button button{.node = buttons_node[i],
                  .rect = rect,
                  .enable = true,
                  .focused = CursorGameInstance::cursor_ui_ == Render};
    button.callback = i == 0 ? ok : cancel;
    components_.push_back(button);
  }
  return components_;
}

std::u16string NoticeUiSystem::PromptText() {
  std::u16string text = u"";
  switch (type_) {
    case NoticeEnum::kShopbuy: {
      text = NoticeText(u"buyItem");
      break;
    }
    case NoticeEnum::kShopbuyMul: {
      text = NoticeText(u"buyItemMul");
      break;
    }
    case NoticeEnum::kShopbuyNoMeso: {
      text = NoticeText(u"noMeso");
      break;
    }
    case NoticeEnum::kNoEquipSpace:
    case NoticeEnum::kEquipNoSpace: {
      text = NoticeText(u"noEqpSpace");
      break;
    }
    case NoticeEnum::kNoConsumeSpace: {
      text = NoticeText(u"noConSpace");
      break;
    }
    case NoticeEnum::kNoInstallSpace: {
      text = NoticeText(u"noInsSpace");
      break;
    }
    case NoticeEnum::kNoEtcSpace: {
      text = NoticeText(u"noEtcSpace");
      break;
    }
    case NoticeEnum::kNoCashSpace: {
      text = NoticeText(u"noCashSpace");
      break;
    }
    case NoticeEnum::kNoDecoSpace: {
      text = NoticeText(u"noDecoSpace");
      break;
    }
    case NoticeEnum::kNoStorageSpace: {
      text = NoticeText(u"noStorageSpace");
      break;
    }
    case NoticeEnum::kEquipNoAbility: {
      text = NoticeText(u"noAbility");
      break;
    }
    case NoticeEnum::kShopbuySell: {
      text = NoticeText(u"sellItem");
      break;
    }
    case NoticeEnum::kShopbuySellMul: {
      text = NoticeText(u"sellItemMul");
      break;
    }
    case NoticeEnum::kCannotThrow: {
      text = WzResource::LoadMSString(u"cannotDropItemAlert");
      break;
    }
    case NoticeEnum::kCraftState: {
      // 制作失败的具体原因（材料/金币/背包空间/技能等级）由 craft_ui_system
      // 填进 notice_text_；没填时回退到 095 的"制作时不能移动"提示。
      text = notice_text_.empty()
                 ? WzResource::LoadMSString(u"cannotCraftNotStanding")
                 : notice_text_;
      break;
    }
    case NoticeEnum::kShopPrice: {
      // 摆摊上架单价输入（095 PutItem）。
      text = WzResource::LoadMSString(u"shopPricePrompt");
      break;
    }
    case NoticeEnum::kMinigameUndo:
    case NoticeEnum::kMinigameNotice:
    case NoticeEnum::kShopNotice:
    case NoticeEnum::kStorageCount: {
      text = notice_text_;
      break;
    }
    case NoticeEnum::kConfirm: {
      // 通用 Yes/No：文本由调用方填 notice_text_。
      text = notice_text_;
      break;
    }
    case NoticeEnum::kMinigameRoomFull: {
      text = WzResource::LoadMSString(u"minigameRoomInGame");
      break;
    }
    case NoticeEnum::kCannotChangeEquip: {
      text = WzResource::LoadMSString(u"cannotChangeEquipAlert");
      break;
    }
    case NoticeEnum::kShopbuySellNoNum: {
      text = NoticeText(u"sellNoNum");
      break;
    }
    case NoticeEnum::kWorldmapDisable: {
      text = NoticeText(u"worldMapDis");
      break;
    }
#ifndef NDEBUG
    case NoticeEnum::kWorldmapTeleport: {
      text = NoticeText(u"worldMapTel");
      break;
    }
#endif
    case NoticeEnum::kThrowMul: {
      text = NoticeText(u"throwMul");
      break;
    }
    case NoticeEnum::kApInc: {
      // maplegd StatWindow._ask_amount：提示语里带上是哪一个属性
      // （SID_MSCW_ASK_STATUP_AP_AMOUNT，%s 换成 HP/MP/STR/DEX/INT/LUK）。
      // 中文界面和 CharacterStat.img 的标签一致：HP/MP 保留原样，STR..LUK
      // 用 力量/敏捷/智力/运气（与 String_cn.img 的 str/dex/int/luk 同词）。
      const bool english = WzResource::GetLanguage() == WzLanguage::kEnglish;
      static const char16_t* const kStatNamesZh[] = {
          u"HP", u"MP", u"力量", u"敏捷", u"智力", u"运气"};
      static const char16_t* const kStatNamesEn[] = {
          u"HP", u"MP", u"STR", u"DEX", u"INT", u"LUK"};
      const char16_t* const* stat_names = english ? kStatNamesEn : kStatNamesZh;
      std::u16string format = WzResource::LoadMSString(
          u"apAddPrompt", u"要为 %s 使用多少能力点？");
      std::u16string name;
      if (const auto* index = std::any_cast<int>(&data_);
          index != nullptr && *index >= 0 && *index < 6) {
        name = stat_names[*index];
      }
      const auto placeholder = format.find(u"%s");
      if (placeholder != std::u16string::npos) {
        format.replace(placeholder, 2, name);
      } else if (!name.empty()) {
        // 数据里的文案没有 %s 占位时，把属性名放前面（"STR: 请输入要添加的…"）。
        format = name + (english ? u": " : u"：") + format;
      }
      text = std::move(format);
      break;
    }
    case NoticeEnum::kQuestGiveup: {
      text = WzResource::LoadMSString(u"forfeitQuest",
                                      u"Do you want to forfeit this quest?");
      break;
    }
    case NoticeEnum::kShopRecharge: {
      uint64_t cost = 0;
      if (auto* cost_ptr = std::any_cast<uint64_t>(&data_);
          cost_ptr != nullptr) {
        cost = *cost_ptr;
      }
      auto num = TextGameInstance::FormatWithCommas(cost);
      text = WzResource::LoadMSString(
                 u"rechargeStar",
                 u"Recharge this throwing star to full?\nCost: ") +
             TextGameInstance::LoadU16str(num.c_str()) +
             WzResource::LoadMSString(u"mesosSuffix", u" mesos");
      break;
    }
    default: {
      break;
    }
  }
  return text;
}

void NoticeUiSystem::RenderText() {
  Freetype::LoadSize(12);
  Freetype::LoadColor(255, 255, 255, 255);
  if (IsInputNotice(type_)) {
    // Notice2 的输入提示和宠物改名框同一版面：12 号白字，按 222px 折行，
    // 每行 18px，窗口高度已经把行数算进去。
    for (size_t i = 0; i < prompt_lines_.size(); ++i) {
      Freetype::DrawLine(
          prompt_lines_[i], pos_.x + kPromptX,
          pos_.y + kPromptY + static_cast<float>(i) * kPromptLineHeight);
    }
    return;
  }
  const std::u16string text = PromptText();
  if (!text.empty()) {
    // 文字宽度按弹窗实际宽度算（右边留 24px）：以前写死 240，加上 x=20 的
    // 起点会压到蓝色底板右侧（如 "Crafting is only available near crafting
    // tools." 会顶出边框）。
    auto [dw, dh] = LoadWh();
    const float text_w =
        std::max(60.0f, static_cast<float>(dw) - kPromptX - 24.0f);
    Freetype::DrawStr(text, pos_.x + kPromptX, pos_.y + kPromptY, text_w, 1.3);
  }
}

void NoticeUiSystem::RenderInput() {
  if (IsInputNotice(type_)) {
    text_.Render();
  }
}

bool NoticeUiSystem::Render() {
  RenderBackgrnd();
  RenderUI();
  RenderText();
  RenderInput();
  return true;
}

void NoticeUiSystem::Open() {
  // 同一个 Notice 已经打开时不要重复播放提示音或重复插入系统。
  auto render_fn = &Render;
  if (std::ranges::contains(System::render_systems_, render_fn)) {
    return;
  }
  KeyboardInputSystem::Reset();
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  if (it != System::render_systems_.end()) {
    if (IsInputNotice(type_)) {
      // 和宠物改名框一样：先按 Notice2 的 222px 文本宽度折行，再让窗口
      // 随行数向下延展，输入框和按钮贴着底部走。
      prompt_lines_ = WrapPrompt(PromptText());
      win_h_ = kInputWinH +
               static_cast<float>(prompt_lines_.size() - 1) *
                   kPromptLineHeight;
    }
    auto wh = LoadWh();
    auto& camera = CameraGameInstance::camera_;
    pos_.x = (camera.w - wh.x) / 2;
    pos_.y = (camera.h - wh.y) / 2;
    // 带输入框的提示先把输入框铺好（默认值随类型不同，见下面第二个 switch）。
    // kShopbuySell 也铺一遍，保持原来的行为。
    if (IsInputNotice(type_) || type_ == NoticeEnum::kShopbuySell) {
      text_ = {
          // 10 位 = 095 的金币上限 int32（2147483647）；原来 9 位填不满上限。
          .max_size = 10,
          .text = u"1",
          .composition = {},
          .disable = false,
          .active = false,
          .r =
              SDL_Rect{
                  static_cast<int>(pos_.x + kEditX),
                  static_cast<int>(pos_.y + wh.y - kEditFromBottom),
                  static_cast<int>(kEditW),
                  static_cast<int>(kEditH),
              },
          // TextInput 默认 pos 是 (5,5)，会把文字往右下推；Notice2 底板的
          // 白色输入框已经画好了，文字必须从输入框左上角起排（同宠物改名框）。
          .pos = {0, 0},
          .font_color = {0, 0, 0, 255},
          .cur_color = {0, 0, 0, 255},
          .font_size = 12,
      };
      text_.type.reset();
      text_.type.set(TextInput::kDigit);
      text_.cur = 1;
      text_.Active();
    }
    switch (type_) {
      case NoticeEnum::kThrowMul: {
        // maplegd NumberDialog：金币默认 10；物品默认整组数量。
        uint64_t num = 0;
        if (std::any_cast<std::nullptr_t>(&NoticeUiSystem::data_) != nullptr) {
          num = 10;
        } else {
          auto p =
              std::any_cast<std::polymorphic<GameItem>*>(NoticeUiSystem::data_);
          num = static_cast<uint64_t>(
              std::max(1, ItemGameInstance::LoadItemNum(*p)));
        }
        auto tmp = std::to_string(num);
        text_.text = {tmp.begin(), tmp.end()};
        text_.cur = text_.text.size();
        break;
      }
      case NoticeEnum::kShopbuySellMul: {
        uint64_t num = 0;
        if (std::any_cast<std::nullptr_t>(&NoticeUiSystem::data_) != nullptr) {
          // 金币：data_ 是 nullptr，数量取当前 meso。
          num = PackageGameInstance::meso_;
        } else {
          auto p =
              std::any_cast<std::polymorphic<GameItem>*>(NoticeUiSystem::data_);
          num = static_cast<uint64_t>(ItemGameInstance::LoadItemNum(*p));
        }
        auto tmp = std::to_string(num);
        text_.text = {tmp.begin(), tmp.end()};
        text_.cur = text_.text.size();
        break;
      }
      case NoticeEnum::kShopPrice: {
        // 定价默认 100 mesos。
        text_.text = u"100";
        text_.cur = text_.text.size();
        break;
      }
      case NoticeEnum::kStorageCount: {
        auto tmp = std::to_string(number_value_);
        text_.text = {tmp.begin(), tmp.end()};
        text_.cur = text_.text.size();
        break;
      }
      case NoticeEnum::kApInc: {
        // maplegd StatWindow._ask_amount 的默认值是剩余 AP（范围 1..AP）。
        auto tmp =
            std::to_string(CharacterStatGameInstance::GetRemainAp());
        text_.text = {tmp.begin(), tmp.end()};
        text_.cur = text_.text.size();
        break;
      }
      default: {
        break;
      }
    }
    AudioGameInstance::PlayNow(u"UI.img/DlgNotice");
    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
  }
}

void NoticeUiSystem::OpenNoSpace(ItemEnum type) {
  switch (type) {
    case ItemEnum::kEquip: {
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kNoEquipSpace;
      break;
    }
    case ItemEnum::kConsume: {
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kNoConsumeSpace;
      break;
    }
    case ItemEnum::kInstall: {
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kNoInstallSpace;
      break;
    }
    case ItemEnum::kEtc: {
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kNoEtcSpace;
      break;
    }
    case ItemEnum::kCash: {
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kNoCashSpace;
      break;
    }
    case ItemEnum::kDeco: {
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kNoDecoSpace;
      break;
    }
  }
  if (!std::ranges::contains(System::render_systems_, &Render)) {
    Open();
  }
}

uint64_t NoticeUiSystem::LoadInputNumber() {
  uint64_t value = 0;
  for (char16_t c : text_.text) {
    if (c < u'0' || c > u'9') {
      continue;
    }
    const uint64_t digit = static_cast<uint64_t>(c - u'0');
    if (value > (UINT64_MAX - digit) / 10) {
      return UINT64_MAX;
    }
    value = value * 10 + digit;
  }
  return value;
}

void NoticeUiSystem::Close() {
  // 通用 Yes/No 的 Cancel：先取出来，窗口关完再执行（可能会再 Open 下一个）。
  auto cancel = type_ == NoticeEnum::kConfirm ? std::move(on_cancel_)
                                              : std::function<void()>{};
  on_cancel_ = nullptr;
  // 点确定/取消（以及 X）关掉提示窗时，把光标上抓着的道具放掉：
  // 否则确认/取消完，手里还挂着刚才拿起来的道具，要再点一次才恢复。
  // 丢弃确认链需要保留手持物到 on_confirm_ 发包，单独放行。
  if (!preserve_hand_) {
    CursorGameInstance::cursor_hand_ = std::nullopt;
  }
  preserve_hand_ = false;
  // 交易结果提示关闭时同时关交易栏（OK / Cancel / X 三个入口都会走到这里）。
  // 只对自己声明过的提示生效：早先按 type_ == kShopNotice 一刀切，
  // 会把"确认交易"的 kConfirm 之外的闲聊提示也当成交易结果。
  if (close_trade_with_notice_) {
    close_trade_with_notice_ = false;
    if (TradeUiSystem::IsOpen()) {
      TradeUiSystem::Close();  // 交易拒绝/取消/成功提示关闭时同时关交易栏
    }
  }
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
  on_confirm_ = nullptr;
  if (cancel) {
    cancel();
  }
}

SDL_FPoint NoticeUiSystem::LoadWh() {
  // Notice2 是带输入框的底板：单行 266x119，多行提示向下延展；其余用 Notice1。
  return IsInputNotice(type_) ? SDL_FPoint{kInputWinW, win_h_}
                              : SDL_FPoint{266, 116};
}

void NoticeUiSystem::EventButtonMinigameUndoAccept() {
  RoomRequestLogicSystem::SendMinigame(7, 1);
  Close();
}

void NoticeUiSystem::EventButtonMinigameUndoReject() {
  RoomRequestLogicSystem::SendMinigame(7, 0);
  Close();
}

void NoticeUiSystem::EventClose() {
  Close();
}

void NoticeUiSystem::EventButtonShopbuy() {
  auto p = std::any_cast<const GameShopItem*>(NoticeUiSystem::data_);
  auto itm = p->item;
  int bought_num =
      itm->type == ItemEnum::kEquip ? 1 : ItemGameInstance::LoadItemNum(itm);
  std::optional<int> must_index;
  if (ShopUiSystem::active_tab_[0] == 1 &&
      ShopUiSystem::active_item_[0].has_value()) {
    must_index = ShopUiSystem::active_item_[0].value();
  }
  switch (type_) {
    case NoticeEnum::kShopbuy: {
      if (!PackageGameInstance::AddItem(itm)) {
        OpenNoSpace(itm->type);
        return;
      }
      PackageGameInstance::meso_ -= p->price;
      break;
    }
    case NoticeEnum::kShopbuyMul: {
      auto num = SafeInt(text_.text);
      if (num <= 0) {
        return;
      }
      bought_num = num;
      ItemGameInstance::SetItemNum(itm, num);
      auto price = static_cast<uint64_t>(p->price) * num;
      if (PackageGameInstance::meso_ < price) {
        type_ = NoticeEnum::kShopbuyNoMeso;
        return;
        break;
      }
      if (must_index.has_value()) {
        auto& must = ShopGameInstance::must_;
        if (*must_index < 0 || *must_index >= static_cast<int>(must.size())) {
          return;
        }
        auto itm_num = ItemGameInstance::LoadItemNum(must[*must_index].item);
        if (num > itm_num) {
          type_ = NoticeEnum::kShopbuySellNoNum;
          return;
        }
      }
      if (PackageGameInstance::AddItem(itm)) {
        PackageGameInstance::meso_ -= price;
      } else {
        OpenNoSpace(itm->type);
        return;
      }
      break;
    }
    default: {
      break;
    }
  }
  // �?Must 买回后只扣除本次购买的数量；整组买完才删除记录�?
  if (must_index.has_value()) {
    auto& must = ShopGameInstance::must_;
    if (*must_index >= 0 && *must_index < static_cast<int>(must.size())) {
      auto& must_item = must[*must_index].item;
      const int before = must_item->type == ItemEnum::kEquip
                             ? 1
                             : ItemGameInstance::LoadItemNum(must_item);
      const int remaining = before - bought_num;
      if (remaining <= 0) {
        must.erase(must.begin() + *must_index);
      } else {
        ItemGameInstance::SetItemNum(must_item, remaining);
      }
    }
    ShopUiSystem::pages_[0] = 0;
  }
  ShopUiSystem::active_tab_[1] = (int)itm->type;
  ShopUiSystem::pages_[1] = 0;
  ShopUiSystem::active_item_ = {};
  Close();
}

void NoticeUiSystem::EventButtonShopbuySell() {
  auto p = std::any_cast<std::polymorphic<GameItem>*>(NoticeUiSystem::data_);
  GameShopItem gst = ShopGameInstance::LoadShopItem((*p)->id);
  gst.item = *p;
  switch (type_) {
    case NoticeEnum::kShopbuySell: {
      if (gst.item->type == ItemEnum::kEquip) {
        // 装备没有 unitPrice，也不能�?ItemGameInstance::LoadItemInfo�?
        PackageGameInstance::AddMeso(gst.price);
        ItemGameInstance::DecItemNum(*p, 1);
      } else {
        auto itm_info = ItemGameInstance::LoadItemInfo(gst.item->id, 0);
        auto unit_price = itm_info->get_child(u"unitPrice");
        auto num = ItemGameInstance::LoadItemNum(gst.item);
        if (unit_price) {
          auto u_price = static_cast<wz::Property<double>*>(unit_price)->get();
          PackageGameInstance::AddMeso(u_price * num);
        } else {
          PackageGameInstance::AddMeso(gst.price);
        }
        if ((*p)->id.starts_with(u"0207")) {
          (*p)->id = u"";
          // 0207 �?DecItemNum 会保�?id，出售时必须把数量一并清零，
          // 否则买回�?AddItemSlot 会把旧数量和新数量相加（3 �?6）�?
          ItemGameInstance::SetItemNum(*p, 0);
        } else {
          ItemGameInstance::DecItemNum(*p, num);
        }
      }
      break;
    }
    case NoticeEnum::kShopbuySellMul: {
      auto num = ItemGameInstance::LoadItemNum(gst.item);
      auto sell_num = SafeInt(text_.text);
      if (sell_num <= 0 || sell_num > num) {
        type_ = NoticeEnum::kShopbuySellNoNum;
        return;
      }
      PackageGameInstance::AddMeso(static_cast<uint64_t>(gst.price) * sell_num);
      ItemGameInstance::DecItemNum(*p, sell_num);
      // Must 中只保留实际卖出的数量，而不是整组数量�?
      ItemGameInstance::SetItemNum(gst.item, sell_num);
      break;
    }
    default: {
      break;
    }
  }
  ShopGameInstance::AddMustItem(gst.item);
  ShopUiSystem::active_tab_[0] = 1;
  ShopUiSystem::active_item_ = {};
  ShopUiSystem::pages_ = {};
  Close();
}

void NoticeUiSystem::EventButtonApInc() {
  if (text_.text.empty()) {
    return;
  }
  auto num = SafeInt(text_.text);
  if (num <= 0) {
    return;
  }
  auto r_ap = CharacterStatGameInstance::GetRemainAp();
  if (num > r_ap) {
    type_ = NoticeEnum::kShopbuySellNoNum;
    return;
  }
  auto p = std::any_cast<int>(NoticeUiSystem::data_);
  switch (p) {
    case 0: {
      // hp
      auto sf_hp = CharacterStatGameInstance::GetHpAp();
      CharacterStatGameInstance::SetHpAp(sf_hp + num);
      break;
    };
    case 1: {
      // mp
      auto sf_mp = CharacterStatGameInstance::GetMpAp();
      CharacterStatGameInstance::SetMpAp(sf_mp + num);
      break;
    };
    case 2: {
      // str
      auto sf_str = CharacterStatGameInstance::GetStrAp();
      CharacterStatGameInstance::SetStrAp(sf_str + num);
      break;
    };
    case 3: {
      // dex
      auto sf_dex = CharacterStatGameInstance::GetDexAp();
      CharacterStatGameInstance::SetDexAp(sf_dex + num);
      break;
    };
    case 4: {
      // int
      auto sf_int = CharacterStatGameInstance::GetIntAp();
      CharacterStatGameInstance::SetIntAp(sf_int + num);
      break;
    };
    case 5: {
      // luk
      auto sf_luk = CharacterStatGameInstance::GetLukAp();
      CharacterStatGameInstance::SetLukAp(sf_luk + num);
      break;
    };
  }
  CharacterStatGameInstance::SetRemainAp(r_ap - num);
  CharacterStatGameInstance::Update();
  Close();
}

#ifndef NDEBUG
void NoticeUiSystem::EventButtonWorldmapTeleport() {
  auto p = std::any_cast<uint32_t>(NoticeUiSystem::data_);
  SceneSystemInstance::EnterPrepare(p, u"sp", 0);
}
#endif  // !NDEBUG

void NoticeUiSystem::EventButtonThrowMul() {
  if (CharacterLogicSystem::IsAlert()) {
    type_ = NoticeEnum::kCannotThrow;
    CursorGameInstance::cursor_hand_ = std::nullopt;
    return;
  }
  uint64_t itm_num = 0;
  std::u16string itm_id;
  std::polymorphic<GameItem>* item = nullptr;
  const bool is_meso =
      std::any_cast<std::nullptr_t>(&NoticeUiSystem::data_) != nullptr;
  if (is_meso) {
    itm_id = u"0";
    itm_num = PackageGameInstance::meso_;
  } else {
    item =
        std::any_cast<std::polymorphic<GameItem>*>(NoticeUiSystem::data_);
    itm_id = (*item)->id;
    itm_num = static_cast<uint64_t>(ItemGameInstance::LoadItemNum(*item));
  }
  // 数量框打开后若这叠现金道具正处于效果激活状态，仍要拦住，不能绕过
  // StartHandDrop 的那道检查把它扣掉。
  if (item != nullptr && ItemGameInstance::IsActiveEffectItem((*item)->id)) {
    const bool english = WzResource::GetLanguage() == WzLanguage::kEnglish;
    type_ = NoticeEnum::kShopNotice;
    notice_text_ = WzResource::LoadMSString(
        u"cannotDropEffectItemAlert",
        english ? u"You cannot drop the effect item while its effect is active. "
                  u"Cancel the effect first."
                : u"使用中的效果道具无法丢弃，请先取消效果。");
    CursorGameInstance::cursor_hand_ = std::nullopt;
    return;
  }
  auto throw_num = SafeInt(text_.text);
  if (throw_num <= 0) {
    return;
  }
  if (is_meso) {
    // maplegd 金币丢弃：10 .. min(meso, 10000)，死亡/禁丢地图直接拒绝。
    if (CharacterStatGameInstance::GetHp() <= 0) {
      type_ = NoticeEnum::kShopNotice;
      notice_text_ = WzResource::LoadMSString(
          u"notice/t1", u"You can't do it once you're dead.");
      return;
    }
    if (MapInfoGameInstance::IsDropDisabled(SceneSystemInstance::map_id_)) {
      type_ = NoticeEnum::kShopNotice;
      notice_text_ = WzResource::LoadMSString(
          u"notice/t2", u"You cannot drop the item here.");
      return;
    }
    // 爬到绳/梯上时 self_fh_ 为 0，但人仍在当前地图内，可以把金币扔到
    // 下方地面（服务端 CreateDts 会从抛物线起点找落点）。只有真正悬空、
    // 脚下既无 foothold 又不在绳/梯上时才拒绝。
    const bool on_foothold =
        FootholdGameInstance::data_.contains(CharacterLogicSystem::self_fh_);
    const bool on_ladder_or_rope = CharacterLogicSystem::self_lr_ != 0;
    if (!on_foothold && !on_ladder_or_rope) {
      type_ = NoticeEnum::kShopNotice;
      notice_text_ = WzResource::LoadMSString(
          u"notice/t3", u"You cannot drop the item here.");
      return;
    }
    const uint64_t high = std::min<uint64_t>(itm_num, 10000);
    if (throw_num < 10 || static_cast<uint64_t>(throw_num) > high) {
      type_ = NoticeEnum::kShopNotice;
      notice_text_ = WzResource::LoadMSString(u"notice/t4",
                                              u"You can't drop that amount.");
      return;
    }
  }
  if (static_cast<uint64_t>(throw_num) > itm_num) {
    type_ = NoticeEnum::kShopbuySellNoNum;
    CursorGameInstance::cursor_hand_ = std::nullopt;
    return;
  }
  // 可堆叠现金道具：按对话框选的数量在本机扣除并抛出，效果与点装一致
  //（不生成地面掉落，也不发服务端）。
  if (item != nullptr && (*item)->type == ItemEnum::kCash) {
    auto drop_item = *item;
    ItemGameInstance::SetItemNum(drop_item, throw_num);
    DropGameInstance::SpawnFadeItem(drop_item);
    ItemGameInstance::DecItemNum(*item, throw_num);
    CursorGameInstance::cursor_hand_ = std::nullopt;
    AudioGameInstance::PlayNow(u"UI.img/DragEnd");
    Close();
    return;
  }
  // 真正发包时才占用 500ms 请求间隔。
  PackageUiSystem::MarkInventoryAction();
  fbs::DropT dt;
  fbs::ItemT it;
  it.item_id = std::stoi(std::string{itm_id.begin(), itm_id.end()});
  it.item_num = throw_num;
  dt.drop.Set(it);
  dt.x1 = CharacterGameInstance::self_.pos.x;
  dt.y1 = CharacterGameInstance::self_.pos.y;
  dt.page = CharacterGameInstance::self_.page;
  fbs::ClientCharacterDropT cct;
  cct.map_id = SceneSystemInstance::map_id_;
  cct.payload = std::make_unique<fbs::DropT>(dt);
  cct.request_id = ClientRequest::NextRequestId();
  ClientRequest::SendToHost(cct);
  // 服务端回 ServerCharacterDrop 才扣背包并放开光标；回执没到会自动重发同一份
  // 请求（请求号不变，服务端只补回执、不再造第二件掉落）。
  CursorLogicSystem::BeginHandDropWait(cct);
  // Close() 会清掉光标手持物，但扣背包道具要等服务器回包时按手持槽位来算
  // （ServerDropInstance::HandleServerDrop 用 cursor_hand_ 定位
  //  data_[val][sub_val]，找不到就当成金币丢弃处理），所以这里把手持物留到
  // 回包，由 HandleServerDrop 自己清。
  const auto hand = CursorGameInstance::cursor_hand_;
  Close();
  CursorGameInstance::cursor_hand_ = hand;
}

void NoticeUiSystem::EventButtonThrowClose() {
  CursorGameInstance::cursor_hand_ = std::nullopt;
  Close();
}

void NoticeUiSystem::EventButtonQuestGiveup() {
  auto confirm = std::move(on_confirm_);
  on_confirm_ = nullptr;
  Close();
  if (confirm) {
    confirm();
  }
}

void NoticeUiSystem::EventButtonShopRecharge() {
  auto confirm = std::move(on_confirm_);
  on_confirm_ = nullptr;
  // OK 走确认回调，不能触发 Cancel 回调。
  on_cancel_ = nullptr;
  Close();
  if (confirm) {
    confirm();
  }
}

void NoticeUiSystem::EventButtonEquipNoAp() {
  CursorGameInstance::cursor_hand_ = std::nullopt;
  Close();
}

bool NoticeUiSystem::EventUI(SDL_Event* event) {
  return DispatchButtonClick(GetComponent(), true);
}

void NoticeUiSystem::EventInput(SDL_Event* event) {
  if (IsInputNotice(type_)) {
    text_.Event(event);
  }
}

void NoticeUiSystem::EventMotionBtAudio(SDL_Event* event) {
  static int8_t bt_audio = -1;
  int8_t bt_in = static_cast<int8_t>(ButtonHoverIndex(GetComponent()));
  if (bt_in != -1 && bt_audio != bt_in) {
    AudioGameInstance::PlayNow(u"UI.img/BtMouseOver");
  }
  bt_audio = bt_in;
}

bool NoticeUiSystem::Event(SDL_Event* event) {
  EventInput(event);
  switch (event->type) {
    case SDL_EVENT_KEY_DOWN: {
      auto scan_code = event->key.scancode;
      switch (scan_code) {
        case SDL_SCANCODE_ESCAPE: {
          AudioGameInstance::PlayNow(u"UI.img/BtMouseClick");
          EventClose();
          if (type_ == NoticeEnum::kThrowMul) {
            CursorGameInstance::cursor_hand_ = std::nullopt;
          }
          break;
        }
        case SDL_SCANCODE_RETURN:
        case SDL_SCANCODE_KP_ENTER: {
          switch (type_) {
            case NoticeEnum::kShopbuy:
            case NoticeEnum::kShopbuyMul: {
              EventButtonShopbuy();
              break;
            }
            case NoticeEnum::kShopbuySell:
            case NoticeEnum::kShopbuySellMul: {
              EventButtonShopbuySell();
              break;
            }
            case NoticeEnum::kApInc: {
              EventButtonApInc();
              break;
            }
#ifndef NDEBUG
            case NoticeEnum::kWorldmapTeleport: {
              EventButtonWorldmapTeleport();
              break;
            }
#endif
            case NoticeEnum::kThrowMul: {
              EventButtonThrowMul();
              break;
            }
            case NoticeEnum::kQuestGiveup: {
              EventButtonQuestGiveup();
              break;
            }
            case NoticeEnum::kShopRecharge: {
              EventButtonShopRecharge();
              break;
            }
            case NoticeEnum::kShopPrice:
            case NoticeEnum::kStorageCount:
            case NoticeEnum::kConfirm: {
              // 数字输入 / 通用确认：走 on_confirm_（与充值确认同模式）。
              EventButtonShopRecharge();
              break;
            }
            default: {
              Close();
              break;
            }
          }
          break;
        }
        default: {
          break;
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
  return false;
}

bool NoticeUiSystem::CursorIn() {
  auto [w, h] = LoadWh();
  auto& mouse = Window::mouse_pos_;
  SDL_FRect pos_rect{pos_.x, pos_.y, w, h};
  return SDL_PointInRectFloat(&mouse, &pos_rect);
}

}  // namespace sdlms
