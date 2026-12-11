#include "src/client/system/logic/cursor_logic_system.h"

#include "src/client/game/game_item.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/drop_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/keyboard_game_instance.h"
#include "src/client/game_instance/npc_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/quest_game_instance.h"
#include "src/client/game_instance/random_game_instance.h"
#include "src/client/game_instance/shop_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/logic/npc_logic_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/avatar_result_ui_system.h"
#include "src/client/system/ui/character_info_ui_system.h"
#include "src/client/system/ui/character_stat_ui_system.h"
#include "src/client/system/ui/chat_log_ui_system.h"
#include "src/client/system/ui/context_menu_ui_system.h"
#include "src/client/system/ui/craft_ui_system.h"
#include "src/client/system/ui/effect_settings_ui_system.h"
#include "src/client/system/ui/equip_ui_system.h"
#include "src/client/system/ui/keybinding_ui_system.h"
#include "src/client/system/ui/login_notice_ui_system.h"
#include "src/client/system/ui/minimap_ui_system.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system/ui/option_ui_system.h"
#include "src/client/system/ui/npc_dlg_ui_system.h"
#include "src/client/system/ui/package_ui_system.h"
#include "src/client/system/ui/user_list_ui_system.h"
#include "src/client/system/ui/player_shop_ui_system.h"
#include "src/client/system/ui/popup_tip_ui_system.h"
#include "src/client/system/ui/video_ui_system.h"
#include "src/client/system/ui/cash_shop_ui_system.h"
#include "src/client/system/ui/beauty_ui_system.h"
#include "src/client/system/ui/maple_chat_ui_system.h"
#include "src/client/system/ui/pet_name_dlg_ui_system.h"
#include "src/client/system/ui/quest_alarm_ui_system.h"
#include "src/client/system/ui/quest_ui_system.h"
#include "src/client/system/ui/quick_slot_ui_system.h"
#include "src/client/system/ui/revive_ui_system.h"
#include "src/client/system/ui/minigame_card_ui_system.h"
#include "src/client/system/ui/minigame_omok_ui_system.h"
#include "src/client/system/ui/minigame_setup_ui_system.h"
#include "src/client/system/ui/shop_ui_system.h"
#include "src/client/system/ui/skill_ui_system.h"
#include "src/client/system/ui/statusbar_menu_ui_system.h"
#include "src/client/system/ui/statusbar_ui_system.h"
#include "src/client/system/ui/storage_ui_system.h"
#include "src/client/system/ui/trade_ui_system.h"
#include "src/client/system/ui/weather_dlg_ui_system.h"
#include "src/client/system/ui/megaphone_dlg_ui_system.h"
#include "src/client/system/ui/worldmap_ui_system.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/client.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/physic/physic.h"
#include "src/common/request/client_request.h"
#include "src/common/script/script.h"
#include "src/common/wz/wz_resource.h"
#include "src/server/server_main.h"

#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_scancode.h>
#include <wz/Property.h>
#include <wz/Wz.h>

#include <array>
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>

