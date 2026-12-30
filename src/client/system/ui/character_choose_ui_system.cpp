#include "src/client/system/ui/character_choose_ui_system.h"
#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/character_stat_game_instance.h"
#include "src/client/game_instance/chat_game_instance.h"
#include "src/client/game_instance/craft_game_instance.h"
#include "src/client/game_instance/job_skill_game_instance.h"
#include "src/client/game_instance/housing_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/keyboard_game_instance.h"
#include "src/client/game_instance/map_info_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/game_instance/pet_game_instance.h"
#include "src/client/game_instance/popup_tip_game_instance.h"
#include "src/client/game_instance/quest_game_instance.h"
#include "src/client/game_instance/skill_game_instance.h"
#include "src/client/game_instance/summon_entity_game_instance.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/render/character_render_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/character_create_ui_system.h"
#include "src/client/system/ui/chat_log_ui_system.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/client/system/ui/craft_ui_system.h"
#include "src/client/system/ui/equip_ui_system.h"
#include "src/client/system/ui/keybinding_ui_system.h"
#include "src/client/system/ui/login_notice_ui_system.h"
#include "src/client/system/ui/login_ui_system.h"
#include "src/client/system/ui/option_ui_system.h"
#include "src/client/system/ui/package_ui_system.h"
#include "src/client/system/ui/quest_ui_system.h"
#include "src/client/system/ui/skill_ui_system.h"
#include "src/client/system/ui/statusbar_ui_system.h"
#include "src/client/system_instance/character_create_system_instance.h"
#include "src/client/system_instance/game_save_system_instance.h"
#include "src/client/system/ui/quick_slot_ui_system.h"
#include "src/client/system_instance/login_notice_system_instance.h"
#include "src/client/system_instance/login_system_instance.h"
#include "src/client/system_instance/scene_system_instance.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <uv.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "wz/Node.h"
#include "wz/Property.h"

