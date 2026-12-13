#pragma once

#include "src/client/game/game_audio.h"

#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <flat_map>
#include <optional>
#include <string>
#include <vector>

namespace sdlms {

// 音效/BGM 播放器，行为对齐 maplegd 的 core/sfx.gd + core/bgm.gd：
//   - 五个 0..19 的音量（master / BGM / 普通 / 怪物 / 技能），有效音量按
//     5 * (setting * master / 20 + 1) 计算，再走 DirectSound 的衰减曲线；
//   - 分类静音、master 静音、失焦静音；
//   - 同一音效的编号子节点（0..15）随机选一个；
//   - 带世界坐标的音效按距离衰减（250px 内满，1000px 外 40）；
//   - 指定间隔的音效（如 DropItem 300ms）不会叠放；
//   - BGM 单轨、交叉淡出 300ms、循环播放。
class AudioGameInstance {
 public:
  static constexpr int kMaxSetting = 19;

  static void Init();

  // 解析路径（含 UOL 与编号子节点），并把 PCM 解码结果缓存下来。
  static GameAudioCache& LoadCache(const std::u16string& path);
  static bool HasSound(const std::u16string& path);

  // ---- 音量 / 静音 ----
  static void SetVolumes(int master, int bgm, int general, int mob, int skill);
  static void SetMutes(bool master, bool bgm, bool general, bool mob,
                       bool skill, bool unfocused);
  // 总静音开关（键位窗口的 Mute 功能 / maplegd MENU_MUTE）。
  static void ToggleMasterMute();
  static int MasterVolume();
  static int BgmVolume();
  static int GeneralVolume();
  static int MobVolume();
  static int SkillVolume();
  // 有效音量 0..100（含静音与失焦判断）。
  static int Effective(AudioCategory category);
  static int EffectiveBgm();
  // 0..100 的有效音量 -> 线性增益（maplegd 的 get_gain_db 曲线）。
  static float GainDb(float level);
  static float LevelGain(float level);
  static float StreamGain(const GameAudio& audio);
  // 把当前音量立即应用到所有正在播放的流。
  static void RefreshGains();

  // ---- 播放 ----
  // 本地角色位置，用于距离衰减；地图逻辑每帧更新，登录页清空。
  static void SetListener(std::optional<SDL_FPoint> at);
  static void ClearListener();

  static void PlayNow(const std::u16string& path);
  static void PlayNow(const std::u16string& path, SDL_FPoint at);
  // delay 是绝对时间（Window::dt_time_ 毫秒）；0 = 立即播放。
  static void Play(const std::u16string& path, uint64_t delay);
  static void Play(const std::u16string& path, uint64_t delay, SDL_FPoint at);
  static void LoadBackgrndAudio(const std::u16string& path);

  // 延迟音效到点后提交数据；AudioLogicSystem 调用。返回 false 表示音效
  // 因资源缺失/静音而放弃，调用方可以关闭流。
  static bool StartPending(GameAudio& audio);
  static void CloseAudio(const GameAudio& audio);

  static inline std::optional<SDL_FPoint> listener_;
  static inline std::vector<GameAudio> backgrnds_;
  static inline std::vector<GameAudio> audios_;
  static inline SDL_AudioDeviceID device_id_ = 0;
  static inline std::flat_map<std::u16string, GameAudioCache> cache_;

 private:
  static std::optional<std::u16string> ResolvePath(const std::u16string& path);
  static AudioCategory CategoryOf(const std::u16string& path);
  static float DistanceScale(SDL_FPoint at);
  static bool ShouldSkipForGap(const std::u16string& path);
  static void NotePlayed(const std::u16string& path);
  static void CreateSfx(const std::u16string& path, uint64_t start_time,
                        const std::optional<SDL_FPoint>& at);
  static void AddBackgrnd(const std::u16string& path);
  static void FadeOutBackgrnds();

  static inline int master_volume_ = 19;
  static inline int bgm_volume_ = 15;
  static inline int general_volume_ = 15;
  static inline int mob_volume_ = 15;
  static inline int skill_volume_ = 15;
  static inline bool mute_master_ = false;
  static inline bool mute_bgm_ = false;
  static inline bool mute_general_ = false;
  static inline bool mute_mob_ = false;
  static inline bool mute_skill_ = false;
  static inline bool mute_unfocused_ = true;
  static inline std::flat_map<std::u16string, uint64_t> last_played_;
};

}  // namespace sdlms
