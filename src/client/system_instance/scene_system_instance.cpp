#include "src/client/system_instance/scene_system_instance.h"

#include "src/client/game/game_character.h"
#include "src/client/game/game_drop.h"
#include "src/client/game/game_mob.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/backgrnd_game_instance.h"
#include "src/client/game_instance/ball_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/drop_game_instance.h"
#include "src/client/game_instance/effect_game_instance.h"
#include "src/client/game_instance/foothold_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/ladderrope_game_instance.h"
#include "src/client/game_instance/map_info_game_instance.h"
#include "src/client/game_instance/map_clock_game_instance.h"
#include "src/client/game_instance/map_ship_game_instance.h"
#include "src/client/game_instance/ship_ride_game_instance.h"
#include "src/client/game_instance/summon_entity_game_instance.h"
#include "src/client/game_instance/mob_game_instance.h"
#include "src/client/game_instance/npc_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/game_instance/obj_game_instance.h"
#include "src/client/game_instance/pet_game_instance.h"
#include "src/client/game_instance/region_skill_game_instance.h"
#include "src/client/game_instance/portal_game_instance.h"
#include "src/client/game_instance/reactor_game_instance.h"
#include "src/client/game_instance/seat_game_instance.h"
#include "src/client/game_instance/tile_game_instance.h"
#include "src/client/game_instance/tooltip_game_instance.h"
#include "src/client/game_instance/trap_game_instance.h"
#include "src/client/game_instance/weather_game_instance.h"
#include "src/client/system/input/keyboard_input_system.h"
#include "src/client/system/logic/audio_logic_system.h"
#include "src/client/system/logic/backgrnd_logic_system.h"
#include "src/client/system/logic/ball_logic_system.h"
#include "src/client/system/logic/camera_logic_system.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/logic/chatballoon_logic_system.h"
#include "src/client/system/logic/cursor_logic_system.h"
#include "src/client/system/logic/drop_logic_system.h"
#include "src/client/system/logic/effect_logic_system.h"
#include "src/client/system/logic/item_logic_system.h"
#include "src/client/system/logic/mob_logic_system.h"
#include "src/client/system/logic/npc_logic_system.h"
#include "src/client/system/logic/obj_logic_system.h"
#include "src/client/system/logic/pet_logic_system.h"
#include "src/client/system/logic/portal_logic_system.h"
#include "src/client/system/logic/reactor_logic_system.h"
#include "src/client/system/logic/skill_logic_system.h"
#include "src/client/system/logic/trap_logic_system.h"
#include "src/client/system/render/backgrnd_render_system.h"
#include "src/client/system/render/ball_render_system.h"
#include "src/client/system/render/character_render_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/render/drop_render_system.h"
#include "src/client/system/render/effect_render_system.h"
#include "src/client/system/render/mob_render_system.h"
#include "src/client/system/render/npc_render_system.h"
#include "src/client/system/render/obj_render_system.h"
#include "src/client/system/render/pet_render_system.h"
#include "src/client/system/render/portal_render_system.h"
#include "src/client/system/render/reactor_render_system.h"
#include "src/client/system/render/tile_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/buff_ui_system.h"
#include "src/client/system/ui/craft_ui_system.h"
#include "src/client/system/ui/gain_log_ui_system.h"
#include "src/client/system/ui/minimap_ui_system.h"
#include "src/client/system/ui/npc_dlg_ui_system.h"
#include "src/client/system/ui/notice_ui_system.h"
#include "src/client/system/ui/party_hp_ui_system.h"
#include "src/client/system/ui/pet_pick_dlg_ui_system.h"
#include "src/client/system/ui/popup_tip_ui_system.h"
#include "src/client/system/ui/player_shop_ui_system.h"
#include "src/client/system/ui/miniroom_balloon_ui_system.h"
#include "src/client/system/ui/quest_alarm_ui_system.h"
#include "src/client/system/ui/quest_progress_notice_ui_system.h"
#include "src/client/system/ui/quick_slot_ui_system.h"
#include "src/client/system/ui/screen_notice_ui_system.h"
#include "src/client/system/ui/statusbar_ui_system.h"
#include "src/client/system/ui/trade_ui_system.h"
#include "src/client/system/logic/room_request_logic_system.h"
#include "src/client/system_instance/cash_shop_system_instance.h"
#include "src/client/system_instance/fade_system_instance.h"
#include "src/client/system_instance/game_save_system_instance.h"
#include "src/client/system_instance/login_notice_system_instance.h"
#include "src/client/system_instance/login_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/flatbuffers/common.h"
#include "src/common/net/scene_transfer_constants.h"
#include "src/common/request/client_request.h"
#include "src/common/script/script.h"
#include "src/server/server_instance/server_character_instance.h"
#include "src/server/server_instance/server_drop_instance.h"
#include "src/server/server_instance/server_heartbeat_instance.h"
#include "src/server/server_instance/server_mob_instance.h"
#include "src/server/server_instance/server_reactor_instance.h"
#include "src/server/server_instance/server_region_skill_instance.h"
#include "src/server/request_handler.h"

