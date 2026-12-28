#include "src/client/system/logic/cursor_logic_system.h"

#include "src/client/game/game_item.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/drop_game_instance.h"
#include "src/client/game_instance/equip_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/map_info_game_instance.h"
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
#include "src/client/system/ui/pet_pick_dlg_ui_system.h"
#include "src/client/system/ui/quest_alarm_ui_system.h"
#include "src/client/system/ui/quest_ui_system.h"
#include "src/client/system/ui/quick_slot_ui_system.h"
#include "src/client/system/ui/revive_ui_system.h"
#include "src/client/system/ui/royal_salon_ui_system.h"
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

#include <SDL3/SDL_log.h>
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
#include <vector>

namespace sdlms {

namespace {

// 丢地回执没到时的重发间隔。
constexpr uint64_t kHandDropRetryMs = 500;
// 等待上限：服务端那边未确认的回执最多重传 30 秒（ServerReliableSystem 的
// kDeadlineMs），过了这个点不可能再收到回执，客户端再留一点余量就放弃等待。
// 平时用不到这条路径——丢一次包会在 0.5 秒内自愈；它只是「整条链路都断了」
// 时的逃生口，否则光标会一直持物，整个背包都点不动。
constexpr uint64_t kHandDropWaitMs = 45 * 1000;

int ReadInfoInt(wz::Node* info, const char16_t* key) {
  if (info == nullptr) {
    return 0;
  }
  auto* node = info->get_child(key);
  return node != nullptr && node->type == wz::Type::Int
             ? static_cast<wz::Property<int>*>(node)->get()
             : 0;
}

wz::Node* LoadDropInfo(int tab, const std::u16string& id) {
  if (tab == static_cast<int>(ItemEnum::kEquip)) {
    return EquipGameInstance::LoadEquipInfo(id);
  }
  return ItemGameInstance::LoadItemInfo(id, 0);
}

std::polymorphic<GameItem> EmptyForTab(int tab) {
  switch (static_cast<ItemEnum>(tab)) {
    case ItemEnum::kEquip:
      return std::polymorphic<GameItem>(GameEquipItem{});
    case ItemEnum::kConsume:
      return std::polymorphic<GameItem>(GameConsumeItem{});
    case ItemEnum::kInstall:
      return std::polymorphic<GameItem>(GameInstallItem{});
    case ItemEnum::kCash:
      return std::polymorphic<GameItem>(GameCashItem{});
    case ItemEnum::kDeco:
      return std::polymorphic<GameItem>(GameDecoItem{});
    default:
      return std::polymorphic<GameItem>(GameEtcItem{});
  }
}

bool IsHardcodedUndroppable(const std::u16string& id) {
  auto text = id;
  if (text.length() < 8) {
    text.insert(0, 8 - text.size(), u'0');
  }
  return text == u"04032832" || text == u"04032833" ||
         text == u"04032834" || text == u"02430559";
}

// 丢弃确认链：先 quest，再 Set-up（0301），最后 tradeBlock（maplegd
// ItemWindow._drop_held 的顺序）。
std::vector<std::u16string> BuildDropQuestions(int tab,
                                               const std::u16string& id) {
  std::vector<std::u16string> questions;
  auto* info = LoadDropInfo(tab, id);
  // 其他栏（Etc）的任务道具丢弃时不弹额外的确认提示。
  if (tab != static_cast<int>(ItemEnum::kEtc) &&
      ReadInfoInt(info, u"quest") != 0) {
    questions.emplace_back(WzResource::LoadMSString(
        u"drop/t0",
        u"This item can't be taken back once thrown away, and the quest "
        u"cannot be completed. Will you still drop it?"));
  }
  if (tab == static_cast<int>(ItemEnum::kInstall) &&
      id.starts_with(u"0301")) {
    questions.emplace_back(WzResource::LoadMSString(
        u"drop/t1",
        u"You might not get this item again after you throw it away. "
        u"Are you sure you want to throw it away?"));
  }
  if (ReadInfoInt(info, u"tradeBlock") != 0) {
    questions.emplace_back(WzResource::LoadMSString(
        u"drop/t2",
        u"This item can't be taken back once thrown away. Will you still "
        u"drop it?"));
  }
  return questions;
}

void SendHandDropPacket(int tab, int slot, int count) {
  auto& bag = PackageGameInstance::data_;
  if (tab < 0 || tab >= static_cast<int>(bag.size()) || slot < 0 ||
      slot >= static_cast<int>(bag[tab].size()) || bag[tab][slot]->id.empty()) {
    CursorGameInstance::cursor_hand_ = std::nullopt;
    return;
  }
  auto& item = bag[tab][slot];
  fbs::DropT dt;
  if (static_cast<ItemEnum>(tab) == ItemEnum::kEquip) {
    fbs::EquipT et;
    et.equip_id = std::stoi(std::string{item->id.begin(), item->id.end()});
    // 装备自己的卷轴记录跟着掉落物走，否则砸过卷的装备丢一次就变白装。
    auto& eq = static_cast<GameEquipItem&>(*item);
    for (const auto& scroll : eq.scroll) {
      fbs::EquipScrollT est;
      est.scroll_id =
          std::stoi(std::string{scroll.id.begin(), scroll.id.end()});
      est.success = scroll.success;
      et.scroll.push_back(std::make_unique<fbs::EquipScrollT>(est));
    }
    dt.drop.Set(et);
  } else {
    fbs::ItemT it;
    it.item_id = std::stoi(std::string{item->id.begin(), item->id.end()});
    it.item_num = static_cast<uint32_t>(std::max(1, count));
    dt.drop.Set(it);
  }
  dt.x1 = CharacterGameInstance::self_.pos.x;
  dt.y1 = CharacterGameInstance::self_.pos.y;
  dt.page = CharacterGameInstance::self_.page;

  fbs::ClientCharacterDropT cct;
  cct.map_id = SceneSystemInstance::map_id_;
  cct.payload = std::make_unique<fbs::DropT>(dt);
  cct.request_id = ClientRequest::NextRequestId();
  ClientRequest::SendToHost(cct);
  CursorLogicSystem::BeginHandDropWait(cct);
}

struct PendingHandDrop {
  int tab = 0;
  int slot = 0;
  int count = 1;
  bool ask_count = false;
  std::vector<std::u16string> questions;
};

std::optional<PendingHandDrop> g_pending_hand_drop;

// 开始丢弃当前手持的背包物品：点装/现金道具仍然走“抛到空中淡出”的本地
// 表现（不发给服务端），其它道具走检查 → 确认 → 数量 → 发包。
void StartHandDrop() {
  if (!CursorGameInstance::cursor_hand_.has_value()) {
    return;
  }
  const auto hand = CursorGameInstance::cursor_hand_.value();
  if (hand.type != CursorGameInstance::CursorHandType::kPackage) {
    return;
  }
  const int tab = hand.val;
  const int slot = hand.sub_val;
  auto& bag = PackageGameInstance::data_;
  if (tab < 0 || tab >= static_cast<int>(bag.size()) || slot < 0 ||
      slot >= static_cast<int>(bag[tab].size()) || bag[tab][slot]->id.empty()) {
    CursorGameInstance::cursor_hand_ = std::nullopt;
    return;
  }
  auto& item = bag[tab][slot];

  // 正在生效的效果道具（501xxxx）不能丢出背包：先再次使用该道具取消效果。
  if (ItemGameInstance::IsActiveEffectItem(item->id)) {
    const bool english = WzResource::GetLanguage() == WzLanguage::kEnglish;
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ = WzResource::LoadMSString(
        u"cannotDropEffectItemAlert",
        english ? u"You cannot drop the effect item while its effect is active. "
                  u"Cancel the effect first."
                : u"使用中的效果道具无法丢弃，请先取消效果。");
    NoticeUiSystem::Open();
    CursorGameInstance::cursor_hand_ = std::nullopt;
    AudioGameInstance::PlayNow(u"UI.img/DragEnd");
    return;
  }

  // 点装 / 现金道具：保留当前 sdlMS 的“抛出去空中消失”，不发服务端。
  const bool cash_equip =
      static_cast<ItemEnum>(tab) == ItemEnum::kEquip &&
      EquipGameInstance::IsCashEquip(item->id);
  if (static_cast<ItemEnum>(tab) == ItemEnum::kCash ||
      static_cast<ItemEnum>(tab) == ItemEnum::kDeco || cash_equip) {
    // 战斗 / 受击状态下不能丢弃，和普通道具走同一道拦截。
    if (CharacterLogicSystem::IsAlert()) {
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kCannotThrow;
      NoticeUiSystem::Open();
      CursorGameInstance::cursor_hand_ = std::nullopt;
      AudioGameInstance::PlayNow(u"UI.img/DragEnd");
      return;
    }
    // 可堆叠的现金道具先询问数量，确认后由 NoticeUiSystem 在本地扣除并抛出。
    if (static_cast<ItemEnum>(tab) == ItemEnum::kCash &&
        ItemGameInstance::LoadItemNum(item) > 1) {
      NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kThrowMul;
      NoticeUiSystem::data_ = &item;
      NoticeUiSystem::Open();
      return;
    }
    DropGameInstance::SpawnFadeItem(item);
    item = EmptyForTab(tab);
    CursorGameInstance::cursor_hand_ = std::nullopt;
    AudioGameInstance::PlayNow(u"UI.img/DragEnd");
    return;
  }

  // 500ms 请求闸门（maplegd _can_request）：点装/现金的本地抛空已在上面的
  // 分支直接处理，不占请求间隔。
  if (!PackageUiSystem::CanInventoryAction()) {
    CursorGameInstance::cursor_hand_ = std::nullopt;
    return;
  }
  PackageUiSystem::MarkInventoryAction();
  // 095 alert 状态禁止丢弃。
  if (CharacterLogicSystem::IsAlert()) {    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kCannotThrow;
    NoticeUiSystem::Open();
    CursorGameInstance::cursor_hand_ = std::nullopt;
    AudioGameInstance::PlayNow(u"UI.img/DragEnd");
    return;
  }
  // maplegd：死亡状态不能丢东西。
  if (CharacterStatGameInstance::GetHp() <= 0) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ = WzResource::LoadMSString(
        u"drop/t3", u"You can't do it once you're dead.");
    NoticeUiSystem::Open();
    CursorGameInstance::cursor_hand_ = std::nullopt;
    return;
  }
  const uint32_t map_id = SceneSystemInstance::map_id_;
  if (MapInfoGameInstance::IsDropDisabled(map_id)) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kShopNotice;
    NoticeUiSystem::notice_text_ =
        WzResource::LoadMSString(u"drop/t4", u"You cannot drop the item here.");
    NoticeUiSystem::Open();
    CursorGameInstance::cursor_hand_ = std::nullopt;
    return;
  }

