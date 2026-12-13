#include "src/client/game_instance/audio_game_instance.h"

#include "src/client/game/game_audio.h"
#include "src/client/window/window.h"
#include "src/common/ffmpeg/ffmpeg.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_audio.h>
#include <wz/Property.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <random>
#include <utility>

namespace sdlms {

namespace {

// 音效编号变体（maplegd Sfx.MAX_VARIANTS）。
constexpr int kMaxVariants = 16;
// DropItem 的防叠放间隔（maplegd DROP_SOUND_GAP_MS）。
constexpr uint64_t kDropSoundGapMs = 300;
// BGM 切换时旧曲的淡出时长（maplegd Bgm.MAP_FADE_OUT_MS）。
constexpr float kBgmFadeOutMs = 300.0f;

wz::Node* ResolveSoundNode(const std::u16string& path) {
  if (WzResource::sound_ == nullptr) {
    return nullptr;
  }
  auto* node = WzResource::sound_->find(path);
  if (node != nullptr && node->type == wz::Type::UOL) {
    node = static_cast<wz::Property<wz::WzUOL>*>(node)->get_uol();
  }
  if (node == nullptr || node->type != wz::Type::Sound) {
    return nullptr;
  }
  return node;
}

std::u16string NumberToU16(int value) {
  auto text = std::to_string(value);
  return {text.begin(), text.end()};
}

std::mt19937& RandomEngine() {
  static std::mt19937 engine(std::random_device{}());
  return engine;
}

}  // namespace

void AudioGameInstance::Init() {
  device_id_ = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr);
}

std::optional<std::u16string> AudioGameInstance::ResolvePath(
    const std::u16string& path) {
  if (ResolveSoundNode(path) != nullptr) {
    return path;
  }
  // maplegd：路径本身不存在时，依次尝试 <path>/0、<path>/1 …（最多 16 个），
  // 在存在的编号里随机选一个。
  std::vector<std::u16string> variants;
  for (int i = 0; i < kMaxVariants; ++i) {
    auto variant = path + u"/" + NumberToU16(i);
    if (ResolveSoundNode(variant) == nullptr) {
      break;
    }
    variants.push_back(std::move(variant));
  }
  if (variants.empty()) {
    return std::nullopt;
  }
  std::uniform_int_distribution<size_t> pick(0, variants.size() - 1);
  return variants[pick(RandomEngine())];
}

GameAudioCache& AudioGameInstance::LoadCache(const std::u16string& path) {
  if (!cache_.contains(path)) {
    GameAudioCache audio{};
    if (auto* audio_node = ResolveSoundNode(path); audio_node != nullptr) {
      audio = Ffmpeg::DecodeAudioPcm(
          static_cast<wz::Property<wz::WzSound>*>(audio_node)->get_raw_data());
    }
    // 资源缺失 / 不是 Sound 时缓存空项；播放侧按空数据跳过。
    cache_[path] = std::move(audio);
  }
  return cache_.at(path);
}

bool AudioGameInstance::HasSound(const std::u16string& path) {
  return ResolvePath(path).has_value();
}

void AudioGameInstance::SetVolumes(int master, int bgm, int general, int mob,
                                   int skill) {
  master_volume_ = std::clamp(master, 0, kMaxSetting);
  bgm_volume_ = std::clamp(bgm, 0, kMaxSetting);
  general_volume_ = std::clamp(general, 0, kMaxSetting);
  mob_volume_ = std::clamp(mob, 0, kMaxSetting);
  skill_volume_ = std::clamp(skill, 0, kMaxSetting);
  RefreshGains();
}

void AudioGameInstance::SetMutes(bool master, bool bgm, bool general, bool mob,
                                 bool skill, bool unfocused) {
  mute_master_ = master;
  mute_bgm_ = bgm;
  mute_general_ = general;
  mute_mob_ = mob;
  mute_skill_ = skill;
  mute_unfocused_ = unfocused;
  RefreshGains();
}

void AudioGameInstance::ToggleMasterMute() {
  SetMutes(!mute_master_, mute_bgm_, mute_general_, mute_mob_, mute_skill_,
           mute_unfocused_);
}

int AudioGameInstance::MasterVolume() { return master_volume_; }
int AudioGameInstance::BgmVolume() { return bgm_volume_; }
int AudioGameInstance::GeneralVolume() { return general_volume_; }
int AudioGameInstance::MobVolume() { return mob_volume_; }
int AudioGameInstance::SkillVolume() { return skill_volume_; }