#include <SDL3/SDL_log.h>
#include <wz/Property.h>

#include <algorithm>
#include <any>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

namespace sdlms {

bool SceneSystemInstance::RenderGame() {
  // page 直接当 0..7 的数组下标用。数据里 page 超出 7 时会越界写坏相邻的
  // vector（症状：部分怪物/角色/掉落物随机不画、闪烁）。这里统一夹到 7。
  auto page_index = [](uint8_t page) -> size_t {
    return page < 8 ? page : 7;
  };  std::array<std::vector<GameCharacter*>, 8> character_array;
  for (auto& other_data : CharacterGameInstance::others_ | std::views::values) {
    auto& g_character = other_data.g_character;
    character_array[page_index(g_character.page)].push_back(&g_character);
  }
  auto& self = CharacterGameInstance::self_;
  character_array[page_index(self.page)].push_back(&self);

  std::array<std::vector<GameMob*>, 8> mob_array;
  for (auto& mob_data : MobGameInstance::data_ | std::views::values) {
    auto& mob = mob_data.mob;
    mob_array[page_index(mob.page)].push_back(&mob);
  }

  std::array<std::vector<GameDrop*>, 8> drop_array;
  for (auto& drop : DropGameInstance::data_ | std::views::values) {
    drop_array[page_index(drop.page)].push_back(&drop);
  }
  //   后景
  for (auto& b_backgrnd : BackgrndGameInstance::back_ | std::views::values) {
    BackgrndRenderSystem::Render(b_backgrnd);
  }
  for (uint8_t i = 0; i < 8; i++) {
    for (auto& obj : ObjGameInstance::data_[i] | std::views::values) {
      ObjRenderSystem::Render(obj);
    }
    for (auto& trap : TrapGameInstance::data_[i] | std::views::values) {
      ObjRenderSystem::Render(trap);
    }
    for (auto& tile : TileGameInstance::data_[i] | std::views::values) {
      TileRenderSystem::Render(tile);
    }
    for (auto& reactor : ReactorGameInstance::data_[i]) {
      ReactorRenderSystem::Render(reactor);
    }
    for (auto& effect : EffectGameInstance::data_[i]) {
      EffectRenderSystem::Render(effect);
    }
    for (auto& npc : NpcGameInstance::data_[i]) {
      NpcRenderSystem::Render(npc);
    }
    for (auto& mob : mob_array[i]) {
      MobRenderSystem::Render(*mob);
    }
    for (auto& ball : BallGameInstance::data_[i]) {
      BallRenderSystem::Render(ball);
    }
    // 地面宠物画在角色之前（在主人身后）；主人在绳子/梯子上时宠物
    // 挂在背上，改由角色之后的一趟绘制（先人物后宠物）。
    PetRenderSystem::Render(static_cast<uint8_t>(i), false);
    for (auto& character : character_array[i]) {
      // 影分身（4111001）：使用 Skill/411.img/skill/4111001/special 里的
      // 分身素材，按角色当前动作/帧同步绘制，画在角色本体之前。
      if (character == &CharacterGameInstance::self_ &&
          std::ranges::any_of(SkillGameInstance::ski_,
                              [](const GameSkill& s) {
                                return s.id == u"4111001";
                              })) {
        CharacterRenderSystem::RenderShadowPartner(*character);
      }
      CharacterRenderSystem::Render(*character);
      // 召唤物实体：傀儡/银鹰/金鹰/神龙，用玩家外观 + 兵种颜色显示。
      if (character == &CharacterGameInstance::self_) {
        for (const auto& summon : SummonEntityGameInstance::summons_) {
          GameCharacter clone = *character;
          clone.pos = summon.pos;
          clone.flip = summon.flip ? 1 : 0;
          switch (summon.skill_id) {
            case 3111000:
            case 3211000:
              clone.color = SDL_Color{175, 175, 175, 235};  // 傀儡
              break;
            case 3111004:
              clone.color = SDL_Color{235, 225, 150, 235};  // 银鹰
              break;
            case 3211004:
              clone.color = SDL_Color{255, 205, 80, 235};  // 金鹰
              break;
            case 2311005:
              clone.color = SDL_Color{120, 225, 205, 235};  // 神龙
              break;
            default:
              clone.color = SDL_Color{205, 205, 255, 220};
              break;
          }
          CharacterRenderSystem::Render(clone);
        }
      }
    }
    PetRenderSystem::Render(static_cast<uint8_t>(i), true);
    for (auto& drop : drop_array[i]) {
      DropRenderSystem::Render(*drop);
    }
  }
  // 传送门
  for (auto& portal : PortalGameInstance::data_ | std::views::values) {
    PortalRenderSystem::Render(portal);
  }
  // 前景
  for (auto& f_backgrnd : BackgrndGameInstance::front_ | std::views::values) {
    BackgrndRenderSystem::Render(f_backgrnd);
  }
  // 区域技能实体（神秘之门/毒雾）：前景之后、天气之前，避免被前景树遮挡。
  for (uint8_t page = 0; page < 8; ++page) {
    RegionSkillGameInstance::Render(page);
  }
  // 095 CShip / CField::RestoreClock：地图内船与时钟画在前景之后。
  MapShipGameInstance::Render();
  MapClockGameInstance::Render();
  // 095 CMapLoadable::TransientLayer_Weather：画在地图之上、聊天气泡与 UI 之下。
  WeatherGameInstance::Render();
  for (auto& npcs : NpcGameInstance::data_) {
    for (auto& npc : npcs) {
      NpcRenderSystem::RenderChatballoon(npc);
    }
  }
  for (auto& cs : character_array) {
    for (auto& c : cs) {
      CharacterRenderSystem::RenderChatballoon(*c);
    }
  }
  // 宠物气泡也放这一趟末尾：所有人物都已经画完，不会被人物遮挡。
  PetRenderSystem::RenderChatballoons();

  return true;
}

void SceneSystemInstance::EnterPrepare() {
  const auto& pos = SceneSystemInstance::prepare_pos_;
  auto& self = CharacterGameInstance::self_;
  if (pos.has_value()) {
    self.pos = pos.value();
    CharacterLogicSystem::RunAction(self, u"jump");
  }
  CharacterLogicSystem::self_fh_ = 0;
  CharacterLogicSystem::self_lr_ = 0;
  CharacterLogicSystem::self_hspeed_ = 0;
  CharacterLogicSystem::self_vspeed_ = 0;
  CharacterLogicSystem::self_swim_ = false;
  CharacterLogicSystem::self_fly_ = false;
  CharacterLogicSystem::self_seat_.reset();
  CharacterLogicSystem::self_recovery_pos_ = {-1.0f, -1.0f};
  CharacterLogicSystem::self_recovery_time_ = 0;
  CharacterLogicSystem::RunUnsitChair(self);

  self.action_animate = true;
  self.tomb = std::nullopt;
  self.skill = std::nullopt;

  // 场景就位后执行一次性回调（商城退出时用来还原进店前的外观，
  // 此时画面还在黑屏/加载，看不到回滚瞬间）。
  if (on_prepare_cb_) {
    auto cb = std::move(on_prepare_cb_);
    on_prepare_cb_ = nullptr;
    cb();
  }
}

void SceneSystemInstance::Enter(uint32_t map_id) {
  EnterPrepare();
  // maplegd crafting_client.gd::on_map_left：切图时结束正在进行的制作
  //（服务端那边也已经停了，这里只是清理本地状态和角色动作）。
  CraftUiSystem::CancelCraft();
  // 换图 = 离开交易房间（095 MiniRoom OnLeave / maplegd on_left_map）。
  // 必须先于下面重建 render_systems_：交易窗会被整表覆盖掉，
  // 那样既不会通知对方，押着的物品也没有回滚点。
  if (TradeUiSystem::IsOpen()) {
    TradeUiSystem::CancelAndClose();
  }
  // 切图时关掉宠物技能道具的选宠框（下面会整表重建 render/event_systems_）。
  if (PetPickDlgUiSystem::IsOpen()) {
    PetPickDlgUiSystem::Close();
  }
  // maplegd DialogHost.close_npc_dialog：换图时当前 NPC 对话直接关掉。
  NpcDlgUiSystem::Close();
  SceneSystemInstance::map_id_ = map_id;
  // 同一张图、同一个角色重新登录时 map_id/id 都不变，不能只靠比较它们来
  // 重置移动/动作同步缓存；每次真正进入场景都强制下一代。
  CharacterLogicSystem::ResetNetworkSyncState();
  // 进入游戏后重新开始心跳，避免沿用上一次登录的超时时间。
  ServerHeartbeatInstance::host_heartbeat = 0;
  ServerHeartbeatInstance::client_started = true;

  FootholdGameInstance::data_ = FootholdGameInstance::Load(map_id);
  BackgrndGameInstance::Load(map_id);
  LadderropeGameInstance::Load(map_id);
  MobGameInstance::Load(map_id);
  NpcGameInstance::Load(map_id);
  ObjGameInstance::Load(map_id);
  TrapGameInstance::Load(map_id);
  PortalGameInstance::data_ = PortalGameInstance::Load(map_id);
  // 095 CField::RestoreClock / CShip::Init：地图时钟与船物件。
  MapClockGameInstance::Load(map_id);
  MapClockGameInstance::Enter(map_id);
  MapShipGameInstance::Load(map_id);
  ReactorGameInstance::Load(map_id);
  TileGameInstance::Load(map_id);
  TooltipGameInstance::Load(map_id);
  SeatGameInstance::Load(map_id);
  MinimapUiSystem::Load();
  CharacterGameInstance::others_.clear();
  // 切图保留 buff: destroy 是绝对时间戳, 持续时间照旧走;
  // 这里只按保留下来的 buff 重算属性 (含移速/跳跃上限)。
  CharacterStatGameInstance::Update();
  EffectGameInstance::Reset();
  RegionSkillGameInstance::Clear();
  MobGameInstance::effect_.clear();
  CameraGameInstance::Reset();
  StatusbarUiSystem::Reset();
  // 095 CWvsContext::OnEnterField：切图时清掉残留的浮动公告。
  ScreenNoticeUiSystem::Clear();
  // 095 CMapLoadable::TransientLayer_Clear：天气粒子随切图清除。
  // 新地图 BGM 在本函数末尾统一加载，这里不恢复旧 BGM。
  WeatherGameInstance::Clear(false);
  BallGameInstance::Reset();
  DropGameInstance::Reset();
  // 换图后宠物重新出现在主人身边。
  PetGameInstance::Clear();
  PetGameInstance::Refresh();
  auto bgm = MapInfoGameInstance::LoadBgm(map_id);
  AudioGameInstance::LoadBackgrndAudio(bgm);

  // 095 CField：地图脚本入口（onFirstUserEnter / onUserEnter / fieldScript）。
  // 未注册的脚本静默跳过，保证数据驱动。
  if (auto* info = MapInfoGameInstance::Load(map_id); info != nullptr) {
    for (const char16_t* key :
         {u"onFirstUserEnter", u"onUserEnter", u"fieldScript"}) {
      auto* node = info->get_child(key);
      if (node == nullptr || node->type != wz::Type::String) {
        continue;
      }
      auto name = static_cast<wz::Property<std::u16string>*>(node)->get();
      auto& fns = Script::fns();
      if (auto it = fns.find(name); it != fns.end()) {
        it->second(std::any{});
      }
    }
  }

  System::event_systems_ = {
      // 放最前面：拖拽需要先于其它系统拿到鼠标按下事件
      PartyHpUiSystem::Event,
      PopupTipUiSystem::Event,    QuestAlarmUiSystem::Event,
      MinimapUiSystem::Event,     QuickSlotUiSystem::Event,
      StatusbarUiSystem::Event,   BuffUiSystem::Event,
      CursorLogicSystem::Event,
      KeyboardInputSystem::Event,
      MiniRoomBalloonUiSystem::Event,
  };

  System::logic_systems_ = {
      CameraLogicSystem::Run,    BackgrndLogicSystem::Run,
      BallLogicSystem::Run,      EffectLogicSystem::Run,
      CharacterLogicSystem::Run, ChatballoonLogicSystem::Run,
      DropLogicSystem::Run,      MobLogicSystem::Run,
      NpcLogicSystem::Run,       PortalLogicSystem::Run,
      AudioLogicSystem::Run,     ObjLogicSystem::Run,
      CursorLogicSystem::Run,    SkillLogicSystem::Run,
      ReactorLogicSystem::Run,   ItemLogicSystem::Run,
      TrapLogicSystem::Run,      PetLogicSystem::Run,
      MapShipGameInstance::Run,
      ShipRideGameInstance::Run,
      SummonEntityGameInstance::Run,
      RegionSkillGameInstance::Run,
      WeatherGameInstance::Run,
      // 交易窗的每帧守卫（死亡/换图/对方离开/锁定超时会取消交易）。
      // 放在 logic 里而不是 Render 里：渲染循环直接遍历 render_systems_。
      TradeUiSystem::Run,
      // 房间类请求（组队邀请/进店/进聊天室）没等到应答就重发同一份（丢包兜底）。
      RoomRequestLogicSystem::Run,
  };
  System::render_systems_ = {
      RenderGame,
      BuffUiSystem::Render,
      // 快捷栏在状态栏后面（maplegd QuickSlotWindow 挂在 StatusBarSlot 中、排在
      // status_bar 之前）：收起时向下滑到状态栏后面，由状态栏遮挡。
      QuickSlotUiSystem::Render,
      StatusbarUiSystem::Render,
      PopupTipUiSystem::Render,
      MinimapUiSystem::Render,
      // 队友头顶血条（095 CUser::DrawPartyHP，画在地图角色之上）
      PartyHpUiSystem::Render,
      MapClockGameInstance::RenderTimer,
      QuestAlarmUiSystem::Render,
      GainLogUiSystem::Render,
      PlayerShopUiSystem::RenderStalls,
      MiniRoomBalloonUiSystem::Render,
      TooltipGameInstance::Render,
      CursorRenderSystem::Render,
      // 屏幕上方的任务进度提示（maplegd QuestProgressNotices）：黄字
      // "蜗牛 1 / 10"，最多 5 条，3 秒淡出。
      QuestProgressNoticeUiSystem::Render,
      // 浮动公告画在最上层：小游戏房间窗口也遮不住它（095 的 FloatNotice 是顶层 layer）。
      ScreenNoticeUiSystem::Render,
  };
  FadeSystemInstance::EnterOut();
  // 换图不清 debuff：debuff 状态本身跨图保留，affected 动画层也要一起留着，
  // 否则切图后状态还在、图标/动画却消失（其他一次性特效仍清掉）。
  std::erase_if(CharacterGameInstance::self_.effect, [](const GameEffect& e) {
    return e.type != GameEffect::EffectType::kMobSkillAffected;
  });
  // 每次进图无条件把 HP/MAX_HP 与椅子/坐骑等常驻状态重新发给服务端：服务端
  // 新 client 记录的 Character 来自 ClientScene，本身不带 states，而客户端
  // 的增量同步在数值没变时不会重发。
  CharacterLogicSystem::QueueFullStateSync();
  Window::delta_time_ = 0;

  // 登录进图后检查一次宠物寿命（不再由 PetLogicSystem 每秒轮询）。
  // 要在 render_systems_ 重建之后调：ValidateExpire 的提示走 NoticeUiSystem::Open。
  if (login_pet_expire_check_) {
    login_pet_expire_check_ = false;
    PetGameInstance::ValidateExpire();
  }
}

SDL_FPoint SceneSystemInstance::LoadPreparePos(const std::u16string& pn,
                                               uint8_t index) {
  SDL_FPoint r;
  GamePortal* por = nullptr;
  auto portals = PortalGameInstance::Load(SceneSystemInstance::prepare_map_id_);
  if (index == 0) {
    // 只需要第一个元素，使用 find 更高效
    auto it = portals.find(pn);
    if (it != portals.end()) {
      por = &it->second;
    }
  } else {
    // 需要第 N 个元素（N>0）
    auto [first, last] = portals.equal_range(pn);
    if (std::distance(first, last) > index) {
      auto it = std::ranges::next(first, index);
      por = &it->second;
    }
  }
  if (por == nullptr) {
    return SDL_FPoint{0.0f, 0.0f};
  }
  r = por->pos;
  // maplegd Field.SPAWN_RAISE：换图后落在目标传送门上方 10px，再下落。
  r.y -= 10;
  return r;
}

uint64_t SceneSystemInstance::NextSceneRequestId() {
  // 服务端只在同一在线客户端内比较这个编号；进程内单调递增即可。
  if (++next_enter_request_id_ == 0) {
    ++next_enter_request_id_;
  }
  return next_enter_request_id_;
}

void SceneSystemInstance::ClearSnapshotAssembly() {
  applying_transfer_id_ = 0;
  active_transfer_id_ = 0;
  active_transfer_request_id_ = 0;
  active_transfer_map_id_ = 0;
  active_transfer_chunk_count_ = 0;
  active_transfer_total_size_ = 0;
  active_transfer_received_count_ = 0;
  active_transfer_data_.clear();
  active_transfer_received_.clear();
}

void SceneSystemInstance::ResetSceneEntry() {
  entry_phase_ = EntryPhase::kIdle;
  enter_request_id_ = 0;
  entry_progress_ms_ = 0;
  entry_last_send_ms_ = 0;
  last_completed_transfer_id_ = 0;
  last_completed_request_id_ = 0;
  last_completed_chunk_count_ = 0;
  ClearSnapshotAssembly();
}

void SceneSystemInstance::SendFadeFalse() {
  fbs::ClientSceneT client_scene;
  client_scene.fade = false;
  client_scene.map_id = prepare_map_id_;
  client_scene.request_id = enter_request_id_;
  ClientRequest::SendToHost(client_scene);
}

void SceneSystemInstance::BeginSceneEntryRequest() {
  ClearSnapshotAssembly();
  entry_phase_ = EntryPhase::kAwaitingFadeReply;
  enter_request_id_ = NextSceneRequestId();
  // 首次选角进图时 Enter() 还没运行，但服务端在 fade=true 后就会登记并
  // 检查心跳；从握手第一包起就发心跳，别让 10 秒心跳超时先于快照重传
  // 看门狗把仍在恢复的连接踢掉。
  ServerHeartbeatInstance::client_started = true;
  ServerHeartbeatInstance::host_heartbeat = 0;
  // 记录起始时间
  const auto now = Window::dt_now_;
  Window::dt_time_start_ = now;
  entry_progress_ms_ = now;
  entry_last_send_ms_ = now;
  SendFadeFalse();
}

void SceneSystemInstance::EnterPrepare(uint32_t map_id,
                                       const std::u16string& pn, int i) {
  // 旧地图逻辑还在跑时会重复触发同一个传送门；同一个待处理请求不要重置
  // 计时器/重新起渐隐。若被服务端强制换到另一张图，则允许覆盖旧请求。
  if (entry_phase_ != EntryPhase::kIdle && map_id == prepare_map_id_) {
    return;
  }
  prepare_map_id_ = map_id;
  prepare_pos_ = LoadPreparePos(pn, i);
  BeginSceneEntryRequest();
}

void SceneSystemInstance::SendFadeTrue() {
  auto g = CharacterGameInstance::self_;
  g.pos = prepare_pos_.value();

  CharacterLogicSystem::RunAction(g, u"jump");
  auto c = ServerCharacterInstance::LoadCharactert(g);

  fbs::ClientSceneT client_scene;
  client_scene.fade = true;
  client_scene.map_id = prepare_map_id_;
  client_scene.request_id = enter_request_id_;
  client_scene.character = std::make_unique<fbs::CharacterT>(std::move(c));

  ClientRequest::SendToHost(client_scene);
}

void SceneSystemInstance::EnterFade() {
  // 只有真正处于渐隐阶段的这次请求才能发 fade=true。被服务端新换图覆盖后，
  // 旧渐隐的回调不能替新请求发错目标图。
  if (entry_phase_ != EntryPhase::kFading) {
    return;
  }
  entry_phase_ = EntryPhase::kWaitingSnapshot;
  entry_progress_ms_ = Window::dt_now_;
  entry_last_send_ms_ = entry_progress_ms_;
  SendFadeTrue();

  // 进图后把自己的宠物状态同步给服务器（其他玩家才能看到）。
  // 用 prepare_map_id_ 而非 map_id_：此时 Enter() 尚未执行，map_id_ 还是旧值。
  PetGameInstance::SendToServer(prepare_map_id_);
}

void SceneSystemInstance::SendSceneAck(uint64_t transfer_id,
                                       uint64_t request_id,
                                       const std::vector<uint8_t>& received) {
  fbs::ClientSceneAckT ack;
  ack.request_id = request_id;
  ack.transfer_id = transfer_id;
  ack.received = received;
  ClientRequest::SendToHost(ack);
}

void SceneSystemInstance::ConfirmSnapshotApplied(uint32_t map_id,
                                                  uint64_t request_id) {
  if (entry_phase_ != EntryPhase::kWaitingSnapshot ||
      request_id != enter_request_id_ || map_id != prepare_map_id_ ||
      applying_transfer_id_ == 0) {
    return;
  }
  SendSceneAck(applying_transfer_id_, request_id, active_transfer_received_);
  last_completed_transfer_id_ = applying_transfer_id_;
  last_completed_request_id_ = request_id;
  last_completed_chunk_count_ = active_transfer_chunk_count_;
  entry_phase_ = EntryPhase::kIdle;
  ClearSnapshotAssembly();
}

void SceneSystemInstance::AbortSceneEntry() {
  SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
               "scene entry stalled (map=%u request=%llu phase=%u); return to "
               "login",
               prepare_map_id_,
               static_cast<unsigned long long>(enter_request_id_),
               static_cast<unsigned>(entry_phase_));
  ResetSceneEntry();
  ServerHeartbeatInstance::client_started = false;
  // 让服务端立刻清掉可能已经登记的 client/scene 状态；若这包也丢了，
  // 服务端 30 秒传输超时或原心跳超时会兜底。
  fbs::ClientQuitT quit;
  quit.reason = 2;
  ClientRequest::SendToHost(quit);
  GameSaveSystemInstance::SaveGame(true);
  FadeSystemInstance::EnterIn([] {
    LoginSystemInstance::Enter();
    LoginNoticeSystemInstance::Enter(
        LoginNoticeSystemInstance::NoticeType::kUnableToConnectToGameSvr,
        nullptr);
    // 与心跳超时/主动退出的渐变保持一致。
    FadeSystemInstance::EnterOut();
    FadeSystemInstance::EnterOut();
  });
}

