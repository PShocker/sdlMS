#include "src/client/system_instance/character_choose_system_instance.h"

#include "src/client/game/game_animate.h"
#include "src/client/game_instance/backgrnd_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/obj_game_instance.h"
#include "src/client/game_instance/storage_game_instance.h"
#include "src/client/game_instance/tile_game_instance.h"
#include "src/client/system/logic/audio_logic_system.h"
#include "src/client/system/logic/backgrnd_logic_system.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/logic/cursor_logic_system.h"
#include "src/client/system/logic/obj_logic_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/character_choose_ui_system.h"
#include "src/client/system/ui/cash_shop_ui_system.h"
#include "src/client/system_instance/game_save_system_instance.h"
#include "src/client/system_instance/login_system_instance.h"
#include "src/common/wz/wz_resource.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <ranges>

namespace sdlms {

bool CharacterChooseSystemInstance::EnterPrepare(const std::string& login) {
  // 存档读不出来（或者格式版本不兼容）：不进选角页，也不给任何"新账号"的待遇。
  // LoadSave 这时不会填 save_.username，所以这次登录里任何 SaveGame 都会直接失败，
  // 原存档保持原样不会被空档盖掉；继续登录还会再次命中不兼容并弹出提示。
  if (GameSaveSystemInstance::LoadSave(login) ==
      GameSaveSystemInstance::LoadResult::kIncompatible) {
    CharacterChooseUiSystem::characters_.clear();
    return false;
  }
  // 仓库是账号级数据，登录后一次性载入
  StorageGameInstance::Load(GameSaveSystemInstance::save_);
  // 现金仓库（Cash Shop 的 Cash Locker）同样是账号级数据。
  CashShopUiSystem::LoadCashLocker(GameSaveSystemInstance::save_);
  // 进入角色选择页时清空上一次的选中状态和卷轴动画。
  CharacterChooseUiSystem::choose_ = std::nullopt;
  CharacterChooseUiSystem::board_ = {};
  CharacterChooseUiSystem::effect_ = {};
  // 进一步解析game_save
  auto character_size = GameSaveSystemInstance::save_.characters.size();
  CharacterChooseUiSystem::characters_.resize(character_size);
  for (int i = 0; i < character_size; i++) {
    auto& sc = GameSaveSystemInstance::save_.characters[i];
    CharacterChooseUiSystem::characters_[i] = sc.character;
    CharacterLogicSystem::RunStandAction(
        CharacterChooseUiSystem::characters_[i]);
    CharacterChooseUiSystem::characters_[i].flip = 1;
  }
  return true;
}

void CharacterChooseSystemInstance::Enter(const std::string& login) {
  if (!EnterPrepare(login)) {
    return;
  }
  Enter();
}

void CharacterChooseSystemInstance::Enter() {
  auto fn = &LoginSystemInstance::RenderGame;
  if (!std::ranges::contains(System::render_systems_, fn)) {
    static auto image = WzResource::ui_->find(u"MapLogin.img");
    BackgrndGameInstance::Load(image);
    ObjGameInstance::Load(image);
    TileGameInstance::Load(image);
  }
  System::logic_systems_ = {
      BackgrndLogicSystem::Run,     ObjLogicSystem::Run,
      AudioLogicSystem::Run,        CursorLogicSystem::Run,
      CharacterChooseUiSystem::Run,
  };
  System::render_systems_ = {
      LoginSystemInstance::RenderGame,
      CharacterChooseUiSystem::Render,
      CursorRenderSystem::Render,
  };
  System::event_systems_ = {
      CharacterChooseUiSystem::Event,
  };
  auto& camera = CameraGameInstance::camera_;
  camera.x = -80 - camera.w / 2;
  camera.y = -479 - camera.h / 2;

  CharacterChooseUiSystem::choose_ = std::nullopt;
  CharacterChooseUiSystem::board_.ani_delay = {250, 50, 50, 0};
  CharacterChooseUiSystem::effect_.ani_delay = {150, 100, 100, 100, 0};
  auto character_size = CharacterChooseUiSystem::characters_.size();
}

}  // namespace sdlms
