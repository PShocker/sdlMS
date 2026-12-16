#include "src/client/system/ui/minigame_omok_ui_system.h"

#include "src/client/game_instance/audio_game_instance.h"
#include "src/client/game_instance/camera_game_instance.h"
#include "src/client/game_instance/character_game_instance.h"
#include "src/client/game_instance/cursor_game_instance.h"
#include "src/client/game_instance/item_game_instance.h"
#include "src/client/game_instance/package_game_instance.h"
#include "src/client/system/input/keyboard_input_system.h"
#include "src/client/system/logic/character_logic_system.h"
#include "src/client/system/render/cursor_render_system.h"
#include "src/client/system/render/character_render_system.h"
#include "src/client/system/system.h"
#include "src/client/window/window.h"
#include "src/common/freetype/freetype.h"
#include "src/common/request/client_request.h"
#include "src/common/wz/wz_resource.h"

#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <wz/Node.h>
#include <wz/Property.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace sdlms {

namespace {

// 窗口内几何（全屏版 Minigame.img 背景实测 + 095 坐标）。
// 右列两个玩家站位：bay 左 ~[382,477]，bay 右 ~[490,585]；名牌在站位下方。
// 背景右侧每个玩家下面是一张两行的表格（源自 Omok/backgrnd）：
//   名牌行   y 145..165
//   第 1 行  y 169..183  标签格 x383..411 / 497..525，数值格 x412..474 / 526..588
//   第 2 行  y 185..200
constexpr float kNameTagY = 124;   // 名片紧贴人物脚底
// 右侧表格 4 行（Omok/backgrnd 与 MatchCards 同构）：
//   第 0 行 y150..165 总分 / 第 1 行 169..183 胜 / 第 2 行 185..200 负 / 第 3 行 202..217 平
constexpr float kRowTop[4] = {150, 169, 185, 202};
constexpr float kRowH[4] = {16, 15, 16, 16};
constexpr float kLabelCx[2] = {397, 511};    // 标签格中心
constexpr float kValueLeft[2] = {414, 528};  // 数值格左边缘
constexpr float kScoreCx[2] = {443, 557};    // 数值格中心
constexpr float kScoreRowY[2] = {169, 185};
constexpr float kStoneBoxCx[2] = {397, 511};   // 标签格中心
constexpr float kStoneBoxY = 172;
constexpr float kReadyLampY = 188;
constexpr float kScoreValueX[2] = {416, 530};  // 数值格左边缘
// 每回合限时（与服务端一致，准备阶段用来显示总时长）。
constexpr uint64_t kTurnTimeoutMs = 30 * 1000;
constexpr float kChatLogY = 264;

// 按钮位置（窗口内坐标）。
// 底栏动作按钮：都放在 LEAVE 左边（LEAVE 在 549..590）。
// READY 在左，START 在右；双方都准备后房主才能点 START。
constexpr SDL_FRect kReadyBtnRect = {392, 397, 65, 19};
constexpr SDL_FRect kStartBtnRect = {465, 397, 65, 19};
constexpr SDL_FRect kFooterActionRect = kReadyBtnRect;
constexpr SDL_FRect kStartRect = kStartBtnRect;   // 房主：开始
constexpr SDL_FRect kReadyRect = kReadyBtnRect;   // 准备
// 对局动作按钮移到右侧面板底栏（离开按钮再往左让一点），棋盘底栏留给文字/时间。
constexpr SDL_FRect kForfeitRect = {380, 397, 46, 17};
constexpr SDL_FRect kUndoRect = {428, 397, 52, 17};
constexpr SDL_FRect kDrawRect = {482, 397, 60, 17};

// 聊天区（右侧面板下半部分）与滚动条几何，两个小游戏共用同一套坐标。
constexpr float kChatTextX = 392;    // 文本左边
constexpr int kChatMaxLines = 6;     // 每次可见行数
constexpr float kChatLineH = 14;     // 行高
constexpr float kChatBoxX = 388;     // 聊天框（滚轮/点击判定）
constexpr float kChatBoxY = 260;
constexpr float kChatBoxW = 160;
constexpr float kChatBoxH = 100;
constexpr float kScrollbarX = 575;  // 背景预留的滚动条槽位
constexpr float kScrollbarY = 258;
constexpr float kScrollbarW = 15;
constexpr float kScrollbarH = 104;
constexpr SDL_FRect kEnterRect = {540, 371, 39, 17};  // 聊天输入框右边的 ENTER 按钮

constexpr SDL_FRect kLeaveRect = {546, 397, 41, 17};

// 房间窗口几何之外的展示角色准备：参照 CashShop 试穿的配置方式
//（face=default + 清地图态 + RunStandAction），地图外的立绘渲染必须
// 走 stand1/stand2（bone_data_ 里没有 "stand" 键，直接设置会 flat_map::at 崩）。
bool AvatarReady(const GameCharacter& g) {
  const auto& avatars = CharacterGameInstance::avatar_data_;
  const auto& faces = CharacterGameInstance::face_data_;
  return avatars.contains(g.head) && avatars.contains(g.body) &&
         avatars.contains(g.hair) && faces.contains(g.face.id) &&
         faces.at(g.face.id).data.contains(g.face.action);
}

std::u16string U16FromNum(uint32_t num) {
  auto s = std::to_string(num);
  return {s.begin(), s.end()};
}

}  // namespace