bool SceneSystemInstance::RunNetwork() {
  if (entry_phase_ == EntryPhase::kIdle) {
    return true;
  }
  const auto now = Window::dt_now_;
  if (entry_phase_ != EntryPhase::kFading &&
      now - entry_progress_ms_ >=
          scene_transfer::kClientEntryTimeoutMs) {
    AbortSceneEntry();
    return true;
  }
  if (entry_phase_ == EntryPhase::kAwaitingFadeReply &&
      now - entry_last_send_ms_ >= scene_transfer::kReplyRetryMs) {
    entry_last_send_ms_ = now;
    SendFadeFalse();
  } else if (entry_phase_ == EntryPhase::kWaitingSnapshot &&
             active_transfer_id_ == 0 &&
             now - entry_last_send_ms_ >=
                 scene_transfer::kSnapshotRetryMs) {
    entry_last_send_ms_ = now;
    SendFadeTrue();
  }
  return true;
}

void SceneSystemInstance::HandleServerScene(const fbs::ServerSceneT& r) {
  if (r.fade) {
    if (entry_phase_ != EntryPhase::kWaitingSnapshot ||
        r.request_id != enter_request_id_ || r.map_id != prepare_map_id_ ||
        applying_transfer_id_ == 0) {
      return;
    }
    Enter(r.map_id);
    for (const auto& c : r.players) {
      ServerCharacterInstance::HandleServerPlayert(c);
    }
    for (const auto& m : r.mobs) {
      ServerMobInstance::HanleServerMob(m);
    }
    for (const auto& d : r.drops) {
      ServerDropInstance::HandleServerSceneDt(*d);
    }
    for (const auto& reactor : r.reactors) {
      ServerReactorInstance::HandleSReactor(*reactor);
    }
    for (const auto& rs : r.region_skill) {
      if (rs != nullptr) {
        ServerRegionSkillInstance::AddRegionSkill(*rs);
      }
    }
    ConfirmSnapshotApplied(r.map_id, r.request_id);
    return;
  }

  // fade=false 且 request_id=0：服务端主动换图通知。让客户端自己发起一轮
  // 带新 request_id 的握手，绝不再恢复成“直接推整张场景”的旁路。
  if (r.request_id == 0) {
    if (r.map_id != 0 && r.map_id != map_id_ && r.client_id != 0 &&
        r.client_id == ServerMain::local_addr_) {
      EnterPrepare(r.map_id, u"sp", 0);
    }
    return;
  }

  // 自己发起的握手回包必须严格对应当前请求；重复/迟到回包只忽略。
  if (entry_phase_ != EntryPhase::kAwaitingFadeReply ||
      r.request_id != enter_request_id_ || r.map_id != prepare_map_id_) {
    return;
  }
  Window::dt_time_end_ = Window::dt_now_;
  Window::dt_time_base_ =
      r.time + (Window::dt_time_end_ - Window::dt_time_start_) / 2;
  Window::dt_time_ = Window::dt_time_base_;
  ServerMain::local_addr_ = r.client_id;
  entry_phase_ = EntryPhase::kFading;
  entry_progress_ms_ = Window::dt_now_;
  // 开始渐隐到黑屏时播放传送音效。
  AudioGameInstance::PlayNow(u"Game.img/Portal");
  FadeSystemInstance::EnterIn(SceneSystemInstance::EnterFade);
}