namespace sdlms {

namespace {

// 主动技能 buff 的收尾：逐个调用 end() 再清列表（和 RunDieAction 同套路）。
// 直接 clear 会跳过 end 里的还原（booster 攻速、Chakra 冷却、morph 等），
// 这些状态不随角色切换自动复位。
void ClearActiveSkillBuffs() {
  auto& buffs = SkillGameInstance::ski_;
  std::vector<std::function<void()>> ends;
  ends.reserve(buffs.size());
  for (const auto& ski : buffs) {
    if (ski.end) {
      ends.push_back(ski.end);
    }
  }
  for (auto& fn : ends) {
    fn();
  }
  buffs.clear();
}

// 道具 buff 的收尾：逐个走 UnuseBuffItem（还原 morph/暴击/属性），
// 最后再清一次列表，兜住找不到 WZ 数据时残留的条目。
void ClearActiveItemBuffs() {
  std::vector<std::u16string> ids;
  ids.reserve(ItemGameInstance::buff_.size());
  for (const auto& buff : ItemGameInstance::buff_) {
    ids.push_back(buff.id);
  }
  for (const auto& id : ids) {
    ItemGameInstance::UnuseBuffItem(id);
  }
  ItemGameInstance::buff_.clear();
}

}  // namespace

SDL_FPoint CharacterChooseUiSystem::LoadPos() {
  SDL_FPoint pos;
  const auto w = 1366;
  const auto h = 768;
  auto& camera = CameraGameInstance::camera_;
  pos.x = (camera.w - w) / 2;
  pos.y = (camera.h - h) / 2;
  return pos;
}

UIComponents& CharacterChooseUiSystem::GetComponent() {
  components_.clear();
  const static std::array<wz::Node*, 4> buttons_nodes = {
      WzResource::ui_->find(u"Login.img/CharSelect/button:select"),
      WzResource::ui_->find(u"Login.img/CharSelect/button:new"),
      WzResource::ui_->find(u"Login.img/CharSelect/button:delete"),
      // 返回按钮使用 LoginStart 的 BtPrev（095 的 LoginStart 没有
      // BtClassicPrev，只有 BtExit/BtPrev/BtStart2/BtWorldSelect）。
      WzResource::ui_->find(u"Login.img/LoginStart/BtPrev"),
  };
  auto pos = LoadPos();
  auto& camera = CameraGameInstance::camera_;
  std::array buttons_rect = {
      SDL_FRect{146 - camera.x, -656 - camera.y, 129, 41},
      SDL_FRect{146 - camera.x, -607 - camera.y, 129, 45},
      SDL_FRect{146 - camera.x, -544 - camera.y, 129, 55},
      SDL_FRect{163 + pos.x, 574 + pos.y, 161, 69},
  };
  std::vector<Button::Callback> callbacks = {
      EventButtonSelect,
      EventButtonNew,
      EventButtonDelete,
      EventButtonBack,
  };
  std::vector<bool> enable = {
      choose_.has_value(),
      true,
      choose_.has_value(),
      true,
  };
  for (size_t i = 0; i < buttons_nodes.size(); ++i) {
    SDL_FRect rect = buttons_rect[i];
    rect.x = (int)rect.x;
    rect.y = (int)rect.y;
    components_.push_back(Button{.node = buttons_nodes[i],
                                 .rect = rect,
                                 .callback = callbacks[i],
                                 .enable = enable[i],
                                 .focused = true});
  }
  return components_;
}


void CharacterChooseUiSystem::RenderBanner() {
  static auto t = WzResource::LoadTexture(
      WzResource::ui_->find(u"Login.img/LoginStart/StepBanner/CharSelect"));
  auto pos = LoadPos();
  SDL_FRect pos_rect{
      pos.x + 160,
      pos.y + 85,
      static_cast<float>(t->w),
      static_cast<float>(t->h),
  };
  Window::Render(t, nullptr, &pos_rect);
}

void CharacterChooseUiSystem::RenderBackgrnd() {
  static auto t = WzResource::LoadTexture(
      WzResource::ui_->find(u"Login.img/Common/classicFrame"));
  auto pos = LoadPos();
  SDL_FRect pos_rect{
      pos.x,
      pos.y,
      static_cast<float>(t->w),
      static_cast<float>(t->h),
  };
  Window::Render(t, nullptr, &pos_rect);
}

void CharacterChooseUiSystem::RenderCharacter() {
  SDL_FPoint pos = LoadPos();
  const std::array character_pos = {
      SDL_FPoint{-270, -404},
      SDL_FPoint{-110, -404},
      SDL_FPoint{50, -404},
  };
  for (uint8_t i = 0; i < characters_.size(); i++) {
    auto& character = characters_[i];
    character.pos.x = character_pos[i].x;
    character.pos.y = character_pos[i].y;
    CharacterLogicSystem::ResetUiPreview(character);
  }
  const bool has_selected =
      choose_.has_value() && choose_.value() < characters_.size();
  // 层次与 095 一致：选择特效在所有角色后面，属性卷轴在角色及其效果道具
  // （例如「创始者之微光」）上面，名字在卷轴上面。
  if (has_selected) {
    RenderCharacterEffect(choose_.value());
  }
  for (auto& character : characters_) {
    CharacterRenderSystem::Render(character);
  }
  if (has_selected) {
    RenderCharacterBoard(choose_.value());
  }
  // CharacterRenderSystem::Render 已经画过一次名字；卷轴打开后再补画一遍，
  // 保证名字位于卷轴上方。
  for (auto& character : characters_) {
    CharacterRenderSystem::RenderNametag(character);
  }
}

void CharacterChooseUiSystem::RenderCharacterBoard(uint8_t i) {
  const std::array board_pos = {
      SDL_FPoint{-366, -684},
      SDL_FPoint{-206, -684},
      SDL_FPoint{-46, -684},
  };
  auto& ani = board_;
  const static std::vector<SDL_Texture*> textures = {
      WzResource::LoadTexture(
          WzResource::ui_->find(u"Login.img/CharSelect/Statboard/open/0")),
      WzResource::LoadTexture(
          WzResource::ui_->find(u"Login.img/CharSelect/Statboard/open/1")),
      WzResource::LoadTexture(
          WzResource::ui_->find(u"Login.img/CharSelect/Statboard/open/2")),
      WzResource::LoadTexture(
          WzResource::ui_->find(u"Login.img/CharSelect/Statboard/open/3")),
  };
  auto& camera = CameraGameInstance::camera_;
  auto t = textures.at(ani.ani_index);
  SDL_FRect pos_rect{
      board_pos[i].x - camera.x,
      board_pos[i].y - camera.y,
      static_cast<float>(t->w),
      static_cast<float>(t->h),
  };
  Window::Render(t, nullptr, &pos_rect);
  if (ani.ani_index == ani.ani_delay.size() - 1) {
    // render stat
    static SDL_Texture* char_info =
        WzResource::LoadTexture(WzResource::ui_->find(
            u"Login.img/CharSelect/Statboard/canvas:charInfo"));
    pos_rect.x += 31;
    pos_rect.y += 35;
    pos_rect.w = char_info->w;
    pos_rect.h = char_info->h;
    Window::Render(char_info, nullptr, &pos_rect);

    const auto& cs = GameSaveSystemInstance::save_.characters[i];
    const float info_x = pos_rect.x;
    const float info_y = pos_rect.y;

    Freetype::LoadSize(13);
    Freetype::LoadColor(0, 0, 0, 255);

    // charInfo 自带 JOB/LV./STR/DEX/INT/LUK 标签，这里只填右侧数值。
    const float value_cx = info_x + 90.0f;
    const auto draw_center = [&](const std::u16string& text, float y) {
      auto w = Freetype::LoadW(text);
      Freetype::DrawLine(text, value_cx - w / 2, info_y + y);
    };
    const auto to_text = [](uint32_t value) {
      auto str = std::to_string(value);
      return std::u16string{str.begin(), str.end()};
    };

    auto job_name = JobSkillGameInstance::LoadJobName(cs.character.job);
    if (!job_name.empty()) {
      draw_center(job_name, 0.0f);
    }
    draw_center(to_text(cs.character.level), 24.0f);
    draw_center(to_text(cs.ap.str_ap), 57.0f);
    draw_center(to_text(cs.ap.dex_ap), 80.0f);
    draw_center(to_text(cs.ap.int_ap), 104.0f);
    draw_center(to_text(cs.ap.luk_ap), 128.0f);
  }
}

void CharacterChooseUiSystem::RenderCharacterEffect(uint8_t i) {
  const std::array effect_pos = {
      SDL_FPoint{-270, -680},
      SDL_FPoint{-110, -680},
      SDL_FPoint{50, -680},
  };
  const static auto effect_node =
      WzResource::ui_->find(u"Login.img/CharSelect/animation:selectEffect1");
  auto& camera = CameraGameInstance::camera_;
  auto texture_node = effect_node->get_child(std::to_string(effect_.ani_index));
  auto origin = WzResource::LoadFpoint(texture_node->get_child(u"origin"));
  auto t = WzResource::LoadTexture(texture_node);

  SDL_FRect pos_rect{
      effect_pos[i].x - camera.x - origin.x,
      effect_pos[i].y - camera.y - origin.y,
      static_cast<float>(t->w),
      static_cast<float>(t->h),
  };
  Window::Render(t, nullptr, &pos_rect);
}

bool CharacterChooseUiSystem::Render() {
  RenderCharacter();
  RenderBackgrnd();
  RenderBanner();
  RenderUI();
  return true;
}

void CharacterChooseUiSystem::EventButtonSelect() {
  if (!choose_.has_value()) {
    return;
  }
  // 退回主菜单再选其他角色进入游戏时，清空上一角色残留的跨角色运行时状态。
  // 这些状态不被存档也不会在进图时重置，否则会泄漏到新角色身上。
  ClearActiveSkillBuffs();
  ClearActiveItemBuffs();
  // Skis() 是静态初始化时建立的技能定义表，不能 clear（否则登录后所有技能
  // 都找不到定义、按键静默失效），这里只清冷却等运行时状态。
  SkillGameInstance::ResetRuntime();
  SummonEntityGameInstance::Clear();
  ItemGameInstance::ResetRuntime();
  CharacterStatGameInstance::ResetCharacterState();
  // 上一角色的聊天记录、界面页签/滚动位置和制作冷却不随角色加载重置。
  ChatGameInstance::Clear();
  ChatLogUiSystem::Reset();
  CraftUiSystem::Reset();
  EquipUiSystem::Reset();
  PackageUiSystem::Reset();
  KeybindingUiSystem::Reset();
  StatusbarUiSystem::ResetForCharacter();
  SkillGameInstance::combo_count_ = 0;
  SkillGameInstance::combo_max_ = 0;
  SkillGameInstance::claw_guard_chance_ = 0;
  // 收尾可能把旧角色的 buff 结束包排进网络队列；旧角色已离场，这些包不能
  // 带着新角色的 map_id 发出去，直接丢弃。
  CharacterLogicSystem::ccs_.map_id = 0;
  CharacterLogicSystem::ccs_.payload.clear();
  CharacterLogicSystem::ccp_.map_id = 0;
  CharacterLogicSystem::ccp_.random_id = 0;
  CharacterLogicSystem::ccp_.pet_index = 0;
  CharacterLogicSystem::ccp_time_ = 0;
  CharacterLogicSystem::ClearCharacterSync();
  // 下面这些是 SceneSystemInstance::EnterPrepare() 不重置的运行时状态；
  // fh/lr/速度/泳态/座位/recovery 已由 EnterPrepare 统一复位，这里不重复。
  CharacterLogicSystem::self_hforce_ = 0.0f;
  CharacterLogicSystem::self_vforce_ = 0.0f;
  CharacterLogicSystem::self_fall_fh_ = 0;
  CharacterLogicSystem::self_fall_min_ = 0.0f;
  CharacterLogicSystem::self_fall_fast_ms_ = 0;
  CharacterLogicSystem::self_attack_cooldown_ = 0;
  CharacterLogicSystem::self_alert_cooldown_ = 0;
  CharacterLogicSystem::self_portal_cooldown_ = 0;
  CharacterLogicSystem::self_flip_cooldown_ = 0;
  CharacterLogicSystem::self_invincible_cooldown_ = 0;
  CharacterLogicSystem::self_hit_invincible_cooldown_ = 0;
  CharacterLogicSystem::self_miss_invincible_cooldown_ = 0;
  CharacterLogicSystem::self_two_jump_cooldown_ = 0;
  CharacterLogicSystem::self_climb_animate_cooldown_ = 0;
  CharacterLogicSystem::self_skill_request_ = 0;
  CharacterLogicSystem::self_buff_request_ = 0;
  CharacterLogicSystem::self_hp_synced_ = 0;
  CharacterLogicSystem::self_max_hp_synced_ = 0;
  CharacterLogicSystem::self_mp_recovery_time_ = 0;
  CharacterLogicSystem::self_foothold_cooldown_ = 0;
  CharacterLogicSystem::self_sit_cooldown_ = 0;
  CharacterLogicSystem::self_face_cooldown_ = 0;
  CharacterLogicSystem::self_ladderrope_cooldown_ = 0;
  CharacterLogicSystem::self_jump_input_down_ = false;
  CharacterLogicSystem::character_action_input_.clear();
  CharacterLogicSystem::character_skill_input_.clear();
  CharacterLogicSystem::character_face_input_.clear();
  CharacterLogicSystem::character_item_input_.clear();
  AudioGameInstance::PlayNow(u"Game.img/GameIn");

  auto cse = choose_.value();
  auto character = characters_[cse];
  // 找得到角色就用存档里的地图/传送门；找不到（数据不一致）时退回新角色的
  // 出生点，别把未初始化的值传进 EnterPrepare。
  uint32_t map_id = 1;
  uint32_t portal_id = 0;
  // 先应用角色自身数据，再按该角色计算 HP/MP 上限。
  CharacterGameInstance::self_ = character;
  // 快捷栏的行数和按键按角色存放在 options 表里（maplegd KeySettings）。
  QuickSlotUiSystem::LoadSettings();
  // Effects Settings 的开关位（options 里的 effectOptions；缺省全开）。
  if (auto it = GameSaveSystemInstance::save_.options.find(u"effectOptions");
      it != GameSaveSystemInstance::save_.options.end()) {
    CharacterGameInstance::self_.effect_options = it->second & 0x1F;
  }
  // load
  // 登录读档期间清理旧提示，并禁止弹已完成任务提示。
  PopupTipGameInstance::Load();
  for (auto& cs : GameSaveSystemInstance::save_.characters) {
    if (cs.character.name == character.name) {
      map_id = cs.map_id;
      portal_id = cs.portal_id;
      // load pack,ski,ap,sp
      PackageGameInstance::Load(cs);
      PetGameInstance::Load(cs);
      CraftGameInstance::Load(cs);
      CharacterStatGameInstance::Load(cs);
      JobSkillGameInstance::Load(cs);
      HousingGameInstance::house_town_ = cs.house_town;
      ItemGameInstance::SetActiveEffectItem(cs.effect_item_id);
      KeyboardGameInstance::Load(cs);
      QuestGameInstance::Load(cs);

      // 095 respawn：死亡状态下退出的存档（HP=0）登录时按复活规则处理
      //——回该图的返回城镇、出生点 0、HP 恢复 50（HeavenMS respawn 的
      // updateHp(50)；安全护符 30% 分支本地无道具数据不做，MP 不动）。
      // 与 ReviveUiSystem::EventButtonOk 的复活路径保持同一套规则。
      if (cs.hp == 0) {
        auto r_map = MapInfoGameInstance::LoadReturnMap(cs.map_id);
        if (r_map != 0) {
          map_id = r_map;
          portal_id = 0;
        }
        CharacterStatGameInstance::SetHp(50);
      }
    }
  }
  PopupTipGameInstance::EndLoad();

  // 清除登录页/上一角色遗留的 QuestUI 窗口、页签和详情状态。
  QuestUiSystem::Reset();
  // 技能页签也是跨角色保留的静态状态，切角色后回到新手页。
  SkillUiSystem::Reset();

  // Option 配置在角色正式进入游戏时才应用，不能在角色选择页提前生效。
  OptionUiSystem::Load();
  // 登录后检查过期道具。
  ItemGameInstance::CheckExpire();
  // 宠物寿命只在登录进图后检查一次（SceneSystemInstance::Enter 消费）。
  SceneSystemInstance::login_pet_expire_check_ = true;
  SceneSystemInstance::EnterPrepare(map_id, u"sp", portal_id);
  // notice login
  auto NoticeType = LoginNoticeSystemInstance::NoticeType::kLogining;
  LoginNoticeSystemInstance::Enter(NoticeType, NULL);
  return;
}

void CharacterChooseUiSystem::EventButtonNew() {
  if (characters_.size() >= 3) {
    LoginNoticeSystemInstance::Enter(
        LoginNoticeSystemInstance::NoticeType::kCharacterFull, nullptr);
    AudioGameInstance::PlayNow(u"UI.img/DlgNotice");
    return;
  }
  AudioGameInstance::PlayNow(u"UI.img/ScrollUp");

  CharacterCreateSystemInstance::EnterPrepare();

  System::logic_systems_.push_back(NewAnimate);
  System::render_systems_ = {
      LoginSystemInstance::RenderGame,
      CharacterCreateUiSystem::Render,
      CursorRenderSystem::Render,
  };
  System::event_systems_ = {};
}

void CharacterChooseUiSystem::EventButtonDeleteCb() {
  if (!choose_.has_value()) {
    return;
  }
  const auto cse = choose_.value();
  const auto character = characters_[cse];
  auto& save = GameSaveSystemInstance::save_;
  // erase_if：照着下标 erase 完再 i++ 会跳过紧跟其后的那一项。
  std::erase_if(save.characters, [&](const CharacterSaveData& c) {
    return c.character.name == character.name;
  });
  characters_.erase(characters_.begin() + cse);
  // CharacterGameInstance::self_ 是"上次玩过的那个角色"，删号之后它还留着被删
  // 角色的数据：不清掉的话，后面任何一次存盘都会按内存里的旧数据把它写回去
  //（删号被撤销）。SaveGame 里也有同样的判断兜底。
  if (CharacterGameInstance::self_.name == character.name) {
    CharacterGameInstance::self_ = {};
  }
  choose_ = std::nullopt;
  LoginNoticeUiSystem::EventClose();
  // 删号立刻落盘：以前只在后续别的操作里顺带保存，而删掉最后一个角色时
  // SaveGame 还会因为角色列表为空直接返回，这次删除等于没发生过。
  GameSaveSystemInstance::SaveGame();
}

void CharacterChooseUiSystem::EventButtonDelete() {
  AudioGameInstance::PlayNow(u"UI.img/DlgNotice");
  LoginNoticeSystemInstance::Enter(
      LoginNoticeSystemInstance::NoticeType::kCharacterDelete,
      EventButtonDeleteCb);
  return;
}

bool CharacterChooseUiSystem::NewAnimate() {
  if (LoginUiSystem::CameraAnimate(-80, -1294)) {
    CharacterCreateSystemInstance::Enter();
    return false;
  }
  return true;
}

bool CharacterChooseUiSystem::BackAnimate() {
  if (LoginUiSystem::CameraAnimate(-80, 1023)) {
    LoginSystemInstance::Enter();
    return false;
  }
  auto& camera = CameraGameInstance::camera_;
  LoginUiSystem::username_.r.x = (-30 - camera.x);
  LoginUiSystem::username_.r.y = (960 - camera.y);
  return true;
}

void CharacterChooseUiSystem::EventButtonBack() {
  ClearChoose();
  AudioGameInstance::PlayNow(u"UI.img/ScrollUp");

  GameSaveSystemInstance::SaveGame();
  LoginSystemInstance::EnterPrepare();

  System::logic_systems_.push_back(BackAnimate);
  System::render_systems_ = {
      LoginSystemInstance::RenderGame,
      LoginUiSystem::Render,
      CursorRenderSystem::Render,
  };
  System::event_systems_ = {};
}

void CharacterChooseUiSystem::ClearChoose() {
  if (!choose_.has_value()) {
    return;
  }
  choose_ = std::nullopt;
  for (auto& character : characters_) {
    CharacterLogicSystem::RunStandAction(character);
  }
  board_.ani_index = 0;
  board_.ani_time = 0;
  effect_.ani_index = 0;
  effect_.ani_time = 0;
}

bool CharacterChooseUiSystem::EventChooseCharacter(SDL_Event* event) {
  std::optional<uint8_t> cse;
  const std::array character_pos = {
      SDL_FPoint{-270, -404},
      SDL_FPoint{-110, -404},
      SDL_FPoint{50, -404},
  };
  auto& camera = CameraGameInstance::camera_;
  for (int i = 0; i < characters_.size(); i++) {
    auto pos = character_pos[i];
    auto character = characters_[i];
    character.pos = pos;
    auto r = CharacterLogicSystem::LoadRect(character);
    r.x -= camera.x;
    r.y -= camera.y;
    if (SDL_PointInRectFloat(&Window::mouse_pos_, &r)) {
      cse = i;
      break;
    }
  }
  if (cse == std::nullopt) {
    return false;
  }
  if (cse == choose_) {
    EventButtonSelect();
  } else {
    choose_ = cse;
    for (auto& character : characters_) {
      CharacterLogicSystem::RunStandAction(character);
    }
    CharacterLogicSystem::RunWalkAction(characters_[cse.value()]);
    board_.ani_index = 0;
    board_.ani_time = 0;
    effect_.ani_index = 0;
    effect_.ani_time = 0;
    AudioGameInstance::PlayNow(u"UI.img/CharSelect");
  }
  return true;
}

bool CharacterChooseUiSystem::EventUI(SDL_Event* event) {
  if (EventChooseCharacter(event)) {
    return true;
  }
  if (DispatchButtonClick(GetComponent(), true)) {
    return true;
  }

  // 点击非角色、非按钮区域时取消选中，卷轴和特效随之隐藏。
  ClearChoose();
  return true;
}

bool CharacterChooseUiSystem::Event(SDL_Event* event) {
  bool r = true;
  switch (event->type) {
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        r = false;
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        r = !EventUI(event);
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      break;
    }
    default: {
      break;
    }
  }

  return r;
}

bool CharacterChooseUiSystem::Run() {
  for (auto& character : characters_) {
    CharacterLogicSystem::RunAnimate(character);
  }
  if (choose_.has_value()) {
    auto anis = {&board_, &effect_};
    for (auto ani : anis) {
      if (ani->ani_index < ani->ani_delay.size()) {
        ani->ani_time += Window::delta_time_;
        auto delay = ani->ani_delay[ani->ani_index];
        if (delay == 0) {
          continue;
        }
        if (ani->ani_time >= delay) {
          ani->ani_index++;
          ani->ani_time = 0;
        }
      }
    }
  }
  return true;
}

}  // namespace sdlms