  auto* info = LoadDropInfo(tab, item->id);
  if (ReadInfoInt(info, u"noDrop") != 0 ||
      ReadInfoInt(info, u"cash") != 0 ||
      IsHardcodedUndroppable(item->id)) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kCannotThrow;
    NoticeUiSystem::Open();
    CursorGameInstance::cursor_hand_ = std::nullopt;
    AudioGameInstance::PlayNow(u"UI.img/DragEnd");
    return;
  }

  int num = ItemGameInstance::LoadItemNum(item);
  if (static_cast<ItemEnum>(tab) == ItemEnum::kEquip) {
    num = 1;
  }
  const bool rechargeable = ItemGameInstance::IsRechargeable(item->id);
  const bool ask_count =
      num > 1 && !rechargeable && static_cast<ItemEnum>(tab) != ItemEnum::kEquip;
  const int count = ask_count ? 1 : std::max(1, num);

  auto questions = BuildDropQuestions(tab, item->id);
  if (!questions.empty()) {
    g_pending_hand_drop = PendingHandDrop{
        .tab = tab,
        .slot = slot,
        .count = count,
        .ask_count = ask_count,
        .questions = std::move(questions),
    };
    CursorLogicSystem::ContinueHandDrop();
    return;
  }
  if (ask_count) {
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kThrowMul;
    NoticeUiSystem::data_ = &item;
    NoticeUiSystem::Open();
    return;
  }
  SendHandDropPacket(tab, slot, count);
}

}  // namespace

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
    } else if (fn == PetPickDlgUiSystem::Render) {
      // 宠物技能道具的选宠框：同样模态。
      CursorGameInstance::modal_overlay_ = fn;
      if (PetPickDlgUiSystem::CursorIn()) {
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
    } else if (fn == RoyalSalonUiSystem::Render) {
      // 皇家美容院是模态窗口。
      CursorGameInstance::modal_overlay_ = fn;
      if (RoyalSalonUiSystem::CursorIn()) {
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
      // ESC 菜单是模态的：打开期间下层不接受输入/hover。
      CursorGameInstance::modal_overlay_ = fn;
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
      // 选项窗口是模态的（maplegd：show_modal + 顶层吞键）：打开期间下层
      // 界面不接受输入/hover，窗外点击也不会落到游戏。
      CursorGameInstance::modal_overlay_ = fn;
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
  RunHandDropRetry();
  RunCursorUi();
  return true;
}

void CursorLogicSystem::BeginHandDropWait(
    const fbs::ClientCharacterDropT& request) {
  const auto now = Window::dt_now_;
  CursorGameInstance::hand_drop_request_ = request;
  CursorGameInstance::cursor_hand_net_ = {
      .type = CursorGameInstance::CursorHandNetType::kDrop,
      .id = request.request_id,
      .next_retry_ms = now + kHandDropRetryMs,
      .deadline_ms = now + kHandDropWaitMs,
  };
}

bool CursorLogicSystem::RunHandDropRetry() {
  auto& net = CursorGameInstance::cursor_hand_net_;
  auto& req = CursorGameInstance::hand_drop_request_;
  if (!net.has_value() ||
      net->type != CursorGameInstance::CursorHandNetType::kDrop) {
    return true;
  }
  const auto now = Window::dt_now_;
  if (!req.has_value() || now >= net->deadline_ms) {
    // 服务端一直没回执（服务端那一侧最早在 30 秒就停止重传了，到这里不可能
    // 再收到）。放弃等待并把光标还给玩家：物品留在背包里，拖动取消。
    // 继续占着 cursor_hand_net_ 会让整个背包都点不动（package_ui_system 的
    // 每次交互都要看它）。
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "hand drop reply timed out (request=%llu)",
                 static_cast<unsigned long long>(net->id));
    CursorGameInstance::cursor_hand_net_ = std::nullopt;
    CursorGameInstance::cursor_hand_ = std::nullopt;
    req = std::nullopt;
    return true;
  }
  if (now >= net->next_retry_ms) {
    net->next_retry_ms = now + kHandDropRetryMs;
    // 重发同一份请求：请求号不变，服务端只会补一份回执，不会造第二件掉落。
    ClientRequest::SendToHost(*req);
  }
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
      StartHandDrop();
      break;
    }
    default: {
      break;
    }
  }

  return false;
}

