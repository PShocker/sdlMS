#include "src/client/system/ui/notice_ui_system.h"

#include "src/client/system/ui/trade_ui_system.h"
#include "src/client/game/game_shop.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/foothold_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/map_info_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/system/ui/package_ui_system.h"
#include "src/client/game_instance/shop_game_instance.h"
#include "src/client/game_instance/text_game_instance.h"
#include "src/client/system/input/keyboard_input_system.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/component/text_input.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/client/system/ui/shop_ui_system.h"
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

}  // namespace


void NoticeUiSystem::RenderBackgrnd() {
  wz::Node* node;

  switch (type_) {
    case NoticeEnum::kWorldmapDisable:

    case NoticeEnum::kWorldmapTeleport:

    case NoticeEnum::kEquipNoAbility:

    case NoticeEnum::kEquipNoSpace:

    case NoticeEnum::kShopbuyNoMeso:

    case NoticeEnum::kNoEquipSpace:

    case NoticeEnum::kNoConsumeSpace:

    case NoticeEnum::kNoInstallSpace:

    case NoticeEnum::kNoEtcSpace:

    case NoticeEnum::kNoCashSpace:

    case NoticeEnum::kNoDecoSpace:

    case NoticeEnum::kNoStorageSpace:

    case NoticeEnum::kShopbuySell:

    case NoticeEnum::kShopbuySellNoNum:

    case NoticeEnum::kCannotThrow:

    case NoticeEnum::kCannotChangeEquip:

    case NoticeEnum::kShopbuy:

    case NoticeEnum::kQuestGiveup:

    case NoticeEnum::kShopRecharge:
    case NoticeEnum::kCraftState:
    case NoticeEnum::kMinigameRoomFull:
    case NoticeEnum::kMinigameUndo:
    case NoticeEnum::kMinigameNotice:
    case NoticeEnum::kShopNotice:
    case NoticeEnum::kConfirm: {
      node = WzResource::ui_->find(u"PopupWindow.img/Notice1");

      break;
    }

    case NoticeEnum::kApInc:

    case NoticeEnum::kShopbuySellMul:

    case NoticeEnum::kShopbuyMul:

    case NoticeEnum::kThrowMul:

    case NoticeEnum::kShopPrice:

    case NoticeEnum::kStorageCount: {
      node = WzResource::ui_->find(u"PopupWindow.img/Notice2");

      break;
    }
  }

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

  std::vector<wz::Node*> buttons_node = {};

  std::vector<SDL_FRect> buttons_rect = {};

  auto [w, h] = LoadWh();

  switch (type_) {
    case NoticeEnum::kWorldmapDisable:

    case NoticeEnum::kWorldmapTeleport:

    case NoticeEnum::kApInc:

    case NoticeEnum::kShopbuySell:

    case NoticeEnum::kShopbuySellMul:

    case NoticeEnum::kShopbuySellNoNum:

    case NoticeEnum::kCannotThrow:

    case NoticeEnum::kCannotChangeEquip:

    case NoticeEnum::kShopbuy:

    case NoticeEnum::kShopbuyMul:

    case NoticeEnum::kShopbuyNoMeso:

    case NoticeEnum::kNoEquipSpace:

    case NoticeEnum::kNoConsumeSpace:

    case NoticeEnum::kNoInstallSpace:

    case NoticeEnum::kNoEtcSpace:

    case NoticeEnum::kNoCashSpace:

    case NoticeEnum::kNoDecoSpace:

    case NoticeEnum::kNoStorageSpace:

    case NoticeEnum::kEquipNoAbility:

    case NoticeEnum::kThrowMul:

    case NoticeEnum::kEquipNoSpace:

    case NoticeEnum::kQuestGiveup:

    case NoticeEnum::kShopRecharge:
    case NoticeEnum::kCraftState:
    case NoticeEnum::kMinigameRoomFull:
    case NoticeEnum::kMinigameUndo:
    case NoticeEnum::kMinigameNotice:
    case NoticeEnum::kShopPrice:
    case NoticeEnum::kShopNotice:
    case NoticeEnum::kStorageCount:
    case NoticeEnum::kConfirm: {
      buttons_node = {

          WzResource::ui_->find(u"Basic.img/BtOK2"),

          WzResource::ui_->find(u"Basic.img/BtCancel2"),

      };

      buttons_rect = {

          {w - 105, h - 30, 47, 18},

          {w - 55, h - 30, 47, 18},

      };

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

    components_.push_back(button);
  }


  switch (type_) {
    case NoticeEnum::kShopbuy:


  case NoticeEnum::kShopbuyMul: {
      std::get<Button>(components_[0]).callback = EventButtonShopbuy;

      std::get<Button>(components_[1]).callback = Close;

      break;
    }

    case NoticeEnum::kApInc: {
      std::get<Button>(components_[0]).callback = EventButtonApInc;

      std::get<Button>(components_[1]).callback = Close;

      break;
    }

    case NoticeEnum::kWorldmapTeleport: {
      std::get<Button>(components_[0]).callback = EventButtonWorldmapTeleport;

      std::get<Button>(components_[1]).callback = Close;

      break;
    }

    case NoticeEnum::kShopbuySell:

    case NoticeEnum::kShopbuySellMul: {
      std::get<Button>(components_[0]).callback = EventButtonShopbuySell;

      std::get<Button>(components_[1]).callback = Close;

      break;
    }

    case NoticeEnum::kThrowMul: {
      std::get<Button>(components_[0]).callback = EventButtonThrowMul;

      std::get<Button>(components_[1]).callback = EventButtonThrowClose;

      break;
    }

    case NoticeEnum::kQuestGiveup: {
      std::get<Button>(components_[0]).callback = EventButtonQuestGiveup;

      std::get<Button>(components_[1]).callback = Close;

      break;
    }

    case NoticeEnum::kShopRecharge: {
      std::get<Button>(components_[0]).callback = EventButtonShopRecharge;

      std::get<Button>(components_[1]).callback = Close;

      break;
    }

    case NoticeEnum::kEquipNoAbility: {
      std::get<Button>(components_[0]).callback = EventButtonEquipNoAp;

      std::get<Button>(components_[1]).callback = EventButtonEquipNoAp;

      break;
    }

    case NoticeEnum::kCannotChangeEquip: {
      std::get<Button>(components_[0]).callback = EventButtonEquipNoAp;
      std::get<Button>(components_[1]).callback = EventButtonEquipNoAp;
      break;
    }

    case NoticeEnum::kShopPrice:

    case NoticeEnum::kShopNotice:

    case NoticeEnum::kStorageCount:
    case NoticeEnum::kConfirm: {
      // 数字输入 / 通用确认：OK 走 on_confirm_（与充值确认同模式），Cancel 丢弃。
      std::get<Button>(components_[0]).callback = EventButtonShopRecharge;
      std::get<Button>(components_[1]).callback = Close;
      break;
    }

    case NoticeEnum::kMinigameUndo: {
      std::get<Button>(components_[0]).callback = EventButtonMinigameUndoAccept;
      std::get<Button>(components_[1]).callback = EventButtonMinigameUndoReject;
      break;
    }

    case NoticeEnum::kMinigameNotice: {
      std::get<Button>(components_[0]).callback = Close;
      std::get<Button>(components_[1]).callback = Close;
      break;
    }

    default: {
      std::get<Button>(components_[0]).callback = Close;

      std::get<Button>(components_[1]).callback = Close;

      break;
    }
  }


  return components_;
}


void NoticeUiSystem::RenderText() {
  std::u16string text = u"";

  SDL_FPoint p;

  switch (type_) {
    case NoticeEnum::kShopbuy: {
      auto n = WzResource::LoadMSNode(u"buyItem");

      text = static_cast<wz::Property<std::u16string>*>(n)->get();

      p = {20, 20};

      break;
    }

  case NoticeEnum::kShopbuyMul: {
      auto n =

          WzResource::LoadMSNode(u"buyItemMul");

      text = static_cast<wz::Property<std::u16string>*>(n)->get();

      p = {20, 20};

      break;
    }

    case NoticeEnum::kShopbuyNoMeso: {
      auto n = WzResource::LoadMSNode(u"noMeso");

      text = static_cast<wz::Property<std::u16string>*>(n)->get();

      p = {20, 20};

      break;
    }

    case NoticeEnum::kNoEquipSpace: {
      auto n =

          WzResource::LoadMSNode(u"noEqpSpace");

      text = static_cast<wz::Property<std::u16string>*>(n)->get();

      p = {20, 20};

      break;
    }

    case NoticeEnum::kNoConsumeSpace: {
      auto n =

          WzResource::LoadMSNode(u"noConSpace");

      text = static_cast<wz::Property<std::u16string>*>(n)->get();

      p = {20, 20};

      break;
    }

    case NoticeEnum::kNoInstallSpace: {
      auto n =

          WzResource::LoadMSNode(u"noInsSpace");

      text = static_cast<wz::Property<std::u16string>*>(n)->get();

      p = {20, 20};

      break;
    }

    case NoticeEnum::kNoEtcSpace: {
      auto n =

          WzResource::LoadMSNode(u"noEtcSpace");

      text = static_cast<wz::Property<std::u16string>*>(n)->get();

      p = {20, 20};

      break;
    }

    case NoticeEnum::kNoCashSpace: {
      auto n =

          WzResource::LoadMSNode(u"noCashSpace");

      text = static_cast<wz::Property<std::u16string>*>(n)->get();

      p = {20, 20};

      break;
    }

    case NoticeEnum::kNoDecoSpace: {
      auto n =

          WzResource::LoadMSNode(u"noDecoSpace");

      text = static_cast<wz::Property<std::u16string>*>(n)->get();

      p = {20, 20};

      break;
    }

    case NoticeEnum::kNoStorageSpace: {
      auto n = WzResource::LoadMSNode(

          u"noStorageSpace");

      text = static_cast<wz::Property<std::u16string>*>(n)->get();

      p = {20, 20};

      break;
    }

    case NoticeEnum::kEquipNoAbility: {
      auto n =

          WzResource::LoadMSNode(u"noAbility");

      text = static_cast<wz::Property<std::u16string>*>(n)->get();

      p = {20, 20};

      break;
    }

    case NoticeEnum::kEquipNoSpace: {
      auto n =

          WzResource::LoadMSNode(u"noEqpSpace");

      text = static_cast<wz::Property<std::u16string>*>(n)->get();

      p = {20, 20};

      break;
    }

    case NoticeEnum::kShopbuySell: {
      auto n = WzResource::LoadMSNode(u"sellItem");

      text = static_cast<wz::Property<std::u16string>*>(n)->get();

      p = {20, 20};

      break;
    }

    case NoticeEnum::kShopbuySellMul: {
      auto n =

          WzResource::LoadMSNode(u"sellItemMul");

      text = static_cast<wz::Property<std::u16string>*>(n)->get();

      p = {20, 20};

      break;
    }

    case NoticeEnum::kCannotThrow: {
      text = WzResource::LoadMSString(u"cannotDropItemAlert");

      p = {20, 20};

      break;
    }

    case NoticeEnum::kCraftState: {
      // 制作失败的具体原因（材料/金币/背包空间/技能等级）由 craft_ui_system
      // 填进 notice_text_；没填时回退到 095 的"制作时不能移动"提示。
      text = notice_text_.empty()
                 ? WzResource::LoadMSString(u"cannotCraftNotStanding")
                 : notice_text_;
      p = {20, 20};
      break;
    }
    case NoticeEnum::kShopPrice: {
      // 摆摊上架单价输入（095 PutItem）。
      text = WzResource::LoadMSString(u"shopPricePrompt");
      p = {20, 20};
      break;
    }
    case NoticeEnum::kMinigameUndo:
    case NoticeEnum::kMinigameNotice:
    case NoticeEnum::kShopNotice:

    case NoticeEnum::kStorageCount: {
      text = notice_text_;
      p = {20, 20};
      break;
    }
    case NoticeEnum::kConfirm: {
      // 通用 Yes/No：文本由调用方填 notice_text_。
      text = notice_text_;
      p = {20, 20};
      break;
    }
    case NoticeEnum::kMinigameRoomFull: {
      text = WzResource::LoadMSString(u"minigameRoomInGame");
      p = {20, 20};
      break;
    }
    case NoticeEnum::kCannotChangeEquip: {
      text = WzResource::LoadMSString(u"cannotChangeEquipAlert");

      p = {20, 20};

      break;
    }

    case NoticeEnum::kShopbuySellNoNum: {
      auto n =

          WzResource::LoadMSNode(u"sellNoNum");

      text = static_cast<wz::Property<std::u16string>*>(n)->get();

      p = {20, 20};

      break;
    }

    case NoticeEnum::kApInc: {
      // 角色加点提示框固定文�?
      text = WzResource::LoadMSString(

          u"apAddPrompt", u"Please enter the number of AP to add.");

      p = {20, 20};

      break;
    }

    case NoticeEnum::kWorldmapDisable: {
      auto n =

          WzResource::LoadMSNode(u"worldMapDis");

      text = static_cast<wz::Property<std::u16string>*>(n)->get();

      p = {20, 20};

      break;
    }

    case NoticeEnum::kWorldmapTeleport: {
      auto n =

          WzResource::LoadMSNode(u"worldMapTel");

      text = static_cast<wz::Property<std::u16string>*>(n)->get();

      p = {20, 20};

      break;
    }

    case NoticeEnum::kThrowMul: {
      auto n = WzResource::LoadMSNode(u"throwMul");

      text = static_cast<wz::Property<std::u16string>*>(n)->get();

      p = {20, 20};

      break;
    }

    case NoticeEnum::kQuestGiveup: {
      text = WzResource::LoadMSString(

          u"forfeitQuest", u"Do you want to forfeit this quest?");

      p = {20, 20};

      break;
    }

    case NoticeEnum::kShopRecharge: {
      uint64_t cost = 0;

      if (auto p = std::any_cast<uint64_t>(&data_); p != nullptr) {
        cost = *p;
      }

      auto num = TextGameInstance::FormatWithCommas(cost);

      text = WzResource::LoadMSString(

                 u"rechargeStar",

                 u"Recharge this throwing star to full?\nCost: ") +

             TextGameInstance::LoadU16str(num.c_str()) +

             WzResource::LoadMSString(u"mesosSuffix", u" mesos");

      p = {20, 20};

      break;
    }

    default: {
      break;
    }
  }

  if (!text.empty()) {

    Freetype::LoadSize(12);

    Freetype::LoadColor(255, 255, 255, 255);

    // 文字宽度按弹窗实际宽度算（右边留 24px）：以前写死 240，加上 x=20 的
    // 起点会压到蓝色底板右侧（如 "Crafting is only available near crafting
    // tools." 会顶出边框）。
    auto [dw, dh] = LoadWh();

    const float text_w = std::max(60.0f, static_cast<float>(dw) - p.x - 24.0f);

    Freetype::DrawStr(text, pos_.x + p.x, pos_.y + p.y, text_w, 1.3);
  }
}


void NoticeUiSystem::RenderInput() {
  switch (type_) {
    case NoticeEnum::kApInc:
    case NoticeEnum::kShopbuySellMul:
    case NoticeEnum::kShopbuyMul:
    case NoticeEnum::kThrowMul:
    case NoticeEnum::kShopPrice:
    case NoticeEnum::kStorageCount: {
      text_.Render();
      break;
    }

    default: {
      break;
    }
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
    auto wh = LoadWh();

    auto& camera = CameraGameInstance::camera_;

    pos_.x = (camera.w - wh.x) / 2;

    pos_.y = (camera.h - wh.y) / 2;


    switch (type_) {
      case NoticeEnum::kApInc:

      case NoticeEnum::kShopbuySell:

      case NoticeEnum::kShopbuySellMul:

      case NoticeEnum::kShopbuyMul:

      case NoticeEnum::kThrowMul:

      case NoticeEnum::kShopPrice:

      case NoticeEnum::kStorageCount: {
        text_ = {

            .max_size = 9,

            .text = u"1",

            .composition = {},

            .disable = false,

            .active = false,

            .r =

                SDL_Rect{

                    static_cast<int>(pos_.x + 18),

                    static_cast<int>(pos_.y + 40),

                    230,

                    20,  // 和 Notice2 白色输入框高度一致，文字才能真正垂直居中

                },

            .font_color = {0, 0, 0, 255},

            .cur_color = {0, 0, 0, 255},

            .font_size = 12,

        };

        text_.type.reset();

        text_.type.set(TextInput::kDigit);

        text_.cur = 1;

        text_.Active();

        break;
      }

      default: {
        break;
      }
    }


    switch (type_) {
      case NoticeEnum::kThrowMul: {
        // maplegd NumberDialog：金币默认 10；物品默认整组数量。
        uint64_t num = 0;
        if (std::any_cast<std::nullptr_t>(&NoticeUiSystem::data_) != nullptr) {
          num = 10;
        } else {
          auto p = std::any_cast<std::polymorphic<GameItem>*>(
              NoticeUiSystem::data_);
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
          auto p = std::any_cast<std::polymorphic<GameItem>*>(

              NoticeUiSystem::data_);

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
  // 交易拒绝提示关闭时同时关交易栏（OK / Cancel / X 三个入口都会走到这里）
  if (type_ == NoticeEnum::kShopNotice && TradeUiSystem::IsOpen()) {
    TradeUiSystem::Close();  // 交易拒绝提示关闭时同时关交易栏
  }
  std::erase(System::render_systems_, Render);

  std::erase(System::event_systems_, Event);

  on_confirm_ = nullptr;
  if (cancel) {
    cancel();
  }
}


SDL_FPoint NoticeUiSystem::LoadWh() {
  switch (type_) {
    case NoticeEnum::kWorldmapDisable:

    case NoticeEnum::kWorldmapTeleport:

    case NoticeEnum::kShopbuySell:

    case NoticeEnum::kShopbuySellNoNum:

    case NoticeEnum::kCannotThrow:

    case NoticeEnum::kCannotChangeEquip:

    case NoticeEnum::kShopbuy:

    case NoticeEnum::kShopbuyNoMeso:

    case NoticeEnum::kNoEquipSpace:

    case NoticeEnum::kNoConsumeSpace:

    case NoticeEnum::kNoInstallSpace:

    case NoticeEnum::kNoEtcSpace:

    case NoticeEnum::kNoCashSpace:

    case NoticeEnum::kNoDecoSpace:

    case NoticeEnum::kNoStorageSpace:

    case NoticeEnum::kEquipNoAbility:

    case NoticeEnum::kEquipNoSpace:

    case NoticeEnum::kQuestGiveup:

    case NoticeEnum::kShopRecharge:
    case NoticeEnum::kCraftState:
    case NoticeEnum::kMinigameRoomFull:
    case NoticeEnum::kMinigameUndo:
    case NoticeEnum::kMinigameNotice:
    case NoticeEnum::kShopNotice:
    case NoticeEnum::kConfirm: {
      return {266, 116};
    }

    case NoticeEnum::kApInc:

    case NoticeEnum::kShopbuySellMul:

    case NoticeEnum::kShopbuyMul:

    case NoticeEnum::kThrowMul:

    case NoticeEnum::kShopPrice:

    case NoticeEnum::kStorageCount:
      return {266, 119};
  }

  return {0, 0};
}


void NoticeUiSystem::EventButtonMinigameUndoAccept() {
  fbs::ClientCharacterMinigameT m;
  m.step = 7;  // 悔棋答复
  m.x = 1;
  ClientRequest::SendToHost(m);
  Close();
}

void NoticeUiSystem::EventButtonMinigameUndoReject() {
  fbs::ClientCharacterMinigameT m;
  m.step = 7;  // 悔棋答复
  m.x = 0;
  ClientRequest::SendToHost(m);
  Close();
}

void NoticeUiSystem::EventClose() {
  Close();
}


void NoticeUiSystem::EventButtonShopbuy() {
  auto p = std::any_cast<const GameShopItem*>(NoticeUiSystem::data_);

  auto itm = p->item;

  int bought_num = itm->type == ItemEnum::kEquip

                       ? 1

                       : ItemGameInstance::LoadItemNum(itm);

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

        auto itm_num =

            ItemGameInstance::LoadItemNum(must[*must_index].item);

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

      auto sell_num =

          SafeInt(text_.text);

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


void NoticeUiSystem::EventButtonWorldmapTeleport() {
  auto p = std::any_cast<uint32_t>(NoticeUiSystem::data_);

  SceneSystemInstance::EnterPrepare(p, u"sp", 0);
}


void NoticeUiSystem::EventButtonThrowMul() {
  if (CharacterLogicSystem::IsAlert()) {
    type_ = NoticeEnum::kCannotThrow;

    CursorGameInstance::cursor_hand_ = std::nullopt;

    return;
  }

  uint64_t itm_num = 0;

  std::u16string itm_id;

  const bool is_meso = std::any_cast<std::nullptr_t>(&NoticeUiSystem::data_) != nullptr;
  if (is_meso) {
    itm_id = u"0";

    itm_num = PackageGameInstance::meso_;

  } else {
    auto p = std::any_cast<std::polymorphic<GameItem>*>(NoticeUiSystem::data_);

    itm_id = (*p)->id;

    itm_num = static_cast<uint64_t>(ItemGameInstance::LoadItemNum(*p));
  }

  auto throw_num = SafeInt(text_.text);

  if (throw_num <= 0) {
    return;
  }

  if (is_meso) {
    // maplegd 金币丢弃：10 .. min(meso, 10000)，死亡/禁丢地图直接拒绝。
    if (CharacterStatGameInstance::GetHp() <= 0) {
      type_ = NoticeEnum::kShopNotice;
      notice_text_ = u"You can't do it once you're dead.";
      return;
    }
    if (MapInfoGameInstance::IsDropDisabled(SceneSystemInstance::map_id_)) {
      type_ = NoticeEnum::kShopNotice;
      notice_text_ = u"You cannot drop the item here.";
      return;
    }
    // maplegd has_floor_below：脚下没有可站立 foothold 时金币不能丢。
    if (!FootholdGameInstance::data_.contains(
            CharacterLogicSystem::self_fh_)) {
      type_ = NoticeEnum::kShopNotice;
      notice_text_ = u"You cannot drop the item here.";
      return;
    }
    const uint64_t high = std::min<uint64_t>(itm_num, 10000);
    if (throw_num < 10 || static_cast<uint64_t>(throw_num) > high) {
      type_ = NoticeEnum::kShopNotice;
      notice_text_ = u"You can't drop that amount.";
      return;
    }
  }

  if (static_cast<uint64_t>(throw_num) > itm_num) {
    type_ = NoticeEnum::kShopbuySellNoNum;

    CursorGameInstance::cursor_hand_ = std::nullopt;

    return;

  } else {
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

    ClientRequest::SendToHost(cct);


    CursorGameInstance::cursor_hand_net_ = {

        .type = CursorGameInstance::CursorHandNetType::kDrop,

    };

    // Close() 会清掉光标手持物，但扣背包道具要等服务器回包时按手持槽位来算
    // （ServerDropInstance::HandleServerDrop 用 cursor_hand_ 定位
    //  data_[val][sub_val]，找不到就当成金币丢弃处理），所以这里把手持物留到
    // 回包，由 HandleServerDrop 自己清。
    const auto hand = CursorGameInstance::cursor_hand_;

    Close();

    CursorGameInstance::cursor_hand_ = hand;
  }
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
  switch (type_) {
    case NoticeEnum::kApInc:

    case NoticeEnum::kShopbuySellMul:

    case NoticeEnum::kShopbuyMul:

    case NoticeEnum::kThrowMul:

    case NoticeEnum::kShopPrice:

    case NoticeEnum::kStorageCount: {
      text_.Event(event);
    }

    default: {
      break;
    }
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

        case SDL_SCANCODE_RETURN: {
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

            case NoticeEnum::kWorldmapTeleport: {
              EventButtonWorldmapTeleport();

              break;
            }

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

    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        if (CursorGameInstance::cursor_ui_ == Render) {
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