SDL_FPoint MinigameOmokUiSystem::LoadWh() {
  return {598, 419};
}

bool MinigameOmokUiSystem::CursorIn() {
  auto [w, h] = LoadWh();
  SDL_FRect pos_rect{pos_.x, pos_.y, w, h};
  return SDL_PointInRectFloat(&Window::mouse_pos_, &pos_rect);
}

void MinigameOmokUiSystem::Open() {
  auto it =
      std::ranges::find(System::render_systems_, &CursorRenderSystem::Render);
  auto [w, h] = LoadWh();
  auto& camera = CameraGameInstance::camera_;
  // 窗口按整数像素摆，避免半像素导致的整体偏移/发虚。
  pos_.x = std::floor((camera.w - w) / 2.0f);
  pos_.y = std::floor((camera.h - h) / 2.0f);
  show_self_ = CharacterGameInstance::self_;
  PrepareShowCharacter(show_self_);
  chat_input_.Close();
  chat_input_ = TextInput{
      .max_size = 60,
      .text = u"",
      .composition = u"",
      .disable = false,
      .active = false,
      .r = SDL_Rect{static_cast<int>(pos_.x + 390),
                    static_cast<int>(pos_.y + 372), 146, 15},
      .pos = {0, 0},
      .font_color = {0, 0, 0, 255},
      .cur_color = {0, 0, 0, 255},
      .font_size = 12,
  };
  // 只开 IME：Active() 会调 SDL_StartTextInput，字符走 TEXT_INPUT；
  // 若同时开 kLetter，KEY_DOWN 回退也会插一次，导致每个字母重复两遍。
  chat_input_.type.set(TextInput::kIme);

  if (it != System::render_systems_.end()) {
    System::render_systems_.insert(it, Render);
    System::event_systems_.insert(System::event_systems_.begin(), Event);
  }
}

void MinigameOmokUiSystem::Close() {
  chat_input_.Close();
  if (std::ranges::find(System::event_systems_, &KeyboardInputSystem::Event) ==
      System::event_systems_.end()) {
    System::event_systems_.push_back(KeyboardInputSystem::Event);
  }
  std::erase(System::render_systems_, Render);
  std::erase(System::event_systems_, Event);
}

void MinigameOmokUiSystem::PrepareShowCharacter(GameCharacter& g) {
  // CashShop 同款：静态站立 + default 脸，清理地图态会干扰立绘的字段。
  CharacterLogicSystem::ResetUiPreview(g);
  g.scale = 1;
  g.action = u"";  // 先清再切，迫使 RunAction 走切换分支重置帧。
  g.action_index = 0;
  g.action_time = 0;
  g.action_animate = true;
  g.chair = std::nullopt;
  g.tomb = std::nullopt;
  g.skill = std::nullopt;
  g.chatballoon = std::nullopt;
  g.effect.clear();
  g.morph.clear();
  g.debuffs.clear();
  CharacterLogicSystem::RunStandAction(g);
}

void MinigameOmokUiSystem::AddChat(const std::u16string& line) {
  chat_log_.push_back(line);
  if (chat_log_.size() > 100) {
    chat_log_.erase(chat_log_.begin());
  }
}

void MinigameOmokUiSystem::ResetRound() {
  for (auto& row : board_) {
    for (auto& cell : row) {
      cell = 0;
    }
  }
  history_.clear();
  for (auto& row : placed_at_) {
    for (auto& cell : row) {
      cell = 0;
    }
  }
  last_stone_[0] = -1;
  last_stone_[1] = -1;
  result_ = -1;
  result_winner_color_ = -1;
  undo_pending_ = false;
  draw_pending_ = false;
}

void MinigameOmokUiSystem::SendStep(uint8_t step, uint8_t x, uint8_t y) {
  fbs::ClientCharacterMinigameT m;
  m.step = step;
  m.x = x;
  m.y = y;
  ClientRequest::SendToHost(m);
}

void MinigameOmokUiSystem::EnterRoomByItem() {
  SendStep(0);
}

void MinigameOmokUiSystem::EnsureTableItem() {
  auto& items = PackageGameInstance::data_[(int)ItemEnum::kInstall];
  for (auto& itm : items) {
    // 注意：卡片桌是 04080100，用 "0408" 判断会把它当五子棋桌，导致五子棋桌永远补不上。
    if (itm->id.starts_with(u"040800")) {
      return;
    }
  }
  for (auto& slot : items) {
    if (slot->id.empty()) {
      slot = ItemGameInstance::LoadItem(u"04080000", 1);
      return;
    }
  }
}