void CursorLogicSystem::ContinueHandDrop() {
  if (!g_pending_hand_drop.has_value()) {
    return;
  }
  auto pending = g_pending_hand_drop.value();
  if (!pending.questions.empty()) {
    const auto question = pending.questions.front();
    pending.questions.erase(pending.questions.begin());
    g_pending_hand_drop = pending;
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kConfirm;
    NoticeUiSystem::preserve_hand_ = true;
    NoticeUiSystem::notice_text_ = question;
    NoticeUiSystem::on_confirm_ = [] { CursorLogicSystem::ContinueHandDrop(); };
    NoticeUiSystem::Open();
    return;
  }
  g_pending_hand_drop.reset();
  if (pending.ask_count) {
    auto& item = PackageGameInstance::data_[pending.tab][pending.slot];
    if (item->id.empty()) {
      CursorGameInstance::cursor_hand_ = std::nullopt;
      return;
    }
    NoticeUiSystem::type_ = NoticeUiSystem::NoticeEnum::kThrowMul;
    NoticeUiSystem::data_ = &item;
    NoticeUiSystem::Open();
    return;
  }
  SendHandDropPacket(pending.tab, pending.slot, pending.count);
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
void ConfirmBeautySalon(std::u16string npc_id, bool hair) {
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

  // VIP 券（第二档）：打开皇家美容院选款；普通券继续走下面的随机结果。
  if (select == 1) {
    RoyalSalonUiSystem::Open(hair);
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
  // 发型/脸型只改了本地数据；标一次 cct_，下一帧 RunNetworkSyncSelf 会发
  // ClientCharacter，服务端 HandleCharacter 再广播 ServerCharacter 给同图玩家。
  CharacterLogicSystem::cct_.map_id = SceneSystemInstance::map_id_;

  AvatarResultUiSystem::Open(
      before, CharacterGameInstance::self_,
      CharacterGameInstance::LoadStyleName(current, hair),
      CharacterGameInstance::LoadStyleName(next, hair), npc_id,
      hair ? WzResource::LoadMSString(u"beautyResultHair")
           : WzResource::LoadMSString(u"beautyResultFace"));
}

// 肤色沙龙：本地数据里身体/头部有 0000200X / 0001200X 七个肤色变体，
// 选一个直接换色并弹出 Before/After 结果框。
void ApplySkinSalon(std::u16string npc_id) {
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
    return std::u16string(WzResource::LoadMSString(u"cursor/t0", u"肤色 ")) +
           std::u16string(s.begin(), s.end());
  };
  const GameCharacter before = CharacterGameInstance::self_;
  CharacterGameInstance::SetSkin(static_cast<uint8_t>(select));
  // 肤色编码在 body/head 里，也属于 Character.appearance，同样要整份同步。
  CharacterLogicSystem::cct_.map_id = SceneSystemInstance::map_id_;
  AvatarResultUiSystem::Open(
      before, CharacterGameInstance::self_, label(before_skin), label(select),
      npc_id, WzResource::LoadMSString(u"cursor/t1", u"肤色结果"));
}

void ShowSkinSalon(const std::u16string& npc_id) {
  std::u16string text =
      WzResource::LoadMSString(u"cursor/t2", u"想换成哪种肤色？");
  for (int i = 0; i < 7; ++i) {
    text += u"\n#L";
    text += static_cast<char16_t>(u'0' + i);
    text += WzResource::LoadMSString(u"cursor/t3", u"#肤色 ");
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
        return WzResource::LoadMSString(
            u"cursor/t4",
            u"你的考验还没有结束。\n"
            u"把 30 颗试炼珠带回来，我才能承认你的实力。");
      }
    }
  }
  return u"……";
}