void SceneSystemInstance::HandleSceneChunk(
    const fbs::ServerSceneChunkT& c) {
  using namespace scene_transfer;
  const auto reset_for_resend = [] {
    ClearSnapshotAssembly();
    entry_progress_ms_ = Window::dt_now_;
    // 下一帧 RunNetwork 立刻重发 fade=true；服务端会把同一 transfer_id
    // 的已收位图清零并重新发送全部块。
    entry_last_send_ms_ = 0;
  };

  if (entry_phase_ != EntryPhase::kWaitingSnapshot) {
    // 已经进图后仍会收到在途的重复块：把完整位图再 ACK 一次即可，不能再
    // Enter 一遍（那会重载地图、重置刚进图的角色状态）。
    if (last_completed_transfer_id_ != 0 &&
        c.transfer_id == last_completed_transfer_id_) {
      std::vector<uint8_t> full((last_completed_chunk_count_ + 7) / 8, 0xFF);
      const uint32_t remainder = last_completed_chunk_count_ % 8;
      if (remainder != 0) {
        full.back() = static_cast<uint8_t>((1u << remainder) - 1);
      }
      SendSceneAck(last_completed_transfer_id_,
                   last_completed_request_id_, full);
    }
    return;
  }
  if (c.request_id != enter_request_id_ || c.map_id != prepare_map_id_ ||
      c.transfer_id == 0) {
    return;
  }
  if (c.total_size == 0 || c.total_size > kMaxSnapshotBytes ||
      c.chunk_count == 0 || c.chunk_count > kMaxChunkCount ||
      c.chunk_index >= c.chunk_count) {
    return;
  }
  const uint32_t expected_chunks =
      (c.total_size + kChunkBytes - 1) / kChunkBytes;
  if (c.chunk_count != expected_chunks) {
    return;
  }
  const uint64_t offset =
      static_cast<uint64_t>(c.chunk_index) * kChunkBytes;
  if (offset >= c.total_size) {
    return;
  }
  const uint32_t expected_size = static_cast<uint32_t>(
      std::min<uint64_t>(kChunkBytes, c.total_size - offset));
  if (c.data.size() != expected_size) {
    return;
  }

  if (active_transfer_id_ == 0) {
    active_transfer_id_ = c.transfer_id;
    active_transfer_request_id_ = c.request_id;
    active_transfer_map_id_ = c.map_id;
    active_transfer_chunk_count_ = c.chunk_count;
    active_transfer_total_size_ = c.total_size;
    active_transfer_received_count_ = 0;
    active_transfer_data_.assign(c.total_size, 0);
    active_transfer_received_.assign((c.chunk_count + 7) / 8, 0);
  } else if (active_transfer_id_ != c.transfer_id ||
             active_transfer_chunk_count_ != c.chunk_count ||
             active_transfer_total_size_ != c.total_size ||
             active_transfer_map_id_ != c.map_id ||
             active_transfer_request_id_ != c.request_id) {
    return;
  }

  const uint32_t byte_index = c.chunk_index / 8;
  const uint8_t mask =
      static_cast<uint8_t>(1u << (c.chunk_index % 8));
  if ((active_transfer_received_[byte_index] & mask) == 0) {
    active_transfer_received_[byte_index] |= mask;
    std::copy(c.data.begin(), c.data.end(),
              active_transfer_data_.begin() +
                  static_cast<std::ptrdiff_t>(offset));
    ++active_transfer_received_count_;
    entry_progress_ms_ = Window::dt_now_;
  }

  if (active_transfer_received_count_ != active_transfer_chunk_count_) {
    // 只 ACK 自己真正收到的位图；服务端下一轮只补缺失块。
    SendSceneAck(active_transfer_id_, active_transfer_request_id_,
                 active_transfer_received_);
    return;
  }

  // 全块到齐后先验证完整 NetPacket，再交给原来的 ServerScene 入口。
  flatbuffers::Verifier verifier(active_transfer_data_.data(),
                                 active_transfer_data_.size());
  if (!fbs::VerifyNetPacketBuffer(verifier)) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "scene snapshot reassembly failed verification (map=%u, "
                 "request=%llu, bytes=%u); retry",
                 prepare_map_id_,
                 static_cast<unsigned long long>(enter_request_id_),
                 active_transfer_total_size_);
    reset_for_resend();
    return;
  }
  const auto* packet = fbs::GetNetPacket(active_transfer_data_.data());
  if (packet == nullptr ||
      packet->payload_type() != fbs::NetPayload_ServerScene) {
    reset_for_resend();
    return;
  }
  fbs::ServerSceneT scene;
  packet->payload_as_ServerScene()->UnPackTo(&scene);
  if (!scene.fade || scene.request_id != enter_request_id_ ||
      scene.map_id != prepare_map_id_) {
    reset_for_resend();
    return;
  }
  applying_transfer_id_ = active_transfer_id_;
  RequestHandler::HandleRequest(0, active_transfer_data_.data(),
                                active_transfer_data_.size());
  if (entry_phase_ == EntryPhase::kWaitingSnapshot) {
    // ServerScene 分支没有完成确认（例如被内部去重逻辑拒绝）：重来，
    // 不能把“已经收完但未应用”的位图留在客户端冒充成功。
    reset_for_resend();
  }
}