void MinigameOmokUiSystem::RenderBackgrnd() {
  static auto backgrnd = WzResource::LoadTexture(
      WzResource::ui_->find(u"Minigame.img/Omok/backgrnd"));
  SDL_FRect pos_rect{
      pos_.x,
      pos_.y,
      static_cast<float>(backgrnd->w),
      static_cast<float>(backgrnd->h),
  };
  Window::Render(backgrnd, nullptr, &pos_rect);
}

void MinigameOmokUiSystem::RenderPlayers() {
  static auto name_tag = WzResource::LoadTexture(
      WzResource::ui_->find(u"Minigame.img/Common/nameTag0"));
  static auto name_tag_empty = WzResource::LoadTexture(
      WzResource::ui_->find(u"Minigame.img/Common/emptyTag"));

  Freetype::LoadSize(12);

  auto draw_side = [&](int slot, bool present, const std::u16string& name,
                       GameCharacter* g) {
    // 角色立绘（095 GetActionPosition：站台，slot0 朝右 / slot1 朝左）。
    if (present && g != nullptr) {
      CharacterLogicSystem::ResetUiPreview(*g);
    }
    if (present && g != nullptr && AvatarReady(*g)) {
      auto& camera = CameraGameInstance::camera_;
      g->pos = {std::floor(pos_.x + kSlotX[slot] + camera.x),
                std::floor(pos_.y + kSlotY + camera.y)};
      g->flip = 0;  // 统一朝左
      // 小游戏窗口里的人物保持静止（不走 idle/blink 动画）。
      g->action_index = 0;
      g->face.index = 0;
      CharacterRenderSystem::RenderCharacter(*g);
    }

    // 名牌：站位下方居中（095 名字画在头像正下方 y=152 附近）。
    SDL_FRect tag_rect{pos_.x + kSlotX[slot] - 44, pos_.y + kNameTagY,
                       static_cast<float>(name_tag->w),
                       static_cast<float>(name_tag->h)};
    if (present) {
      Freetype::LoadColor(255, 255, 255, 255);
    } else {
      Freetype::LoadColor(150, 150, 150, 255);
    }
    Window::Render(present ? name_tag : name_tag_empty,
                      nullptr, &tag_rect);
    if (!name.empty()) {
      // 名字在名片框里水平+垂直居中。
      const float name_w = Freetype::LoadW(name);
      const float line_h = Freetype::LoadLh();
      Freetype::DrawLine(
          name, std::floor(tag_rect.x + (tag_rect.w - name_w) / 2.0f),
          std::floor(tag_rect.y + (tag_rect.h - line_h) / 2.0f) - 1.0f);
    }

    // 战绩：自己一侧用服务端同步的战绩，对手一侧取镜像（胜↔负）。
    uint32_t win = slot == my_slot_ ? my_win_ : my_lose_;
    uint32_t lose = slot == my_slot_ ? my_lose_ : my_win_;
    uint32_t draw = my_draw_;
    // 右侧表格四行：总分 / 胜场 / 负场 / 平场。文案读 sdlMS.wz（minigame2/*）。
    const uint32_t score = win * 3 + draw;
    const std::u16string values[4] = {
        std::u16string{U16FromNum(score)} +
            WzResource::LoadMSString(u"minigame2/scoreSuffix", u" \u5206"),
        std::u16string{U16FromNum(win)}, std::u16string{U16FromNum(lose)},
        std::u16string{U16FromNum(draw)}};
    const std::u16string labels[4] = {
        u"", WzResource::LoadMSString(u"minigame2/win", u"\u80dc"),
        WzResource::LoadMSString(u"minigame2/lose", u"\u8d1f"),
        WzResource::LoadMSString(u"minigame2/draw", u"\u5e73")};
    for (int row = 0; row < 4; ++row) {
      const float line_h = Freetype::LoadLh();
      const float ty = std::floor(pos_.y + kRowTop[row] +
                                  (kRowH[row] - line_h) / 2.0f) - 1.0f;
      Freetype::LoadColor(40, 40, 40, 255);
      const float vw = Freetype::LoadW(values[row]);
      Freetype::DrawLine(values[row],
                         std::floor(pos_.x + kScoreCx[slot] - vw / 2.0f), ty);
      if (!labels[row].empty()) {
        Freetype::LoadColor(70, 80, 100, 255);
        const float lw = Freetype::LoadW(labels[row]);
        Freetype::DrawLine(labels[row],
                           std::floor(pos_.x + kLabelCx[slot] - lw / 2.0f), ty);
      }
    }
  };

  bool me_left = my_slot_ == 0;
  if (me_left) {
    draw_side(0, true, CharacterGameInstance::self_.name, &show_self_);
    draw_side(1, has_peer_, peer_name_, has_peer_ ? &peer_ : nullptr);
  } else {
    draw_side(1, true, CharacterGameInstance::self_.name, &show_self_);
    draw_side(0, has_peer_, peer_name_, has_peer_ ? &peer_ : nullptr);
  }
}

