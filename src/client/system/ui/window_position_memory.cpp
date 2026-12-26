#include "src/client/system/ui/window_position_memory.h"

#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/party_game_instance.h"
#include "src/client/system/system.h"
#include "src/client/system/ui/character_info_ui_system.h"
#include "src/client/system/ui/character_stat_ui_system.h"
#include "src/client/system/ui/craft_ui_system.h"
#include "src/client/system/ui/equip_ui_system.h"
#include "src/client/system/ui/keybinding_ui_system.h"
#include "src/client/system/ui/maple_chat_ui_system.h"
#include "src/client/system/ui/minigame_setup_ui_system.h"
#include "src/client/system/ui/minimap_ui_system.h"
#include "src/client/system/ui/package_ui_system.h"
#include "src/client/system/ui/party_hp_ui_system.h"
#include "src/client/system/ui/quest_alarm_ui_system.h"
#include "src/client/system/ui/quest_ui_system.h"
#include "src/client/system/ui/skill_ui_system.h"
#include "src/client/system/ui/user_list_ui_system.h"
#include "src/client/system/ui/worldmap_ui_system.h"
#include "src/server/server_instance/server_heartbeat_instance.h"

#include <algorithm>
#include <cmath>
#include <flat_map>

namespace sdlms {

namespace {

// maplegd src/ui/window_placement.gd WindowPlacement constants.
constexpr float kSnapDistance = 10.0f;
constexpr float kReleaseDistance = 15.0f;
constexpr float kAlignInset = 5.0f;

std::flat_map<const void*, SDL_FPoint>& Positions() {
  static std::flat_map<const void*, SDL_FPoint> positions;
  return positions;
}

SDL_FRect Grow(const SDL_FRect& rect, float amount) {
  return {rect.x - amount, rect.y - amount, rect.w + amount * 2,
          rect.h + amount * 2};
}

bool Overlaps(const SDL_FRect& a, const SDL_FRect& b) {
  return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h &&
         b.y < a.y + a.h;
}

// One axis outside another window: the start onto its end, else the end onto
// its start.
float SnapOutside(float start, float length, float other_start,
                  float other_length) {
  if (std::fabs(start - (other_start + other_length)) <= kSnapDistance) {
    return other_start + other_length;
  }
  if (std::fabs(start + length - other_start) <= kSnapDistance) {
    return other_start - length;
  }
  return start;
}

// One axis onto a span's lines: the start onto low, else the end onto high.
float SnapToLine(float start, float length, float low, float high) {
  if (std::fabs(start - low) <= kSnapDistance) {
    return low;
  }
  if (std::fabs(start + length - high) <= kSnapDistance) {
    return high - length;
  }
  return start;
}

void SnapToWindow(SDL_FPoint& at, SDL_FPoint size, const SDL_FRect& other) {
  if (!Overlaps({at.x, at.y, size.x, size.y}, Grow(other, kSnapDistance))) {
    return;
  }
  // Outside: against the other's far edge, else its near edge.
  at.x = SnapOutside(at.x, size.x, other.x, other.w);
  at.y = SnapOutside(at.y, size.y, other.y, other.h);
  // Edge alignment, unless it overlaps the other's inner part.
  if (!Overlaps({at.x, at.y, size.x, size.y}, Grow(other, -kAlignInset))) {
    at.x = SnapToLine(at.x, size.x, other.x, other.x + other.w);
    at.y = SnapToLine(at.y, size.y, other.y, other.y + other.h);
  }
}

}  // namespace

std::optional<SDL_FPoint> WindowPositionMemory::Load(WindowKey window, float w,
                                                     float h) {
  const auto* key = reinterpret_cast<const void*>(window);
  auto it = Positions().find(key);
  if (it == Positions().end()) {
    return std::nullopt;
  }
  const auto& camera = CameraGameInstance::camera_;
  SDL_FPoint p = it->second;
  p.x = std::clamp(p.x, 0.0f, std::max(0.0f, camera.w - w));
  p.y = std::clamp(p.y, 0.0f, std::max(0.0f, camera.h - h));
  return p;
}

void WindowPositionMemory::Save(WindowKey window, SDL_FPoint pos) {
  Positions()[reinterpret_cast<const void*>(window)] = pos;
}

SDL_FPoint WindowPositionMemory::Drag(WindowKey window, SDL_FPoint target,
                                      float w, float h) {
  SDL_FPoint at{std::round(target.x), std::round(target.y)};
  const SDL_FPoint size{w, h};
  const auto shown = [](WindowKey key) {
    return std::ranges::contains(System::render_systems_, key);
  };
  const auto snap = [&](WindowKey key, SDL_FPoint pos, SDL_FPoint other_size) {
    if (key != window) {
      SnapToWindow(at, size, {pos.x, pos.y, other_size.x, other_size.y});
    }
  };

  // The main HUD windows in maplegd's track order.
  if (shown(&PackageUiSystem::Render)) {
    snap(&PackageUiSystem::Render, PackageUiSystem::pos_,
         PackageUiSystem::LoadWh());
  }
  if (shown(&EquipUiSystem::Render)) {
    snap(&EquipUiSystem::Render, EquipUiSystem::pos_, EquipUiSystem::LoadWh());
  }
  if (shown(&CharacterStatUiSystem::Render)) {
    snap(&CharacterStatUiSystem::Render, CharacterStatUiSystem::pos_,
         CharacterStatUiSystem::LoadWh());
  }
  if (shown(&SkillUiSystem::Render)) {
    snap(&SkillUiSystem::Render, SkillUiSystem::pos_, SkillUiSystem::LoadWh());
  }
  if (shown(&KeybindingUiSystem::Render)) {
    snap(&KeybindingUiSystem::Render, KeybindingUiSystem::pos_,
         KeybindingUiSystem::LoadWh());
  }
  if (QuestAlarmUiSystem::visible_) {
    snap(&QuestAlarmUiSystem::Render, QuestAlarmUiSystem::pos_,
         QuestAlarmUiSystem::LoadWh());
  }
  if (shown(&WorldmapUiSystem::Render)) {
    snap(&WorldmapUiSystem::Render, WorldmapUiSystem::pos_,
         WorldmapUiSystem::LoadWh());
  }
  if (shown(&UserListUiSystem::Render)) {
    snap(&UserListUiSystem::Render, UserListUiSystem::pos_,
         UserListUiSystem::LoadWh());
  }
  // The minimap stays in the scene's render list; it is always a visible
  // window in the HUD.
  snap(&MinimapUiSystem::Render, MinimapUiSystem::pos_,
       MinimapUiSystem::LoadWh());
  if (shown(&QuestUiSystem::Render)) {
    snap(&QuestUiSystem::Render, QuestUiSystem::pos_, QuestUiSystem::LoadWh());
  }
  // Windows registered directly / through maplegd's show_room.
  if (shown(&CharacterInfoUiSystem::Render)) {
    snap(&CharacterInfoUiSystem::Render, CharacterInfoUiSystem::pos_,
         CharacterInfoUiSystem::LoadWh());
  }
  if (shown(&PartyHpUiSystem::Render) && UserListUiSystem::show_hp_ &&
      ServerHeartbeatInstance::client_started &&
      PartyGameInstance::data_.has_value() &&
      !PartyGameInstance::data_->members.empty()) {
    snap(&PartyHpUiSystem::Render, PartyHpUiSystem::pos_,
         PartyHpUiSystem::LoadWh());
  }
  if (shown(&CraftUiSystem::Render)) {
    snap(&CraftUiSystem::Render, CraftUiSystem::pos_, CraftUiSystem::LoadWh());
  }
  if (shown(&MapleChatUiSystem::Render)) {
    snap(&MapleChatUiSystem::Render, MapleChatUiSystem::pos_,
         MapleChatUiSystem::LoadWh());
  }
  if (shown(&MinigameSetupUiSystem::Render)) {
    snap(&MinigameSetupUiSystem::Render, MinigameSetupUiSystem::pos_,
         MinigameSetupUiSystem::LoadWh());
  }

  const auto& screen = CameraGameInstance::camera_;
  at.x = SnapToLine(at.x, w, 0.0f, screen.w);
  at.y = SnapToLine(at.y, h, 0.0f, screen.h);
  if (std::fabs(at.x - target.x) > kReleaseDistance) {
    at.x = target.x;
  }
  if (std::fabs(at.y - target.y) > kReleaseDistance) {
    at.y = target.y;
  }
  at.x = std::clamp(at.x, 0.0f, std::max(0.0f, screen.w - w));
  at.y = std::clamp(at.y, 0.0f, std::max(0.0f, screen.h - h));
  return {std::round(at.x), std::round(at.y)};
}

void WindowPositionMemory::Clear() { Positions().clear(); }

}  // namespace sdlms
