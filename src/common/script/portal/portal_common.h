#pragma once

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/system_instance/scene_system_instance.h"

namespace sdlms::portal {

// 095 portal 脚本的 warp：播放门音效并切图落在指定门（pn）。
inline void Warp(uint32_t map, const std::u16string& pn) {
  AudioGameInstance::PlayNow(u"Game.img/Portal");
  SceneSystemInstance::EnterPrepare(map, pn, 0);
}

}  // namespace sdlms::portal