void MinigameOmokUiSystem::RenderStoneBoxes() {
  static auto black_stone = WzResource::LoadTexture(
      WzResource::ui_->find(u"Minigame.img/Omok/stone/0/black/0"));
  static auto white_stone = WzResource::LoadTexture(
      WzResource::ui_->find(u"Minigame.img/Omok/stone/0/white/0"));
  static auto ready_on = WzResource::LoadTexture(
      WzResource::ui_->find(u"Minigame.img/Common/readyOn"));
  static auto ready_off = WzResource::LoadTexture(
      WzResource::ui_->find(u"Minigame.img/Common/readyOff"));

  // 房主执黑：slot0 黑，slot1 白。
  for (int slot = 0; slot < 2; ++slot) {
    auto* stone = slot == 0 ? black_stone : white_stone;
    // 棋色图标画在头像框左上角（整数坐标）。
    SDL_FRect r{std::floor(pos_.x + kSlotX[slot] - 46.0f),
                std::floor(pos_.y + 40.0f), static_cast<float>(stone->w),
                static_cast<float>(stone->h)};
    Window::Render(stone, nullptr, &r);

    // 就绪灯（095 DrawReadyOrNot：readyOn/readyOff）。
    bool ready = phase_ == Phase::kPlaying;
    if (slot == my_slot_) {
      ready = ready || my_ready_;
    } else {
      ready = ready || peer_ready_;
    }
    auto* lamp = ready ? ready_on : ready_off;
    // 准备 R 徽章：表格第 0 行（总分）的标签格里，整数坐标。
    r = {std::floor(pos_.x + kLabelCx[slot] - lamp->w / 2.0f),
         std::floor(pos_.y + kRowTop[0] +
                    (kRowH[0] - static_cast<float>(lamp->h)) / 2.0f),
         static_cast<float>(lamp->w), static_cast<float>(lamp->h)};
    Window::Render(lamp, nullptr, &r);
  }
}

void MinigameOmokUiSystem::RenderStones() {
  // 095 Omok/stone：每颗子 3 帧、delay 100ms。
  // 只有最后一手（last_stone_）播放动画：落子时 180ms 弹入，之后 3 帧呼吸；
  // 其余棋子全部定格在第 0 帧。悔棋后 last_stone_ 指回上一颗，动画也跟着回去。
  constexpr int kFrames = 3;
  constexpr uint64_t kFrameMs = 100;
  static std::array<SDL_Texture*, kFrames> black{};
  static std::array<SDL_Texture*, kFrames> white{};
  static bool loaded = false;
  if (!loaded) {
    loaded = true;
    for (int f = 0; f < kFrames; ++f) {
      const auto fs = std::to_string(f);
      black[f] = WzResource::LoadTexture(WzResource::ui_->find(
          u"Minigame.img/Omok/stone/0/black/" + std::u16string{fs.begin(), fs.end()}));
      white[f] = WzResource::LoadTexture(WzResource::ui_->find(
          u"Minigame.img/Omok/stone/0/white/" + std::u16string{fs.begin(), fs.end()}));
    }
  }
  const int anim_frame =
      static_cast<int>((Window::dt_now_ / kFrameMs) % static_cast<uint64_t>(kFrames));

  // 最后一手是否有效（没下过/刚 ResetRound 过为 false）。
  const bool has_last = last_stone_[0] >= 0 && last_stone_[0] < kBoardSize &&
                        last_stone_[1] >= 0 && last_stone_[1] < kBoardSize &&
                        board_[last_stone_[1]][last_stone_[0]] != 0;

  for (int row = 0; row < kBoardSize; ++row) {
    for (int col = 0; col < kBoardSize; ++col) {
      const auto cell = board_[row][col];
      if (cell == 0) {
        continue;
      }
      const bool is_last =
          has_last && row == last_stone_[1] && col == last_stone_[0];
      // 落定的棋子固定画第 0 帧，只有最后一手跟着时钟走。
      const int frame = is_last ? anim_frame : 0;
      auto* stone = (cell == 1 ? black[frame] : white[frame]);
      if (stone == nullptr) {
        stone = cell == 1 ? black[0] : white[0];
      }
      if (stone == nullptr) {
        continue;
      }
      const int ix = static_cast<int>(std::floor(
          pos_.x + kBoardOriginX + col * kBoardSpacing));
      const int iy = static_cast<int>(std::floor(
          pos_.y + kBoardOriginY + row * kBoardSpacing));
      // 落子“插入”动画（095 InsertStoneCheckerLayer）：新子 180ms 内从 55% 弹到 100%。
      float scale = 1.0f;
      if (is_last && placed_at_[row][col] != 0) {
        constexpr uint64_t kPopMs = 180;
        const uint64_t el = Window::dt_now_ - placed_at_[row][col];
        if (el < kPopMs) {
          const float t = static_cast<float>(el) / static_cast<float>(kPopMs);
          const float ease = 1.0f - (1.0f - t) * (1.0f - t);  // ease-out
          scale = 0.55f + 0.45f * ease;
        }
      }
      const int dw = std::max(1, static_cast<int>(std::lround(stone->w * scale)));
      const int dh = std::max(1, static_cast<int>(std::lround(stone->h * scale)));
      SDL_FRect r{static_cast<float>(ix - dw / 2), static_cast<float>(iy - dh / 2),
                  static_cast<float>(dw), static_cast<float>(dh)};
      Window::Render(stone, nullptr, &r);
    }
  }
}