// 没任务、没脚本（或 info/script 里没有脚本名）的 NPC：095 点开时会读
// String.wz/Npc.img/<id>/d0 的本地默认台词，弹一个只有 OK 的对话框。
// 没有 d0 的 NPC 不弹空框，返回 false。
bool ShowNpcDefaultTalk(const std::u16string& npc_id) {
  auto text = NpcGameInstance::LoadNpcText(npc_id, u"d0");
  if (text.empty()) {
    return false;
  }
  NpcDlgUiSystem::type_ = NpcDlgUiSystem::NpcDlgEnum::kScript;
  NpcDlgUiSystem::index_ = 0;
  NpcDlgUiSystem::max_index_ = 0;
  NpcDlgUiSystem::select_ = 0;
  NpcDlgUiSystem::max_select_ = 0;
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
  return true;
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
        // info/script 下面没有脚本名：当成没脚本的 NPC，显示默认台词 d0。
        if (ShowNpcDefaultTalk(npc_id)) {
          r = true;
        }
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
          NpcDlgUiSystem::text_ = WzResource::LoadMSString(
              u"cursor/t5", u"你的考验还没有完成。\n要重新进入试炼场吗？");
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
    case NpcGameInstance::NpcType::kNone:
    default: {
      // 没任务没脚本的 NPC 也会说一句 String.wz 的 d0（本地默认台词）。
      if (ShowNpcDefaultTalk(npc_id)) {
        r = true;
      }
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