int AudioGameInstance::Effective(AudioCategory category) {
  if (mute_master_ || (mute_unfocused_ && !Window::focused_) ||
      master_volume_ <= 0) {
    return 0;
  }
  int setting = general_volume_;
  bool muted = mute_general_;
  switch (category) {
    case AudioCategory::kSkill:
      setting = skill_volume_;
      muted = mute_skill_;
      break;
    case AudioCategory::kMob:
      setting = mob_volume_;
      muted = mute_mob_;
      break;
    case AudioCategory::kGeneral:
      break;
  }
  if (muted || setting <= 0) {
    return 0;
  }
  // maplegd Sfx.effective：5 * (setting * master / 20 + 1)，整数除法。
  return 5 * (setting * master_volume_ / 20 + 1);
}

int AudioGameInstance::EffectiveBgm() {
  if (mute_master_ || mute_bgm_ || (mute_unfocused_ && !Window::focused_) ||
      master_volume_ <= 0 || bgm_volume_ <= 0) {
    return 0;
  }
  return 5 * (bgm_volume_ * master_volume_ / 20 + 1);
}

float AudioGameInstance::GainDb(float level) {
  if (level <= 0.0f) {
    return -80.0f;
  }
  if (level >= 128.0f) {
    return 0.0f;
  }
  // maplegd Sfx.get_gain_db：DirectSound SetVolume 的衰减曲线。
  return (625.0f - std::floor(1280000.0f / (15.0f * level + 128.0f))) /
         100.0f;
}

float AudioGameInstance::LevelGain(float level) {
  if (level <= 0.0f) {
    return 0.0f;
  }
  return std::pow(10.0f, GainDb(level) / 20.0f);
}

float AudioGameInstance::StreamGain(const GameAudio& audio) {
  const float level = audio.bgm
                          ? static_cast<float>(EffectiveBgm())
                          : static_cast<float>(Effective(audio.category)) *
                                audio.distance_scale;
  return LevelGain(level) * std::clamp(audio.fade, 0.0f, 1.0f);
}

void AudioGameInstance::RefreshGains() {
  for (auto& audio : audios_) {
    if (audio.stream != nullptr) {
      SDL_SetAudioStreamGain(audio.stream, StreamGain(audio));
    }
  }
  for (auto& audio : backgrnds_) {
    if (audio.stream != nullptr) {
      SDL_SetAudioStreamGain(audio.stream, StreamGain(audio));
    }
  }
}

void AudioGameInstance::SetListener(std::optional<SDL_FPoint> at) {
  listener_ = at;
}

void AudioGameInstance::ClearListener() { listener_ = std::nullopt; }

AudioCategory AudioGameInstance::CategoryOf(const std::u16string& path) {
  if (path.starts_with(u"Skill.img/")) {
    return AudioCategory::kSkill;
  }
  if (path.starts_with(u"Weapon.img/") && path.ends_with(u"/Attack2")) {
    return AudioCategory::kSkill;
  }
  if (path.starts_with(u"Mob.img/") || path.starts_with(u"MobSkill.img/")) {
    return AudioCategory::kMob;
  }
  return AudioCategory::kGeneral;
}

float AudioGameInstance::DistanceScale(SDL_FPoint at) {
  if (!listener_.has_value()) {
    return 0.4f;  // 没有本地角色时按最远音量（maplegd FAR_VOLUME）。
  }
  const float dx = listener_->x - at.x;
  const float dy = listener_->y - at.y;
  const float distance = std::sqrt(dx * dx + dy * dy);
  int level = 0;
  if (distance <= 250.0f) {
    level = 100;
  } else if (distance <= 1000.0f) {
    level = static_cast<int>(120.0f - 0.08f * distance);
  } else {
    level = 40;
  }
  return static_cast<float>(level) / 100.0f;
}

bool AudioGameInstance::ShouldSkipForGap(const std::u16string& path) {
  // 通用按钮点击声：窗口按钮本身已经播了一次，Open/Close 里的同一次点击
  // 在 30ms 内不再叠一遍（Esc / 快捷键打开时没有前置点击，仍会响）。
  if (path.ends_with(u"UI.img/BtMouseClick")) {
    auto it = last_played_.find(path);
    return it != last_played_.end() && Window::dt_now_ - it->second < 30;
  }
  if (!path.ends_with(u"Game.img/DropItem")) {
    return false;
  }
  auto it = last_played_.find(path);
  return it != last_played_.end() &&
         Window::dt_now_ - it->second < kDropSoundGapMs;
}

void AudioGameInstance::NotePlayed(const std::u16string& path) {
  last_played_[path] = Window::dt_now_;
}

