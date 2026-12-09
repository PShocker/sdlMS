#include "src/client/system/logic/audio_logic_system.h"

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/window/window.h"

#include <algorithm>

namespace sdlms {

void AudioLogicSystem::RunBackgrnd() {
  auto& backgrnds = AudioGameInstance::backgrnds_;
  if (backgrnds.empty()) {
    return;
  }
  auto& audio = backgrnds.front();
  if (!audio.started || audio.stream == nullptr) {
    return;
  }
  auto& data = AudioGameInstance::LoadCache(audio.path);
  if (!audio.fading_out && !data.data.empty() &&
      SDL_GetAudioStreamQueued(audio.stream) <
          static_cast<int>(data.data.size())) {
    // 队列剩不到一首时补上一整首，循环处无缝衔接。
    SDL_PutAudioStreamData(audio.stream, data.data.data(), data.data.size());
    SDL_FlushAudioStream(audio.stream);
  }
  if (audio.fading_out) {
    // 旧曲 300ms 淡出（maplegd Bgm.MAP_FADE_OUT_MS）；新曲已经在下面全音量播放。
    const float delta = static_cast<float>(
        std::clamp<int32_t>(Window::delta_time_, 0, 100));
    audio.fade -= delta / 300.0f;
    if (audio.fade <= 0.0f) {
      AudioGameInstance::CloseAudio(audio);
      backgrnds.erase(backgrnds.begin());
      return;
    }
    SDL_SetAudioStreamGain(audio.stream, AudioGameInstance::StreamGain(audio));
  }
}

void AudioLogicSystem::RunAudios() {
  auto& audios = AudioGameInstance::audios_;
  for (auto it = audios.begin(); it != audios.end();) {
    if (!it->started) {
      if (!AudioGameInstance::StartPending(*it)) {
        AudioGameInstance::CloseAudio(*it);
        it = audios.erase(it);
        continue;
      }
      if (!it->started) {
        // 延迟还没到（StartPending 返回 true 且未开始）。
        ++it;
        continue;
      }
    }
    if (it->stream == nullptr) {
      it = audios.erase(it);
      continue;
    }
    // 给极短的音效留出 50ms，避免刚提交就被判为播完。
    if (SDL_GetAudioStreamQueued(it->stream) == 0 &&
        Window::dt_now_ - it->started_at > 50) {
      AudioGameInstance::CloseAudio(*it);
      it = audios.erase(it);
      continue;
    }
    ++it;
  }
}

bool AudioLogicSystem::Run() {
  // 选项音量、失焦静音变化后立即作用到正在播放的流。
  AudioGameInstance::RefreshGains();
  RunBackgrnd();
  RunAudios();
  return true;
}

}  // namespace sdlms