void MinigameOmokUiSystem::RenderTurn() {
  if (phase_ == Phase::kIdle) {
    return;
  }
  // ---- 棋盘底栏（任何阶段都显示）：左侧回合、闹钟右侧的倒数时间 ----
  // 闹钟图标实测 y569..582（中心 575.5）：行盒顶取 566，glyph 中心 ≈ 566 + 9.5。
  const float text_y = std::floor(pos_.y + 392.0f);
  Freetype::LoadSize(12);
  // 动作按钮已经挪到右侧面板，棋盘底栏左侧恢复显示回合文字。
  Freetype::LoadColor(235, 235, 235, 255);
  Freetype::DrawLine(
      phase_ == Phase::kPlaying
          ? (turn_color_ == my_color_
                 ? WzResource::LoadMSString(u"minigameYourTurn")
                 : WzResource::LoadMSString(u"minigameOpponentTurn"))
          : WzResource::LoadMSString(u"minigameReady"),
      std::floor(pos_.x + 14.0f), text_y);

  // 准备/等待阶段显示本回合的总时长（30s），对局中显示剩余秒数。
  uint64_t left = 0;
  if (phase_ == Phase::kPlaying) {
    if (Window::dt_now_ < turn_deadline_) {
      left = (turn_deadline_ - Window::dt_now_) / 1000;
    }
  } else {
    left = kTurnTimeoutMs / 1000;
  }
  auto time_text = WzResource::LoadMSString(u"minigameTimePrefix") +
                   U16FromNum(static_cast<uint32_t>(left)) +
                   WzResource::LoadMSString(u"minigameTimeSuffix");
  Freetype::LoadColor(255, 220, 120, 255);
  Freetype::DrawLine(time_text, std::floor(pos_.x + 282.0f), text_y);

  if (phase_ != Phase::kPlaying) {
    return;
  }
  static auto turn =
      WzResource::LoadTexture(WzResource::ui_->find(u"Minigame.img/Common/turn"));
  if (turn == nullptr) {
    return;
  }
  // 框贴在头像槽位上（槽位 y 36..143，框 97x115 居中）。
  const int slot = turn_color_ == 0 ? 0 : 1;
  SDL_FRect r{std::floor(pos_.x + kSlotX[slot] - turn->w / 2.0f),
              std::floor(pos_.y + 32.0f), static_cast<float>(turn->w),
              static_cast<float>(turn->h)};
  Window::Render(turn, nullptr, &r);
}

void MinigameOmokUiSystem::RenderResult() {
  if (result_ < 0) {
    return;
  }
  static auto win =
      WzResource::LoadTexture(WzResource::ui_->find(u"Minigame.img/Common/win"));
  static auto lose =
      WzResource::LoadTexture(WzResource::ui_->find(u"Minigame.img/Common/lose"));
  static auto draw =
      WzResource::LoadTexture(WzResource::ui_->find(u"Minigame.img/Common/draw"));
  static auto char_win = WzResource::LoadTexture(
      WzResource::ui_->find(u"Minigame.img/Common/charWin"));
  static auto char_lose = WzResource::LoadTexture(
      WzResource::ui_->find(u"Minigame.img/Common/charLose"));
  static auto char_draw = WzResource::LoadTexture(
      WzResource::ui_->find(u"Minigame.img/Common/charDraw"));

  // 大幅结算画布盖在棋盘上（095 DrawGameResult：248x117 居中于棋盘）。
  auto* big = result_ == 0 ? win : (result_ == 1 ? lose : draw);
  SDL_FRect r{pos_.x + 63, pos_.y + 151, static_cast<float>(big->w),
              static_cast<float>(big->h)};
  Window::Render(big, nullptr, &r);

  // 头顶小牌（095：胜负牌画在头像上方 y=113）。
  auto* my_tag = result_ == 0   ? char_win
                 : result_ == 1 ? char_lose
                                : char_draw;
  auto* peer_tag = result_ == 0   ? char_lose
                   : result_ == 1 ? char_win
                                  : char_draw;
  r = {pos_.x + kSlotX[my_slot_] - static_cast<float>(my_tag->w) / 2,
       pos_.y + 108, static_cast<float>(my_tag->w),
       static_cast<float>(my_tag->h)};
  Window::Render(my_tag, nullptr, &r);
  r = {pos_.x + kSlotX[1 - my_slot_] - static_cast<float>(peer_tag->w) / 2,
       pos_.y + 108, static_cast<float>(peer_tag->w),
       static_cast<float>(peer_tag->h)};
  Window::Render(peer_tag, nullptr, &r);
}


