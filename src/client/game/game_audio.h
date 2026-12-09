#pragma once

#include <SDL3/SDL_audio.h>

#include <cstdint>
#include <string>
#include <vector>

namespace sdlms {

// 音效通道：maplegd 的 Sfx.Category（普通 / 技能 / 怪物）。
enum class AudioCategory : uint8_t {
  kGeneral,
  kSkill,
  kMob,
};

struct GameAudioCache {
  SDL_AudioSpec spec{};
  std::vector<uint8_t> data;
};

struct GameAudio {
  std::u16string path;
  // 延迟播放的绝对开始时间（Window::dt_time_ 毫秒）；0 表示立即。
  uint64_t start_time = 0;
  // 实际提交数据的时刻，用于给极短的音效留出播放时间。
  uint64_t started_at = 0;
  // 线性淡出系数（1 = 原音量，0 = 静音）；BGM 切换旧曲时从 1 降到 0。
  float fade = 1.0f;
  SDL_AudioStream* stream = nullptr;
  AudioCategory category = AudioCategory::kGeneral;
  // 距离衰减系数（0..1），只在带世界坐标播放时不是 1。
  float distance_scale = 1.0f;
  bool started = false;
  bool fading_out = false;
  bool bgm = false;
};

}  // namespace sdlms
