#pragma once

#include "src/client/game/game_character.h"
#include "src/client/system/ui/component/ui_component.h"
#include "src/common/flatbuffers/common.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_rect.h>

#include <cstdint>
#include <utility>
#include <string>
#include <vector>

namespace sdlms {

// 卡片配对（095 CMemoryGameDlg）：30 张牌（15 对），
// 网格 6 列，起点 (33,39)，卡 49x62，间距 56x67，卡背 back2。
class MinigameCardUiSystem : public UiComponentHost<MinigameCardUiSystem> {
 public:
  static constexpr int kCardCols = 6;
  static constexpr int kCardCount = 30;
  // 左侧白区 10..378 / 26..390，6×5 的牌阵居中。
  static constexpr float kCardOriginX = 30;
  static constexpr float kCardOriginY = 43;
  static constexpr float kCardGapX = 56;
  static constexpr float kCardGapY = 67;
  static constexpr float kCardW = 49;
  static constexpr float kCardH = 62;

  // 开局预览节奏：单张翻面时长 / 相邻两张开始翻的间隔 / 最后一张展示后的停顿。
  // 顺序固定为从左到右、从上到下（按索引 0..kCardCount-1）。
  static constexpr uint64_t kFlipMs = 160;
  static constexpr uint64_t kPreviewStaggerMs = 100;
  static constexpr uint64_t kPreviewHoldMs = 5000;
  // 整个预览序列的时长：逐张翻完 + 停 5s + 全体翻回。
  // 服务端这一局第一次超时判负要把这段补上（预览期间不计时）。
  static constexpr uint64_t kPreviewMs =
      (kCardCount - 1) * kPreviewStaggerMs + kFlipMs + kPreviewHoldMs + kFlipMs;

  // 卡面显示状态。
  enum class Face {
    kBack = 0,    // 背面
    kOpen = 1,    // 翻开
    kMatched = 2, // 已配对（保持翻开并标记）
  };

  enum class Phase {
    kIdle,
    kWaiting,
    kReady,
    kPlaying,
    kResult,
  };

 private:
  static void RenderBackgrnd();
  static void RenderPlayers();
  static void RenderCards();
  static void RenderScore();
  static void RenderChat();
  // 聊天滚动条（右侧）：滚轮/点击/拖动都能翻看历史。
  static void RenderChatScroll();
  static void ClampChatScroll();
  // 发送输入框里的内容（回车键和 ENTER 按钮共用）。
  static void SendChat();
  static void EventButtonEnter();
  // 聊天滚动状态。
  static inline int chat_scroll_ = 0;         // 0 = 停在最新一条
  static inline bool chat_drag_ = false;      // 正在拖动滚动条
  static inline float chat_drag_y_ = 0.0f;    // 拖动起点
  static inline int chat_drag_scroll0_ = 0;   // 拖动开始时的滚动值
  // 当前行动方的高亮框（Common/turn，095 m_pLayerTurn）。
  static void RenderTurn();
  // 结算：大横幅 + 两人头像上的 WIN/LOSE/DRAW 牌（095 DrawGameResult）。
  static void RenderResult();
  static bool EventUI(SDL_Event* event);

  static void EventButtonStart();
  static void EventButtonReady();
  static void EventButtonForfeit();
  static void EventButtonDraw();
  static void EventButtonLeave();

  static void SendStep(uint8_t step, uint8_t x = 0);
  static int CardAt(float mx, float my);

 public:
  static UIComponents& GetComponent();

  // 房间状态（ServerMinigameInstance::HandleServer 写入）。
  static inline Phase phase_ = Phase::kIdle;
  static inline int my_slot_ = 0;
  static inline bool has_peer_ = false;
  static inline bool peer_ready_ = false;
  static inline bool my_ready_ = false;
  static inline bool my_turn_ = false;
  static inline bool draw_pending_ = false;
  static inline GameCharacter peer_{};
  static inline fbs::PlayerT peer_player_{};
  static inline std::u16string peer_name_;
  static inline GameCharacter show_self_{};
  static inline uint32_t my_win_ = 0;
  static inline uint32_t my_lose_ = 0;
  static inline uint32_t my_draw_ = 0;
  static inline int result_ = -1;    // -1 无 0 我胜 1 我负 2 平局
  // 本局配对数（左=slot0 右=slot1）。
  static inline uint8_t pair_score_[2] = {0, 0};

  static inline uint8_t cards_[kCardCount] = {};  // 牌面值 0-14
  static inline Face face_[kCardCount] = {};      // 显示状态
  // 我方已点张数（点击两张后等服务器判定）。
  static inline int picked_ = 0;
  // 配对失败的两张：到时翻回（095 TurnUpCard_Back 延时翻回）。
  static inline std::vector<std::pair<int, uint64_t>> flip_back_pending_;
  // 开局预览（095 m_bShowAndHide）：开始前全是背面，然后按从左到右、从上到下
  // 逐张翻开，最后一张展示完停 5s，再全体过渡回背面，之后才允许玩家翻牌。
  static inline uint64_t preview_start_ = 0;  // 序列起点，0 = 没有预览
  static inline uint64_t turn_deadline_ = 0;
  // 配对成功特效：卡索引 → 开始时刻（095 DrawEffect：发光边框放大出现）。
  static inline uint64_t match_fx_at_[kCardCount] = {};
  // 配对者 slot（0/1）：决定光框颜色 effect0(绿)/effect1(蓝)，未配对用 effect2(粉)。
  static inline uint8_t match_fx_slot_[kCardCount] = {};
  // 翻牌动画起始时间（095 TurnUpCard_Pic：横向收放模拟翻面）。
  static inline uint64_t flip_at_[kCardCount] = {};
  // 翻牌方向：0=背面→正面，1=正面→背面（两个方向都要有过渡）。
  static inline uint8_t flip_to_[kCardCount] = {};

  static inline std::vector<std::u16string> chat_log_;
  static inline SDL_FPoint pos_;
  static inline TextInput chat_input_{};

  // 进房请求（背包使用 Match Cards 道具）。
  static void EnterRoomByItem();
  // 开发便利：确保背包里有一套 Match Cards。
  static void EnsureItem();

  static void Open();
  static void Close();
  static bool Render();
  static bool Event(SDL_Event* event);

  static void AddChat(const std::u16string& line);
  // Arms the "turn both cards back over" timer for a mismatched pair.
  static void QueueFlipBack(int a, int b, uint64_t at);
  static void ResetRound();

  static SDL_FPoint LoadWh();
  static bool CursorIn();
};

}  // namespace sdlms