void MinigameOmokUiSystem::ClampChatScroll() {
  const int total = static_cast<int>(chat_log_.size());
  const int max_scroll = std::max(0, total - kChatMaxLines);
  chat_scroll_ = std::clamp(chat_scroll_, 0, max_scroll);
}

void MinigameOmokUiSystem::RenderChatScroll() {
  // 样式和位置都对齐 package UI：直接用 Scroll 组件（Basic.img/VScr4），
  // 放在背景预留的槽位里。
  const int total = static_cast<int>(chat_log_.size());
  const int max_scroll = std::max(0, total - kChatMaxLines);
  Scroll scroll(static_cast<uint32_t>(max_scroll - chat_scroll_),
                static_cast<uint32_t>(std::max(total, kChatMaxLines)),
                static_cast<int32_t>(kScrollbarH),
                static_cast<uint32_t>(kChatMaxLines));
  scroll.pos = {std::floor(pos_.x + kScrollbarX),
                std::floor(pos_.y + kScrollbarY)};
  scroll.top = CursorGameInstance::cursor_ui_ == Render;
  scroll.Render();
}


void MinigameOmokUiSystem::SendChat() {
  if (chat_input_.text.empty()) {
    return;
  }
  // 服务端只把消息转给对方，自己这条要本地回显。
  AddChat(CharacterGameInstance::self_.name +
          WzResource::LoadMSString(u"chatSep", u" : ") + chat_input_.text);
  fbs::ClientCharacterMinigameT m;
  m.step = 5;
  m.chat = {chat_input_.text.begin(), chat_input_.text.end()};
  ClientRequest::SendToHost(m);
  chat_input_.text.clear();
  chat_input_.cur = 0;
  chat_input_.composition.clear();
  chat_scroll_ = 0;  // 发完自动回到最新
}

void MinigameOmokUiSystem::EventButtonEnter() { SendChat(); }

void MinigameOmokUiSystem::RenderChat() {
  ClampChatScroll();
  Freetype::LoadSize(12);
  Freetype::LoadColor(80, 60, 20, 255);
  const int total = static_cast<int>(chat_log_.size());
  int begin = total - kChatMaxLines - chat_scroll_;
  begin = std::max(0, begin);
  const int end_idx = std::min(total, begin + kChatMaxLines);
  for (int i = begin; i < end_idx; ++i) {
    Freetype::DrawLine(chat_log_[i], std::floor(pos_.x + kChatTextX),
                       std::floor(pos_.y + kChatLogY + (i - begin) * kChatLineH));
  }
  RenderChatScroll();
  chat_input_.Render();
}

UIComponents& MinigameOmokUiSystem::GetComponent() {
  components_.clear();
  auto add_button = [](const char16_t* path, SDL_FRect rect, bool enable,
                       void (*callback)()) {
    // 禁用时也注册，Button::Render 会画 disabled/0（灰掉），并且不响应 hover/点击。
    Button button{.node = WzResource::ui_->find(path),
                  .rect = rect,
                  .enable = enable,
                  .focused = CursorGameInstance::cursor_ui_ == Render};
    // 按钮按整数像素渲染，避免半像素造成的模糊/偏移。
    button.rect.x = std::floor(pos_.x + rect.x);
    button.rect.y = std::floor(pos_.y + rect.y);
    button.rect.w = std::floor(rect.w);
    button.rect.h = std::floor(rect.h);
    button.callback = callback;
    components_.push_back(button);
  };

  if (phase_ == Phase::kPlaying) {
    add_button(u"Minigame.img/btForfeit", kForfeitRect, true,
               EventButtonForfeit);
    add_button(u"Minigame.img/btUndo", kUndoRect, !undo_pending_ && !history_.empty(),
               EventButtonUndo);
    add_button(u"Minigame.img/btDraw", kDrawRect, !draw_pending_,
               EventButtonDraw);
  } else {
    // 双方都可以准备（准备过之后按钮变灰）。
    // 准备按钮可反复切换：已准备时再点一次 = 取消准备（095 OnUserCancelReady）。
    add_button(u"Minigame.img/btReady", kReadyBtnRect, true,
               EventButtonReady);
    if (my_slot_ == 0) {
      // 房主：只有双方都准备后才能点开始。
      add_button(u"Minigame.img/btStart", kStartBtnRect,
                 my_ready_ && peer_ready_, EventButtonStart);
    }
  }
  // 聊天输入框右边的 ENTER 按钮：点击发送。
  add_button(u"Minigame.img/btEnter", kEnterRect, true,
             EventButtonEnter);
  add_button(u"Minigame.img/btLeave", kLeaveRect, true, EventButtonLeave);

  return components_;
}

bool MinigameOmokUiSystem::EventUI(SDL_Event* event) {
  return DispatchButtonClick(GetComponent(), true);
}


bool MinigameOmokUiSystem::Render() {
  // 房间气泡属于地图层：先画，房间窗口再盖在上面。
  RenderBackgrnd();
  RenderTurn();
  RenderStoneBoxes();
  RenderPlayers();
  RenderStones();
  RenderResult();
  RenderChat();
  RenderUI();
  return true;
}