void AudioGameInstance::CreateSfx(
    const std::u16string& path, uint64_t start_time,
    const std::optional<SDL_FPoint>& at) {
  if (ShouldSkipForGap(path)) {
    return;
  }
  auto resolved = ResolvePath(path);
  if (!resolved.has_value()) {
    return;
  }
  auto& data = LoadCache(*resolved);
  if (data.data.empty()) {
    return;
  }
  const auto category = CategoryOf(*resolved);
  if (Effective(category) <= 0) {
    return;
  }
  GameAudio audio{
      .path = *resolved,
      .start_time = start_time,
      .category = category,
      .distance_scale = at.has_value() ? DistanceScale(*at) : 1.0f,
  };
  audio.stream = SDL_CreateAudioStream(&data.spec, nullptr);
  if (audio.stream == nullptr) {
    return;
  }
  SDL_SetAudioStreamGain(audio.stream, StreamGain(audio));
  SDL_BindAudioStream(device_id_, audio.stream);
  if (start_time == 0) {
    SDL_PutAudioStreamData(audio.stream, data.data.data(), data.data.size());
    SDL_FlushAudioStream(audio.stream);
    audio.started = true;
    audio.started_at = Window::dt_now_;
  }
  audios_.push_back(std::move(audio));
  NotePlayed(path);
}

void AudioGameInstance::PlayNow(const std::u16string& path) {
  CreateSfx(path, 0, std::nullopt);
}

void AudioGameInstance::PlayNow(const std::u16string& path, SDL_FPoint at) {
  CreateSfx(path, 0, at);
}

void AudioGameInstance::Play(const std::u16string& path, uint64_t delay) {
  if (delay == 0) {
    PlayNow(path);
    return;
  }
  CreateSfx(path, delay, std::nullopt);
}

void AudioGameInstance::Play(const std::u16string& path, uint64_t delay,
                             SDL_FPoint at) {
  if (delay == 0) {
    PlayNow(path, at);
    return;
  }
  CreateSfx(path, delay, at);
}

bool AudioGameInstance::StartPending(GameAudio& audio) {
  if (audio.started) {
    return true;
  }
  if (Window::dt_time_ < audio.start_time) {
    return true;  // 还没到播放时间
  }
  if (Effective(audio.category) <= 0) {
    return false;
  }
  auto& data = LoadCache(audio.path);
  if (data.data.empty() || audio.stream == nullptr) {
    return false;
  }
  SDL_SetAudioStreamGain(audio.stream, StreamGain(audio));
  SDL_PutAudioStreamData(audio.stream, data.data.data(), data.data.size());
  SDL_FlushAudioStream(audio.stream);
  audio.started = true;
  audio.started_at = Window::dt_now_;
  return true;
}

void AudioGameInstance::FadeOutBackgrnds() {
  for (auto& audio : backgrnds_) {
    if (!audio.fading_out) {
      audio.fading_out = true;
    }
  }
}

void AudioGameInstance::AddBackgrnd(const std::u16string& path) {
  auto resolved = ResolvePath(path);
  if (!resolved.has_value()) {
    FadeOutBackgrnds();
    return;
  }
  auto& data = LoadCache(*resolved);
  if (data.data.empty()) {
    FadeOutBackgrnds();
    return;
  }
  GameAudio audio{
      .path = *resolved,
      .category = AudioCategory::kGeneral,
      .bgm = true,
  };
  audio.stream = SDL_CreateAudioStream(&data.spec, nullptr);
  if (audio.stream == nullptr) {
    FadeOutBackgrnds();
    return;
  }
  SDL_SetAudioStreamGain(audio.stream, StreamGain(audio));
  SDL_BindAudioStream(device_id_, audio.stream);
  SDL_PutAudioStreamData(audio.stream, data.data.data(), data.data.size());
  SDL_FlushAudioStream(audio.stream);
  audio.started = true;
  audio.started_at = Window::dt_now_;

  // 新曲立即以正常音量开始，旧曲在 300ms 内淡出（maplegd Bgm.play）。
  FadeOutBackgrnds();
  backgrnds_.push_back(std::move(audio));
}

void AudioGameInstance::LoadBackgrndAudio(const std::u16string& path) {
  if (path.empty()) {
    FadeOutBackgrnds();
    return;
  }
  if (!backgrnds_.empty()) {
    const auto& front = backgrnds_.front();
    // 同一首曲子还在播：保持连续，不重新开始（maplegd Bgm.play）。
    if (front.path == path && !front.fading_out && front.started) {
      return;
    }
  }
  AddBackgrnd(path);
}

void AudioGameInstance::CloseAudio(const GameAudio& audio) {
  if (audio.stream == nullptr) {
    return;
  }
  SDL_UnbindAudioStream(audio.stream);
  SDL_DestroyAudioStream(audio.stream);
}

}  // namespace sdlms