namespace sdlms {

std::optional<GameNpc> CursorLogicSystem::CursorNpc() {
  const auto& pos = Window::mouse_pos_;
  auto& camera = CameraGameInstance::camera_;
  for (auto& m : NpcGameInstance::data_) {
    for (auto& g_npc : m) {
      auto quest_rr = NpcGameInstance::LoadQuestRect(g_npc);
      if (quest_rr.has_value()) {
        auto quest_r = quest_rr.value();
        quest_r.x -= camera.x;
        quest_r.y -= camera.y;
        if (SDL_PointInRectFloat(&pos, &quest_r)) {
          return g_npc;
        }
      }
      auto npc_rect = NpcGameInstance::LoadRect(g_npc);
      npc_rect.x -= camera.x;
      npc_rect.y -= camera.y;
      if (SDL_PointInRectFloat(&pos, &npc_rect)) {
        return g_npc;
      }
    }
  }
  return std::nullopt;
}

bool CursorLogicSystem::RunPackageMotion() {
  auto index = PackageUiSystem::mouse_index_;
  if (!index.has_value()) {
    return false;
  }
  auto active_tab = PackageUiSystem::active_tab_;
  const auto& r = PackageGameInstance::data_[active_tab];
  if (index.value() >= r.size()) {
    return false;
  }
  if (r[index.value()]->id.empty()) {
    return false;
  }
  return true;
}

bool CursorLogicSystem::RunVscrollMotion() {
  return CursorGameInstance::cursor_vscr_;
}

void CursorLogicSystem::RunCursorAction(const std::u16string& action) {
  if (CursorGameInstance::cursor_type_ != action) {
    CursorGameInstance::cursor_type_ = action;
    CursorGameInstance::cursor_index_ = 0;
    CursorGameInstance::cursor_time_ = 0;
  }
}

bool CursorLogicSystem::RunDefault() {
  if (CursorGameInstance::cursor_hand_.has_value()) {
    if (!CursorGameInstance::modal_overlay_) {
      RunCursorAction(u"11");
      return true;
    }
  }
  // 左键按下时优先使用默认按下光标，不要让滚动条的 Cursor/7
  // (vscroll 的 u"9") 覆盖按下反馈。
  if (Window::mouse_state_ & SDL_BUTTON_LMASK) {
    RunCursorAction(u"12");
    return true;
  }
  if (CursorGameInstance::cursor_ui_ == nullptr) {
    if (!(Window::mouse_state_ & SDL_BUTTON_LMASK)) {
      auto npc = CursorNpc();
      if (npc.has_value()) {
        RunCursorAction(u"1");
        return true;
      }
    }
  }
  if (CursorGameInstance::cursor_ui_ == PackageUiSystem::Render &&
      !CursorGameInstance::modal_overlay_) {
    if (RunVscrollMotion()) {
      RunCursorAction(u"9");
      return true;
    }
    if (RunPackageMotion()) {
      RunCursorAction(u"5");
      return true;
    }
  }
  // 装备窗：悬停已穿戴的道具时也用“取道具”手型（maplegd get_cursor_state）。
  if (CursorGameInstance::cursor_ui_ == EquipUiSystem::Render &&
      !CursorGameInstance::modal_overlay_ &&
      EquipUiSystem::CursorOverItem()) {
    RunCursorAction(u"5");
    return true;
  }
  if (CursorGameInstance::cursor_ui_ == CharacterInfoUiSystem::Render) {
    if (RunVscrollMotion()) {
      RunCursorAction(u"9");
      return true;
    }
  }
  if (CursorGameInstance::cursor_ui_ == SkillUiSystem::Render) {
    if (RunVscrollMotion()) {
      RunCursorAction(u"9");
      return true;
    }
  }
  if (CursorGameInstance::cursor_ui_ == ShopUiSystem::Render) {
    if (RunVscrollMotion()) {
      RunCursorAction(u"9");
      return true;
    }
  }
  if (CursorGameInstance::cursor_ui_ == QuestUiSystem::Render) {
    if (RunVscrollMotion()) {
      RunCursorAction(u"9");
      return true;
    }
  }
  if (CursorGameInstance::cursor_ui_ == StorageUiSystem::Render) {
    if (RunVscrollMotion()) {
      RunCursorAction(u"9");
      return true;
    }
  }
  RunCursorAction(u"0");

  return true;
}

void CursorLogicSystem::RunCursorUi() {
  CursorGameInstance::cursor_ui_ = nullptr;
  CursorGameInstance::cursor_vscr_ = false;
  CursorGameInstance::modal_overlay_ = nullptr;
  // 095 CUIRevive 是模态框：死亡复活窗打开期间下层界面不接受输入、
  // 按钮不接受 hover（光标命中只允许复活窗自己）。先探测它是否存在。
  const bool revive_modal =
      std::ranges::contains(System::render_systems_, &ReviveUiSystem::Render);
  // 仓库是模态窗口：它下面的窗口一律不参与命中（上面新开的弹窗仍然可用）。
  const auto storage_it = std::ranges::find(
      System::render_systems_, &StorageUiSystem::Render);
  const bool storage_modal = storage_it != System::render_systems_.end();
  const auto storage_index = storage_modal
                                 ? storage_it - System::render_systems_.begin()
                                 : 0;
  for (auto it = System::render_systems_.rbegin();
       it != System::render_systems_.rend(); ++it) {
    auto fn = *it;
    if (revive_modal && fn != ReviveUiSystem::Render) {
      continue;
    }
    if (storage_modal &&
        (System::render_systems_.rend() - it - 1) < storage_index) {
      continue;  // 在仓库窗口下层
    }
    if (fn == MinimapUiSystem::Render) {
      if (MinimapUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == StatusbarUiSystem::Render) {
      if (StatusbarUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == ChatLogUiSystem::Render) {
      if (ChatLogUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == WorldmapUiSystem::Render) {
      if (WorldmapUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == EquipUiSystem::Render) {
      if (EquipUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == EffectSettingsUiSystem::Render) {
      if (EffectSettingsUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == PackageUiSystem::Render) {
      if (PackageUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == CharacterStatUiSystem::Render) {
      if (CharacterStatUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == CharacterInfoUiSystem::Render) {
      if (CharacterInfoUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == SkillUiSystem::Render) {
      if (SkillUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == CraftUiSystem::Render) {
      if (CraftUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == MinigameOmokUiSystem::Render) {
      // 五子棋房间窗口：模态；按钮要能 hover/点击，必须把 cursor_ui_ 指到它。
      CursorGameInstance::modal_overlay_ = fn;
      if (MinigameOmokUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == MinigameCardUiSystem::Render) {
      // 卡片配对房间窗口：同上。
      CursorGameInstance::modal_overlay_ = fn;
      if (MinigameCardUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == MinigameSetupUiSystem::Render) {
      // 095 开房设置弹窗是模态的：打开期间下层不接受输入/hover。
      CursorGameInstance::modal_overlay_ = fn;
      if (MinigameSetupUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == WeatherDlgUiSystem::Render) {
      // 095 CUtilDlgEx 天气留言框：模态，下层不接受输入/hover。
      CursorGameInstance::modal_overlay_ = fn;
      if (WeatherDlgUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == MegaphoneDlgUiSystem::Render) {
      // 扩音器留言框：模态，下层不接受输入/hover。
      CursorGameInstance::modal_overlay_ = fn;
      if (MegaphoneDlgUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == PetNameDlgUiSystem::Render) {
      // 宠物命名牌的输入框：模态，下层不接受输入/hover。
      CursorGameInstance::modal_overlay_ = fn;
      if (PetNameDlgUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == ReviveUiSystem::Render) {
      CursorGameInstance::modal_overlay_ = fn;
      if (ReviveUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == TradeUiSystem::Render) {
      if (TradeUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == AvatarResultUiSystem::Render) {
      // 美容结果框是模态的：打开期间下层不接收输入/hover。
      CursorGameInstance::modal_overlay_ = fn;
      if (AvatarResultUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == StorageUiSystem::Render) {
      // 仓库窗口是模态的：打开期间下层界面不接收输入/hover。
      CursorGameInstance::modal_overlay_ = fn;
      if (StorageUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == ContextMenuUiSystem::Render) {
      if (ContextMenuUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == UserListUiSystem::Render) {
      if (UserListUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == StatusbarMenuUiSystem::Render) {
      if (StatusbarMenuUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == NpcDlgUiSystem::Render) {
      CursorGameInstance::modal_overlay_ = fn;
      if (NpcDlgUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == ShopUiSystem::Render) {
      CursorGameInstance::modal_overlay_ = fn;
      if (ShopUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == NoticeUiSystem::Render) {
      CursorGameInstance::modal_overlay_ = fn;
      if (NoticeUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == QuestUiSystem::Render) {
      if (QuestUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == QuickSlotUiSystem::Render) {
      if (QuickSlotUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == QuestAlarmUiSystem::Render) {
      if (QuestAlarmUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == KeybindingUiSystem::Render) {
      if (KeybindingUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == OptionUiSystem::Render) {
      if (OptionUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == LoginNoticeUiSystem::Render) {
      CursorGameInstance::modal_overlay_ = fn;
    } else if (fn == PlayerShopUiSystem::Render) {
      // 玩家商店窗口：挡住下层窗口（否则下层 tooltip 会盖在它上面）。
      if (PlayerShopUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == MapleChatUiSystem::Render) {
      // 聊天室窗口：同上。
      if (MapleChatUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == BeautyUiSystem::Render) {
      // 美容/整容窗口：同上。
      if (BeautyUiSystem::CursorIn()) {
        CursorGameInstance::cursor_ui_ = fn;
      }
    } else if (fn == CashShopUiSystem::Render) {
      // 现金商店是整屏覆盖层：下层不参与 hover/输入。
      CursorGameInstance::modal_overlay_ = fn;
    } else if (fn == VideoUiSystem::Render) {
      // 视频播放在最顶层整屏覆盖：同上。
      CursorGameInstance::modal_overlay_ = fn;
    }
    if (CursorGameInstance::cursor_ui_ != nullptr ||
        CursorGameInstance::modal_overlay_ != nullptr) {
      break;
    }
  }
}

bool CursorLogicSystem::RunAnimate() {
  static auto cursor_node = WzResource::ui_->find(u"Cursor.img");
  auto type_node = cursor_node->get_child(CursorGameInstance::cursor_type_);
  auto child_count = type_node->children_count();
  auto index = std::to_string(CursorGameInstance::cursor_index_);
  type_node = type_node->get_child(index);
  if (type_node->type == wz::Type::UOL) {
    type_node = static_cast<wz::Property<wz::WzUOL>*>(type_node)->get_uol();
  }
  int delay = 0;
  if (type_node->get_child(u"delay")) {
    delay =
        static_cast<wz::Property<int>*>(type_node->get_child(u"delay"))->get();
  }
  CursorGameInstance::cursor_time_ += Window::delta_time_;
  if (CursorGameInstance::cursor_time_ >= delay) {
    CursorGameInstance::cursor_time_ = 0;
    CursorGameInstance::cursor_index_ += 1;
    CursorGameInstance::cursor_index_ =
        CursorGameInstance::cursor_index_ % child_count;
  }
  return true;
}

bool CursorLogicSystem::Run() {
  RunAnimate();
  RunDefault();
  RunCursorUi();
  return true;
}

bool CursorLogicSystem::EventCursorHand(SDL_Event* event) {
  // 1. 事件类型检查
  if (!event || event->type != SDL_EVENT_MOUSE_BUTTON_UP ||
      event->button.button != SDL_BUTTON_LEFT) {
    return false;
  }

  auto& cursor_hand = CursorGameInstance::cursor_hand_;
  auto& cursor_hand_net = CursorGameInstance::cursor_hand_net_;

  // 2. 前置条件检查
  if (CursorGameInstance::cursor_ui_ != nullptr || !cursor_hand.has_value() ||
      cursor_hand_net.has_value()) {
    return false;
  }

  // 3. 根据光标类型处理
  switch (cursor_hand->type) {
    case CursorGameInstance::CursorHandType::kKeybind: {
      auto c = (SDL_Scancode)cursor_hand->val;
      KeyboardGameInstance::EraseInput(c);
      cursor_hand = std::nullopt;
      AudioGameInstance::PlayNow(u"UI.img/DragEnd");
      break;
    }
    case CursorGameInstance::CursorHandType::kEquipment: {
      cursor_hand = std::nullopt;
      AudioGameInstance::PlayNow(u"UI.img/DragEnd");

      break;
    }
    case CursorGameInstance::CursorHandType::kSkill: {
      cursor_hand = std::nullopt;
      AudioGameInstance::PlayNow(u"UI.img/DragEnd");
      break;
    }
    case CursorGameInstance::CursorHandType::kPackage: {
      // 交易窗口打开时不允许把背包物品丢到地上（只保留交易里放/拿）
      if (TradeUiSystem::IsOpen()) {
        cursor_hand = std::nullopt;
        AudioGameInstance::PlayNow(u"UI.img/DragEnd");
        break;
      }
      // 095：alert 状态禁止丢弃物品，弹出不可丢弃提示。
      if (CharacterLogicSystem::IsAlert()) {
        NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kCannotThrow;
        NoticeUiSystem::Open();
        cursor_hand = std::nullopt;
        AudioGameInstance::PlayNow(u"UI.img/DragEnd");
        break;
      }
      int active_tab = cursor_hand->val;
      int sub_index = cursor_hand->sub_val;
      // Deco (cash cosmetic) items are not droppable ground items: dropping one
      // just clears the bag slot locally. No drop packet is sent, so the server
      // never broadcasts it to the map.
      auto& bag = PackageGameInstance::data_;
      if (active_tab >= 0 && active_tab < static_cast<int>(bag.size()) &&
          sub_index >= 0 && sub_index < static_cast<int>(bag[active_tab].size())) {
        auto& held = bag[active_tab][sub_index];
        if (!held->id.empty() && held->type == ItemEnum::kDeco) {
          // Play the normal throw-and-fall animation locally, then fade out.
          DropGameInstance::SpawnFadeItem(held);
          held = std::polymorphic<GameItem>(GameDecoItem{});
          cursor_hand = std::nullopt;
          AudioGameInstance::PlayNow(u"UI.img/DragEnd");
          break;
        }
      }
      // 处理装备丢弃
      if (active_tab == static_cast<int>(ItemEnum::kEquip)) {
        auto& equip = PackageGameInstance::data_[0][sub_index];
        fbs::DropT dt;

        fbs::EquipT et;
        et.equip_id =
            std::stoi(std::string(equip->id.begin(), equip->id.end()));
        dt.drop.Set(et);

        dt.x1 = CharacterGameInstance::self_.pos.x;
        dt.y1 = CharacterGameInstance::self_.pos.y;
        dt.page = CharacterGameInstance::self_.page;

        fbs::ClientCharacterDropT cct;
        cct.map_id = SceneSystemInstance::map_id_;
        cct.payload = std::make_unique<fbs::DropT>(dt);
        ClientRequest::SendToHost(cct);

        cursor_hand_net = {.type =
                               CursorGameInstance::CursorHandNetType::kDrop};
      }
      // 处理物品丢弃
      else {
        auto& itm = PackageGameInstance::data_[active_tab][sub_index];
        int num = ItemGameInstance::LoadItemNum(itm);
        auto itm_info = ItemGameInstance::LoadItemInfo(itm->id, 0);
        bool unit_price = itm_info->get_child(u"unitPrice");
        // 飞镖 0207 按整组处理，不能拆出单个丢弃。
        bool is_star = itm->id.starts_with(u"0207");

        // 数量>1且非单价物品，弹出多选对话框
        if (num > 1 && !unit_price && !is_star) {
          NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kThrowMul;
          NoticeUiSystem::data_ = &itm;
          NoticeUiSystem::Open();
          break;  // 不执行丢弃，等待用户选择数量
        }

        // 执行物品丢弃
        fbs::DropT dt;
        fbs::ItemT it;
        it.item_id = std::stoi(std::string(itm->id.begin(), itm->id.end()));
        it.item_num = std::max(0, num);
        dt.drop.Set(it);

        dt.x1 = CharacterGameInstance::self_.pos.x;
        dt.y1 = CharacterGameInstance::self_.pos.y;
        dt.page = CharacterGameInstance::self_.page;

        fbs::ClientCharacterDropT cct;
        cct.map_id = SceneSystemInstance::map_id_;
        cct.payload = std::make_unique<fbs::DropT>(dt);
        ClientRequest::SendToHost(cct);

        cursor_hand_net = {.type =
                               CursorGameInstance::CursorHandNetType::kDrop};
      }
      break;
    }
    default: {
      break;
    }
  }

  return false;
}

bool CursorLogicSystem::EventCharacter(SDL_Event* event) {
  bool r = false;
  switch (event->type) {
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (event->button.button == SDL_BUTTON_LEFT &&
          event->button.clicks >= 2) {
        if (CursorGameInstance::cursor_ui_ != nullptr) {
          break;
        }
        auto& camera = CameraGameInstance::camera_;
        // 先看自己，再看同图的其他玩家（要带上 client_id 供 TRADE 按钮用）
        auto try_open = [&](GameCharacter& g, uint64_t cid) {
          auto rect = CharacterLogicSystem::LoadRect(g);
          rect.x -= camera.x;
          rect.y -= camera.y;
          if (!SDL_PointInRectFloat(&Window::mouse_pos_, &rect)) {
            return false;
          }
          CharacterInfoUiSystem::character_ = g;
          CharacterInfoUiSystem::client_id_ = cid;
          CharacterInfoUiSystem::Close();
          CharacterInfoUiSystem::Open();
          return true;
        };
        if (try_open(CharacterGameInstance::self_, 0)) {
          return true;
        }
        for (auto&& entry : CharacterGameInstance::others_) {
          if (try_open(entry.second.g_character, entry.first)) {
            return true;
          }
        }
      } else if (event->button.button == SDL_BUTTON_RIGHT) {
        if (CursorGameInstance::cursor_ui_ != nullptr) {
          break;
        }
        auto others = CharacterGameInstance::others_;
        CharacterOtherData s{.g_character = CharacterGameInstance::self_};
        others[0] = s;
        auto& camera = CameraGameInstance::camera_;
        for (auto [k, v] : others) {
          auto rect = CharacterLogicSystem::LoadRect(v.g_character);
          rect.x -= camera.x;
          rect.y -= camera.y;
          bool ins = SDL_PointInRectFloat(&Window::mouse_pos_, &rect);
          if (ins) {
            ContextMenuUiSystem::pos_ = Window::mouse_pos_;
            ContextMenuUiSystem::client_id_ = k;
            ContextMenuUiSystem::client_name_ = v.g_character.name;
            ContextMenuUiSystem::Close();
            ContextMenuUiSystem::Open();
            return true;
          }
        }
      }
      break;
    }
    default: {
      break;
    }
  }
  return r;
}

namespace {

// 发型/脸型券：普通（Mystery）和皇家（Signature）两档，id 与显示名都从数据取。
struct BeautyCoupon {
  std::u16string id;
  std::u16string name;
};

std::array<BeautyCoupon, 2> LoadBeautyCoupons(bool hair) {
  const char16_t* ids[2] = {
      hair ? u"05150000" : u"05152000",  // Mystery Hair / Face Coupon
      hair ? u"05150100" : u"05152200",  // Signature Hair / Face Coupon
  };
  std::array<BeautyCoupon, 2> out;
  for (int i = 0; i < 2; ++i) {
    out[i].id = ids[i];
    out[i].name = ItemGameInstance::LoadItemText(out[i].id, u"name");
    if (out[i].name.empty()) {
      out[i].name = out[i].id;
    }
  }
  return out;
}

// 现金道具（GameCashItem）没有 num 字段，LoadItemNum 对它返回 0，
// 所以这里按格子计数：一个格子算一张（消耗/其它栏的堆叠数才用 LoadItemNum）。
int CountCoupon(const std::u16string& id) {
  int count = 0;
  for (auto& bucket : PackageGameInstance::data_) {
    for (auto& itm : bucket) {
      if (itm->id != id) {
        continue;
      }
      const int num = ItemGameInstance::LoadItemNum(itm);
      count += std::max(1, num);
    }
  }
  return count;
}

// 扣一张券：现金道具直接清空格子（不能 DecItemNum，它不认 kCash），
// 其它可堆叠栏正常减 1。
bool ConsumeCoupon(const std::u16string& id) {
  for (auto& bucket : PackageGameInstance::data_) {
    for (auto& itm : bucket) {
      if (itm->id != id) {
        continue;
      }
      const int num = ItemGameInstance::LoadItemNum(itm);
      if (num > 1) {
        ItemGameInstance::DecItemNum(itm, 1);
      } else if (itm->type == ItemEnum::kCash) {
        itm = std::polymorphic<GameItem>(std::in_place_type<GameCashItem>);
      } else if (itm->type == ItemEnum::kConsume) {
        itm = std::polymorphic<GameItem>(std::in_place_type<GameConsumeItem>);
      } else {
        itm = std::polymorphic<GameItem>(std::in_place_type<GameEtcItem>);
      }
      return true;
    }
  }
  return false;
}

// 选择档位后：检查/消耗背包里的券，随机换造型并弹出 Before/After 结果框。
void ConfirmBeautySalon(const std::u16string& npc_id, bool hair) {
  const auto coupons = LoadBeautyCoupons(hair);
  const int select =
      std::clamp<int>(NpcDlgUiSystem::select_, 0, static_cast<int>(coupons.size()) - 1);
  const auto& coupon = coupons[select];

  NpcDlgUiSystem::Close();

  if (CountCoupon(coupon.id) <= 0) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ =
        WzResource::LoadMSString(u"beautyCouponMissingPrefix") + coupon.name +
        WzResource::LoadMSString(u"beautyCouponMissingSuffix");
    NoticeUiSystem::Open();
    return;
  }

  const GameCharacter before = CharacterGameInstance::self_;
  const auto current = hair ? before.hair : before.face.id;
  const auto next = CharacterGameInstance::RandomStyle(current, hair);
  if (next.empty()) {
    return;
  }

  ConsumeCoupon(coupon.id);
  if (hair) {
    CharacterGameInstance::AddHair(CharacterGameInstance::self_, next);
  } else {
    CharacterGameInstance::AddFace(CharacterGameInstance::self_, next);
  }

  AvatarResultUiSystem::Open(
      before, CharacterGameInstance::self_,
      CharacterGameInstance::LoadStyleName(current, hair),
      CharacterGameInstance::LoadStyleName(next, hair), npc_id,
      hair ? WzResource::LoadMSString(u"beautyResultHair")
           : WzResource::LoadMSString(u"beautyResultFace"));
}

// 肤色沙龙：本地数据里身体/头部有 0000200X / 0001200X 七个肤色变体，
// 选一个直接换色并弹出 Before/After 结果框。
void ApplySkinSalon(const std::u16string& npc_id) {
  const int select = std::clamp<int>(NpcDlgUiSystem::select_, 0, 6);
  const uint8_t before_skin =
      CharacterGameInstance::GetSkin(CharacterGameInstance::self_);
  NpcDlgUiSystem::Close();
  if (static_cast<uint8_t>(select) == before_skin) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ = WzResource::LoadMSString(u"beautySameSkin");
    NoticeUiSystem::Open();
    return;
  }
  auto label = [](int skin) {
    const auto s = std::to_string(skin + 1);
    return std::u16string(u"肤色 ") + std::u16string(s.begin(), s.end());
  };
  const GameCharacter before = CharacterGameInstance::self_;
  CharacterGameInstance::SetSkin(static_cast<uint8_t>(select));
  AvatarResultUiSystem::Open(before, CharacterGameInstance::self_,
                             label(before_skin), label(select), npc_id,
                             u"肤色结果");
}

void ShowSkinSalon(const std::u16string& npc_id) {
  std::u16string text = u"想换成哪种肤色？";
  for (int i = 0; i < 7; ++i) {
    text += u"\n#L";
    text += static_cast<char16_t>(u'0' + i);
    text += u"#肤色 ";
    text += static_cast<char16_t>(u'1' + i);
    text += u"#l";
  }
  NpcDlgUiSystem::Close();
  NpcDlgUiSystem::npc_id_ = npc_id;
  NpcDlgUiSystem::type_ = NpcDlgUiSystem::NpcDlgEnum::kSelect;
  NpcDlgUiSystem::index_ = 0;
  NpcDlgUiSystem::max_index_ = 0;
  NpcDlgUiSystem::select_ = 0;
  NpcDlgUiSystem::max_select_ = 6;
  NpcDlgUiSystem::buttons_ = NpcDlgUiSystem::NpcDlgButton::kDefault;
  NpcDlgUiSystem::on_yes_ = nullptr;
  NpcDlgUiSystem::on_no_ = nullptr;
  NpcDlgUiSystem::on_ok_ = nullptr;
  NpcDlgUiSystem::cb_ = [npc_id] { ApplySkinSalon(npc_id); };
  NpcDlgUiSystem::text_ = text;
  NpcDlgUiSystem::time_ = Window::dt_now_;
  NpcDlgUiSystem::Open();
}

// 美容 NPC 的选择页：台词 + 两张券的图标 + 两个可选项。
void ShowBeautySalon(const std::u16string& npc_id, bool hair) {
  const auto coupons = LoadBeautyCoupons(hair);

  // 参考图里第一句（"I'm Natalie, ..."）不需要，直接从券的说明开始。
  std::u16string text;
  // 文本标记 #i<7 位 id>#（渲染器会自动补一个前导 0 变成 8 位）。
  auto icon_id = [](const std::u16string& id) {
    auto view = id | std::views::drop_while([](char16_t c) { return c == u'0'; });
    return std::u16string(view.begin(), view.end());
  };
  text += WzResource::LoadMSString(u"beautySalonIntroPrefix") + u"#i" +
          icon_id(coupons[0].id) + u"# #i" + icon_id(coupons[1].id) + u"#" +
          WzResource::LoadMSString(hair ? u"beautySalonActionHair"
                                        : u"beautySalonActionFace");
  text += WzResource::LoadMSString(u"beautySalonChoose");
  for (size_t i = 0; i < coupons.size(); ++i) {
    text += u"\n#L";
    text += static_cast<char16_t>(u'0' + i);
    text += u"#";
    text += coupons[i].name;
    text += u"#l";
  }

  NpcDlgUiSystem::Close();
  NpcDlgUiSystem::npc_id_ = npc_id;
  NpcDlgUiSystem::type_ = NpcDlgUiSystem::NpcDlgEnum::kSelect;
  NpcDlgUiSystem::index_ = 0;
  NpcDlgUiSystem::max_index_ = 0;
  NpcDlgUiSystem::select_ = 0;
  NpcDlgUiSystem::max_select_ = static_cast<int8_t>(coupons.size() - 1);
  NpcDlgUiSystem::buttons_ = NpcDlgUiSystem::NpcDlgButton::kDefault;
  NpcDlgUiSystem::on_yes_ = nullptr;
  NpcDlgUiSystem::on_no_ = nullptr;
  NpcDlgUiSystem::on_ok_ = nullptr;
  NpcDlgUiSystem::cb_ = [npc_id, hair] { ConfirmBeautySalon(npc_id, hair); };
  NpcDlgUiSystem::text_ = text;
  NpcDlgUiSystem::time_ = Window::dt_now_;
  NpcDlgUiSystem::Open();
}

}  // namespace

// 二转教官在 String.wz 里没有 d0；任务进行中时任务对话会只剩一个空框。
// 这里补一句进度提示，避免"在试炼场死亡复活后点教官出现空对话框"。
namespace {

std::u16string LoadQuestGreeting(const std::u16string& npc_id) {
  auto text = NpcGameInstance::LoadNpcText(npc_id, u"d0");
  if (!text.empty()) {
    return text;
  }
  const bool instructor = npc_id == u"0000227" || npc_id == u"0000319" ||
                          npc_id == u"0000424" || npc_id == u"0000514";
  if (instructor) {
    for (const auto& [id, quest] : QuestGameInstance::progress_quests_) {
      (void)quest;
      if (QuestGameInstance::LoadJobTestArea(id).has_value()) {
        return u"你的考验还没有结束。\n"
               u"把 30 颗试炼珠带回来，我才能承认你的实力。";
      }
    }
  }
  return u"……";
}

}  // namespace

bool CursorLogicSystem::EventClickNpc(GameNpc npc) {
  bool r = false;
  auto npc_id = npc.id;

  // 打造工具 NPC（800010-800015）：双击直接打开对应职业的打造 UI，不触发对话。
  // maplegd: open_tool(npc_id) → 检查 NPC ID → open(profession)。
  static const std::array<std::u16string, 6> station_ids = {
      u"800010", u"800011", u"800012", u"800013", u"800014", u"800015"};
  for (uint8_t i = 0; i < 6; ++i) {
    if (npc_id == station_ids[i]) {
      CraftUiSystem::Close();
      CraftUiSystem::selected_tab_ = i;
      CraftUiSystem::selected_recipe_ = 0;
      CraftUiSystem::recipe_scroll_ = 0;
      CraftUiSystem::Open();
      return true;
    }
  }

  // 美发 / 整容 NPC：参考图里的沙龙选择页（普通券 / 皇家券），
  // 选完检查并消耗背包里的券，再随机换造型并弹出 Before/After 结果框。
  const auto beauty = NpcGameInstance::LoadBeautyType(npc_id);
  if (beauty == NpcGameInstance::BeautyType::kSkin) {
    ShowSkinSalon(npc_id);
    return true;
  }
  if (beauty != NpcGameInstance::BeautyType::kNone) {
    ShowBeautySalon(npc_id, beauty == NpcGameInstance::BeautyType::kHair);
    return true;
  }

  // 制作台 NPC（0800010–0800015）：点它直接打开 craftUI 对应职业页签，
  // 不说台词（maplegd crafting_client.gd::open_tool）。
  if (npc_id.size() == 7 && npc_id.starts_with(u"080001")) {
    const uint8_t tab = static_cast<uint8_t>(npc_id.back() - u'0');
    if (tab < 6) {
      CraftUiSystem::selected_tab_ = tab;
      CraftUiSystem::Open();
      return true;
    }
  }

  auto NpcType = NpcGameInstance::LoadNpcType(npc_id);
  switch (NpcType) {
    case NpcGameInstance::NpcType::kShop: {
      auto shop = ShopGameInstance::LoadNpcShop(npc_id);
      ShopUiSystem::shop_ = shop;
      ShopUiSystem::npc_ = npc;
      ShopUiSystem::Close();
      ShopUiSystem::Open();
      r = true;
      break;
    }
    case NpcGameInstance::NpcType::kScript: {
      auto* node = WzResource::npc_->find(npc_id + u".img");
      // UOL 节点（如出租车 NPC）需解析到实际模板才能读 info/script。
      if (node != nullptr && node->type == wz::Type::UOL) {
        node = static_cast<wz::Property<wz::WzUOL>*>(node)->get_uol();
      }
      auto script_node = node != nullptr
                             ? node->find(u"info/script/0/script")
                             : nullptr;
      if (script_node == nullptr) {
        break;
      }
      auto script_str =
          static_cast<wz::Property<std::u16string>*>(script_node)->get();
      auto& fns = Script::fns();
      auto it = fns.find(script_str);
      if (it == fns.end()) {
        // 数据里引用了尚未实现的脚本：退回 NPC 的普通对话（String d0），
        // 否则双击 NPC 完全没有反应（npc_18/19、skin_* 等）。
        auto text = NpcGameInstance::LoadNpcText(npc_id, u"d0");
        if (text.empty()) {
          text = u"……";
        }
        NpcDlgUiSystem::type_ = NpcDlgUiSystem::NpcDlgEnum::kScript;
        NpcDlgUiSystem::index_ = 0;
        NpcDlgUiSystem::max_index_ = 0;
        NpcDlgUiSystem::buttons_ = NpcDlgUiSystem::NpcDlgButton::kOk;
        NpcDlgUiSystem::on_ok_ = nullptr;
        NpcDlgUiSystem::on_yes_ = nullptr;
        NpcDlgUiSystem::on_no_ = nullptr;
        NpcDlgUiSystem::cb_ = nullptr;
        NpcDlgUiSystem::npc_id_ = npc_id;
        NpcDlgUiSystem::text_ = std::move(text);
        NpcDlgUiSystem::time_ = Window::dt_now_;
        NpcDlgUiSystem::Close();
        NpcDlgUiSystem::Open();
        r = true;
        break;
      }
      // 脚本自己会重新设置需要的回调；先清掉，避免沿用上一个 NPC 的 on_ok_。
      NpcDlgUiSystem::on_ok_ = nullptr;
      NpcDlgUiSystem::on_yes_ = nullptr;
      NpcDlgUiSystem::on_no_ = nullptr;
      // 设置 npc_id_ 供脚本函数区分同名脚本的不同 NPC（如 sell_ticket 对应 322/1000）。
      NpcDlgUiSystem::npc_id_ = npc_id;
      it->second(nullptr);
      r = true;
      break;
    }
    case NpcGameInstance::NpcType::kQuest: {
      // 二转试炼中断（在试炼场死亡复活、或中途离开）后，任务仍在进行中，
      // 玩家回到教官这里时需要一条"重新进入试炼场"的入口；否则只能看到
      // 任务列表，而教官没有 String d0，对话框会是空的。
      const bool instructor = npc_id == u"0000227" || npc_id == u"0000319" ||
                              npc_id == u"0000424" || npc_id == u"0000514";
      if (instructor) {
        for (const auto& [quest_id, quest] :
             QuestGameInstance::progress_quests_) {
          if (!QuestGameInstance::LoadJobTestArea(quest_id).has_value()) {
            continue;
          }
          if (quest.item_bool && quest.mob_bool) {
            break;  // 已达标：走正常的交任务流程
          }
          NpcDlgUiSystem::Close();
          NpcDlgUiSystem::npc_id_ = npc_id;
          NpcDlgUiSystem::type_ = NpcDlgUiSystem::NpcDlgEnum::kScript;
          NpcDlgUiSystem::index_ = 0;
          NpcDlgUiSystem::max_index_ = 0;
          NpcDlgUiSystem::select_ = 0;
          NpcDlgUiSystem::max_select_ = 0;
          NpcDlgUiSystem::buttons_ = NpcDlgUiSystem::NpcDlgButton::kYesNo;
          NpcDlgUiSystem::on_ok_ = nullptr;
          NpcDlgUiSystem::cb_ = nullptr;
          NpcDlgUiSystem::on_yes_ = [quest_id] {
            QuestGameInstance::EnterJobTestArena(quest_id);
          };
          NpcDlgUiSystem::on_no_ = [] { NpcDlgUiSystem::Close(); };
          NpcDlgUiSystem::time_ = Window::dt_now_;
          NpcDlgUiSystem::text_ =
              u"你的考验还没有完成。\n要重新进入试炼场吗？";
          NpcDlgUiSystem::Open();
          return true;
        }
      }
      NpcDlgUiSystem::type_ = NpcDlgUiSystem::NpcDlgEnum::kQuest;
      NpcDlgUiSystem::index_ = 0;
      NpcDlgUiSystem::max_index_ = 0;
      NpcDlgUiSystem::npc_id_ = npc_id;
      NpcDlgUiSystem::time_ = Window::dt_now_;
      // string.wz找d0；教官没有 d0 时用任务进度提示兜底，避免空对话框。
      NpcDlgUiSystem::text_ = LoadQuestGreeting(npc_id);
      NpcDlgUiSystem::cb_ = {};
      NpcDlgUiSystem::Close();
      NpcDlgUiSystem::Open();
      r = true;
      break;
    }
    case NpcGameInstance::NpcType::kStorage: {
      // 仓库 NPC：显示仓库（Trunk）窗口
      StorageUiSystem::npc_id_ = npc_id;
      StorageUiSystem::npc_ = npc;
      StorageUiSystem::Close();
      StorageUiSystem::Open();
      r = true;
      break;
    }
    default: {
      break;
    }
  }
  return r;
}

bool CursorLogicSystem::EventHiredShop(SDL_Event* event) {
  // 095 HiredShop：双击地图上的雇员物件进入雇佣商店。
  if (event->type != SDL_EVENT_MOUSE_BUTTON_UP ||
      event->button.button != SDL_BUTTON_LEFT ||
      event->button.clicks < 2) {
    return false;
  }
  if (CursorGameInstance::cursor_ui_ != nullptr) {
    return false;
  }
  auto& camera = CameraGameInstance::camera_;
  for (const auto& [owner, stall] : PlayerShopUiSystem::hired_stalls_) {
    SDL_FRect r{
        stall.pos.x - camera.x - 40,
        stall.pos.y - camera.y - 110,
        80,
        120,
    };
    if (SDL_PointInRectFloat(&Window::mouse_pos_, &r)) {
      if (owner == ServerMain::local_addr_) {
        // 摊主本人：远程管理货架（同时结算离线收入）。
        PlayerShopUiSystem::ManageHired(owner);
      } else {
        PlayerShopUiSystem::OpenBrowse(owner);
      }
      return true;
    }
  }
  return false;
}

bool CursorLogicSystem::EventNpc(SDL_Event* event) {
  if (CursorGameInstance::cursor_hand_net_.has_value()) {
    return false;
  }
  bool r = false;
  switch (event->type) {
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (event->button.button == SDL_BUTTON_LEFT &&
          event->button.clicks >= 2) {
        if (CursorGameInstance::cursor_ui_ != nullptr) {
          break;
        }
        auto npc = CursorNpc();
        if (npc.has_value()) {
          r = EventClickNpc(npc.value());
        }
      }
    }
    default: {
      break;
    }
  }
  return r;
}

bool CursorLogicSystem::Event(SDL_Event* event) {
  if (EventCursorHand(event)) {
    return false;
  }
  if (EventCharacter(event)) {
    return false;
  }
  if (EventNpc(event)) {
    return false;
  }
  if (EventHiredShop(event)) {
    return false;
  }

  return true;
}

}  // namespace sdlms