void MinigameOmokUiSystem::PutStoneAt(float mx, float my) {
  float dx = mx - pos_.x - kBoardOriginX;
  float dy = my - pos_.y - kBoardOriginY;
  if (dx < -8 || dy < -8 || dx > (kBoardSize - 1) * kBoardSpacing + 8 ||
      dy > (kBoardSize - 1) * kBoardSpacing + 8) {
    return;
  }
  int col = static_cast<int>(std::lround(dx / kBoardSpacing));
  int row = static_cast<int>(std::lround(dy / kBoardSpacing));
  if (col < 0 || col >= kBoardSize || row < 0 || row >= kBoardSize) {
    return;
  }
  // 095 GetStoneCheckerPositionFromPoint：交叉点周围 14x14 判定。
  if (std::fabs(dx - col * kBoardSpacing) > 8 ||
      std::fabs(dy - row * kBoardSpacing) > 8) {
    return;
  }
  // 不是自己的回合、或该交叉点已有棋子时都不发送落子请求，
  // 避免同一位置被连点、也避免非回合内点击被服务端丢弃后玩家以为“没反应”。
  if (phase_ != Phase::kPlaying || turn_color_ != my_color_) {
    return;
  }
  if (board_[row][col] != 0) {
    return;
  }
  SendStep(4, static_cast<uint8_t>(col), static_cast<uint8_t>(row));
}

void MinigameOmokUiSystem::EventButtonStart() {
  SendStep(2);
}

void MinigameOmokUiSystem::EventButtonReady() {
  // 切换准备状态：已准备 → 取消准备（x=0），否则准备（x=1）。
  my_ready_ = !my_ready_;
  AudioGameInstance::PlayNow(u"MiniGame.img/Ready");
  SendStep(1, my_ready_ ? 1 : 0);
}

void MinigameOmokUiSystem::EventButtonForfeit() {
  SendStep(10);
}

void MinigameOmokUiSystem::EventButtonUndo() {
  if (undo_pending_) {
    return;
  }
  undo_pending_ = true;
  SendStep(6);
}

void MinigameOmokUiSystem::EventButtonDraw() {
  if (draw_pending_) {
    return;
  }
  draw_pending_ = true;
  SendStep(8);
}

void MinigameOmokUiSystem::EventButtonLeave() {
  SendStep(3);
  // 退房时清掉本地准备状态（服务端 ready[] 也会清），避免下次进房一进去就是已准备。
  my_ready_ = false;
  peer_ready_ = false;
  has_peer_ = false;
  phase_ = Phase::kIdle;
  Close();
}

