#include "src/client/game_instance/audio_game_instance.h"

#include "src/client/game/game_audio.h"
#include "src/common/ffmpeg/ffmpeg.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_audio.h>
#include <wz/Property.h>

#include <algorithm>
#include <cstddef>

namespace sdlms {

void AudioGameInstance::Init() {
  device_id_ = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
}

GameAudioCache& AudioGameInstance::LoadCache(const std::u16string& path) {
  if (!cache_.contains(path)) {
    auto audio_node = WzResource::sound_->find(path);
    if (audio_node->type == wz::Type::UOL) {
      audio_node = static_cast<wz::Property<wz::WzUOL>*>(audio_node)->get_uol();
    }
    auto audio = static_cast<wz::Property<wz::WzSound>*>(audio_node);
    auto audio_data = audio->get_raw_data();
    cache_[path] = Ffmpeg::DecodeAudioPcm(audio_data);
  }
  return cache_.at(path);
}

float AudioGameInstance::SfxGain() {
  return master_volume_ * sfx_volume_;
}

float AudioGameInstance::BgmGain() {
  return master_volume_ * bgm_volume_;
}

void AudioGameInstance::SetVolume(float master, float bgm, float sfx) {
  master_volume_ = std::clamp(master, 0.0f, 1.0f);
  bgm_volume_ = std::clamp(bgm, 0.0f, 1.0f);
  sfx_volume_ = std::clamp(sfx, 0.0f, 1.0f);
  for (auto& audio : audios_) {
    // 渐隐中的流也要立即应用新音量；下一帧 fade 逻辑再继续衰减。
    SDL_SetAudioStreamGain(audio.stream,
                           (audio.fade > 0 ? audio.fade : 1.0f) * SfxGain());
  }
  for (auto& audio : backgrnds_) {
    SDL_SetAudioStreamGain(audio.stream,
                           (audio.fade > 0 ? audio.fade : 1.0f) * BgmGain());
  }
}

void AudioGameInstance::LoadAudio(const std::u16string& path, uint64_t delay) {
  GameAudio audio{
      .path = path,
      .delay = delay,
      .fade = 0,
  };
  auto spec = LoadCache(path).spec;
  audio.stream = SDL_CreateAudioStream(&spec, NULL);
  SDL_SetAudioStreamGain(audio.stream, SfxGain());
  SDL_BindAudioStream(device_id_, audio.stream);
  audios_.emplace_back(audio);
}

void AudioGameInstance::PlayNow(const std::u16string& path) {
  LoadAudio(path, 0);
  // 音效资源不存在时 LoadAudio 不会新增，这里必须防御，否则 back() 直接崩
  if (audios_.empty()) {
    return;
  }
  auto& audio = audios_.back();
  auto& data = LoadCache(path);
  SDL_PutAudioStreamData(audio.stream, data.data.data(), data.data.size());
  SDL_FlushAudioStream(audio.stream);
  audio.fade = 1;
}

void AudioGameInstance::Play(const std::u16string& path, uint64_t delay) {
  if (delay == 0) {
    PlayNow(path);
  } else {
    LoadAudio(path, delay);
  }
}

void AudioGameInstance::LoadBackgrndAudio(const std::u16string& path) {
  if (path.empty()) {
    return;
  }
  if (!backgrnds_.empty()) {
    if (backgrnds_[0].path == path && backgrnds_[0].fade == 0) {
      return;
    }
  }
  GameAudio backgrnd{
      .path = path,
      .delay = 0,
      .fade = 0,
  };
  auto spec = LoadCache(path).spec;
  backgrnd.stream = SDL_CreateAudioStream(&spec, NULL);
  // 新地图 BGM 必须继承当前选项音量，否则 master/bgm 为 0 时会恢复默认音量。
  SDL_SetAudioStreamGain(backgrnd.stream, BgmGain());
  SDL_BindAudioStream(device_id_, backgrnd.stream);
  if (!backgrnds_.empty()) {
    if (backgrnds_[0].fade == 0) {
      backgrnds_[0].fade = 1;
    }
  }
  backgrnds_.emplace_back(backgrnd);
}

void AudioGameInstance::CloseAudio(const GameAudio& audio) {
  SDL_UnbindAudioStream(audio.stream);
  SDL_DestroyAudioStream(audio.stream);
}

}  // namespace sdlms