void SceneSystemInstance::EnterQuit() {
  ServerHeartbeatInstance::client_started = false;
  LoginSystemInstance::Enter();
  FadeSystemInstance::EnterOut();
  FadeSystemInstance::EnterOut();
}

void SceneSystemInstance::QuitPrepare() {
  // 退出到登录页前保存当前角色，包括任务和背包状态。
  // 交易里押着的物品是"离身"的，必须先回滚再存档，否则这部分会丢。
  if (TradeUiSystem::IsOpen() || !TradeUiSystem::my_offers_.empty()) {
    TradeUiSystem::Close();
  }
  // 已发出退回到登录页的请求：停掉可能仍在进行的进图握手，避免渐隐期间
  // 一个迟到的 ServerScene 回包把画面从“去登录页”劫持回地图。
  ResetSceneEntry();
  GameSaveSystemInstance::SaveGame(true);
  // 原来这里发 ClientScene{map_id=0}，服务端只会 CleanClient（把人从场景里
  // 摘掉并广播 ServerCharacterOut），clients_/宠物/交易这些全局状态还留着，
  // 得靠 10 秒心跳超时兜底。改用 ClientQuit 后服务端一次做完：
  // 移出场景 + 广播 + 清全局状态（和掉线判定的路径完全一致）。
  fbs::ClientQuitT quit;
  quit.reason = 0;
  ClientRequest::SendToHost(quit);
  FadeSystemInstance::EnterIn(SceneSystemInstance::EnterQuit);
}

void SceneSystemInstance::EnterCashShop() {
  // 进商城也是换图：交易按"离开地图"处理。
  if (TradeUiSystem::IsOpen()) {
    TradeUiSystem::CancelAndClose();
  }
  CashShopSystemInstance::Enter();
  FadeSystemInstance::EnterOut();
  FadeSystemInstance::EnterOut();
}

void SceneSystemInstance::EnterCashShopReturn(uint32_t map_id, SDL_FPoint pos) {
  if (entry_phase_ != EntryPhase::kIdle) {
    return;
  }
  prepare_map_id_ = map_id;
  prepare_pos_ = pos;
  BeginSceneEntryRequest();
}

void SceneSystemInstance::CashShopPrepare() {
  // 和 CashShopUiSystem::OpenImmediate 一致：进商城只是离开场地，不发 ClientQuit，
  // 靠心跳把服务端会话续着。
  // 注意：目前没有调用点，留在这里是为了将来接商城入口时语义能对上。
  fbs::ClientSceneT client_scene;
  client_scene.fade = false;
  client_scene.map_id = 0;
  ClientRequest::SendToHost(client_scene);
  FadeSystemInstance::EnterIn(SceneSystemInstance::EnterQuit);
}

}  // namespace sdlms