bool MinigameOmokUiSystem::Event(SDL_Event* event) {
  if (phase_ == Phase::kIdle) {
    return true;
  }
  auto cr = chat_input_.Event(event);
  bool r = true;
  switch (event->type) {
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
      if (event->button.button == SDL_BUTTON_LEFT) {
        // 滚动条：点滑块开始拖动，点轨道直接跳转。
        if (event->button.button == SDL_BUTTON_LEFT) {
          // 事件里的 button.x/y 才是窗口内坐标；
          // Window::mouse_pos_ 在窗口失焦时会退化成屏幕坐标。
          const float mx = event->button.x;
          const float my = event->button.y;
          const float track_x = std::floor(pos_.x + kScrollbarX);
          const float track_y = std::floor(pos_.y + kScrollbarY);

          const int total = static_cast<int>(chat_log_.size());
          const int max_scroll = std::max(0, total - kChatMaxLines);
          const float track_h = kScrollbarH;
          const float thumb_h = std::clamp(
              track_h * kChatMaxLines / static_cast<float>(std::max(1, total)),
              12.0f, track_h);
          float ratio = 0.0f;
          if (max_scroll > 0) {
            ratio = static_cast<float>(max_scroll - chat_scroll_) /
                    static_cast<float>(max_scroll);
          }
          const float thumb_y = track_y + (track_h - thumb_h) * ratio;
          if (mx >= track_x && mx <= track_x + kScrollbarW && my >= track_y &&
              my <= track_y + track_h) {
            constexpr float kArrowH = 13.0f;  // VScr4 上/下按钮高度
            if (my >= track_y && my < track_y + kArrowH) {
              // 上箭头：往前翻一行
              chat_scroll_ = std::min(chat_scroll_ + 1, max_scroll);
            } else if (my > track_y + track_h - kArrowH &&
                       my <= track_y + track_h) {
              // 下箭头：回到新一行
              chat_scroll_ = std::max(chat_scroll_ - 1, 0);
            } else if (max_scroll > 0) {
              // 按住滑块或轨道任意位置都进入拖动状态：
              // 按下时先按点击位置跳一下，之后跟着鼠标移动连续翻页。
              chat_drag_ = true;
              chat_drag_y_ = my;
              chat_drag_scroll0_ = chat_scroll_;
              if (track_h > thumb_h) {
                const float t = (my - track_y - thumb_h * 0.5f) /
                                (track_h - thumb_h);
                chat_scroll_ = std::clamp(
                    max_scroll -
                        static_cast<int>(std::lround(t * max_scroll)),
                    0, max_scroll);
              }
              chat_drag_scroll0_ = chat_scroll_;
            } else if (false) {
              const float t = (my - track_y - thumb_h * 0.5f) /
                              (track_h - thumb_h);
              chat_scroll_ = std::clamp(
                  max_scroll - static_cast<int>(std::lround(t * max_scroll)),
                  0, max_scroll);
            }
            r = false;
            break;
          }
        }

        // 点击输入框外时退出输入状态，恢复游戏键盘系统。
        if (cr &&
            std::ranges::find(System::event_systems_,
                               &KeyboardInputSystem::Event) ==
                System::event_systems_.end()) {
          System::event_systems_.push_back(KeyboardInputSystem::Event);
        }
        if (CursorIn()) {
          r = false;
        }
      }
      break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
      if (chat_drag_) {
        chat_drag_ = false;
        r = false;
        break;
      }
      if (event->button.button == SDL_BUTTON_LEFT && CursorIn()) {
        if (!EventUI(event)) {
          if (phase_ == Phase::kPlaying && turn_color_ == my_color_) {
            PutStoneAt(Window::mouse_pos_.x, Window::mouse_pos_.y);
          }
        }
        r = false;
      }
      break;
    }
    case SDL_EVENT_MOUSE_WHEEL: {
      // 滚轮在聊天框内 = 翻看聊天记录
      const SDL_FPoint mp{event->wheel.mouse_x, event->wheel.mouse_y};
      // 聊天框内、或直接悬在滚动条上滚轮都算
      const bool in_box =
          mp.x >= pos_.x + kChatBoxX &&
          mp.x <= pos_.x + kChatBoxX + kChatBoxW &&
          mp.y >= pos_.y + kChatBoxY &&
          mp.y <= pos_.y + kChatBoxY + kChatBoxH;
      const bool in_bar =
          mp.x >= pos_.x + kScrollbarX &&
          mp.x <= pos_.x + kScrollbarX + kScrollbarW &&
          mp.y >= pos_.y + kScrollbarY &&
          mp.y <= pos_.y + kScrollbarY + kScrollbarH;
      if (in_box || in_bar) {
        const int max_scroll =
            std::max(0, static_cast<int>(chat_log_.size()) - kChatMaxLines);
        chat_scroll_ = std::clamp(
            chat_scroll_ + (event->wheel.y > 0 ? 1 : -1), 0, max_scroll);
        r = false;
      }
      break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
      if (chat_drag_) {
        const int total = static_cast<int>(chat_log_.size());
        const int max_scroll = std::max(0, total - kChatMaxLines);
        Scroll scroll(static_cast<uint32_t>(max_scroll - chat_drag_scroll0_),
                      static_cast<uint32_t>(std::max(total, kChatMaxLines)),
                      static_cast<int32_t>(kScrollbarH),
                      static_cast<uint32_t>(kChatMaxLines));
        scroll.pos = {std::floor(pos_.x + kScrollbarX),
                      std::floor(pos_.y + kScrollbarY)};
        // Scroll::Drag() short-circuits unless the bar is "focused", which for
        // this throwaway instance means top = true.
        scroll.top = true;
        const auto v = static_cast<int>(scroll.Drag(SDL_FPoint{
            event->motion.x, event->motion.y}));
        chat_scroll_ = std::clamp(max_scroll - v, 0, max_scroll);
        r = false;
      }
      break;
    }
    case SDL_EVENT_TEXT_INPUT:
    case SDL_EVENT_TEXT_EDITING: {
      r = false;
      break;
    }
    case SDL_EVENT_KEY_DOWN: {
      auto scan_code = event->key.scancode;
      if (scan_code == SDL_SCANCODE_ESCAPE) {
        if (chat_input_.active) {
          chat_input_.Close();
          chat_input_.text.clear();
          chat_input_.cur = 0;
          chat_input_.composition.clear();
          if (std::ranges::find(System::event_systems_,
                                &KeyboardInputSystem::Event) ==
              System::event_systems_.end()) {
            System::event_systems_.push_back(KeyboardInputSystem::Event);
          }
        } else {
          EventButtonLeave();
        }
        r = false;
      } else if (scan_code == SDL_SCANCODE_RETURN) {
        if (chat_input_.active) {
          SendChat();
        } else {
          chat_input_.Active();
          // 打字期间键盘系统被摘掉，之前按住的方向键收不到 key-up，退出聊天后
          // 人物会一直朝那个方向走；开始输入时先清掉按键状态。
          KeyboardInputSystem::Reset();
          std::erase(System::event_systems_, KeyboardInputSystem::Event);
        }
        r = false;
      } else if (chat_input_.active) {
        r = false;
      }
      break;
    }
    default: {
      break;
    }
  }
  return r;
}

}  // namespace sdlms
